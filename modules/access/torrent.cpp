/*****************************************************************************
 * torrent.cpp : BitTorrent access module for VLC (libtorrent-rasterbar)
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
 * Streams one file out of a .torrent download.
 *
 * MRL syntax:
 *   torrent://<path to .torrent file>?file=<file index>
 *   magnet:?xt=urn:btih:<info hash>[&...]
 *   magnet:?xt=urn:btih:<info hash>[&...]&file=<file index>
 *
 * A magnet link without a "file" selection behaves as a playlist node: the
 * metadata is fetched from the swarm (DHT/trackers/peers), then every media
 * file is listed as a "magnet:...&file=<index>" subitem. Metadata fetched
 * from a magnet is cached so that subitems (and later replays) do not have
 * to fetch it again.
 *
 * The "file" option selects which file of the torrent to play (as listed in
 * the torrent info dictionary, 0-based). Without it, the largest video/audio
 * file is selected. Such MRLs are normally created by the torrent playlist
 * import module (modules/demux/playlist/torrent.cpp) when opening a .torrent
 * file, so that every media file of the torrent shows up in the playlist.
 *
 * Playback is progressive ("on air"): reads only wait for the pieces they
 * need, so playback starts as soon as the first pieces arrive, long before
 * the file is complete. A deadline window ahead of the read position keeps
 * the download sequential, and the last pieces of the file are prefetched
 * early since container indexes (MP4 moov, MKV cues, AVI index) usually sit
 * at the end and are needed before playback can start.
 *
 * A single libtorrent session is shared by all open torrent accesses. The
 * torrent itself is shared (and reference counted) between accesses playing
 * different files of the same torrent, so the payload is only downloaded
 * once. Only the pieces of the files currently open are downloaded, with
 * deadlines set on a window ahead of the read position to get sequential
 * (stream friendly) behaviour.
 *
 * By default the downloaded data is kept on disk (in "torrent-save-path")
 * so that replaying a torrent does not download it again. When the
 * "torrent-keep-download" option is disabled, the data is deleted as soon
 * as the torrent is no longer used by any access, to save storage space.
 * With "torrent-memory-only", nothing is written to disk at all: a custom
 * in-memory disk I/O subsystem (torrent_memory.hpp) buffers the media in
 * RAM for the duration of playback.
 */

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <exception>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <vlc_common.h>
#include <vlc_access.h>
#include <vlc_configuration.h>
#include <vlc_fs.h>
#include <vlc_input_item.h>
#include <vlc_interrupt.h>
#include <vlc_plugin.h>
#include <vlc_url.h>

#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/alert_types.hpp>
#include <libtorrent/download_priority.hpp>
#include <libtorrent/load_torrent.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/settings_pack.hpp>
#include <libtorrent/torrent_handle.hpp>
#include <libtorrent/torrent_info.hpp>
#include <libtorrent/torrent_status.hpp>
#include <libtorrent/write_resume_data.hpp>
#include <libtorrent/version.hpp>

#include "torrent_common.h"
#include "torrent_memory.hpp"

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

/*****************************************************************************
 * Module descriptor
 *****************************************************************************/
#define SAVEPATH_TEXT N_("Download directory")
#define SAVEPATH_LONGTEXT N_( \
    "Directory where torrent data is downloaded. Data is kept across " \
    "sessions so that replaying a torrent does not download it again. " \
    "By default, the user download directory is used.")

#define DOWNRATE_TEXT N_("Maximum download rate (KiB/s)")
#define DOWNRATE_LONGTEXT N_("Maximum torrent download rate in KiB/s. 0 means unlimited.")

#define UPRATE_TEXT N_("Maximum upload rate (KiB/s)")
#define UPRATE_LONGTEXT N_("Maximum torrent upload (seeding) rate in KiB/s. 0 means unlimited.")

