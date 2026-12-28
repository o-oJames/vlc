/*****************************************************************************
 * torrent_cache.c: play a reduced-resolution partial cache first, then switch
 *                  to the original torrent payload.
 *****************************************************************************
 * Copyright (C) 2026 VLC authors and VideoLAN
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation; either version 2.1 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program; if not, write to the Free Software Foundation,
 * Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>

#include <vlc_common.h>
#include <vlc_plugin.h>
#include <vlc_demux.h>
#include <vlc_stream.h>
#include <vlc_es_out.h>
#include <vlc_fs.h>
#include <vlc_url.h>
#include <vlc_configuration.h>

typedef struct
{
    demux_t *p_cache;        /* reduced-resolution cache demuxer */
    demux_t *p_original;     /* underlying torrent demuxer */
    es_out_t *p_out;         /* real ES output shared by both */
    es_out_t cache_out;      /* proxy ES output boosting cache ES priority */
    char *psz_cache_uri;     /* cache file URI, kept to reopen on backward seek */
    vlc_tick_t i_cache_end;  /* reusable cached prefix duration */
    vlc_tick_t i_cache_time; /* last position actually demuxed from the cache */
    es_out_id_t *cache_es[ES_CATEGORY_COUNT]; /* cache ES per category */
    bool b_cache_phase;
} demux_sys_t;

/* The cache demuxer and the original demuxer share one ES output and each
 * registers its own elementary streams. During the cache phase the cache
 * streams must win selection over the silent, seeked-ahead original ones.
 * es_out auto-selects the higher-priority ES, so feed the cache demuxer through
 * a thin proxy that raises the priority of every ES it adds. Deleting the cache
 * demuxer on switch removes its ES and lets the original ones be selected again.
 */
static es_out_id_t *CacheEsAdd(es_out_t *out, input_source_t *in,
                               const es_format_t *fmt)
{
    demux_sys_t *sys = container_of(out, demux_sys_t, cache_out);
    es_out_id_t *id;
    if (fmt->i_priority >= ES_PRIORITY_SELECTABLE_MIN + 1)
    {
        /* Already high enough: no need to copy/boost. */
        id = sys->p_out->cbs->add(sys->p_out, in, fmt);
    }
    else
    {
        es_format_t boosted;
        if (es_format_Copy(&boosted, fmt) != VLC_SUCCESS)
        {
            /* Out of memory: still add the stream, just unboosted, rather than
             * dropping it (a NULL id would break demuxers that use it). */
            id = sys->p_out->cbs->add(sys->p_out, in, fmt);
        }
        else
        {
            boosted.i_priority = ES_PRIORITY_SELECTABLE_MIN + 1;
            id = sys->p_out->cbs->add(sys->p_out, in, &boosted);
            es_format_Clean(&boosted);
        }
    }
    if (id != NULL && fmt->i_cat >= 0 && fmt->i_cat < ES_CATEGORY_COUNT
        && sys->cache_es[fmt->i_cat] == NULL)
        sys->cache_es[fmt->i_cat] = id;
    return id;
}

static int CacheEsSend(es_out_t *out, es_out_id_t *id, block_t *block)
{
    demux_sys_t *sys = container_of(out, demux_sys_t, cache_out);
    return sys->p_out->cbs->send(sys->p_out, id, block);
}

static void CacheEsDel(es_out_t *out, es_out_id_t *id)
{
    demux_sys_t *sys = container_of(out, demux_sys_t, cache_out);
    for (int c = 0; c < ES_CATEGORY_COUNT; c++)
        if (sys->cache_es[c] == id)
            sys->cache_es[c] = NULL;
    sys->p_out->cbs->del(sys->p_out, id);
}

static int CacheEsControl(es_out_t *out, input_source_t *in, int query,
                          va_list args)
{
    demux_sys_t *sys = container_of(out, demux_sys_t, cache_out);
    return sys->p_out->cbs->control(sys->p_out, in, query, args);
}

static void CacheEsDestroy(es_out_t *out)
{
    /* Borrowed proxy embedded in demux_sys_t; freed with it. */
    (void)out;
}

