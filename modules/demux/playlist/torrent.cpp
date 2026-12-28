/*****************************************************************************
 * torrent.cpp : BitTorrent playlist import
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
 * Opens a local .torrent file and exposes its content as a playlist: every
 * video/audio file it contains becomes a playlist item with a
 * "torrent://<path to .torrent>?file=<index>" MRL, streamed by the torrent
 * access module (modules/access/torrent.cpp). If the torrent contains no
 * recognizable media file, all files are listed instead. A torrent with a
 * single media file plays directly (VLC collapses single-item nodes).
 */

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include <algorithm>
#include <memory>
#include <new>
#include <string>

#include <vlc_common.h>
#include <vlc_access.h>
#include <vlc_configuration.h>
#include <vlc_demux.h>
#include <vlc_fs.h>
#include <vlc_input_item.h>
#include <vlc_plugin.h>
#include <vlc_url.h>

#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/load_torrent.hpp>
#include <libtorrent/torrent_info.hpp>
#include <libtorrent/version.hpp>

#include "../../access/torrent_common.h"
#include "../../access/torrent_cache.h"

namespace lt = libtorrent;

/* torrent_info::files() was renamed to layout() in libtorrent 2.1. */
static inline const lt::file_storage &TorrentFiles(const lt::torrent_info &ti)
{
#if LIBTORRENT_VERSION_NUM >= 20100
    return ti.layout();
#else
    return ti.files();
#endif
}

static int  Open(vlc_object_t *);
static void Close(vlc_object_t *);
static int  ReadDir(stream_t *, input_item_node_t *);
static int  Control(stream_t *, int, va_list);

vlc_module_begin()
    set_shortname(N_("Torrent playlist"))
    set_description(N_("BitTorrent playlist import"))
    set_subcategory(SUBCAT_INPUT_DEMUX)
    set_capability("demux", 10)
    set_callbacks(Open, Close)
    add_shortcut("torrent")
    add_file_extension("torrent")
vlc_module_end()

struct demux_sys_t
{
    std::string path; /* local path of the .torrent file */
    std::shared_ptr<const lt::torrent_info> info;
};

/* Looks like a bencoded torrent dictionary? */
static bool LooksLikeTorrent(stream_t *demux)
{
    if (stream_HasExtension(demux, ".torrent"))
        return true;

    char *mime = stream_MimeType(demux->s);
    const bool mime_match =
        mime != nullptr && vlc_ascii_strcasecmp(mime, "application/x-bittorrent") == 0;
    free(mime);
    if (mime_match)
        return true;

    const uint8_t *peek;
    const ssize_t len = vlc_stream_Peek(demux->s, &peek, 1024);
    if (len < 12 || peek[0] != 'd')
        return false;
    /* Typical leading keys of a torrent metainfo dictionary. */
    static const char *const keys[] = {
        "8:announce", "13:announce-list", "4:info", "10:created by",
    };
    for (const char *key : keys)
        if (std::search(peek, peek + len, key, key + strlen(key)) != peek + len)
            return true;
    return false;
}

static int Open(vlc_object_t *obj)
{
    auto *demux = (stream_t *)obj;

    if (!demux->obj.force && !LooksLikeTorrent(demux))
        return VLC_EGENERIC;

    input_item_t *item = demux->p_input_item;
    if (item == nullptr)
        return VLC_EGENERIC;

    /* The access module needs the .torrent file itself, so only local
     * torrent files can be expanded into a playlist. */
    char *path = vlc_uri2path(item->psz_uri);
    if (path == nullptr)
    {
        msg_Err(obj, "only local torrent files are supported");
        return VLC_EGENERIC;
    }

    lt::error_code ec;
    lt::add_torrent_params params = lt::load_torrent_file(path, ec, {});
    if (ec)
    {
        msg_Err(obj, "cannot parse torrent file %s: %s", path,
                ec.message().c_str());
        free(path);
        return VLC_EGENERIC;
    }
    if (TorrentFiles(*params.ti).num_files() <= 0)
    {
        free(path);
        return VLC_EGENERIC;
    }

    auto *sys = new (std::nothrow) demux_sys_t{ path, std::move(params.ti) };
    free(path);
    if (sys == nullptr)
        return VLC_ENOMEM;

    demux->p_sys = sys;
    demux->pf_readdir = ReadDir;
    demux->pf_control = Control;
    return VLC_SUCCESS;
}