#define KEEP_TEXT N_("Keep downloaded data")
#define KEEP_LONGTEXT N_( \
    "Keep the torrent data on disk after playback so that it can be " \
    "replayed without downloading again. When disabled, the data is " \
    "deleted as soon as the torrent is no longer in use, to save storage " \
    "space. Switching between files of the same torrent may then " \
    "re-download some data.")

#define MEMORY_TEXT N_("Play in memory only (no disk storage)")
#define MEMORY_LONGTEXT N_( \
    "Do not write any torrent data to disk. The media is buffered in RAM " \
    "while playing and discarded afterwards. This saves storage space, " \
    "but uses memory proportional to the file size and downloads the " \
    "data again on each playback.")

static int  Open(vlc_object_t *);
static void Close(vlc_object_t *);

vlc_module_begin()
    set_shortname(N_("Torrent"))
    set_description(N_("BitTorrent input"))
    set_subcategory(SUBCAT_INPUT_ACCESS)
    add_string("torrent-save-path", "", SAVEPATH_TEXT, SAVEPATH_LONGTEXT)
    add_integer("torrent-download-rate", 0, DOWNRATE_TEXT, DOWNRATE_LONGTEXT)
    add_integer("torrent-upload-rate", 0, UPRATE_TEXT, UPRATE_LONGTEXT)
    add_bool("torrent-keep-download", true, KEEP_TEXT, KEEP_LONGTEXT)
    add_bool("torrent-memory-only", false, MEMORY_TEXT, MEMORY_LONGTEXT)
    set_capability("access", 0)
    add_shortcut("torrent", "magnet")
    set_callbacks(Open, Close)
vlc_module_end()

namespace {

/* Amount of data to request ahead of the current read position. */
constexpr size_t READAHEAD_BYTES = 8 * 1024 * 1024;
constexpr int READAHEAD_MIN = 4;   /* pieces */
constexpr int READAHEAD_MAX = 64;  /* pieces */

/* Tail prefetch: container indexes usually sit at the end of the file. */
constexpr size_t TAIL_BYTES = 2 * 1024 * 1024;
constexpr int TAIL_MIN = 1;  /* pieces */
constexpr int TAIL_MAX = 8;  /* pieces */

/* A piece fetched from the libtorrent disk thread. */
struct PieceBuffer
{
    std::vector<char> data;
    bool error = false; /* the disk read failed */
};

/* State shared by every access reading from the same torrent. */
struct TorrentEntry
{
    lt::torrent_handle handle;
    unsigned refs = 0; /* number of open accesses */
    int num_files = 0;
    bool keep = true; /* keep the data on disk once the torrent is closed */
    std::map<lt::file_index_t, unsigned> open_files;
    std::map<lt::piece_index_t, PieceBuffer> cache;
    std::set<lt::piece_index_t> pending; /* read_piece() requests in flight */
};

/* The process-wide libtorrent session, shared by all torrent accesses. */
struct Session
{
    lt::session session;
    std::mutex mutex;
    std::condition_variable cond;
    std::map<lt::sha1_hash, std::shared_ptr<TorrentEntry>> torrents;
    unsigned refs = 0;
    bool stop = false;
    std::thread thread;

    explicit Session(vlc_object_t *obj, bool memory)
        : session(Params(obj, memory))
    {
        thread = std::thread([this] { DispatchAlerts(); });
    }

    ~Session()
    {
        {
            std::lock_guard<std::mutex> lock(mutex);
            stop = true;
        }
        thread.join();
    }

    static lt::session_params Params(vlc_object_t *obj, bool memory)
    {
        lt::session_params params(Settings(obj));
        if (memory)
            params.disk_io_constructor =
                [](lt::io_context &ios, lt::settings_interface const &s,
                   lt::counters &c) -> std::unique_ptr<lt::disk_interface>
                {
                    return std::make_unique<vlc_torrent::MemoryDiskIO>(ios, s, c);
                };
        return params;
    }