static const struct es_out_callbacks cache_es_cbs = {
    .add = CacheEsAdd,
    .send = CacheEsSend,
    .del = CacheEsDel,
    .control = CacheEsControl,
    .destroy = CacheEsDestroy,
};

/* (Re)open the cache demuxer on the priority-boosting proxy output. */
static int OpenCacheDemux(demux_t *p_demux)
{
    demux_sys_t *sys = p_demux->p_sys;
    stream_t *s = vlc_stream_NewURL(p_demux, sys->psz_cache_uri);
    if (s == NULL)
        return VLC_EGENERIC;
    sys->p_cache = demux_New(VLC_OBJECT(p_demux), "any", sys->psz_cache_uri,
                             s, &sys->cache_out);
    if (sys->p_cache == NULL)
    {
        vlc_stream_Delete(s);
        return VLC_EGENERIC;
    }
    sys->b_cache_phase = true;
    sys->i_cache_time = VLC_TICK_INVALID;
    return VLC_SUCCESS;
}

static vlc_tick_t ReadCacheDuration(const char *psz_path)
{
    char *psz_idx = NULL;
    if (asprintf(&psz_idx, "%s.idx", psz_path) < 0)
        return VLC_TICK_INVALID;

    FILE *f = vlc_fopen(psz_idx, "r");
    free(psz_idx);
    if (f == NULL)
        return VLC_TICK_INVALID;

    int64_t us = 0;
    int eos = 0;
    const int n = fscanf(f, "%" PRId64 " %d", &us, &eos);
    fclose(f);
    if (n < 1 || us <= 0)
        return VLC_TICK_INVALID;
    return VLC_TICK_FROM_US(us);
}

static demux_t *ActiveDemux(demux_t *p_demux)
{
    demux_sys_t *p_sys = p_demux->p_sys;
    return p_sys->b_cache_phase ? p_sys->p_cache : p_sys->p_original;
}

static void SwitchToOriginal(demux_t *p_demux)
{
    demux_sys_t *p_sys = p_demux->p_sys;
    if (!p_sys->b_cache_phase)
        return;

    msg_Dbg(p_demux, "torrent cache prefix finished, switching to original");

    /* Switch at the last position actually demuxed from the cache. An
     * interrupted cache can hold less than the index claims, and GET_TIME at
     * EOF may be invalid, so prefer the tracked playback position over the
     * recorded prefix length (which would skip content). */
    vlc_tick_t i_switch = p_sys->i_cache_time;
    if (p_sys->p_cache != NULL)
    {
        vlc_tick_t i_time;
        if (demux_Control(p_sys->p_cache, DEMUX_GET_TIME, &i_time) == VLC_SUCCESS
            && i_time != VLC_TICK_INVALID)
            i_switch = i_time;
        /* Deleting the cache demuxer removes its ES from the shared output. */
        demux_Delete(p_sys->p_cache);
        p_sys->p_cache = NULL;
    }
    if (i_switch == VLC_TICK_INVALID)
        i_switch = p_sys->i_cache_end;

    es_out_Control(p_sys->p_out, ES_OUT_RESET_PCR);
    demux_Control(p_sys->p_original, DEMUX_SET_TIME, i_switch, true);
    p_sys->b_cache_phase = false;
}

static int Demux(demux_t *p_demux)
{
    demux_sys_t *p_sys = p_demux->p_sys;

    if (p_sys->b_cache_phase)
    {
        int i_ret = demux_Demux(p_sys->p_cache);
        if (i_ret == VLC_DEMUXER_EOF)
        {
            SwitchToOriginal(p_demux);
            return demux_Demux(p_sys->p_original);
        }
        if (i_ret != VLC_DEMUXER_SUCCESS)
            return i_ret;

        vlc_tick_t i_time;
        if (demux_Control(p_sys->p_cache, DEMUX_GET_TIME, &i_time) == VLC_SUCCESS
            && i_time != VLC_TICK_INVALID)
        {
            p_sys->i_cache_time = i_time;
            if (i_time >= p_sys->i_cache_end)
            {
                SwitchToOriginal(p_demux);
                return demux_Demux(p_sys->p_original);
            }
        }
        return VLC_DEMUXER_SUCCESS;
    }

    return demux_Demux(p_sys->p_original);
}

