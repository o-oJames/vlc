/*****************************************************************************
 * torrent_cache.h: reduced-resolution disk cache helpers for torrent media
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

#ifndef VLC_TORRENT_CACHE_H
# define VLC_TORRENT_CACHE_H

#include <cstdio>
#include <cstdlib>
#include <string>

#include <inttypes.h>

#include <sys/stat.h>

#include <vlc_common.h>
#include <vlc_configuration.h>
#include <vlc_fs.h>

#include <libtorrent/info_hash.hpp>
#include <libtorrent/sha1_hash.hpp>

namespace vlc_torrent_cache {

namespace lt = libtorrent;

/* Target heights accepted by the cache-resolution selector. 0 means "keep the
 * original torrent payload" (no transcoding). */
static inline bool ValidHeight(int height)
{
    return height == 0 || height == 360 || height == 480 || height == 720
        || height == 1080 || height == 1440 || height == 2160;
}

/* Rough H.264 bitrate budget (kb/s) for each target height. */
static inline int Bitrate(int height)
{
    switch (height)
    {
        case 2160: return 15000;
        case 1440: return 9000;
        case 1080: return 6000;
        case 720:  return 2500;
        case 480:  return 1200;
        case 360:  return 700;
        default:   return 0;
    }
}

/* Canonical cache key: prefer the v1 info-hash. Must match the access module's
 * CanonicalHash() so the playlist import and the torrent access agree on the
 * cache file name for hybrid / v2 torrents (otherwise a cache written by one is
 * never found by the other). */
static inline lt::sha1_hash CanonicalHash(const lt::info_hash_t &hashes)
{
    return hashes.has_v1() ? hashes.v1 : hashes.get_best();
}

static inline std::string HashHex(const lt::sha1_hash &hash)
{
    char hex[41];
    for (int i = 0; i < 20; i++)
        snprintf(hex + 2 * i, 3, "%02x",
                 static_cast<unsigned char>(hash.data()[i]));
    return hex;
}

/* Download directory used for torrent payload and the reduced cache. */
static inline std::string SavePath(vlc_object_t *obj)
{
    char *opt = var_InheritString(obj, "torrent-save-path");
    std::string path;
    if (opt != nullptr && opt[0] != '\0')
        path = opt;
    free(opt);
    if (path.empty())
    {
        char *dir = config_GetUserDir(VLC_DOWNLOAD_DIR);
        if (dir != nullptr)
        {
            path = dir;
            free(dir);
        }
    }
    if (path.empty())
        path = ".";
    return path;
}

static inline std::string Dir(const std::string &save_path)
{
    return save_path + "/.vlc-torrent-cache";
}

static inline std::string Path(const std::string &save_path,
                               const std::string &hash_hex, int file_index,
                               int height)
{
    return Dir(save_path) + "/" + hash_hex + "-" + std::to_string(file_index)
         + "-" + std::to_string(height) + "p.mkv";
}

static inline std::string DonePath(const std::string &path)
{
    return path + ".done";
}

static inline std::string IndexPath(const std::string &path)
{
    return path + ".idx";
}

/* Duration (in VLC ticks) of the reusable prefix recorded by the transcode.
 * Returns VLC_TICK_INVALID when no usable index exists. */
static inline vlc_tick_t CachedDuration(const std::string &path)
{
    FILE *f = vlc_fopen(IndexPath(path).c_str(), "r");
    if (f == nullptr)
        return VLC_TICK_INVALID;

    int64_t us = 0;
    int eos = 0;
    const int n = fscanf(f, "%" PRId64 " %d", &us, &eos);
    fclose(f);
    if (n < 1 || us <= 0)
        return VLC_TICK_INVALID;
    return VLC_TICK_FROM_US(us);
}

/* A cache is reusable once it has a completion marker or a partial index. */
static inline bool Exists(const std::string &path)
{
    struct stat st;
    if (vlc_stat(path.c_str(), &st) != 0 || st.st_size <= 0)
        return false;
    if (vlc_stat(DonePath(path).c_str(), &st) == 0)
        return true;
    return CachedDuration(path) != VLC_TICK_INVALID;
}

static inline bool Complete(const std::string &path)
{
    struct stat st;
    if (vlc_stat(DonePath(path).c_str(), &st) != 0)
        return false;
    if (vlc_stat(path.c_str(), &st) != 0 || st.st_size <= 0)
        return false;
    return true;
}

static inline std::string Escape(const std::string &value)
{
    char *escaped = config_StringEscape(value.c_str());
    std::string result = escaped != nullptr ? escaped : "";
    free(escaped);
    return result;
}

/* Sout chain that plays the reduced-resolution transcode while writing the
 * same transcoded payload to the cache file. The transcode runs first, then a
 * duplicate feeds both the display branch and the cache file, so playback
 * matches the cached resolution instead of the original torrent quality. The
 * std chain is a single duplicate "dst" value: it must be quoted (and escaped)
 * as one piece or the option parser would split it at the ':'. The standard
 * output's "done" marker is only written on a clean end-of-stream;
 * seeks/interruptions keep the partial cache and its time index. */
static inline std::string Sout(const std::string &path, int height)
{
    const std::string dst = Escape(path);
    const std::string done = Escape(DonePath(path));
    const std::string transcode =
        "transcode{vcodec=h264,vb=" + std::to_string(Bitrate(height))
        + ",height=" + std::to_string(height)
        + ",acodec=mp4a,ab=128,channels=2,samplerate=48000,scodec=none}";
    const std::string cache =
        "std{access=file,mux=mkv,dst=\"" + dst + "\",done=\"" + done + "\"}";
    return "#" + transcode + ":duplicate{dst=display,dst=\""
        + Escape(cache) + "\"}";
}

/* Demux filter that plays a partial cache first and then switches to the
 * original torrent payload. The cache path is passed via the
 * "torrent-cache-path" input option. */
static inline std::string FilterChain(const std::string &path, int height)
{
    (void)path;
    (void)height;
    return "torrent_cache";
}

} // namespace vlc_torrent_cache

#endif /* VLC_TORRENT_CACHE_H */