    static lt::settings_pack Settings(vlc_object_t *obj)
    {
        lt::settings_pack pack;
        pack.set_str(lt::settings_pack::user_agent, "VLC/" PACKAGE_VERSION);
        pack.set_int(lt::settings_pack::alert_mask,
                     lt::alert_category::error | lt::alert_category::storage);
        const int down = var_InheritInteger(obj, "torrent-download-rate");
        const int up = var_InheritInteger(obj, "torrent-upload-rate");
        pack.set_int(lt::settings_pack::download_rate_limit,
                     down > 0 ? down * 1024 : 0);
        pack.set_int(lt::settings_pack::upload_rate_limit,
                     up > 0 ? up * 1024 : 0);
        /* Never queue torrents: every torrent open in VLC must stay active. */
        pack.set_int(lt::settings_pack::active_downloads, -1);
        pack.set_int(lt::settings_pack::active_seeds, -1);
        pack.set_int(lt::settings_pack::active_limit, -1);
        return pack;
    }

    /* Routes read_piece_alert results to the per-torrent piece caches. */
    void DispatchAlerts()
    {
        for (;;)
        {
            session.wait_for_alert(lt::milliseconds(250));
            {
                std::lock_guard<std::mutex> lock(mutex);
                if (stop)
                    return;
            }

            std::vector<lt::alert *> alerts;
            session.pop_alerts(&alerts);
            if (alerts.empty())
                continue;

            std::lock_guard<std::mutex> lock(mutex);
            for (lt::alert *a : alerts)
            {
                lt::read_piece_alert *rpa = lt::alert_cast<lt::read_piece_alert>(a);
                if (rpa == nullptr)
                    continue;
                auto it = torrents.find(rpa->handle.info_hashes().get_best());
                if (it == torrents.end())
                    continue;
                TorrentEntry &entry = *it->second;
                PieceBuffer buf;
                if (rpa->error || rpa->buffer.get() == nullptr)
                    buf.error = true;
                else
                    buf.data.assign(rpa->buffer.get(),
                                    rpa->buffer.get() + rpa->size);
                entry.cache[rpa->piece] = std::move(buf);
                entry.pending.erase(rpa->piece);
            }
            cond.notify_all();
        }
    }
};

std::mutex session_mutex;
Session *session_instance = nullptr;        /* disk-backed */
Session *session_instance_memory = nullptr; /* RAM-only */

Session *AcquireSession(vlc_object_t *obj, bool memory)
{
    std::lock_guard<std::mutex> lock(session_mutex);
    Session *&inst = memory ? session_instance_memory : session_instance;
    if (inst == nullptr)
        inst = new Session(obj, memory);
    inst->refs++;
    return inst;
}

void ReleaseSession(Session *s)
{
    std::lock_guard<std::mutex> lock(session_mutex);
    if (--s->refs == 0)
    {
        if (session_instance == s)
            session_instance = nullptr;
        if (session_instance_memory == s)
            session_instance_memory = nullptr;
        delete s;
    }
}

/* Downloads only the files that are currently open. */
void UpdateFilePriorities(TorrentEntry &entry)
{
    std::vector<lt::download_priority_t> priorities(entry.num_files,
                                                    lt::dont_download);
    for (const auto &pair : entry.open_files)
        priorities[static_cast<int>(pair.first)] = lt::default_priority;
    entry.handle.prioritize_files(priorities);
}

} // anonymous namespace

struct access_sys_t
{
    Session *session;
    std::shared_ptr<TorrentEntry> entry;
    lt::sha1_hash hash;
    bool directory = false; /* magnet playlist node (no file selected yet) */
    std::string magnet;     /* original magnet MRL, to build subitem MRLs */
    lt::file_index_t file{ -1 };
    int num_files;
    int64_t file_offset; /* offset of the file within the torrent payload */
    int64_t size;        /* size of the file */
    int64_t offset = 0;  /* read position within the file */
    int piece_length;
    int first_piece, last_piece; /* inclusive range of pieces covering the file */
    int readahead;
    int deadline_first = 0, deadline_last = 0; /* half-open piece window */
    int tail_first = 0, tail_last = 0; /* half-open tail prefetch window */
};