static int Control(demux_t *p_demux, int i_query, va_list args)
{
    demux_sys_t *p_sys = p_demux->p_sys;

    switch (i_query)
    {
        case DEMUX_CAN_SEEK:
            *va_arg(args, bool *) = true;
            return VLC_SUCCESS;

        case DEMUX_GET_LENGTH:
        {
            vlc_tick_t *pi_len = va_arg(args, vlc_tick_t *);
            /* The total duration is the original's. The partial cache only
             * covers a prefix, so reporting its length would shrink the seek
             * bar; report unknown instead. */
            return demux_Control(p_sys->p_original, DEMUX_GET_LENGTH, pi_len);
        }

        case DEMUX_GET_TIME:
            return demux_vaControl(ActiveDemux(p_demux), DEMUX_GET_TIME, args);

        case DEMUX_GET_POSITION:
        {
            double *pf_pos = va_arg(args, double *);
            vlc_tick_t i_time, i_len;
            if (demux_Control(ActiveDemux(p_demux), DEMUX_GET_TIME, &i_time)
                    != VLC_SUCCESS)
                return VLC_EGENERIC;
            if (demux_Control(p_demux, DEMUX_GET_LENGTH, &i_len) != VLC_SUCCESS
                || i_len <= 0)
                return VLC_EGENERIC;
            *pf_pos = (double)i_time / (double)i_len;
            return VLC_SUCCESS;
        }

        case DEMUX_SET_TIME:
        {
            vlc_tick_t i_time = va_arg(args, vlc_tick_t);
            bool b_precise = va_arg(args, int) != 0;

            if (i_time < p_sys->i_cache_end)
            {
                /* Seek back into the cached prefix: reopen the cache demuxer if
                 * a previous switch closed it, so the prefix plays from disk
                 * again instead of re-downloading from the torrent. */
                const bool reopen = p_sys->p_cache == NULL;
                if (reopen && OpenCacheDemux(p_demux) != VLC_SUCCESS)
                    return VLC_EGENERIC;
                if (demux_Control(p_sys->p_cache, DEMUX_SET_TIME,
                                  i_time, b_precise) != VLC_SUCCESS)
                    return VLC_EGENERIC;
                p_sys->b_cache_phase = true;
                es_out_Control(p_sys->p_out, ES_OUT_RESET_PCR);
                if (reopen)
                {
                    /* Force the reopened cache streams to win selection even if
                     * an original stream was explicitly selected by the user. */
                    for (int c = 0; c < ES_CATEGORY_COUNT; c++)
                        if (p_sys->cache_es[c] != NULL)
                            es_out_Control(p_sys->p_out, ES_OUT_SET_ES,
                                           p_sys->cache_es[c]);
                }
                /* Prefetch the original from the point where the cache ends so
                 * the switch is ready when the cached prefix runs out. */
                demux_Control(p_sys->p_original, DEMUX_SET_TIME,
                              p_sys->i_cache_end, true);
                return VLC_SUCCESS;
            }

            if (p_sys->b_cache_phase)
                SwitchToOriginal(p_demux);
            return demux_Control(p_sys->p_original, DEMUX_SET_TIME,
                                 i_time, b_precise);
        }

        case DEMUX_SET_POSITION:
        {
            double f_pos = va_arg(args, double);
            bool b_precise = va_arg(args, int) != 0;
            vlc_tick_t i_len;
            if (demux_Control(p_demux, DEMUX_GET_LENGTH, &i_len) != VLC_SUCCESS
                || i_len <= 0)
                return VLC_EGENERIC;
            vlc_tick_t i_time = (vlc_tick_t)(f_pos * (double)i_len);
            return demux_Control(p_demux, DEMUX_SET_TIME, i_time, b_precise);
        }

        case DEMUX_SET_NEXT_DEMUX_TIME:
        case DEMUX_SET_PAUSE_STATE:
        case DEMUX_GET_PTS_DELAY:
        case DEMUX_CAN_PAUSE:
        case DEMUX_CAN_CONTROL_PACE:
        case DEMUX_TEST_AND_CLEAR_FLAGS:
            return demux_vaControl(ActiveDemux(p_demux), i_query, args);

        case DEMUX_GET_META:
            return demux_vaControl(p_sys->p_original, i_query, args);

        default:
            return demux_vaControl(ActiveDemux(p_demux), i_query, args);
    }
}

