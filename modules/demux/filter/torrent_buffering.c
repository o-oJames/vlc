/*****************************************************************************
 * torrent_buffering.c: keep the input responsive while torrent data downloads.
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

/**
 * Wraps the demuxer of a torrent stream so that the input thread never waits
 * for the swarm.
 *
 * A torrent access blocks a read until the needed pieces arrive. The input
 * thread only processes controls (pause, seek, stop) between demux calls, so
 * any read that blocks at the current position delays them: the picture
 * freezes while the clock keeps running, the play button keeps showing
 * "pause" after a click, and a seek is only honoured once the data arrives.
 *
 * Two things are needed to avoid that:
 *
 *  - Demuxing only runs when the byte stream can serve it without blocking.
 *    The filter asks the (prefetch-buffered) stream how much data is ready
 *    and returns VLC_DEMUXER_BUFFERING when it is not enough, exactly like
 *    adaptive streaming demuxers do. The input then rebuffers, shows the
 *    loading indicator and stays able to process controls immediately. The
 *    threshold adapts to the largest amount a single demux call ever
 *    consumed, so a call cannot drain the buffer half way through.
 *
 *  - Seeks are acknowledged at once. The demuxer would otherwise block
 *    inside DEMUX_SET_POSITION/DEMUX_SET_TIME reading the target position.
 *    The request is recorded, reported as done (so the position bar jumps
 *    immediately) and the byte stream is moved to the target so the download
 *    window follows. The real demuxer seek is performed later, once the
 *    target pieces are available; until then the filter reports buffering.
 */

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include <vlc_common.h>
#include <vlc_plugin.h>
#include <vlc_demux.h>
#include <vlc_stream.h>
#include <vlc_interrupt.h>

typedef struct
{
    stream_t *s;          /* byte stream feeding the upstream demuxer */
    uint64_t size;        /* stream size, 0 when unknown */
    uint64_t gate;        /* bytes needed to run one demux call */
    uint64_t max_used;    /* largest consumption of a single demux call */
    vlc_tick_t length;    /* media length, VLC_TICK_INVALID when unknown */

    /* Seek acknowledged to the input but not yet applied to the demuxer. */
    bool pending;
    int pending_query;    /* DEMUX_SET_POSITION or DEMUX_SET_TIME */
    double pending_pos;
    vlc_tick_t pending_time;
    bool pending_precise;
} demux_sys_t;

/* Availability thresholds: enough for one demux call, small enough not to
 * delay start-up on a slow swarm. */
#define GATE_INITIAL (16 * 1024)
#define GATE_FLOOR   (16 * 1024)
#define GATE_CEIL    (1024 * 1024)

/* The input calls the demuxer again immediately when it reports buffering.
 * Wait a little (like the adaptive demuxers do) so a slow swarm does not turn
 * the input loop into a busy spin, while keeping control latency low. */
static void Wait(demux_t *demux)
{
    (void) demux;
    vlc_msleep_i11e(VLC_TICK_FROM_MS(20)); /* interruptible by input stop */
}

static bool GetAvailable(demux_sys_t *sys, uint64_t *avail, bool *eof)
{
    return vlc_stream_Control(sys->s, STREAM_GET_AVAILABLE, avail, eof)
            == VLC_SUCCESS;
}

/* Bytes needed at the read position before the demuxer may run. */
static uint64_t Gate(demux_sys_t *sys)
{
    uint64_t gate = sys->gate;
    if (sys->size > 0)
    {
        const uint64_t offset = vlc_stream_Tell(sys->s);
        if (offset < sys->size && sys->size - offset < gate)
            gate = sys->size - offset;
    }
    return gate;
}

/* Byte offset of a seek target, UINT64_MAX when it cannot be computed. */
static uint64_t TargetOffset(demux_t *demux)
{
    demux_sys_t *sys = demux->p_sys;
    if (sys->size == 0)
        return UINT64_MAX;

    if (sys->pending_query == DEMUX_SET_POSITION)
        return (uint64_t)(sys->pending_pos * (double)sys->size);

    if (sys->length == VLC_TICK_INVALID || sys->length <= VLC_TICK_0)
        return UINT64_MAX;
    const double frac = (double)(sys->pending_time - VLC_TICK_0)
                      / (double)(sys->length - VLC_TICK_0);
    if (frac < 0.0 || frac > 1.0)
        return UINT64_MAX;
    return (uint64_t)(frac * (double)sys->size);
}

/* Performs the recorded seek once its target data is available.
 * Returns false while the input should keep reporting buffering. */
static bool ApplyPendingSeek(demux_t *demux)
{
    demux_sys_t *sys = demux->p_sys;
    uint64_t avail = 0;
    bool eof = false;

    if (GetAvailable(sys, &avail, &eof) && !eof && avail < Gate(sys))
        return false;

    int ret;
    if (sys->pending_query == DEMUX_SET_POSITION)
        ret = demux_Control(demux->s, DEMUX_SET_POSITION, sys->pending_pos,
                            sys->pending_precise);
    else
        ret = demux_Control(demux->s, DEMUX_SET_TIME, sys->pending_time,
                            sys->pending_precise);

    sys->pending = false;
    if (ret != VLC_SUCCESS)
        msg_Warn(demux, "torrent seek could not be applied");
    return true;
}