/*****************************************************************************
 * Piece fetching
 *****************************************************************************/
/* Sets deadlines on [cur, cur + readahead) so that libtorrent downloads the
 * pieces we are about to read first. Called with the session mutex held. */
static void UpdateDeadlines(access_sys_t *sys, int cur)
{
    const int first = cur;
    const int last = std::min(cur + sys->readahead, sys->last_piece + 1);
    if (first == sys->deadline_first && last == sys->deadline_last)
        return;

    const lt::torrent_handle &handle = sys->entry->handle;
    for (int p = sys->deadline_first; p < sys->deadline_last; p++)
        if ((p < first || p >= last)
            && (p < sys->tail_first || p >= sys->tail_last))
            handle.reset_piece_deadline(lt::piece_index_t(p));
    for (int p = first; p < last; p++)
        handle.set_piece_deadline(lt::piece_index_t(p), (p - cur) * 100);
    sys->deadline_first = first;
    sys->deadline_last = last;
}

/* Drops cached pieces far away from the read position. */
static void EvictCache(TorrentEntry &entry, int cur, int readahead)
{
    for (auto it = entry.cache.begin(); it != entry.cache.end(); )
    {
        const int p = static_cast<int>(it->first);
        if (p < cur - 4 || p > cur + readahead + 8)
            it = entry.cache.erase(it);
        else
            ++it;
    }
}

/* Waits for a piece to be downloaded, reads it from disk through libtorrent
 * and copies the requested chunk out. Returns 0 on success, -1 on error. */
static int ReadPiece(stream_t *access, access_sys_t *sys, int piece,
                     size_t in_piece, size_t chunk, uint8_t *out)
{
    Session &s = *sys->session;
    std::unique_lock<std::mutex> lock(s.mutex);
    TorrentEntry &entry = *sys->entry;

    UpdateDeadlines(sys, piece);

    for (;;)
    {
        if (vlc_killed())
            return -1;

        auto it = entry.cache.find(lt::piece_index_t(piece));
        if (it != entry.cache.end())
        {
            if (it->second.error)
            {
                msg_Err(access, "torrent piece %d read error", piece);
                return -1;
            }
            if (it->second.data.size() < in_piece + chunk)
            {
                msg_Err(access, "torrent piece %d is too small", piece);
                return -1;
            }
            memcpy(out, it->second.data.data() + in_piece, chunk);
            EvictCache(entry, piece, sys->readahead);
            return 0;
        }

        if (entry.handle.have_piece(lt::piece_index_t(piece)))
        {
            if (entry.pending.insert(lt::piece_index_t(piece)).second)
                entry.handle.read_piece(lt::piece_index_t(piece));
        }

        /* Wait for the alert thread (piece download / disk read completion). */
        if (s.cond.wait_for(lock, std::chrono::milliseconds(100))
                == std::cv_status::timeout)
        {
            const lt::torrent_status st = entry.handle.status();
            if (st.errc)
            {
                msg_Err(access, "torrent error: %s", st.errc.message().c_str());
                return -1;
            }
        }
    }
}

/*****************************************************************************
 * Stream callbacks
 *****************************************************************************/
static ssize_t Read(stream_t *access, void *buf, size_t len)
{
    auto *sys = static_cast<access_sys_t *>(access->p_sys);

    if (sys->offset >= sys->size)
        return 0; /* end of file */
    len = std::min<size_t>(len, sys->size - sys->offset);

    auto *out = static_cast<uint8_t *>(buf);
    size_t done = 0;
    while (done < len)
    {
        const int64_t pos = sys->file_offset + sys->offset + done;
        const int piece = static_cast<int>(pos / sys->piece_length);
        const size_t in_piece = static_cast<size_t>(pos % sys->piece_length);
        const size_t chunk =
            std::min(len - done, static_cast<size_t>(sys->piece_length) - in_piece);

        if (ReadPiece(access, sys, piece, in_piece, chunk, out + done) != 0)
            return done > 0 ? static_cast<ssize_t>(done) : -1;
        done += chunk;
    }
    sys->offset += done;
    return static_cast<ssize_t>(done);
}

