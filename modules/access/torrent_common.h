/*****************************************************************************
 * torrent_common.h: helpers shared by the torrent access and playlist modules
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

#ifndef VLC_TORRENT_COMMON_H
# define VLC_TORRENT_COMMON_H

#include <string.h>
#include <vlc_strings.h>

/**
 * Tells whether a file inside a torrent looks like a video or audio file,
 * based on its extension.
 */
static inline bool IsTorrentMediaFile(const char *path)
{
    static const char *const extensions[] = {
        /* video */
        "3gp", "asf", "avi", "divx", "flv", "m2ts", "m4v", "mkv", "mov",
        "mp4", "mpeg", "mpg", "mts", "ogv", "rm", "rmvb", "ts", "vob",
        "webm", "wmv",
        /* audio */
        "aac", "ac3", "aif", "aiff", "ape", "dts", "flac", "m4a", "m4b",
        "mka", "mp2", "mp3", "mpc", "oga", "ogg", "opus", "ra", "wav",
        "wma", "wv",
    };
    const char *ext = strrchr(path, '.');
    if (ext == NULL)
        return false;
    ext++;
    for (size_t i = 0; i < sizeof(extensions) / sizeof(extensions[0]); i++)
        if (vlc_ascii_strcasecmp(ext, extensions[i]) == 0)
            return true;
    return false;
}

#endif /* VLC_TORRENT_COMMON_H */
