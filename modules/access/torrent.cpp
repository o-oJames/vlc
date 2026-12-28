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
 * Playback is progressive ("on air"): reads only wait for the pieces they
 * need, so playback starts as soon as the first pieces arrive.
 *
 * Download focus follows the playback position:
 *  - A play window ahead of the read position covers a fixed playback
 *    duration ("torrent-buffer-window", converted to bytes with the media
 *    bitrate). Its pieces carry urgent, position-ordered deadlines, so the
 *    swarm always works on what is needed to keep playing, including right
 *    after a seek.
 *  - Only once that window is fully downloaded does the focus shift to the
 *    rest of the content: the tail of the file (container indexes: MP4 moov,
 *    MKV cues, AVI index) and the next media file of the playlist. As soon as
 *    playback eats into the window again, the background work is dropped and
 *    every request goes back to the play window.
 *
 * Loading feedback:
 *  - While a read is blocked waiting for data, a cancellable progress dialog
 *    shows the download percentage, rate, peer count and estimated time to
 *    playback.
 *  - The per-piece availability of the file is published on the input item
 *    (hidden ".torrent" info category, "map" entry) so the interface can draw
 *    which parts of the seek bar are already downloaded and can be seeked to
 *    instantly. Human readable stats are published under "Torrent".
 *
 * Loading speed:
 *  - The libtorrent session and each torrent are kept alive for a grace
 *    period after the last access closes, so moving to the next file of the
 *    same torrent (e.g. a small sample followed by the main feature) reuses
 *    the warm swarm, the piece cache and the on-disk data instead of tearing
 *    everything down and starting over.
 *  - While a file plays, the next media file of the torrent is downloaded in
 *    the background at low priority, with its head and tail prefetched once
 *    the play window is full, so it is ready to play almost immediately when
 *    reached without ever slowing down the current playback.
 *  - Resume data is saved when a torrent is discarded (when keeping data) and
 *    reloaded on the next open, avoiding a full re-check / re-download.
 *  - Trackers are all announced in parallel and peer connection ramp-up is
 *    made more aggressive to reach full download speed sooner.
 */

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include <algorithm>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <exception>
#include <cstdint>
#include <cstdio>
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
#include <vlc_charset.h>
#include <vlc_configuration.h>
#include <vlc_fs.h>
#include <vlc_input_item.h>
#include <vlc_interrupt.h>
#include <vlc_plugin.h>
#include <vlc_stream.h>
#include <vlc_url.h>

#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/alert_types.hpp>
#include <libtorrent/download_priority.hpp>
#include <libtorrent/load_torrent.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/read_resume_data.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/settings_pack.hpp>
#include <libtorrent/socks5_stream.hpp>
#include <libtorrent/torrent_handle.hpp>
#include <libtorrent/torrent_info.hpp>
#include <libtorrent/torrent_status.hpp>
#include <libtorrent/write_resume_data.hpp>
#include <libtorrent/version.hpp>

#include "torrent_common.h"
#include "torrent_cache.h"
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

/* Canonical info-hash used as the session map key and for alert lookup. A
 * magnet carries the v1 hash (btih); for a hybrid torrent get_best() would
 * return v2, so keying the map by the magnet hash but looking up alerts by
 * get_best() would miss. Prefer v1 whenever present, consistently. */
static inline lt::sha1_hash CanonicalHash(const lt::info_hash_t &ih)
{
    return ih.has_v1() ? ih.v1 : ih.get_best();
}

/* torrent_status::pieces became a typed bitfield in libtorrent 2.0. */
static inline bool StatusHavePiece(const lt::torrent_status &st, int piece)
{
#if LIBTORRENT_VERSION_NUM >= 20000
    return st.pieces.get_bit(lt::piece_index_t(piece));
#else
    return st.pieces.get_bit(piece);
#endif
}

/* Formats a byte count for humans (KiB/MiB/GiB). */
static void HumanSize(double bytes, char *buf, size_t len)
{
    static const char *const unit[] = { "B", "KiB", "MiB", "GiB", "TiB" };
    int i = 0;
    while (bytes >= 1024.0 && i < 4)
    {
        bytes /= 1024.0;
        i++;
    }
    snprintf(buf, len, i == 0 ? "%.0f %s" : "%.1f %s", bytes, unit[i]);
}

/* Index of the next media file after "cur", or -1. Used to pre-load the file
 * the playlist is most likely to play next. */
static int NextMediaFile(const lt::file_storage &files, int cur)
{
    for (int i = cur + 1; i < files.num_files(); i++)
        if (IsTorrentMediaFile(files.file_path(lt::file_index_t(i)).c_str()))
            return i;
    return -1;
}

/* Directory holding cached metadata and resume data. */
static std::string TorrentCacheDir()
{
    char *cache = config_GetUserDir(VLC_CACHE_DIR);
    if (cache == nullptr)
        return {};
    std::string dir = std::string(cache) + "/torrents";
    free(cache);
    vlc_mkdir_parent(dir.c_str(), 0700);
    return dir;
}

static std::string HashHex(const lt::sha1_hash &hash)
{
    char hex[41];
    for (int i = 0; i < 20; i++)
        snprintf(hex + 2 * i, 3, "%02x", (unsigned char)hash.data()[i]);
    return hex;
}

static std::string MetadataCachePath(const lt::sha1_hash &hash)
{
    const std::string dir = TorrentCacheDir();
    return dir.empty() ? std::string() : dir + "/" + HashHex(hash) + ".torrent";
}

static std::string ResumeCachePath(const lt::sha1_hash &hash)
{
    const std::string dir = TorrentCacheDir();
    return dir.empty() ? std::string() : dir + "/" + HashHex(hash) + ".resume";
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

static void SaveResumeFile(const std::string &path,
                           const lt::add_torrent_params &params)
{
    if (path.empty())
        return;
    try
    {
        const std::vector<char> buf = lt::write_resume_data_buf(params);
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        f.write(buf.data(), buf.size());
    }
    catch (const std::exception &)
    {
    }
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
    "Do not write any torrent data to disk. The original media is buffered " \
    "in RAM as a sliding window (two buffer sections ahead of the playback " \
    "position and one behind); already played sections are discarded. This " \
    "saves storage space and bounds memory use, but downloads the data again " \
    "on each playback and re-downloads when seeking back beyond the buffer.")

#define BUFFERWINDOW_TEXT N_("Playback buffer window (seconds)")
#define BUFFERWINDOW_LONGTEXT N_( \
    "Length, in seconds, of one buffer section. The RAM buffer keeps two " \
    "sections ahead of the playback position downloaded and one section " \
    "behind it; older sections are discarded. The download focus stays on " \
    "filling the two sections ahead before moving to other parts of the " \
    "torrent (end of the file, next playlist file).")

#define CACHERES_TEXT N_("Cache resolution")
#define CACHERES_LONGTEXT N_( \
    "When caching to disk, transcode the media to this height and save the " \
    "reduced-resolution copy to disk. The original payload is buffered in " \
    "RAM as a sliding window (two sections ahead, one behind) and never " \
    "written to disk. 0 keeps the original torrent payload on disk instead.")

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
    add_integer("torrent-cache-resolution", 0, CACHERES_TEXT, CACHERES_LONGTEXT)
    add_integer_with_range("torrent-buffer-window", 20, 1, 300,
                           BUFFERWINDOW_TEXT, BUFFERWINDOW_LONGTEXT)
    /* Proxy settings moved to Advanced -> Network -> Proxy (global "proxy-*"
     * options). Keep the old keys registered as obsolete so existing saved
     * values can still be read as a fallback below. */
    add_obsolete_string("torrent-proxy-type")
    add_obsolete_string("torrent-proxy-host")
    add_obsolete_integer("torrent-proxy-port")
    add_obsolete_string("torrent-proxy-username")
    add_obsolete_string("torrent-proxy-password")
    add_obsolete_bool("torrent-proxy-trackers")
    add_obsolete_bool("torrent-proxy-dns")
    set_capability("access", 0)
    add_shortcut("torrent", "magnet")
    set_callbacks(Open, Close)
vlc_module_end()