static int Seek(stream_t *access, uint64_t offset)
{
    auto *sys = static_cast<access_sys_t *>(access->p_sys);
    if (offset > static_cast<uint64_t>(sys->size))
        return VLC_EGENERIC;
    sys->offset = offset; /* piece deadlines are updated on the next read */
    return VLC_SUCCESS;
}

static int Control(stream_t *access, int query, va_list args)
{
    auto *sys = static_cast<access_sys_t *>(access->p_sys);

    switch (query)
    {
        case STREAM_CAN_SEEK:
            *va_arg(args, bool *) = true;
            break;
        case STREAM_CAN_FASTSEEK:
            *va_arg(args, bool *) = false;
            break;
        case STREAM_CAN_PAUSE:
        case STREAM_CAN_CONTROL_PACE:
        case STREAM_CAN_DOWNLOAD:
            *va_arg(args, bool *) = true;
            break;
        case STREAM_GET_SIZE:
            *va_arg(args, uint64_t *) = sys->size;
            break;
        case STREAM_GET_PTS_DELAY:
            *va_arg(args, vlc_tick_t *) =
                VLC_TICK_FROM_MS(var_InheritInteger(access, "network-caching"));
            break;
        case STREAM_SET_PAUSE_STATE:
        {
            const bool pause = va_arg(args, int) != 0;
            std::lock_guard<std::mutex> lock(sys->session->mutex);
            /* Only pause the torrent if no other access is using it. */
            if (sys->entry->refs == 1)
            {
                if (pause)
                {
                    /* Drop auto-management so the queue cannot resume it. */
                    sys->entry->handle.unset_flags(lt::torrent_flags::auto_managed);
                    sys->entry->handle.pause();
                }
                else
                {
                    sys->entry->handle.set_flags(lt::torrent_flags::auto_managed);
                    sys->entry->handle.resume();
                }
            }
            break;
        }
        default:
            return VLC_EGENERIC;
    }
    return VLC_SUCCESS;
}

/* Picks the largest media file, or the largest file if there is none. */
static int SelectDefaultFile(const lt::file_storage &files)
{
    int best = -1, best_media = -1;
    for (int i = 0; i < files.num_files(); i++)
    {
        const lt::file_index_t idx(i);
        if (best < 0 || files.file_size(idx) > files.file_size(lt::file_index_t(best)))
            best = i;
        if (IsTorrentMediaFile(files.file_path(idx).c_str())
            && (best_media < 0
                || files.file_size(idx) > files.file_size(lt::file_index_t(best_media))))
            best_media = i;
    }
    return best_media >= 0 ? best_media : best;
}

/* Extracts our "file=<index>" parameter from a magnet query string. */
static long MagnetFileOption(const char *mrl)
{
    for (const char *p = strchr(mrl, '?'); p != nullptr; p = strchr(p, '&'))
    {
        p++;
        if (strncmp(p, "file=", 5) != 0)
            continue;
        char *end;
        const long val = strtol(p + 5, &end, 10);
        if (end != p + 5 && (*end == '\0' || *end == '&') && val >= 0)
            return val;
    }
    return -1;
}

/* Cache path for metadata fetched from a magnet link, so that playlist
 * subitems and later replays do not have to fetch it from the swarm again. */
static std::string MetadataCachePath(const lt::sha1_hash &hash)
{
    char *cache = config_GetUserDir(VLC_CACHE_DIR);
    if (cache == nullptr)
        return {};
    std::string dir = std::string(cache) + "/torrents";
    free(cache);
    vlc_mkdir_parent(dir.c_str(), 0700);

    char hex[41];
    for (int i = 0; i < 20; i++)
        snprintf(hex + 2 * i, 3, "%02x", (unsigned char)hash.data()[i]);
    return dir + "/" + hex + ".torrent";
}