static void Close(vlc_object_t *obj)
{
    auto *demux = (stream_t *)obj;
    delete static_cast<demux_sys_t *>(demux->p_sys);
}

static int ReadDir(stream_t *demux, input_item_node_t *node)
{
    auto *sys = static_cast<demux_sys_t *>(demux->p_sys);
    const lt::file_storage &files = TorrentFiles(*sys->info);

    char *base = vlc_path2uri(sys->path.c_str(), "torrent");
    if (base == nullptr)
        return VLC_ENOMEM;

    int height = static_cast<int>(
        var_InheritInteger(demux, "torrent-cache-resolution"));
    if (!vlc_torrent_cache::ValidHeight(height))
        height = 0;
    /* Background opens must not write a reduced-resolution disk cache. */
    if (demux->b_preparsing || demux->b_thumbnailing)
        height = 0;
    const std::string save_path = vlc_torrent_cache::SavePath(VLC_OBJECT(demux));
    const std::string hash_hex = vlc_torrent_cache::HashHex(
        vlc_torrent_cache::CanonicalHash(sys->info->info_hashes()));
    if (height > 0)
        vlc_mkdir_parent(vlc_torrent_cache::Dir(save_path).c_str(), 0700);

    /* If there is at least one media file, only list media files. */
    bool has_media = false;
    for (int i = 0; i < files.num_files(); i++)
        if (IsTorrentMediaFile(files.file_path(lt::file_index_t(i)).c_str()))
        {
            has_media = true;
            break;
        }

    for (int i = 0; i < files.num_files(); i++)
    {
        const std::string &file_path = files.file_path(lt::file_index_t(i));
        if (has_media && !IsTorrentMediaFile(file_path.c_str()))
            continue;

        /* Torrent file paths use '/' as separator (BEP 3). */
        const size_t slash = file_path.find_last_of("/\\");
        const char *name = slash == std::string::npos
            ? file_path.c_str() : file_path.c_str() + slash + 1;

        std::string mrl;
        bool cache_complete = false;
        bool cache_partial = false;
        std::string cache_path;
        if (height > 0)
        {
            cache_path = vlc_torrent_cache::Path(save_path, hash_hex, i, height);
            cache_complete = vlc_torrent_cache::Complete(cache_path);
            cache_partial = !cache_complete
                && vlc_torrent_cache::Exists(cache_path);
        }

        if (cache_complete)
        {
            char *uri = vlc_path2uri(cache_path.c_str(), "file");
            if (uri != nullptr)
            {
                mrl = uri;
                free(uri);
            }
        }
        if (mrl.empty())
            mrl = std::string(base) + "?file=" + std::to_string(i);

        input_item_t *item =
            input_item_NewExt(mrl.c_str(), name, INPUT_DURATION_UNSET,
                              ITEM_TYPE_FILE, ITEM_NET);
        if (item == nullptr)
            continue;

        input_item_CopyOptions(item, demux->p_input_item);
        if (height > 0 && !cache_complete)
        {
            const std::string res_opt =
                "torrent-cache-resolution=" + std::to_string(height);
            input_item_AddOption(item, res_opt.c_str(),
                                 VLC_INPUT_OPTION_TRUSTED);
            input_item_AddOption(item, "torrent-keep-download=0",
                                 VLC_INPUT_OPTION_TRUSTED);

            if (cache_partial)
            {
                const std::string path_opt =
                    "torrent-cache-path=" + vlc_torrent_cache::Escape(cache_path);
                input_item_AddOption(item, path_opt.c_str(),
                                     VLC_INPUT_OPTION_TRUSTED);
                const std::string filter =
                    "demux-filter=" + vlc_torrent_cache::FilterChain(cache_path,
                                                                     height);
                input_item_AddOption(item, filter.c_str(),
                                     VLC_INPUT_OPTION_TRUSTED);
            }
            else
            {
                const std::string sout =
                    "sout=" + vlc_torrent_cache::Sout(cache_path, height);
                input_item_AddOption(item, sout.c_str(),
                                     VLC_INPUT_OPTION_TRUSTED);
            }
        }

        input_item_node_AppendItem(node, item);
        input_item_Release(item);
    }
    free(base);
    return VLC_SUCCESS;
}

static int Control(stream_t *demux, int query, va_list args)
{
    switch (query)
    {
        case STREAM_GET_TYPE:
            *va_arg(args, int *) = ITEM_TYPE_PLAYLIST;
            return VLC_SUCCESS;
        default:
            return access_vaDirectoryControlHelper(demux, query, args);
    }
}