namespace {

/* Play window: the pieces ahead of the read position that must be downloaded
 * before any other part of the torrent gets download focus. Its size is a
 * playback duration (torrent-buffer-window) converted to bytes with the media
 * bitrate; READAHEAD_BYTES is the fallback used until the duration is known.
 * The piece and byte bounds keep the window sane for both tiny and huge piece
 * sizes, and for very low or very high bitrates. */
constexpr size_t READAHEAD_BYTES = 8 * 1024 * 1024;
constexpr uint64_t PLAY_WINDOW_MIN_BYTES = 2 * 1024 * 1024;
constexpr uint64_t PLAY_WINDOW_MAX_BYTES = 64 * 1024 * 1024;
constexpr int PLAY_WINDOW_MIN_PIECES = 4;
constexpr int PLAY_WINDOW_MAX_PIECES = 128;

/* The RAM buffer is managed in "sections" whose length is the configured
 * playback buffer window (torrent-buffer-window). Playback keeps two sections
 * ahead of the read position downloaded, and retains one section behind it so
 * a modest backward seek is served from RAM. Sections older than that are
 * discarded from the RAM buffer (see UpdateRetention / EvictCache). */
constexpr int PLAY_SECTIONS_AHEAD = 2;
constexpr int RETAIN_SECTIONS_BEHIND = 1;

/* Deadline spacing inside the play window: every piece of the window is
 * urgent, ordered by its distance from the read position. */
constexpr int PLAY_DEADLINE_STEP_MS = 50;
constexpr int PLAY_DEADLINE_MAX_MS =
    PLAY_WINDOW_MAX_PIECES * PLAY_SECTIONS_AHEAD * PLAY_DEADLINE_STEP_MS;

/* Background work (file tail, next media file) starts only once the play
 * window is complete, and its deadlines always sit behind the window ones. */
constexpr int BG_DEADLINE_BASE_MS = PLAY_DEADLINE_MAX_MS + 2000;
constexpr int BG_DEADLINE_STEP_MS = 150;

/* Re-evaluation intervals: the focus state (cheap, done on every availability
 * poll) and the window size (needs the media duration, refreshed rarely). */
constexpr int FOCUS_INTERVAL_MS = 250;
constexpr int WINDOW_INTERVAL_MS = 1000;
/* How often the play-window deadlines are re-stated (see ReassertPlayWindow). */
constexpr int REASSERT_INTERVAL_MS = 500;

/* Depth of the per-peer request queue, in 16 KiB blocks. A bulk client keeps
 * seconds of requests in flight, so a change of download focus would only be
 * honoured once that backlog is served. Keep it shallow: the focus (and a
 * seek) then takes effect almost immediately. */
constexpr int REQUEST_QUEUE_BLOCKS = 128; /* 2 MiB per peer */
constexpr int REQUEST_QUEUE_SECONDS = 1;

/* Tail prefetch: container indexes usually sit at the end of the file. */
constexpr size_t TAIL_BYTES = 2 * 1024 * 1024;
constexpr int TAIL_MIN = 1;  /* pieces */
constexpr int TAIL_MAX = 8;  /* pieces */

/* Head prefetch of the next media file, downloaded while the current plays. */
constexpr size_t PREFETCH_HEAD_BYTES = 4 * 1024 * 1024;

/* How long an unused torrent (and its swarm) is kept warm before discard. */
constexpr int TORRENT_LINGER_SECONDS = 30;
/* Max wait for the resume-data alert when discarding a torrent. */
constexpr int RESUME_SAVE_TIMEOUT_SECONDS = 10;

/* Minimum interval between input-item state publications. */
constexpr int PUBLISH_INTERVAL_MS = 500;

/* Freshness of the torrent status used for read-availability checks. */
constexpr int STATUS_CACHE_MS = 100;
/* Upper bound of the piece walk done by AvailableBytes(). */
constexpr uint64_t AVAIL_SCAN_MAX = 8 * 1024 * 1024;

/* A piece fetched from the libtorrent disk thread. */
struct PieceBuffer
{
    std::vector<char> data;
    bool error = false; /* the disk read failed */
};

/* Deadline claims held on a piece. Play-window claims are urgent, background
 * claims (file tail, next media file) are lazy; they are counted separately so
 * an urgent deadline always wins over a lazy one, and dropping one kind never
 * cancels the other. */
struct DeadlineUsers
{
    unsigned play = 0;
    unsigned background = 0;
    int background_ms = 0;
};

/* State shared by every access reading from the same torrent. */
struct TorrentEntry
{
    lt::torrent_handle handle;
    /* Original add_torrent_params, kept so a re-add (eviction re-download)
     * preserves the peer sources (trackers, URL/web seeds) that torrent_info
     * alone does not carry. */
    lt::add_torrent_params origin;
    unsigned refs = 0; /* number of open accesses */
    int num_files = 0;
    bool keep_data = false; /* sticky: an access wanted the payload kept on disk */
    unsigned paused_refs = 0; /* open accesses that paused playback */
    std::map<lt::file_index_t, unsigned> open_files;
    std::map<int, DeadlineUsers> deadline_users; /* per-piece deadline claims */
    std::map<int, unsigned> retain_users; /* per-piece RAM retention claims */
    std::set<int> evicted; /* pieces dropped from RAM, to re-download on seek */
    std::map<lt::piece_index_t, PieceBuffer> cache;
    std::set<lt::piece_index_t> pending; /* read_piece() requests in flight */
    std::chrono::steady_clock::time_point idle_since; /* refs dropped to 0 */
};

/* Whether the configured proxy can carry UDP (DHT, UDP trackers). Only
 * SOCKS5 (UDP ASSOCIATE) can; HTTP and SOCKS4 are TCP-only. */
bool ProxyCarriesUdp(int type)
{
    return type == lt::settings_pack::none
        || type == lt::settings_pack::socks5
        || type == lt::settings_pack::socks5_pw;
}

/* Builds the libtorrent proxy settings from the global VLC proxy options
 * (Advanced -> Network -> Proxy). Peer (download) traffic is always routed
 * through the proxy when one is configured; tracker connections and DNS
 * resolution are optional. Falls back to the legacy torrent-proxy-* keys
 * when the global proxy host has not been set. */
lt::settings_pack ProxySettings(vlc_object_t *obj)
{
    char *psz_type = var_InheritString(obj, "proxy-type");
    char *psz_host = var_InheritString(obj, "proxy-host");
    char *psz_user = var_InheritString(obj, "proxy-username");
    char *psz_pass = var_InheritString(obj, "proxy-password");
    bool legacy = false;
    if (psz_host == nullptr || *psz_host == '\0')
    {
        free(psz_type);
        free(psz_host);
        free(psz_user);
        free(psz_pass);
        psz_type = config_GetPsz("torrent-proxy-type");
        psz_host = config_GetPsz("torrent-proxy-host");
        psz_user = config_GetPsz("torrent-proxy-username");
        psz_pass = config_GetPsz("torrent-proxy-password");
        legacy = true;
    }
    const std::string type = psz_type != nullptr ? psz_type : "";
    std::string host = psz_host != nullptr ? psz_host : "";
    const std::string user = psz_user != nullptr ? psz_user : "";
    const std::string pass = psz_pass != nullptr ? psz_pass : "";
    free(psz_type);
    free(psz_host);
    free(psz_user);
    free(psz_pass);

    /* Tolerate stray whitespace around the host. */
    const auto not_space = [](unsigned char c) { return !std::isspace(c); };
    host.erase(host.begin(),
               std::find_if(host.begin(), host.end(), not_space));
    host.erase(std::find_if(host.rbegin(), host.rend(), not_space).base(),
               host.end());

    const bool auth = !user.empty() || !pass.empty();
    int proxy_type = lt::settings_pack::none;
    if (type == "socks4")
        proxy_type = lt::settings_pack::socks4;
    else if (type == "socks5")
        proxy_type = auth ? lt::settings_pack::socks5_pw
                          : lt::settings_pack::socks5;
    else if (type == "http")
        proxy_type = auth ? lt::settings_pack::http_pw
                          : lt::settings_pack::http;

    if (proxy_type != lt::settings_pack::none && host.empty())
    {
        msg_Warn(obj, "torrent proxy type is set but no proxy host is "
                      "configured; ignoring the proxy");
        proxy_type = lt::settings_pack::none;
    }

    lt::settings_pack pack;
    pack.set_int(lt::settings_pack::proxy_type, proxy_type);
    if (proxy_type == lt::settings_pack::none)
        return pack;

    pack.set_str(lt::settings_pack::proxy_hostname, host);
    /* Port is a 16-bit field: cap an over-large user value at 65535. */
    const int64_t port = legacy ? config_GetInt("torrent-proxy-port")
                                : var_InheritInteger(obj, "proxy-port");
    pack.set_int(lt::settings_pack::proxy_port,
                 static_cast<int>(std::min<int64_t>(port, 65535)));
    pack.set_str(lt::settings_pack::proxy_username, user);
    pack.set_str(lt::settings_pack::proxy_password, pass);
    /* The download traffic itself always goes through the proxy. */
    pack.set_bool(lt::settings_pack::proxy_peer_connections, true);
    pack.set_bool(lt::settings_pack::proxy_tracker_connections,
                 legacy ? (config_GetInt("torrent-proxy-trackers") != 0)
                        : var_InheritBool(obj, "proxy-trackers"));
    pack.set_bool(lt::settings_pack::proxy_hostnames,
                 legacy ? (config_GetInt("torrent-proxy-dns") != 0)
                        : var_InheritBool(obj, "proxy-dns"));
    return pack;
}

/* The process-wide libtorrent session, shared by all torrent accesses. It is
 * created on first use and kept for the lifetime of the process so that
 * consecutive playlist items reuse the same warm swarm. When no torrent
 * remains, DHT/LSD are disabled to avoid background traffic. */
struct Session
{
    /* Initialized before "session": the disk-io constructor fills it in while
     * the libtorrent session is being constructed. Null for disk-backed
     * sessions. Declared first so it is ready when Params() runs. */
    std::shared_ptr<vlc_torrent::MemoryDiskIO*> memory_io_slot;
    lt::session session;
    bool memory;
    std::mutex mutex;
    std::condition_variable cond;
    std::map<lt::sha1_hash, std::shared_ptr<TorrentEntry>> torrents;
    /* Torrents removed from the session, awaiting their resume-data alert. */
    std::map<lt::sha1_hash, std::chrono::steady_clock::time_point> dying;
    bool dht_on = false; /* actual DHT state (see SetDiscovery) */
    bool lsd_on = false; /* actual LSD state (see SetDiscovery) */
    int proxy_type = lt::settings_pack::none;
    std::string proxy_error; /* latest proxy alert, reported while reading */
    std::chrono::steady_clock::time_point last_flush;
    unsigned refs = 0;
    bool stop = false;
    std::thread thread;