static int Demux(demux_t *demux)
{
    demux_sys_t *sys = demux->p_sys;

    if (sys->pending && !ApplyPendingSeek(demux))
    {
        Wait(demux);
        return VLC_DEMUXER_BUFFERING;
    }

    uint64_t avail = 0;
    bool eof = false;
    if (!GetAvailable(sys, &avail, &eof))
        return demux_Demux(demux->s); /* no availability info: pass through */

    if (!eof && avail < Gate(sys))
    {
        Wait(demux);
        return VLC_DEMUXER_BUFFERING;
    }

    const uint64_t before = vlc_stream_Tell(sys->s);
    const int ret = demux_Demux(demux->s);
    const uint64_t after = vlc_stream_Tell(sys->s);

    /* Learn how much a demux call can consume so the next one is only started
     * when that much data is ready (a demuxer may read several blocks). */
    if (after > before)
    {
        const uint64_t used = after - before;
        if (used > sys->max_used)
        {
            sys->max_used = used;
            uint64_t gate = 2 * used;
            if (gate < GATE_FLOOR)
                gate = GATE_FLOOR;
            if (gate > GATE_CEIL)
                gate = GATE_CEIL;
            sys->gate = gate;
        }
    }
    return ret;
}

/* Acknowledges a seek without touching the demuxer: the input can move the
 * position bar and keep handling controls while the target downloads. */
static int DeferSeek(demux_t *demux, int query, double pos, vlc_tick_t time,
                     bool precise)
{
    demux_sys_t *sys = demux->p_sys;

    sys->pending = true;
    sys->pending_query = query;
    sys->pending_pos = pos;
    sys->pending_time = time;
    sys->pending_precise = precise;

    /* Move the byte stream now: this shifts the torrent download window to
     * the requested area instead of continuing to fetch the old position.
     * The demuxer is not called until the real seek is applied, so it never
     * reads from the moved position by accident. */
    const uint64_t offset = TargetOffset(demux);
    if (offset != UINT64_MAX && vlc_stream_Seek(sys->s, offset) != VLC_SUCCESS)
        msg_Warn(demux, "cannot move the torrent download window");

    return VLC_SUCCESS;
}

static int Control(demux_t *demux, int query, va_list args)
{
    demux_sys_t *sys = demux->p_sys;

    switch (query)
    {
        case DEMUX_SET_POSITION:
        {
            const double pos = va_arg(args, double);
            const bool precise = va_arg(args, int) != 0;
            return DeferSeek(demux, query, pos, VLC_TICK_INVALID, precise);
        }
        case DEMUX_SET_TIME:
        {
            const vlc_tick_t time = va_arg(args, vlc_tick_t);
            const bool precise = va_arg(args, int) != 0;
            return DeferSeek(demux, query, -1.0, time, precise);
        }
        case DEMUX_GET_POSITION:
        {
            double *pos = va_arg(args, double *);
            if (sys->pending)
            {
                if (sys->pending_query == DEMUX_SET_POSITION)
                {
                    *pos = sys->pending_pos;
                    return VLC_SUCCESS;
                }
                if (sys->length > VLC_TICK_0)
                {
                    *pos = (double)(sys->pending_time - VLC_TICK_0)
                         / (double)(sys->length - VLC_TICK_0);
                    return VLC_SUCCESS;
                }
            }
            return demux_Control(demux->s, DEMUX_GET_POSITION, pos);
        }
        case DEMUX_GET_TIME:
        {
            vlc_tick_t *time = va_arg(args, vlc_tick_t *);
            if (sys->pending)
            {
                if (sys->pending_query == DEMUX_SET_TIME)
                {
                    *time = sys->pending_time;
                    return VLC_SUCCESS;
                }
                if (sys->length > VLC_TICK_0)
                {
                    *time = VLC_TICK_0 + (vlc_tick_t)(sys->pending_pos
                            * (double)(sys->length - VLC_TICK_0));
                    return VLC_SUCCESS;
                }
            }
            return demux_Control(demux->s, DEMUX_GET_TIME, time);
        }
        case DEMUX_GET_LENGTH:
        {
            vlc_tick_t *length = va_arg(args, vlc_tick_t *);
            const int ret = demux_Control(demux->s, DEMUX_GET_LENGTH, length);
            if (ret == VLC_SUCCESS)
                sys->length = *length;
            return ret;
        }
        default:
            break;
    }
    return demux_vaControl(demux->s, query, args);
}

static int Open(vlc_object_t *obj)
{
    demux_t *demux = (demux_t *)obj;

    /* Only meaningful for a stream that reports non-blocking availability
     * (the torrent prefetch path). */
    stream_t *s = demux->s != NULL ? demux->s->s : NULL;
    if (s == NULL)
        return VLC_EGENERIC;

    uint64_t avail;
    bool eof;
    if (vlc_stream_Control(s, STREAM_GET_AVAILABLE, &avail, &eof)
            != VLC_SUCCESS)
        return VLC_EGENERIC;

    demux_sys_t *sys = malloc(sizeof (*sys));
    if (unlikely(sys == NULL))
        return VLC_ENOMEM;

    *sys = (demux_sys_t) {
        .s = s,
        .size = 0,
        .gate = GATE_INITIAL,
        .max_used = 0,
        .length = VLC_TICK_INVALID,
        .pending = false,
        .pending_query = 0,
        .pending_pos = 0.0,
        .pending_time = VLC_TICK_INVALID,
        .pending_precise = false,
    };
    if (vlc_stream_GetSize(s, &sys->size) != VLC_SUCCESS)
        sys->size = 0;

    demux->p_sys = sys;
    demux->pf_demux = Demux;
    demux->pf_control = Control;
    return VLC_SUCCESS;
}

static void Close(vlc_object_t *obj)
{
    demux_t *demux = (demux_t *)obj;
    free(demux->p_sys);
}

vlc_module_begin()
    set_description(N_("Torrent buffering demux filter"))
    set_subcategory(SUBCAT_INPUT_STREAM_FILTER)
    set_capability("demux_filter", 0)
    set_callbacks(Open, Close)
    add_shortcut("torrent_buffering")
vlc_module_end()