static void SaveMetadataCache(const std::string &path,
                              const std::shared_ptr<const lt::torrent_info> &ti)
{
    if (path.empty())
        return;
    try
    {
        lt::add_torrent_params params;
        params.ti = std::const_pointer_cast<lt::torrent_info>(ti);
        const std::vector<char> buf = lt::write_torrent_file_buf(params, {});
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        f.write(buf.data(), buf.size());
    }
    catch (const std::exception &)
    {
        /* Best effort: the metadata can always be fetched again. */
    }
}

/* Blocks until the swarm provides the torrent metadata (magnet links).
 * Returns nullptr on error or interruption. */
static std::shared_ptr<const lt::torrent_info>
WaitMetadata(stream_t *access, const lt::torrent_handle &handle,
             const std::string &cache_path)
{
    msg_Dbg(access, "waiting for torrent metadata from the swarm");
    for (;;)
    {
        if (vlc_killed())
            return nullptr;
        std::shared_ptr<const lt::torrent_info> ti = handle.torrent_file();
        if (ti)
        {
            SaveMetadataCache(cache_path, ti);
            return ti;
        }
        const lt::torrent_status st = handle.status();
        if (st.errc)
        {
            msg_Err(access, "torrent error: %s", st.errc.message().c_str());
            return nullptr;
        }
        if (vlc_msleep_i11e(VLC_TICK_FROM_MS(100)) != 0)
            return nullptr; /* interrupted */
    }
}

/* Lists the media files of a magnet link as playlist subitems. */
static int ReadDir(stream_t *access, input_item_node_t *node)
{
    auto *sys = static_cast<access_sys_t *>(access->p_sys);
    const std::shared_ptr<const lt::torrent_info> ti =
        sys->entry->handle.torrent_file();
    if (!ti)
        return VLC_EGENERIC;
    const lt::file_storage &files = TorrentFiles(*ti);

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

        const std::string mrl = sys->magnet + "&file=" + std::to_string(i);
        const size_t slash = file_path.find_last_of("/\\");
        const char *name = slash == std::string::npos
            ? file_path.c_str() : file_path.c_str() + slash + 1;

        input_item_t *item =
            input_item_NewExt(mrl.c_str(), name, INPUT_DURATION_UNSET,
                              ITEM_TYPE_FILE, ITEM_NET);
        if (item == nullptr)
            continue;
        input_item_node_AppendItem(node, item);
        input_item_Release(item);
    }
    return VLC_SUCCESS;
}

static int DirControl(stream_t *access, int query, va_list args)
{
    if (query == STREAM_GET_TYPE)
    {
        *va_arg(args, int *) = ITEM_TYPE_PLAYLIST;
        return VLC_SUCCESS;
    }
    return access_vaDirectoryControlHelper(access, query, args);
}

/* Undoes the torrent registration done by Open(). */
static void ReleaseTorrent(access_sys_t *sys)
{
    Session &s = *sys->session;
    std::lock_guard<std::mutex> lock(s.mutex);
    TorrentEntry &entry = *sys->entry;

    for (int p = sys->deadline_first; p < sys->deadline_last; p++)
        entry.handle.reset_piece_deadline(lt::piece_index_t(p));
    for (int p = sys->tail_first; p < sys->tail_last; p++)
        entry.handle.reset_piece_deadline(lt::piece_index_t(p));

    auto it = entry.open_files.find(sys->file);
    if (it != entry.open_files.end() && --it->second == 0)
        entry.open_files.erase(it);

    if (--entry.refs == 0)
    {
        /* Delete the payload (including the part-file) unless the user
         * asked to keep it for later reuse. */
        s.session.remove_torrent(entry.handle,
            entry.keep ? lt::remove_flags_t{}
                       : lt::remove_flags_t(lt::session::delete_files));
        s.torrents.erase(sys->hash);
    }
    else
        UpdateFilePriorities(entry);
}