    explicit Session(vlc_object_t *obj, bool mem)
        : memory_io_slot(std::make_shared<vlc_torrent::MemoryDiskIO*>(nullptr)),
          session(Params(obj, mem, memory_io_slot)), memory(mem)
    {
        proxy_type =
            session.get_settings().get_int(lt::settings_pack::proxy_type);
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

    /* The RAM storage instance, or nullptr for a disk-backed session. */
    vlc_torrent::MemoryDiskIO *MemoryIO() const
    {
        return memory_io_slot ? *memory_io_slot : nullptr;
    }

    static lt::session_params Params(vlc_object_t *obj, bool memory,
                                     const std::shared_ptr<vlc_torrent::MemoryDiskIO*> &slot)
    {
        lt::session_params params(Settings(obj));
        if (memory)
            params.disk_io_constructor =
                [slot](lt::io_context &ios, lt::settings_interface const &s,
                       lt::counters &c) -> std::unique_ptr<lt::disk_interface>
                {
                    auto io = std::make_unique<vlc_torrent::MemoryDiskIO>(ios, s, c);
                    *slot = io.get();
                    return io;
                };
        return params;
    }

    static lt::settings_pack Settings(vlc_object_t *obj)
    {
        lt::settings_pack pack = ProxySettings(obj);
        /* Discovery stays off until a torrent is added (SetDiscovery), and
         * is only enabled when the proxy can carry it. */
        pack.set_bool(lt::settings_pack::enable_dht, false);
        pack.set_bool(lt::settings_pack::enable_lsd, false);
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
        /* Reach full speed sooner: query every tracker in parallel and ramp
         * up peer connections aggressively. */
        pack.set_bool(lt::settings_pack::announce_to_all_trackers, true);
        pack.set_bool(lt::settings_pack::announce_to_all_tiers, true);
        pack.set_int(lt::settings_pack::connection_speed, 200);
        pack.set_int(lt::settings_pack::torrent_connect_boost, 60);
        pack.set_int(lt::settings_pack::peer_connect_timeout, 5);
        /* Stream, do not bulk-download: a short request queue is what makes
         * the piece deadlines above actually steer the traffic, especially
         * right after a seek. */
        pack.set_int(lt::settings_pack::request_queue_time,
                     REQUEST_QUEUE_SECONDS);
        pack.set_int(lt::settings_pack::max_out_request_queue,
                     REQUEST_QUEUE_BLOCKS);
        return pack;
    }

    /* Enables or disables background peer discovery (DHT/LSD). DHT needs
     * UDP, which only a SOCKS5 proxy (or no proxy) can carry; LSD is local
     * multicast and is only used when no proxy is configured. This keeps
     * discovery traffic from leaking outside the proxy. */
    void SetDiscovery(bool enable)
    {
        const bool dht = enable && ProxyCarriesUdp(proxy_type);
        const bool lsd = enable && proxy_type == lt::settings_pack::none;
        if (dht_on == dht && lsd_on == lsd)
            return;
        lt::settings_pack pack;
        pack.set_bool(lt::settings_pack::enable_dht, dht);
        pack.set_bool(lt::settings_pack::enable_lsd, lsd);
        session.apply_settings(pack);
        dht_on = dht;
        lsd_on = lsd;
    }

    /* Re-applies the options that may have changed since the session was
     * created (rate limits, proxy): the session outlives individual opens.
     * Returns the proxy type now in effect. */
    int UpdateSettings(vlc_object_t *obj)
    {
        lt::settings_pack pack = ProxySettings(obj);
        const int down = var_InheritInteger(obj, "torrent-download-rate");
        const int up = var_InheritInteger(obj, "torrent-upload-rate");
        pack.set_int(lt::settings_pack::download_rate_limit,
                     down > 0 ? down * 1024 : 0);
        pack.set_int(lt::settings_pack::upload_rate_limit,
                     up > 0 ? up * 1024 : 0);

        std::lock_guard<std::mutex> lock(mutex);
        proxy_type = pack.get_int(lt::settings_pack::proxy_type);
        session.apply_settings(pack);
        SetDiscovery(!torrents.empty());
        return proxy_type;
    }

    /* Reports the latest proxy error, if any. Called with the mutex held. */
    void ReportProxyError(vlc_object_t *obj)
    {
        if (proxy_error.empty())
            return;
        msg_Warn(obj, "torrent proxy: %s", proxy_error.c_str());
        proxy_error.clear();
    }

    /* Discards torrents idle for longer than the linger period, saving resume
     * data first when the payload is kept. Called with the mutex held. */
    void ReapIdle()
    {
        const auto now = std::chrono::steady_clock::now();
        for (auto it = torrents.begin(); it != torrents.end(); )
        {
            TorrentEntry &entry = *it->second;
            if (entry.refs != 0
                || now - entry.idle_since
                       < std::chrono::seconds(TORRENT_LINGER_SECONDS))
            {
                ++it;
                continue;
            }
            const lt::sha1_hash hash = it->first;
            if (!memory && entry.keep_data)
            {
                /* Flush the write cache first so the resume bitfield does not
                 * reference pieces that are still only in RAM. */
                entry.handle.flush_cache();
                entry.handle.save_resume_data();
                dying[hash] = now;
                session.remove_torrent(entry.handle, lt::remove_flags_t{});
            }
            else
            {
                if (!memory)
                    vlc_unlink(ResumeCachePath(hash).c_str());
                session.remove_torrent(entry.handle,
                    lt::remove_flags_t(lt::session::delete_files));
            }
            it = torrents.erase(it);
        }

        for (auto it = dying.begin(); it != dying.end(); )
        {
            if (now - it->second
                    > std::chrono::seconds(RESUME_SAVE_TIMEOUT_SECONDS))
                it = dying.erase(it);
            else
                ++it;
        }

        if (torrents.empty())
            SetDiscovery(false);
    }

    /* Routes alerts to the per-torrent piece caches and resume-data files. */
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

            std::lock_guard<std::mutex> lock(mutex);
            for (lt::alert *a : alerts)
            {
                if (lt::read_piece_alert *rpa = lt::alert_cast<lt::read_piece_alert>(a))
                {
                    auto it = torrents.find(CanonicalHash(rpa->handle.info_hashes()));
                    if (it == torrents.end())
                        continue;
                    TorrentEntry &entry = *it->second;
                    /* Ignore stale/duplicate alerts for pieces we no longer
                     * await, so an evicted piece is not re-inserted. */
                    if (entry.pending.erase(rpa->piece) == 0)
                        continue;
                    PieceBuffer buf;
                    if (rpa->error || rpa->buffer.get() == nullptr)
                        buf.error = true;
                    else
                        buf.data.assign(rpa->buffer.get(),
                                        rpa->buffer.get() + rpa->size);
                    entry.cache[rpa->piece] = std::move(buf);
                }
                else if (lt::save_resume_data_alert *sra =
                             lt::alert_cast<lt::save_resume_data_alert>(a))
                {
                    const lt::sha1_hash hash = CanonicalHash(sra->params.info_hashes);
                    if (dying.erase(hash) > 0)
                        SaveResumeFile(ResumeCachePath(hash), sra->params);
                }
                else if (lt::save_resume_data_failed_alert *sfa =
                             lt::alert_cast<lt::save_resume_data_failed_alert>(a))
                {
                    dying.erase(CanonicalHash(sfa->handle.info_hashes()));
                }
                else if (lt::socks5_alert *sa =
                             lt::alert_cast<lt::socks5_alert>(a))
                {
                    /* Stored for the reading threads to report: the alert
                     * thread has no VLC object to log against. */
                    proxy_error = sa->message();
                }
                else if (lt::tracker_error_alert *te =
                             lt::alert_cast<lt::tracker_error_alert>(a))
                {
                    /* Proxy handshake failures (e.g. rejected credentials)
                     * surface as tracker errors in the SOCKS category. */
                    if (te->error.category() == lt::socks_category())
                        proxy_error = te->error.message();
                }
            }
            cond.notify_all();
            ReapIdle();

            /* Periodically flush the write cache so downloaded data persists
             * promptly even if the process exits without a clean shutdown. */
            const auto now = std::chrono::steady_clock::now();
            if (now - last_flush > std::chrono::seconds(2))
            {
                last_flush = now;
                for (auto &pair : torrents)
                    if (pair.second->refs > 0)
                        pair.second->handle.flush_cache();
            }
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

/* Sessions are process-wide singletons and are intentionally never destroyed:
 * keeping them alive lets consecutive torrent items reuse the warm swarm. */
void ReleaseSession(Session *s)
{
    std::lock_guard<std::mutex> lock(session_mutex);
    if (s->refs > 0)
        s->refs--;
}

/* Downloads the files that are currently open, plus the next media file of
 * each open file at low priority so it is ready when the playlist reaches it. */
void UpdateFilePriorities(TorrentEntry &entry)
{
    /* Derive the file count from the torrent metadata rather than a cached
     * value: a concurrent open may not have published num_files yet, and
     * prioritize_files() needs a vector sized to the real file count. With no
     * metadata there is nothing to prioritize (the call would be a no-op). */
    const std::shared_ptr<const lt::torrent_info> ti = entry.handle.torrent_file();
    if (!ti)
        return;
    const lt::file_storage &files = TorrentFiles(*ti);
    const int num_files = files.num_files();
    std::vector<lt::download_priority_t> priorities(num_files,
                                                    lt::dont_download);
    for (const auto &pair : entry.open_files)
    {
        const int idx = static_cast<int>(pair.first);
        if (idx >= 0 && idx < num_files)
            priorities[idx] = lt::default_priority;
    }
    for (const auto &pair : entry.open_files)
    {
        const int next = NextMediaFile(files, static_cast<int>(pair.first));
        if (next >= 0 && priorities[next] == lt::dont_download)
            priorities[next] = lt::low_priority;
    }
    entry.handle.prioritize_files(priorities);
}

/* Pause the shared torrent only while every open access has paused playback;
 * otherwise keep it active. Call with the session mutex held. */
void UpdatePauseState(TorrentEntry &entry)
{
    if (entry.refs > 0 && entry.paused_refs >= entry.refs)
    {
        /* Drop auto-management so the queue cannot resume it. */
        entry.handle.unset_flags(lt::torrent_flags::auto_managed);
        entry.handle.pause();
    }
    else
    {
        entry.handle.set_flags(lt::torrent_flags::auto_managed);
        entry.handle.resume();
    }
}

} // anonymous namespace

struct access_sys_t
{
    Session *session;
    std::shared_ptr<TorrentEntry> entry;
    lt::sha1_hash hash;
    bool directory = false; /* magnet playlist node (no file selected yet) */
    bool keep_vote = false; /* this access wants to keep the payload on disk */
    std::string magnet;     /* original magnet MRL, to build subitem MRLs */
    std::string file_name;  /* name of the file being streamed */
    std::string save_path;  /* torrent download directory */
    std::string cache_path; /* reduced-resolution cache file, if any */
    int cache_resolution = 0; /* target cache height, 0 = original */
    long requested_file = -1; /* magnet file= selection, for single-item nodes */
    stream_t *cache_stream = nullptr; /* delegated file stream on cache hit */
    lt::file_index_t file{ -1 };
    bool paused = false; /* this access paused playback */
    int num_files = 0;
    int64_t file_offset = 0; /* offset of the file within the torrent payload */
    int64_t size = 0;        /* size of the file */
    int64_t offset = 0;  /* read position within the file */
    int piece_length = 0;
    int first_piece = 0, last_piece = 0; /* inclusive range of pieces covering the file */
    int readahead = 0; /* play window size, in pieces */
    uint64_t window_bytes = 0; /* play window size, in bytes (buffer time) */
    int buffer_seconds = 20; /* configured playback buffer window */
    vlc_tick_t window_date = 0; /* last play-window sizing */
    vlc_tick_t focus_date = 0; /* last download-focus evaluation */
    vlc_tick_t reassert_date = 0; /* last play-window deadline re-statement */
    bool background = false; /* background deadlines are currently applied */
    std::set<int> bg_pieces; /* pieces claimed for background work */
    int deadline_first = 0, deadline_last = 0; /* half-open play window */
    int retain_first = 0, retain_last = 0; /* half-open RAM retention window */
    int tail_first = 0, tail_last = 0; /* half-open tail prefetch window */
    int next_first = 0, next_last = 0; /* next media file head prefetch */
    int next_tail_first = 0, next_tail_last = 0; /* next media file tail */
    vlc_tick_t last_publish = 0; /* last input-item state publication */
    std::string last_map; /* last published piece map, to avoid churn */
    lt::torrent_status status; /* cached status for availability checks */
    vlc_tick_t status_date = 0; /* when the cached status was fetched */
};

/*****************************************************************************
 * Reduced-resolution cache hit: stream the finished cache file directly.
 *****************************************************************************/
static ssize_t CacheRead(stream_t *access, void *buf, size_t len)
{
    auto *sys = static_cast<access_sys_t *>(access->p_sys);
    return vlc_stream_Read(sys->cache_stream, buf, len);
}

static int CacheSeek(stream_t *access, uint64_t offset)
{
    auto *sys = static_cast<access_sys_t *>(access->p_sys);
    return vlc_stream_Seek(sys->cache_stream, offset);
}

static int CacheControl(stream_t *access, int query, va_list args)
{
    auto *sys = static_cast<access_sys_t *>(access->p_sys);
    return vlc_stream_vaControl(sys->cache_stream, query, args);
}

/*****************************************************************************
 * Input-item state publication (seek-bar download map + stats)
 *****************************************************************************/
/* Builds the piece availability map of the file as "<total>;<a>-<b>,<c>,...".
 * Indices are relative to the first piece of the file. Also returns the number
 * of pieces held and the total piece count. */
static std::string BuildMap(const access_sys_t *sys,
                            const lt::torrent_status &st,
                            int *have_out, int *total_out)
{
    const int total = sys->last_piece - sys->first_piece + 1;
    std::string map = std::to_string(total) + ";";
    int have = 0;
    int run_start = -1;
    bool first = true;
    for (int i = 0; i < total; i++)
    {
        const bool h = StatusHavePiece(st, sys->first_piece + i);
        if (h)
        {
            have++;
            if (run_start < 0)
                run_start = i;
        }
        if ((!h || i == total - 1) && run_start >= 0)
        {
            const int end = h ? i : i - 1;
            if (!first)
                map += ",";
            first = false;
            if (run_start == end)
                map += std::to_string(run_start);
            else
                map += std::to_string(run_start) + "-" + std::to_string(end);
            run_start = -1;
        }
    }
    *have_out = have;
    *total_out = total;
    return map;
}

/* Publishes the download map and stats on the input item so the interface can
 * render them. Throttled unless "force" is set. */
static void PublishState(stream_t *access, access_sys_t *sys, bool force)
{
    input_item_t *item = access->p_input_item;
    if (item == nullptr)
        return;

    const vlc_tick_t now = vlc_tick_now();
    if (!force && now - sys->last_publish < VLC_TICK_FROM_MS(PUBLISH_INTERVAL_MS))
        return;
    sys->last_publish = now;

    const lt::torrent_status st = sys->entry->handle.status();
    int have, total;
    const std::string map = BuildMap(sys, st, &have, &total);
    const double frac = total > 0 ? static_cast<double>(have) / total : 0.0;

    /* Hidden, machine-readable map for the seek-bar overlay. */
    if (map != sys->last_map)
    {
        sys->last_map = map;
        input_item_DelInfo(item, ".torrent", nullptr);
        input_item_AddInfo(item, ".torrent", "map", "%s", map.c_str());
        input_item_AddInfo(item, ".torrent", "percent", "%.0f", frac * 100.0);
    }

    /* Human-readable statistics for the media information panel. */
    char sizebuf[32], ratebuf[32];
    HumanSize(static_cast<double>(sys->size), sizebuf, sizeof(sizebuf));
    HumanSize(static_cast<double>(st.download_payload_rate), ratebuf,
              sizeof(ratebuf));
    input_item_DelInfo(item, "Torrent", nullptr);
    input_item_AddInfo(item, "Torrent", "Progress", "%.1f%% of %s",
                       frac * 100.0, sizebuf);
    input_item_AddInfo(item, "Torrent", "Download rate", "%s/s", ratebuf);
    input_item_AddInfo(item, "Torrent", "Peers", "%d (%d seeds)",
                       st.num_peers, st.num_seeds);
}

/*****************************************************************************
 * Piece fetching
 *****************************************************************************/
/* Piece deadlines are shared by every access reading the torrent. Reference-
 * count them, per kind, so one access moving its read window or closing does
 * not cancel pieces another access still needs. Call with the session mutex
 * held. */
static void AddPlayDeadline(TorrentEntry &entry, int piece, int ms)
{
    entry.deadline_users[piece].play++;
    /* Always (re)set the deadline: a background claim may have installed a
     * lazy one on a piece the playback now needs. */
    entry.handle.set_piece_deadline(lt::piece_index_t(piece), ms);
}

static void DropPlayDeadline(TorrentEntry &entry, int piece)
{
    auto it = entry.deadline_users.find(piece);
    if (it == entry.deadline_users.end() || it->second.play == 0)
        return;
    if (--it->second.play > 0)
        return;
    if (it->second.background > 0)
    {
        /* Still wanted in the background: keep it, at the lazy deadline. */
        entry.handle.set_piece_deadline(lt::piece_index_t(piece),
                                        it->second.background_ms);
        return;
    }
    entry.handle.reset_piece_deadline(lt::piece_index_t(piece));
    entry.deadline_users.erase(it);
}

static void AddBackgroundDeadline(TorrentEntry &entry, int piece, int ms)
{
    DeadlineUsers &users = entry.deadline_users[piece];
    users.background++;
    users.background_ms = ms;
    if (users.play == 0)
        entry.handle.set_piece_deadline(lt::piece_index_t(piece), ms);
}

static void DropBackgroundDeadline(TorrentEntry &entry, int piece)
{
    auto it = entry.deadline_users.find(piece);
    if (it == entry.deadline_users.end() || it->second.background == 0)
        return;
    if (--it->second.background > 0 || it->second.play > 0)
        return; /* still claimed, and the urgent deadline stays in charge */
    entry.handle.reset_piece_deadline(lt::piece_index_t(piece));
    entry.deadline_users.erase(it);
}

/* Moves the play window to [cur, cur + readahead): these are the pieces the
 * playback needs next, and they get the earliest deadlines of the torrent.
 * Called with the session mutex held. */
static void UpdateDeadlines(access_sys_t *sys, int cur)
{
    const int first = cur;
    const int last = std::min(cur + sys->readahead * PLAY_SECTIONS_AHEAD,
                              sys->last_piece + 1);
    if (first == sys->deadline_first && last == sys->deadline_last)
        return;

    TorrentEntry &entry = *sys->entry;
    for (int p = sys->deadline_first; p < sys->deadline_last; p++)
        if (p < first || p >= last)
            DropPlayDeadline(entry, p);
    /* Only pieces entering the window need a deadline: libtorrent deadlines
     * are absolute, so the pieces already in the window expire before the new
     * ones and stay ahead of them in the download order. Re-setting them on
     * every move would post one request per window piece per piece read. */
    for (int p = first; p < last; p++)
        if (p < sys->deadline_first || p >= sys->deadline_last)
            AddPlayDeadline(entry, p, (p - cur) * PLAY_DEADLINE_STEP_MS);
    sys->deadline_first = first;
    sys->deadline_last = last;
}

/* Re-states the deadlines of the play window. libtorrent applies file
 * priorities asynchronously (prioritize_files() may move data to and from the
 * partfile) and re-applies piece priorities when that finishes, which drops
 * deadlines set in the meantime. Without this, a window that does not move --
 * exactly the case where playback is waiting for its first pieces -- would
 * silently lose the focus and the swarm would go back to rarest-first.
 * Called with the session mutex held. */
static void ReassertPlayWindow(access_sys_t *sys)
{
    const vlc_tick_t now = vlc_tick_now();
    if (sys->reassert_date != 0 &&
        now - sys->reassert_date < VLC_TICK_FROM_MS(REASSERT_INTERVAL_MS))
        return;
    sys->reassert_date = now;

    const int64_t pos = sys->file_offset + sys->offset;
    const int cur = static_cast<int>(pos / sys->piece_length);
    TorrentEntry &entry = *sys->entry;
    for (int p = sys->deadline_first; p < sys->deadline_last; p++)
        entry.handle.set_piece_deadline(lt::piece_index_t(p),
                                        std::max(0, p - cur) * PLAY_DEADLINE_STEP_MS);
}

/* Drops read-cache pieces outside the retention window: one section behind
 * the read position and two sections ahead of it. Played sections further back
 * are discarded so the RAM buffer stays bounded while playing. */
static void EvictCache(TorrentEntry &entry, int cur, int readahead)
{
    const int behind = cur - readahead * RETAIN_SECTIONS_BEHIND;
    const int ahead = cur + readahead * PLAY_SECTIONS_AHEAD;
    for (auto it = entry.cache.begin(); it != entry.cache.end(); )
    {
        const int p = static_cast<int>(it->first);
        if (p < behind || p > ahead)
            it = entry.cache.erase(it);
        else
            ++it;
    }
}

/*****************************************************************************
 * RAM retention window: keep one section behind and two ahead of the read
 * position, discard the rest (RAM-backed payload only).
 *****************************************************************************/
/* Retention claims are reference-counted per piece, like download deadlines,
 * so overlapping accesses of one torrent do not discard pieces another still
 * needs. Called with the session mutex held. */
static void AddRetain(TorrentEntry &entry, int piece)
{
    entry.retain_users[piece]++;
}

static void DropRetain(TorrentEntry &entry, Session &s,
                       const lt::sha1_hash &hash, int piece)
{
    auto it = entry.retain_users.find(piece);
    if (it == entry.retain_users.end() || it->second == 0)
        return;
    if (--it->second > 0)
        return;
    entry.retain_users.erase(it);

    /* Still wanted by the background prefetch or an in-flight read: keep it. */
    auto du = entry.deadline_users.find(piece);
    if (du != entry.deadline_users.end() && du->second.background > 0)
        return;
    if (entry.pending.count(lt::piece_index_t(piece)) > 0)
        return;

    vlc_torrent::MemoryDiskIO *io = s.MemoryIO();
    if (io == nullptr)
        return; /* disk-backed payload persists; nothing to discard */
    io->EvictPiece(hash, piece);
    entry.evicted.insert(piece);
    entry.cache.erase(lt::piece_index_t(piece));
}

/* Moves the RAM retention window to [cur - one section, cur + two sections).
 * Pieces leaving it (and claimed by no other access) are discarded from RAM.
 * Called with the session mutex held. */
static void UpdateRetention(access_sys_t *sys, int cur)
{
    const int first = std::max(sys->first_piece,
                               cur - sys->readahead * RETAIN_SECTIONS_BEHIND);
    const int last = std::min(cur + sys->readahead * PLAY_SECTIONS_AHEAD,
                              sys->last_piece + 1);
    if (first == sys->retain_first && last == sys->retain_last)
        return;

    TorrentEntry &entry = *sys->entry;
    Session &s = *sys->session;
    for (int p = sys->retain_first; p < sys->retain_last; p++)
        if (p < first || p >= last)
            DropRetain(entry, s, sys->hash, p);
    for (int p = first; p < last; p++)
        if (p < sys->retain_first || p >= sys->retain_last)
            AddRetain(entry, p);
    sys->retain_first = first;
    sys->retain_last = last;
}

/* Re-download evicted pieces after a backward seek beyond the RAM buffer.
 * libtorrent has no public per-piece "forget" call, so remove and re-add the
 * torrent with resume data listing only the pieces still resident in RAM: the
 * RAM storage survives the re-add (keyed by info-hash), resident pieces are
 * trusted and kept, and evicted pieces become missing and are re-requested
 * from the swarm. Returns 0 on success, -1 on failure. Called with the
 * session mutex held. */
static int ReAddTorrent(stream_t *access, access_sys_t *sys)
{
    Session &s = *sys->session;
    TorrentEntry &entry = *sys->entry;
    vlc_torrent::MemoryDiskIO *io = s.MemoryIO();
    if (io == nullptr || entry.evicted.empty())
        return 0;
    const std::shared_ptr<const lt::torrent_info> ti = entry.handle.torrent_file();
    if (!ti)
        return -1;

    /* Start from the original params so trackers and URL/web seeds survive
     * the re-add (torrent_info alone does not carry them); then claim only the
     * pieces still resident in RAM so the evicted ones are re-requested. */
    lt::add_torrent_params params = entry.origin;
    params.ti = std::const_pointer_cast<lt::torrent_info>(ti);
    params.save_path = sys->save_path;
    params.have_pieces.clear();
    params.have_pieces.resize(ti->num_pieces());
    for (int p : io->ResidentPieces(sys->hash))
        if (p >= 0 && p < ti->num_pieces())
            params.have_pieces.set_bit(lt::piece_index_t(p));
    params.unfinished_pieces.clear();
    params.flags &= ~lt::torrent_flags::paused;
    params.flags &= ~lt::torrent_flags::seed_mode;
    params.flags |= lt::torrent_flags::auto_managed;

    msg_Dbg(access, "re-downloading %zu evicted piece(s) after a backward seek",
            entry.evicted.size());
    s.session.remove_torrent(entry.handle, lt::remove_flags_t{});
    lt::error_code ec;
    lt::torrent_handle h = s.session.add_torrent(params, ec);
    if (ec)
    {
        msg_Err(access, "cannot re-add torrent to re-download evicted pieces: %s",
                ec.message().c_str());
        entry.evicted.clear(); /* do not spin retrying a failed re-add */
        return -1;
    }
    entry.handle = h;
    entry.evicted.clear();

    /* Deadlines and retention were claimed on the old handle: re-apply. */
    sys->deadline_first = sys->deadline_last = 0;
    sys->retain_first = sys->retain_last = 0;
    sys->background = false;
    sys->bg_pieces.clear();
    entry.deadline_users.clear();
    entry.retain_users.clear();
    UpdateFilePriorities(entry);
    const int64_t pos = sys->file_offset + sys->offset;
    const int cur = static_cast<int>(pos / sys->piece_length);
    UpdateDeadlines(sys, cur);
    UpdateRetention(sys, cur);
    return 0;
}

/* Waits for a piece to be downloaded, reads it from disk through libtorrent
 * and copies the requested chunk out. Returns 0 on success, -1 on error, and
 * 1 when wait is false and the piece is not ready yet (a short read is
 * preferred over blocking). While blocked, shows a buffering progress dialog
 * and publishes state. */
static int ReadPiece(stream_t *access, access_sys_t *sys, int piece,
                     size_t in_piece, size_t chunk, uint8_t *out, bool wait)
{
    Session &s = *sys->session;
    std::unique_lock<std::mutex> lock(s.mutex);
    TorrentEntry &entry = *sys->entry;

    UpdateDeadlines(sys, piece);
    const size_t ev_before = entry.evicted.size();
    UpdateRetention(sys, piece);
    if (entry.evicted.size() > ev_before)
        msg_Dbg(access, "torrent RAM buffer discarded %zu played piece(s)",
                entry.evicted.size() - ev_before);
    /* A backward seek beyond the RAM buffer lands on an evicted piece:
     * re-download it (and any other evicted pieces) before reading. */
    if (entry.evicted.count(piece) > 0 && ReAddTorrent(access, sys) < 0)
        return -1;

    int retries = 0;
    for (;;)
    {
        if (vlc_killed())
            return -1;

        auto it = entry.cache.find(lt::piece_index_t(piece));
        if (it != entry.cache.end())
        {
            if (it->second.error)
            {
                /* A disk read can fail transiently; drop the failed result and
                 * retry a few times rather than failing the piece forever. */
                entry.cache.erase(it);
                entry.pending.erase(lt::piece_index_t(piece));
                if (++retries > 3)
                {
                    msg_Err(access, "torrent piece %d read error", piece);
                    return -1;
                }
                continue;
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

        /* In non-blocking mode, do not wait for a piece that is not ready:
         * the caller returns a short read so the prefetch buffer is filled
         * incrementally and the input thread is never starved. */
        if (!wait)
            return 1;

        /* Wait for the alert thread (piece download / disk read completion). */
        s.cond.wait_for(lock, std::chrono::milliseconds(100));
        s.ReportProxyError(VLC_OBJECT(access));
        /* The read is stuck on this piece, so the window is not moving and
         * nothing else would re-state its deadlines. */
        ReassertPlayWindow(sys);

        /* Drop the global mutex across the blocking status() round-trip and the
         * input-item updates: holding it here stalls the alert thread and every
         * other access, and nests the input-item lock under the session lock. */
        lock.unlock();
        const lt::torrent_status st = entry.handle.status();
        if (st.errc)
        {
            msg_Err(access, "torrent error: %s", st.errc.message().c_str());
            return -1;
        }

        /* Keep the playlist percentage and seek-bar map fresh while waiting. */
        PublishState(access, sys, false);
        lock.lock();
    }
}

/*****************************************************************************
 * Stream callbacks
 *****************************************************************************/
/* Cached torrent status: querying libtorrent for every availability check
 * would hammer the session thread. */
static const lt::torrent_status &CachedStatus(access_sys_t *sys)
{
    const vlc_tick_t now = vlc_tick_now();
    if (sys->status_date == 0 ||
        now - sys->status_date > VLC_TICK_FROM_MS(STATUS_CACHE_MS))
    {
        sys->status = sys->entry->handle.status();
        sys->status_date = now;
    }
    return sys->status;
}

/* Bytes downloaded contiguously from the read position, stopping at the first
 * missing piece or after "limit" bytes. */
static uint64_t ContiguousBytes(const access_sys_t *sys,
                                const lt::torrent_status &st, uint64_t limit)
{
    if (sys->offset >= sys->size || limit == 0)
        return 0;

    const int64_t pos = sys->file_offset + sys->offset;
    int piece = static_cast<int>(pos / sys->piece_length);
    size_t in_piece = static_cast<size_t>(pos % sys->piece_length);
    uint64_t avail = 0;
    const uint64_t left = std::min<uint64_t>(
        static_cast<uint64_t>(sys->size - sys->offset), limit);

    while (piece <= sys->last_piece && avail < left)
    {
        if (!StatusHavePiece(st, piece))
            break;
        avail += std::min<uint64_t>(
            static_cast<uint64_t>(sys->piece_length) - in_piece, left - avail);
        in_piece = 0;
        piece++;
    }
    return avail;
}

/* Number of bytes that can be read from the current offset without waiting
 * for the swarm. Used by the buffering demux filter to decide whether the
 * demuxer can run without blocking the input thread. */
static uint64_t AvailableBytes(access_sys_t *sys)
{
    return ContiguousBytes(sys, CachedStatus(sys), AVAIL_SCAN_MAX);
}

/*****************************************************************************
 * Download focus: the play window first, the rest of the content afterwards
 *****************************************************************************/
/* Sizes the play window so that it covers the configured playback duration,
 * whatever the bitrate: a fixed byte window would mean seconds of buffer on a
 * high-bitrate video and minutes on an audio track. Until the media duration
 * is known, a fixed byte window is used instead. Called without the session
 * mutex held: it takes the input item lock. */
static void UpdatePlayWindow(stream_t *access, access_sys_t *sys)
{
    const vlc_tick_t now = vlc_tick_now();
    if (sys->window_date != 0 &&
        now - sys->window_date < VLC_TICK_FROM_MS(WINDOW_INTERVAL_MS))
        return;
    sys->window_date = now;

    uint64_t bytes = READAHEAD_BYTES;
    if (sys->size > 0 && access->p_input_item != nullptr)
    {
        const vlc_tick_t duration = input_item_GetDuration(access->p_input_item);
        if (duration > 0)
        {
            const double seconds =
                static_cast<double>(duration) / VLC_TICK_FROM_SEC(1);
            const double rate = static_cast<double>(sys->size) / seconds;
            bytes = static_cast<uint64_t>(rate * sys->buffer_seconds);
        }
    }
    sys->window_bytes = std::clamp<uint64_t>(bytes, PLAY_WINDOW_MIN_BYTES,
                                             PLAY_WINDOW_MAX_BYTES);
    const uint64_t pieces = (sys->window_bytes + sys->piece_length - 1)
                          / static_cast<uint64_t>(sys->piece_length);
    sys->readahead = std::clamp<int>(static_cast<int>(pieces),
                                     PLAY_WINDOW_MIN_PIECES,
                                     PLAY_WINDOW_MAX_PIECES);
}

/* Applies or removes the background download focus: the tail of the current
 * file (container indexes) and the head and tail of the next media file. Their
 * deadlines are later than any play-window deadline, so they only use what the
 * playback does not need. Called with the session mutex held. */
static void SetBackground(stream_t *access, access_sys_t *sys, bool enable)
{
    if (enable == sys->background)
        return;
    sys->background = enable;
    TorrentEntry &entry = *sys->entry;
    msg_Dbg(access, "download focus on %s (play window %" PRIu64 " KiB, %d pieces)",
            enable ? "the rest of the torrent" : "the playback position",
            sys->window_bytes / 1024, sys->readahead);

    if (!enable)
    {
        for (int p : sys->bg_pieces)
            DropBackgroundDeadline(entry, p);
        sys->bg_pieces.clear();
        return;
    }

    int i = 0;
    const auto claim = [&](int first, int last)
    {
        for (int p = first; p < last; p++, i++)
        {
            /* Ranges can overlap on short files: claim a piece only once. */
            if (sys->bg_pieces.insert(p).second)
                AddBackgroundDeadline(entry, p,
                                      BG_DEADLINE_BASE_MS + i * BG_DEADLINE_STEP_MS);
        }
    };
    claim(sys->tail_first, sys->tail_last);
    claim(sys->next_first, sys->next_last);
    claim(sys->next_tail_first, sys->next_tail_last);
}

/* Decides where the download goes: while the play window ahead of the current
 * position is incomplete it has exclusive focus; once it is full, the rest of
 * the content may use the swarm. Playback advancing (or a seek) eats into the
 * window and takes the focus back. Called without the session mutex held: it
 * queries the torrent status. */
static void RefreshFocus(stream_t *access, access_sys_t *sys, bool force)
{
    const vlc_tick_t now = vlc_tick_now();
    if (!force && sys->focus_date != 0 &&
        now - sys->focus_date < VLC_TICK_FROM_MS(FOCUS_INTERVAL_MS))
        return;
    sys->focus_date = now;

    const uint64_t left = sys->offset < sys->size
        ? static_cast<uint64_t>(sys->size - sys->offset) : 0;
    const uint64_t need = std::min(left,
        sys->window_bytes * static_cast<uint64_t>(PLAY_SECTIONS_AHEAD));
    const uint64_t avail = ContiguousBytes(sys, CachedStatus(sys), need);
    const bool focus = avail < need;

    std::lock_guard<std::mutex> lock(sys->session->mutex);
    SetBackground(access, sys, !focus);
    if (focus)
        ReassertPlayWindow(sys);
}

static ssize_t Read(stream_t *access, void *buf, size_t len)
{
    auto *sys = static_cast<access_sys_t *>(access->p_sys);

    if (sys->offset >= sys->size)
        return 0; /* end of file */
    len = std::min<size_t>(len, sys->size - sys->offset);

    /* Keep the download focused on what the playback needs next. */
    UpdatePlayWindow(access, sys);
    RefreshFocus(access, sys, false);

    auto *out = static_cast<uint8_t *>(buf);
    size_t done = 0;
    while (done < len)
    {
        const int64_t pos = sys->file_offset + sys->offset + done;
        const int piece = static_cast<int>(pos / sys->piece_length);
        const size_t in_piece = static_cast<size_t>(pos % sys->piece_length);
        const size_t chunk =
            std::min(len - done, static_cast<size_t>(sys->piece_length) - in_piece);

        /* Block only for the first piece needed; afterwards return whatever
         * is already available instead of waiting for the whole request. The
         * prefetch filter reads in large chunks, and blocking until all of
         * them download would publish nothing (starving the input) and delay
         * seeks/pause. Short reads let the buffer fill piece by piece. */
        const int r = ReadPiece(access, sys, piece, in_piece, chunk, out + done,
                                done == 0);
        if (r < 0)
            return done > 0 ? static_cast<ssize_t>(done) : -1;
        if (r > 0)
            break; /* next piece not ready yet */
        done += chunk;
    }
    sys->offset += done;
    PublishState(access, sys, false);
    return static_cast<ssize_t>(done);
}

static int Seek(stream_t *access, uint64_t offset)
{
    auto *sys = static_cast<access_sys_t *>(access->p_sys);
    if (offset > static_cast<uint64_t>(sys->size))
        return VLC_EGENERIC;
    sys->offset = offset; /* piece deadlines are updated on the next read */

    /* Move the download window immediately so a cache-first filter (or a
     * plain seek) starts fetching the original pieces for the new position
     * without waiting for the first read. */
    std::lock_guard<std::mutex> lock(sys->session->mutex);
    const int64_t pos = sys->file_offset + sys->offset;
    const int piece = static_cast<int>(pos / sys->piece_length);
    UpdateDeadlines(sys, piece);
    UpdateRetention(sys, piece);
    /* The playback position moved: give the new window exclusive focus at
     * once instead of waiting for the next availability check. */
    SetBackground(access, sys, false);
    sys->focus_date = 0;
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
        case STREAM_CAN_DOWNLOAD:
            *va_arg(args, bool *) = true;
            break;
        case STREAM_CAN_CONTROL_PACE:
            /* The payload is a finite, seekable file: let the input pace the
             * demuxer against the playback clock. Without pace control the
             * input demuxes flat out, runs straight into the download
             * frontier and blocks there, so pause and seek are only handled
             * once the swarm catches up. Missing data is reported as
             * buffering by the torrent_buffering demux filter, which freezes
             * the clock instead of blocking the input thread. */
            *va_arg(args, bool *) = true;
            break;
        case STREAM_GET_AVAILABLE:
        {
            uint64_t *avail = va_arg(args, uint64_t *);
            bool *eof = va_arg(args, bool *);
            *avail = AvailableBytes(sys);
            *eof = sys->offset >= sys->size;
            /* The buffering demux filter polls this while it waits for data:
             * it is also the tick that hands the focus to the background work
             * once the play window fills up, even when no read is running. */
            RefreshFocus(access, sys, false);
            break;
        }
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
            TorrentEntry &entry = *sys->entry;
            if (pause != sys->paused)
            {
                sys->paused = pause;
                if (pause)
                    entry.paused_refs++;
                else if (entry.paused_refs > 0)
                    entry.paused_refs--;
            }
            /* Pause the shared torrent only when every open access is paused. */
            UpdatePauseState(entry);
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

/* VLC's input layer rebuilds every MRL as "<access>://<path>", which turns
 * "magnet:?xt=..." into "magnet://?xt=...". libtorrent only accepts the
 * standard "magnet:?..." form and a lowercase scheme, so normalize both. */
static std::string NormalizeMagnetMRL(const char *mrl)
{
    std::string s(mrl);
    for (size_t i = 0; i < 7 && i < s.size(); i++)
        s[i] = static_cast<char>(vlc_ascii_tolower(static_cast<unsigned char>(s[i])));
    if (s.size() >= 9 && s.compare(7, 2, "//") == 0)
        s.erase(7, 2);
    return s;
}

/* Extracts our "file=<index>" parameter from a magnet query string. */
static long MagnetFileOption(const char *mrl)
{
    for (const char *p = strchr(mrl, '?'); p != nullptr; p = strchr(p, '&'))
    {
        p++;
        if (strncmp(p, "file=", 5) != 0)
            continue;
        if (p[5] < '0' || p[5] > '9') /* digits only: no sign/whitespace */
            continue;
        char *end;
        const long val = strtol(p + 5, &end, 10);
        if (end != p + 5 && (*end == '\0' || *end == '&') && val >= 0)
            return val;
    }
    return -1;
}

/* Blocks until the swarm provides the torrent metadata (magnet links).
 * Returns nullptr on error or interruption. */
static std::shared_ptr<const lt::torrent_info>
WaitMetadata(stream_t *access, Session &s, const lt::torrent_handle &handle,
             const std::string &cache_path)
{
    msg_Dbg(access, "waiting for torrent metadata from the swarm");
    for (;;)
    {
        if (vlc_killed())
            break;
        {
            std::lock_guard<std::mutex> lock(s.mutex);
            s.ReportProxyError(VLC_OBJECT(access));
        }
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
            break;
        }
        if (vlc_msleep_i11e(VLC_TICK_FROM_MS(100)) != 0)
            break; /* interrupted */
    }
    return nullptr;
}

/* Lists the media files of a magnet link as playlist subitems. When a reduced
 * cache resolution is requested, each subitem carries a transcode sout chain
 * writing a per-file cache; finished caches are exposed as plain file items. */
static int ReadDir(stream_t *access, input_item_node_t *node)
{
    auto *sys = static_cast<access_sys_t *>(access->p_sys);
    const std::shared_ptr<const lt::torrent_info> ti =
        sys->entry->handle.torrent_file();
    if (!ti)
        return VLC_EGENERIC;
    const lt::file_storage &files = TorrentFiles(*ti);

    const int height = sys->cache_resolution;
    const std::string hash_hex = vlc_torrent_cache::HashHex(sys->hash);
    if (height > 0)
        vlc_mkdir_parent(vlc_torrent_cache::Dir(sys->save_path).c_str(), 0700);

    bool has_media = false;
    for (int i = 0; i < files.num_files(); i++)
        if (IsTorrentMediaFile(files.file_path(lt::file_index_t(i)).c_str()))
        {
            has_media = true;
            break;
        }

    /* An out-of-range file= selection falls back to listing the media files
     * instead of producing an empty node. */
    const long want = (sys->requested_file >= 0
                       && sys->requested_file < files.num_files())
        ? sys->requested_file : -1;
    for (int i = 0; i < files.num_files(); i++)
    {
        if (want >= 0 && i != want)
            continue;
        const std::string &file_path = files.file_path(lt::file_index_t(i));
        if (want < 0 && has_media
            && !IsTorrentMediaFile(file_path.c_str()))
            continue;

        const size_t slash = file_path.find_last_of("/\\");
        std::string name = slash == std::string::npos
            ? file_path : file_path.substr(slash + 1);
        EnsureUTF8(name.data()); /* names may use a legacy encoding */

        std::string mrl;
        bool cache_complete = false;
        bool cache_partial = false;
        std::string cache_path;
        if (height > 0)
        {
            cache_path = vlc_torrent_cache::Path(sys->save_path, hash_hex,
                                                 i, height);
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
        {
            const bool magnet_base = sys->magnet.compare(0, 7, "magnet:") == 0;
            mrl = sys->magnet + (magnet_base ? "&file=" : "?file=")
                + std::to_string(i);
        }

        input_item_t *item =
            input_item_NewExt(mrl.c_str(), name.c_str(), INPUT_DURATION_UNSET,
                              ITEM_TYPE_FILE, ITEM_NET);
        if (item == nullptr)
            continue;

        if (access->p_input_item != nullptr)
            input_item_CopyOptions(item, access->p_input_item);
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

/* Releases this access' claim on the torrent. The torrent itself is kept warm
 * for a grace period (see Session::ReapIdle) so the next file can reuse it. */
static void ReleaseTorrent(access_sys_t *sys)
{
    Session &s = *sys->session;
    std::lock_guard<std::mutex> lock(s.mutex);
    TorrentEntry &entry = *sys->entry;

    for (int p = sys->deadline_first; p < sys->deadline_last; p++)
        DropPlayDeadline(entry, p);
    for (int p = sys->retain_first; p < sys->retain_last; p++)
        DropRetain(entry, s, sys->hash, p);
    for (int p : sys->bg_pieces)
        DropBackgroundDeadline(entry, p);
    sys->bg_pieces.clear();

    auto it = entry.open_files.find(sys->file);
    if (it != entry.open_files.end() && --it->second == 0)
        entry.open_files.erase(it);

    if (sys->paused && entry.paused_refs > 0)
        entry.paused_refs--;

    if (--entry.refs == 0)
    {
        /* Stop downloading and let the torrent linger before it is discarded
         * (with resume data saved) by the alert thread. */
        entry.idle_since = std::chrono::steady_clock::now();
    }
    else
        UpdatePauseState(entry);
    UpdateFilePriorities(entry);
}

/* Records the head and tail piece ranges of the next media file, prefetched in
 * the background (see SetBackground) so it is ready to play when the playlist
 * reaches it. */
static void SetNextFileRanges(access_sys_t *sys, const lt::file_storage &files,
                              int file_idx)
{
    const int next = NextMediaFile(files, file_idx);
    if (next < 0)
        return;
    const lt::file_index_t file(next);
    const int64_t off = files.file_offset(file);
    const int64_t size = files.file_size(file);
    if (size <= 0)
        return;
    const int pl = files.piece_length();
    const int first = static_cast<int>(off / pl);
    const int last = static_cast<int>((off + size - 1) / pl);

    const int head_count = std::clamp(
        static_cast<int>(PREFETCH_HEAD_BYTES / pl), 1, PLAY_WINDOW_MAX_PIECES);
    const int tail_count = std::clamp(
        static_cast<int>(TAIL_BYTES / pl), TAIL_MIN, TAIL_MAX);

    sys->next_first = first;
    sys->next_last = std::min(first + head_count, last + 1);
    sys->next_tail_first = std::max(first, last + 1 - tail_count);
    sys->next_tail_last = last + 1;
}

static int Open(vlc_object_t *obj)
{
    auto *access = (stream_t *)obj;
    const char *mrl = access->psz_url;
    const bool is_magnet = strncasecmp(mrl, "magnet:", 7) == 0;
    /* Background opens (metadata preparse, thumbnailing) run without the
     * item's playback options, so "torrent-memory-only" may be absent even
     * for a memory-only item (e.g. when the media library re-parses or
     * thumbnails a remembered stream). Never write to disk for them: force
     * the RAM session regardless of the option. */
    const bool background = access->b_preparsing || access->b_thumbnailing;
    const bool memory = background
        || var_InheritBool(access, "torrent-memory-only");
    int cache_resolution =
        static_cast<int>(var_InheritInteger(access, "torrent-cache-resolution"));
    const int buffer_seconds = std::clamp<int>(
        static_cast<int>(var_InheritInteger(access, "torrent-buffer-window")),
        1, 300);
    if (!vlc_torrent_cache::ValidHeight(cache_resolution) || memory)
        cache_resolution = 0;
    /* The original torrent payload is buffered in RAM whenever the user opts
     * out of disk storage, or when a reduced-resolution disk cache is requested
     * (only the transcoded copy is written to disk then; the original pieces
     * are temporary and live in the RAM buffer). "memory" stays the user's
     * no-disk choice (it also suppresses the metadata cache); "ram" selects
     * the RAM-backed libtorrent storage. */
    const bool ram = memory || cache_resolution > 0;

    lt::error_code ec;
    lt::add_torrent_params params;
    long file_idx = -1;
    std::string cache_path;
    std::string magnet_mrl;

    if (is_magnet)
    {
        magnet_mrl = NormalizeMagnetMRL(mrl);
        file_idx = MagnetFileOption(magnet_mrl.c_str());
        params = lt::parse_magnet_uri(magnet_mrl, ec);
        if (ec)
        {
            msg_Err(obj, "invalid magnet link: %s", ec.message().c_str());
            return VLC_EGENERIC;
        }

        /* Reuse cached metadata when available. In memory-only mode nothing
         * is written to disk, so the metadata cache is neither read nor
         * written. */
        if (!memory)
            cache_path = MetadataCachePath(CanonicalHash(params.info_hashes));
        if (!cache_path.empty())
        {
            lt::error_code cec;
            lt::add_torrent_params cached =
                lt::load_torrent_file(cache_path, cec, {});
            if (!cec && cached.ti
                && CanonicalHash(cached.ti->info_hashes())
                       == CanonicalHash(params.info_hashes))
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
            if (*opt >= '0' && *opt <= '9') /* digits only: no sign/whitespace */
            {
                char *end;
                const long val = strtol(opt, &end, 10);
                if (end != opt && (*end == '\0' || *end == '&') && val >= 0)
                    file_idx = val;
            }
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
    const std::string save_path = vlc_torrent_cache::SavePath(VLC_OBJECT(access));
    params.save_path = save_path;

    const lt::sha1_hash hash = is_magnet ? CanonicalHash(params.info_hashes)
                                         : CanonicalHash(params.ti->info_hashes());

    /* Reload resume data (partial download state) to avoid re-checking and
     * re-downloading data already on disk. Only meaningful for disk-backed
     * playback (the RAM buffer holds no persistent pieces) and when the save
     * path is unchanged. */
    if (!ram)
    {
        const std::string resume_path = ResumeCachePath(hash);
        std::ifstream f(resume_path, std::ios::binary);
        if (f)
        {
            std::vector<char> buf((std::istreambuf_iterator<char>(f)),
                                  std::istreambuf_iterator<char>());
            lt::error_code rec;
            lt::add_torrent_params rp = lt::read_resume_data(buf, rec);
            if (!rec && CanonicalHash(rp.info_hashes) == hash
                && rp.save_path == save_path)
            {
                if (params.ti)
                    rp.ti = params.ti;
                rp.save_path = save_path;
                rp.flags &= ~lt::torrent_flags::paused;
                rp.flags |= lt::torrent_flags::auto_managed;
                params = std::move(rp);
            }
        }
    }

    auto *sys = new (std::nothrow) access_sys_t;
    if (sys == nullptr)
        return VLC_ENOMEM;

    try
    {
        sys->session = AcquireSession(obj, ram);
    }
    catch (const std::exception &e)
    {
        msg_Err(obj, "cannot start torrent session: %s", e.what());
        delete sys;
        return VLC_EGENERIC;
    }

    /* Apply current rate limits and proxy settings (the session outlives
     * individual opens). */
    const int proxy_type = sys->session->UpdateSettings(obj);

    /* A proxy that cannot carry UDP (HTTP, SOCKS4) leaves a magnet without
     * HTTP trackers or web seeds with no peer source: DHT and UDP trackers
     * are disabled to avoid unproxied traffic. Warn instead of silently
     * buffering forever. */
    if (is_magnet && !ProxyCarriesUdp(proxy_type))
    {
        bool has_http_source = false;
        for (const std::string &tracker : params.trackers)
            if (tracker.compare(0, 4, "http") == 0)
                has_http_source = true;
        for (const std::string &seed : params.url_seeds)
            if (seed.compare(0, 4, "http") == 0)
                has_http_source = true;
        if (!has_http_source)
            msg_Warn(obj, "this magnet has no HTTP trackers or web seeds; "
                          "the configured proxy cannot carry DHT or UDP "
                          "trackers, so peers may not be found");
    }

    sys->hash = hash;
    sys->save_path = save_path;
    sys->cache_resolution = cache_resolution;
    sys->requested_file = file_idx;

    /* A stream that already carries a sout chain (a generated cache subitem)
     * or a cache-first demux filter plays directly. Otherwise, when a reduced
     * cache is requested, route the selected file(s) through a playlist node so
     * ReadDir can attach the per-file transcode/filter chain. This applies to
     * magnets and to direct torrent:// MRLs alike, so a torrent://...?file=N
     * opened with a cache resolution still produces a cache. */
    char *sout = var_InheritString(access, "sout");
    const bool has_sout = sout != nullptr && sout[0] != '\0';
    free(sout);
    char *demux_filter = var_InheritString(access, "demux-filter");
    const bool has_filter = demux_filter != nullptr && demux_filter[0] != '\0';
    free(demux_filter);
    const bool needs_cache_chain =
        cache_resolution > 0 && !has_sout && !has_filter;
    sys->directory = (is_magnet && file_idx < 0) || needs_cache_chain;
    if (is_magnet)
        sys->magnet = magnet_mrl;
    else
        sys->magnet = std::string(mrl).substr(0, std::string(mrl).find('?'));

    bool registered = false;
    {
        Session &s = *sys->session;
        std::lock_guard<std::mutex> lock(s.mutex);

        const bool was_empty = s.torrents.empty();
        auto it = s.torrents.find(sys->hash);
        if (it != s.torrents.end())
        {
            sys->entry = it->second;
            /* The torrent may have been paused or left idle: wake it up. */
            sys->entry->handle.set_flags(lt::torrent_flags::auto_managed);
            sys->entry->handle.resume();
        }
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
            sys->entry->origin = params;
            s.torrents.emplace(sys->hash, sys->entry);
        }
        sys->entry->refs++;
        /* Keep the payload only while at least one open access wants it.
         * Reduced-resolution caching treats the original pieces as temporary,
         * so a cache-mode access does not vote to keep; a later keep-mode
         * access of the same torrent must not have its data deleted, and vice
         * versa. */
        sys->keep_vote = !ram
            && var_InheritBool(access, "torrent-keep-download");
        if (sys->keep_vote)
            sys->entry->keep_data = true;
        if (was_empty)
            s.SetDiscovery(true);
        registered = true;
    }

    /* Magnet links start without metadata: fetch it from the swarm. */
    std::shared_ptr<const lt::torrent_info> ti;
    if (is_magnet && !params.ti)
        ti = WaitMetadata(access, *sys->session, sys->entry->handle,
                          cache_path);
    else
        ti = is_magnet ? params.ti
                       : std::const_pointer_cast<const lt::torrent_info>(params.ti);
    if (!ti)
        goto error;

    {
        const lt::file_storage &files = TorrentFiles(*ti);
        if (files.num_files() <= 0)
            goto error;
        {
            std::lock_guard<std::mutex> lock(sys->session->mutex);
            sys->entry->num_files = files.num_files();
        }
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
        sys->file_name = files.file_path(file);
        const size_t slash = sys->file_name.find_last_of("/\\");
        if (slash != std::string::npos)
            sys->file_name = sys->file_name.substr(slash + 1);
        /* Torrent metadata may store names in a legacy encoding; scrub
         * invalid UTF-8 so dialog and playlist labels stay displayable. */
        EnsureUTF8(sys->file_name.data());

        if (cache_resolution > 0)
        {
            sys->cache_path = vlc_torrent_cache::Path(
                save_path, vlc_torrent_cache::HashHex(sys->hash),
                static_cast<int>(file_idx), cache_resolution);
            vlc_mkdir_parent(vlc_torrent_cache::Dir(save_path).c_str(), 0700);

            /* Only a finished cache can replace the torrent outright; a partial
             * cache is handled by the cache-first demux filter instead. */
            if (vlc_torrent_cache::Complete(sys->cache_path))
            {
                char *uri = vlc_path2uri(sys->cache_path.c_str(), "file");
                if (uri != nullptr)
                {
                    sys->cache_stream = vlc_stream_NewURL(access, uri);
                    free(uri);
                }
                if (sys->cache_stream != nullptr)
                {
                    msg_Dbg(obj, "playing reduced-resolution cache %s",
                            sys->cache_path.c_str());
                    /* Playing from the finished cache: do not keep downloading
                     * the original payload in the background. */
                    {
                        std::lock_guard<std::mutex> lock(sys->session->mutex);
                        UpdateFilePriorities(*sys->entry);
                    }
                    access->p_sys = sys;
                    access->pf_read = CacheRead;
                    access->pf_seek = CacheSeek;
                    access->pf_control = CacheControl;
                    return VLC_SUCCESS;
                }
            }
        }

        sys->file_offset = files.file_offset(file);
        sys->size = files.file_size(file);
        sys->piece_length = files.piece_length();
        sys->first_piece = static_cast<int>(sys->file_offset / sys->piece_length);
        sys->last_piece = sys->size > 0
            ? static_cast<int>((sys->file_offset + sys->size - 1) / sys->piece_length)
            : sys->first_piece;
        sys->buffer_seconds = buffer_seconds;
        UpdatePlayWindow(access, sys);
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
             * read, but only the play window: the file tail and the next media
             * file are fetched later, once that window is complete, so nothing
             * competes with the start of playback. A demuxer that needs the
             * container index reads it through the stream anyway, which moves
             * the play window there. */
            UpdateDeadlines(sys, sys->first_piece);
            UpdateRetention(sys, sys->first_piece);

            /* Ranges for the background prefetch of the next media file (not
             * when only caching the current file at a reduced resolution). */
            if (cache_resolution == 0)
                SetNextFileRanges(sys, files, static_cast<int>(file_idx));
        }

        msg_Dbg(obj, "streaming file \"%s\" (%" PRId64 " bytes) from torrent",
                files.file_path(file).c_str(), sys->size);

        access->p_sys = sys;
        access->pf_read = Read;
        access->pf_seek = Seek;
        access->pf_control = Control;

        /* Keep the input thread responsive while pieces download. The
         * demuxer would otherwise block reading the current position,
         * delaying any seek until that read finishes (old content keeps
         * playing meanwhile). The buffering filter reports buffering
         * instead of blocking, so a seek is processed immediately and the
         * loading indicator shows until the new position is available. */
        if (!access->b_preparsing)
        {
            char *chain = var_GetNonEmptyString(vlc_object_parent(access),
                                                    "demux-filter");
            std::string filters = "torrent_buffering";
            if (chain != nullptr)
            {
                filters += ":";
                filters += chain;
                free(chain);
            }
            var_SetString(vlc_object_parent(access), "demux-filter",
                          filters.c_str());
        }
        PublishState(access, sys, true);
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

    if (sys->cache_stream != nullptr)
        vlc_stream_Delete(sys->cache_stream);
    ReleaseTorrent(sys);
    ReleaseSession(sys->session);
    delete sys;
}
