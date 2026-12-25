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
 * Wraps the demuxer of a torrent stream. A torrent access blocks a read until
 * the needed pieces arrive from the swarm. The input thread only processes
 * controls (seeks, pause, stop) between demux calls, so a read that blocks for
 * a long time at the current position delays a seek: the already buffered
 * decoded data keeps playing at the old time until the read finally returns.
 *
 * To keep the input responsive, this filter checks how many bytes the
 * underlying (prefetch-buffered) stream can supply without blocking. When no
 * data at the read position is available yet, it returns
 * VLC_DEMUXER_BUFFERING instead of calling the demuxer (which would block).
 * The input then rebuffers, shows the loading indicator and stays able to
 * process a seek immediately; once the pieces arrive the demuxer runs and
 * playback resumes at the requested position. This mirrors how adaptive
 * streaming demuxers report buffering.
 */

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include <vlc_common.h>
#include <vlc_plugin.h>
#include <vlc_demux.h>
#include <vlc_stream.h>

static int Demux(demux_t *demux)
{
    /* demux->s is the upstream demuxer; its input byte stream carries the
     * prefetch buffer fed by the torrent access. */
    stream_t *s = demux->s->s;
    if (s != NULL)
    {
        uint64_t avail = 0;
        bool eof = false;
        if (vlc_stream_Control(s, STREAM_GET_AVAILABLE, &avail, &eof)
                == VLC_SUCCESS && !eof && avail == 0)
            return VLC_DEMUXER_BUFFERING;
    }
    return demux_Demux(demux->s);
}

static int Control(demux_t *demux, int query, va_list args)
{
    return demux_vaControl(demux->s, query, args);
}

static int Open(vlc_object_t *obj)
{
    demux_t *demux = (demux_t *)obj;

    /* Only meaningful for a stream that reports non-blocking availability
     * (the torrent prefetch path). Otherwise stay a transparent pass-through. */
    demux->pf_demux = Demux;
    demux->pf_control = Control;
    return VLC_SUCCESS;
}

vlc_module_begin()
    set_description(N_("Torrent buffering demux filter"))
    set_subcategory(SUBCAT_INPUT_STREAM_FILTER)
    set_capability("demux_filter", 0)
    set_callbacks(Open, NULL)
    add_shortcut("torrent_buffering")
vlc_module_end()