static int Open(vlc_object_t *obj)
{
    auto *access = (stream_t *)obj;
    const char *mrl = access->psz_url;
    const bool is_magnet = strncasecmp(mrl, "magnet:", 7) == 0;
    const bool memory = var_InheritBool(access, "torrent-memory-only");

    lt::error_code ec;
    lt::add_torrent_params params;
    long file_idx = -1;
    std::string cache_path;

    if (is_magnet)
    {
        file_idx = MagnetFileOption(mrl);
        params = lt::parse_magnet_uri(mrl, ec);
        if (ec)
        {
            msg_Err(obj, "invalid magnet link: %s", ec.message().c_str());
            return VLC_EGENERIC;
        }

        /* Reuse cached metadata when available. In memory-only mode nothing
         * is written to disk, so the metadata cache is neither read nor
         * written. */
        if (!memory)
            cache_path = MetadataCachePath(params.info_hashes.get_best());
        if (!cache_path.empty())
        {
            lt::error_code cec;
            lt::add_torrent_params cached =
                lt::load_torrent_file(cache_path, cec, {});
            if (!cec && cached.ti
                && cached.ti->info_hashes().get_best()
                       == params.info_hashes.get_best())
                params.ti = std::move(cached.ti);
        }
    }
    else
    {
        /* Parse torrent://<path>?file=<index> */
        vlc_url_t url;
        if (vlc_UrlParse(&url, mrl) != 0 || url.psz_path == nullptr
            || url.psz_path[0] == '\0')
        {
            vlc_UrlClean(&url);
            msg_Err(obj, "invalid torrent MRL (expected "
                    "torrent://<path to .torrent>?file=<index>)");
            return VLC_EGENERIC;
        }

        if (url.psz_option != nullptr)
        {
            const char *opt = url.psz_option;
            if (strncmp(opt, "file=", 5) == 0)
                opt += 5;
            char *end;
            const long val = strtol(opt, &end, 10);
            if (end != opt && (*end == '\0' || *end == '&') && val >= 0)
                file_idx = val;
        }

        /* vlc_UrlParse() keeps the path percent-encoded. */
        char *path = vlc_uri_decode_duplicate(url.psz_path);
        vlc_UrlClean(&url);
        if (path == nullptr)
            return VLC_EGENERIC;

        params = lt::load_torrent_file(path, ec, {});
        if (ec)
            msg_Err(obj, "cannot load torrent file %s: %s", path,
                    ec.message().c_str());
        free(path);
        if (ec)
            return VLC_EGENERIC;
    }

    /* Download directory: option, else the user download directory. */
    char *opt_path = var_InheritString(access, "torrent-save-path");
    std::string save_path;
    if (opt_path != nullptr && opt_path[0] != '\0')
        save_path = opt_path;
    free(opt_path);
    if (save_path.empty())
    {
        char *dir = config_GetUserDir(VLC_DOWNLOAD_DIR);
        if (dir != nullptr)
        {
            save_path = dir;
            free(dir);
        }
    }
    if (save_path.empty())
        save_path = ".";
    params.save_path = std::move(save_path);

    auto *sys = new (std::nothrow) access_sys_t;
    if (sys == nullptr)
        return VLC_ENOMEM;

    try
    {
        sys->session = AcquireSession(obj, memory);
    }
    catch (const std::exception &e)
    {
        msg_Err(obj, "cannot start torrent session: %s", e.what());
        delete sys;
        return VLC_EGENERIC;
    }

    sys->hash = is_magnet ? params.info_hashes.get_best()
                          : params.ti->info_hashes().get_best();
    sys->directory = is_magnet && file_idx < 0;
    if (is_magnet)
        sys->magnet = mrl;

    bool registered = false;
    {
        Session &s = *sys->session;
        std::lock_guard<std::mutex> lock(s.mutex);

        auto it = s.torrents.find(sys->hash);
        if (it != s.torrents.end())
            sys->entry = it->second;
        else
        {
            lt::torrent_handle handle = s.session.add_torrent(params, ec);
            if (ec)
            {
                msg_Err(obj, "cannot add torrent: %s", ec.message().c_str());
                ReleaseSession(sys->session);
                delete sys;
                return VLC_EGENERIC;
            }
            sys->entry = std::make_shared<TorrentEntry>();
            sys->entry->handle = handle;
            s.torrents.emplace(sys->hash, sys->entry);
        }
        sys->entry->refs++;
        sys->entry->keep = var_InheritBool(access, "torrent-keep-download");
        registered = true;
    }

    /* Magnet links start without metadata: fetch it from the swarm. */
    std::shared_ptr<const lt::torrent_info> ti;
    if (is_magnet && !params.ti)
        ti = WaitMetadata(access, sys->entry->handle, cache_path);
    else
        ti = is_magnet ? params.ti
                       : std::const_pointer_cast<const lt::torrent_info>(params.ti);
    if (!ti)
        goto error;

    {
        const lt::file_storage &files = TorrentFiles(*ti);
        if (files.num_files() <= 0)
            goto error;
        sys->entry->num_files = files.num_files();
        sys->num_files = files.num_files();

        if (sys->directory)
        {
            /* Playlist node: list files, do not download any payload. */
            std::lock_guard<std::mutex> lock(sys->session->mutex);
            UpdateFilePriorities(*sys->entry);

            access->p_sys = sys;
            access->pf_readdir = ReadDir;
            access->pf_control = DirControl;
            return VLC_SUCCESS;
        }

        if (file_idx < 0)
            file_idx = SelectDefaultFile(files);
        if (file_idx >= files.num_files())
        {
            msg_Err(obj, "torrent has no file #%ld", file_idx);
            goto error;
        }
        const lt::file_index_t file(static_cast<int>(file_idx));

        sys->file = file;
        sys->file_offset = files.file_offset(file);
        sys->size = files.file_size(file);
        sys->piece_length = files.piece_length();
        sys->first_piece = static_cast<int>(sys->file_offset / sys->piece_length);
        sys->last_piece = sys->size > 0
            ? static_cast<int>((sys->file_offset + sys->size - 1) / sys->piece_length)
            : sys->first_piece;
        sys->readahead = std::clamp(
            static_cast<int>(READAHEAD_BYTES / sys->piece_length),
            READAHEAD_MIN, READAHEAD_MAX);
        const int tail_count = std::clamp(
            static_cast<int>(TAIL_BYTES / sys->piece_length),
            TAIL_MIN, TAIL_MAX);
        sys->tail_first = std::max(sys->first_piece,
                                   sys->last_piece + 1 - tail_count);
        sys->tail_last = sys->last_piece + 1;

        {
            std::lock_guard<std::mutex> lock(sys->session->mutex);
            sys->entry->open_files[file]++;
            UpdateFilePriorities(*sys->entry);

            /* Start downloading right away, without waiting for the first
             * read: the head window for playback, plus the file tail (at a
             * lower urgency) for container indexes. */
            UpdateDeadlines(sys, sys->first_piece);
            const lt::torrent_handle &handle = sys->entry->handle;
            for (int p = sys->tail_first; p < sys->tail_last; p++)
                handle.set_piece_deadline(lt::piece_index_t(p),
                                          1000 + (p - sys->tail_first) * 200);
        }

        msg_Dbg(obj, "streaming file \"%s\" (%" PRId64 " bytes) from torrent",
                files.file_path(file).c_str(), sys->size);

        access->p_sys = sys;
        access->pf_read = Read;
        access->pf_seek = Seek;
        access->pf_control = Control;
        return VLC_SUCCESS;
    }

error:
    if (registered)
        ReleaseTorrent(sys);
    ReleaseSession(sys->session);
    delete sys;
    return VLC_EGENERIC;
}

static void Close(vlc_object_t *obj)
{
    auto *access = (stream_t *)obj;
    auto *sys = static_cast<access_sys_t *>(access->p_sys);

    ReleaseTorrent(sys);
    ReleaseSession(sys->session);
    delete sys;
}