static int Open(vlc_object_t *p_this)
{
    demux_t *p_demux = (demux_t *)p_this;

    char *psz_path = var_InheritString(p_demux, "torrent-cache-path");
    if (psz_path == NULL || psz_path[0] == '\0')
    {
        free(psz_path);
        return VLC_EGENERIC;
    }

    demux_sys_t *p_sys = calloc(1, sizeof(*p_sys));
    if (p_sys == NULL)
    {
        free(psz_path);
        return VLC_ENOMEM;
    }

    p_sys->p_original = p_demux->s;
    /* The underlying demuxer may itself be a demux filter (the torrent
     * buffering filter is prepended by the access), and a demux filter's
     * ->out is NULL. The real ES output shared by both branches lives at the
     * bottom of the filter chain, so walk down to it. */
    demux_t *p_out_owner = p_sys->p_original;
    while (p_out_owner != NULL && p_out_owner->out == NULL)
        p_out_owner = p_out_owner->s;
    p_sys->p_out = p_out_owner != NULL ? p_out_owner->out : NULL;
    if (p_sys->p_out == NULL)
    {
        free(psz_path);
        free(p_sys);
        return VLC_EGENERIC;
    }
    p_sys->cache_out.cbs = &cache_es_cbs;
    p_sys->i_cache_end = ReadCacheDuration(psz_path);
    if (p_sys->i_cache_end == VLC_TICK_INVALID)
    {
        free(psz_path);
        free(p_sys);
        return VLC_EGENERIC;
    }

    p_sys->psz_cache_uri = vlc_path2uri(psz_path, "file");
    free(psz_path);
    if (p_sys->psz_cache_uri == NULL)
    {
        free(p_sys);
        return VLC_ENOMEM;
    }

    p_demux->p_sys = p_sys;
    if (OpenCacheDemux(p_demux) != VLC_SUCCESS)
    {
        free(p_sys->psz_cache_uri);
        free(p_sys);
        p_demux->p_sys = NULL;
        return VLC_EGENERIC;
    }

    p_demux->pf_demux = Demux;
    p_demux->pf_control = Control;

    /* Start fetching the original payload for the switch point while the
     * cached prefix plays. */
    demux_Control(p_sys->p_original, DEMUX_SET_TIME, p_sys->i_cache_end, true);

    msg_Dbg(p_demux, "using torrent cache prefix up to %" PRId64 " us",
            (int64_t)p_sys->i_cache_end);
    return VLC_SUCCESS;
}

static void Close(vlc_object_t *p_this)
{
    demux_t *p_demux = (demux_t *)p_this;
    demux_sys_t *p_sys = p_demux->p_sys;

    if (p_sys->p_cache != NULL)
        demux_Delete(p_sys->p_cache);
    free(p_sys->psz_cache_uri);
    free(p_sys);
}

#define CACHEPATH_TEXT N_("Torrent cache file path")
#define CACHEPATH_LONGTEXT N_( \
    "Reduced-resolution cache file played first, before switching to the " \
    "original torrent payload. Set internally on cache playlist items; it " \
    "must be a registered option so the input option parser keeps it.")

vlc_module_begin()
    set_description(N_("Torrent cache-first demux filter"))
    set_subcategory(SUBCAT_INPUT_STREAM_FILTER)
    set_capability("demux_filter", 0)
    add_string("torrent-cache-path", "", CACHEPATH_TEXT, CACHEPATH_LONGTEXT)
    set_callbacks(Open, Close)
    add_shortcut("torrent_cache")
vlc_module_end()
