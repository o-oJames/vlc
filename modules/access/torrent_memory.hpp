/*****************************************************************************
 * torrent_memory.hpp: in-memory disk I/O for the torrent access module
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
 * A libtorrent disk_interface implementation that keeps all torrent data in
 * RAM: nothing is ever written to disk. Used when the original payload is
 * buffered in memory ("torrent-memory-only", or a reduced-resolution disk
 * cache where only the transcoded copy goes to disk). Modelled on libtorrent's
 * examples/custom_storage.cpp: operations run synchronously on the network
 * thread and completion handlers are posted back to the io_context.
 *
 * The RAM buffer is bounded by the access module, which evicts already played
 * pieces (see EvictPiece) as the playback window slides forward. libtorrent
 * has no public per-piece "forget" call, so an evicted piece still shows as
 * "have" in its bitfield; to re-download it after a backward seek the access
 * removes and re-adds the torrent with resume data listing only the resident
 * pieces (see ResidentPieces). For that re-add to keep the pieces still in
 * RAM, the storage is persisted across remove/re-add keyed by info-hash and
 * only released on an explicit delete_files.
 *
 * All state is guarded by a mutex: the async_* callbacks run on libtorrent's
 * network thread while EvictPiece()/ResidentPieces() are called from the VLC
 * input thread.
 */

#ifndef VLC_TORRENT_MEMORY_HPP
# define VLC_TORRENT_MEMORY_HPP

#include <libtorrent/disk_interface.hpp>
#include <libtorrent/disk_buffer_holder.hpp>
#include <libtorrent/error_code.hpp>
#include <libtorrent/file_storage.hpp>
#include <libtorrent/hasher.hpp>
#include <libtorrent/io_context.hpp>
#include <libtorrent/peer_request.hpp>
#include <libtorrent/storage_defs.hpp>
#include <libtorrent/torrent_info.hpp>

#include <boost/asio/post.hpp>

#include <algorithm>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <vector>

namespace vlc_torrent {

namespace lt = libtorrent;

class MemoryDiskIO final : public lt::disk_interface
{
public:
    MemoryDiskIO(lt::io_context &ios, lt::settings_interface const &,
                 lt::counters &) : ios_(ios) {}

    lt::storage_holder new_torrent(lt::storage_params const &p,
                                   std::shared_ptr<void> const &owner) override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        /* Reuse the RAM of a previous instance of the same torrent so a
         * remove/re-add (used to re-download evicted pieces) keeps the pieces
         * still resident. v2-only torrents report a zero v1 info-hash and
         * cannot be keyed this way; they get a fresh storage each time. */
        const lt::sha1_hash ih = p.info_hash;
        const bool keyed = !ih.is_all_zeros();
        if (keyed)
        {
            auto prev = by_hash_.find(ih);
            if (prev != by_hash_.end())
            {
                auto it = storage_.find(prev->second);
                if (it != storage_.end())
                {
                    it->second->owner = owner;
                    it->second->files = &p.files;
                    return lt::storage_holder(prev->second, *this);
                }
            }
        }
        const lt::storage_index_t idx(next_++);
        auto st = std::make_unique<Storage>();
        st->owner = owner; /* keeps p.files alive */
        st->files = &p.files;
        st->info_hash = ih;
        /* Pieces are allocated lazily on first write (see CopyIn) so memory
         * usage stays proportional to the data actually downloaded. */
        storage_.emplace(idx, std::move(st));
        if (keyed)
            by_hash_[ih] = idx;
        return lt::storage_holder(idx, *this);
    }

    void remove_torrent(lt::storage_index_t idx) override
    {
        /* Keep the RAM: a remove may be followed by a re-add of the same
         * torrent (eviction re-download). The data is released only by
         * async_delete_files (session::delete_files) or EvictPiece. */
        std::lock_guard<std::mutex> lock(mutex_);
        (void)idx;
    }

    void async_read(lt::storage_index_t storage, lt::peer_request const &r,
                    std::function<void(lt::disk_buffer_holder,
                                       lt::storage_error const&)> handler,
                    lt::disk_job_flags_t) override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        Storage *st = Find(storage);
        if (st == nullptr || r.start < 0 || r.length <= 0
            || r.length > lt::default_block_size)
        {
            Post([handler = std::move(handler)]() mutable
                 { handler(lt::disk_buffer_holder(), InvalidStorage()); });
            return;
        }
        auto it = st->pieces.find(r.piece);
        if (it == st->pieces.end())
        {
            /* The piece was evicted from RAM while libtorrent still believes
             * it has it. Report an error so the reader re-downloads it rather
             * than serving zeroes. */
            Post([handler = std::move(handler)]() mutable
                 { handler(lt::disk_buffer_holder(), EvictedStorage()); });
            return;
        }
        char *buf = new char[lt::default_block_size];
        CopyOut(*st, r.piece, r.start, r.length, buf);
        lt::disk_buffer_holder holder(alloc_, buf);
        boost::asio::post(ios_,
            [handler = std::move(handler), holder = std::move(holder)]() mutable
            { handler(std::move(holder), lt::storage_error()); });
    }

    bool async_write(lt::storage_index_t storage, lt::peer_request const &r,
                     char const *buf, std::shared_ptr<lt::disk_observer>,
                     std::function<void(lt::storage_error const&)> handler,
                     lt::disk_job_flags_t) override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        Storage *st = Find(storage);
        if (st == nullptr || r.start < 0 || r.length <= 0
            || r.length > lt::default_block_size)
        {
            Post([handler = std::move(handler)]() mutable
                 { handler(InvalidStorage()); });
            return false;
        }
        CopyIn(*st, r.piece, r.start, r.length, buf);
        Post([handler = std::move(handler)]() mutable
             { handler(lt::storage_error()); });
        return false; /* the write queue is never full */
    }

    void async_hash(lt::storage_index_t storage, lt::piece_index_t piece,
                    lt::span<lt::sha256_hash> v2, lt::disk_job_flags_t flags,
                    std::function<void(lt::piece_index_t, lt::sha1_hash const&,
                                       lt::storage_error const&)> handler) override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        Storage *st = Find(storage);
        if (st == nullptr)
        {
            Post([handler = std::move(handler), piece]() mutable
                 { handler(piece, lt::sha1_hash(), InvalidStorage()); });
            return;
        }
        const int piece_size = st->files->piece_size(piece);
        std::vector<char> data(piece_size);
        CopyOut(*st, piece, 0, piece_size, data.data());

        lt::sha1_hash hash;
        if (flags & lt::disk_interface::v1_hash)
            hash = lt::hasher(data.data(), piece_size).final();
        const int blocks = (piece_size + lt::default_block_size - 1)
                         / lt::default_block_size;
        const int nblocks = std::min(static_cast<int>(v2.size()), blocks);
        for (int i = 0; i < nblocks; i++)
        {
            const int offset = i * lt::default_block_size;
            const int len = std::min(lt::default_block_size, piece_size - offset);
            v2[i] = lt::hasher256(data.data() + offset, len).final();
        }
        Post([handler = std::move(handler), piece, hash]() mutable
             { handler(piece, hash, lt::storage_error()); });
    }

    void async_hash2(lt::storage_index_t storage, lt::piece_index_t piece,
                     int offset, lt::disk_job_flags_t,
                     std::function<void(lt::piece_index_t, lt::sha256_hash const&,
                                        lt::storage_error const&)> handler) override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        Storage *st = Find(storage);
        if (st == nullptr || offset < 0 || offset >= st->files->piece_size(piece))
        {
            Post([handler = std::move(handler), piece]() mutable
                 { handler(piece, lt::sha256_hash(), InvalidStorage()); });
            return;
        }
        const int piece_size = st->files->piece_size(piece);
        const int len = std::min(lt::default_block_size, piece_size - offset);
        std::vector<char> data(len);
        CopyOut(*st, piece, offset, len, data.data());
        const lt::sha256_hash hash = lt::hasher256(data.data(), len).final();
        Post([handler = std::move(handler), piece, hash]() mutable
             { handler(piece, hash, lt::storage_error()); });
    }

    void async_move_storage(lt::storage_index_t, std::string p, lt::move_flags_t,
                            std::function<void(lt::status_t, std::string const&,
                                               lt::storage_error const&)> handler) override
    {
        /* Nothing on disk: just acknowledge the new path. */
        Post([handler = std::move(handler), p = std::move(p)]() mutable
             { handler(lt::status_t{}, p, lt::storage_error()); });
    }

    void async_release_files(lt::storage_index_t,
                             std::function<void()> handler) override
    {
        if (handler) Post(std::move(handler));
    }

    void async_check_files(lt::storage_index_t, lt::add_torrent_params const *,
                           lt::aux::vector<std::string, lt::file_index_t>,
                           std::function<void(lt::status_t,
                                              lt::storage_error const&)> handler) override
    {
        /* No persistent data to validate against disk: trust the resume data
         * have_pieces bitfield the access supplies on a re-add. */
        Post([handler = std::move(handler)]() mutable
             { handler(lt::status_t{}, lt::storage_error()); });
    }

    void async_stop_torrent(lt::storage_index_t,
                            std::function<void()> handler) override
    {
        if (handler) Post(std::move(handler));
    }

    void async_rename_file(lt::storage_index_t, lt::file_index_t index,
                           std::string name,
                           std::function<void(std::string const&, lt::file_index_t,
                                              lt::storage_error const&)> handler) override
    {
        Post([handler = std::move(handler), name = std::move(name), index]() mutable
             { handler(name, index, lt::storage_error()); });
    }

    void async_delete_files(lt::storage_index_t storage, lt::remove_flags_t,
                            std::function<void(lt::storage_error const&)> handler) override
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            Storage *st = Find(storage);
            if (st != nullptr)
            {
                if (!st->info_hash.is_all_zeros())
                    by_hash_.erase(st->info_hash);
                st->pieces.clear(); /* release the RAM */
            }
        }
        Post([handler = std::move(handler)]() mutable
             { handler(lt::storage_error()); });
    }

    void async_set_file_priority(lt::storage_index_t,
                                 lt::aux::vector<lt::download_priority_t,
                                                 lt::file_index_t> prio,
                                 std::function<void(lt::storage_error const&,
                                     lt::aux::vector<lt::download_priority_t,
                                                     lt::file_index_t>)> handler) override
    {
        Post([handler = std::move(handler), prio = std::move(prio)]() mutable
             { handler(lt::storage_error(), std::move(prio)); });
    }

    void async_clear_piece(lt::storage_index_t storage, lt::piece_index_t index,
                           std::function<void(lt::piece_index_t)> handler) override
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            Storage *st = Find(storage);
            if (st != nullptr)
                st->pieces.erase(index);
        }
        Post([handler = std::move(handler), index]() mutable
             { handler(index); });
    }

    void update_stats_counters(lt::counters &) const override {}
    std::vector<lt::open_file_state> get_status(lt::storage_index_t) const override
    {
        return {};
    }
    void abort(bool) override {}
    void submit_jobs() override {}
    void settings_updated() override {}

    /* ---- Access-module helpers (called from the VLC input thread) ---- */

    /* Discards one piece from the RAM buffer. libtorrent still reports it as
     * "have"; a later read returns an error and the access re-downloads it via
     * a remove/re-add. No-op for v2-only torrents (zero info-hash). */
    void EvictPiece(const lt::sha1_hash &hash, int piece)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        Storage *st = FindByHash(hash);
        if (st != nullptr)
            st->pieces.erase(lt::piece_index_t(piece));
    }

    /* Pieces currently resident in RAM, used to build the resume data of a
     * re-add so resident pieces are preserved and evicted ones re-requested. */
    std::vector<int> ResidentPieces(const lt::sha1_hash &hash)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<int> out;
        Storage *st = FindByHash(hash);
        if (st != nullptr)
            for (const auto &pair : st->pieces)
                out.push_back(static_cast<int>(pair.first));
        return out;
    }

private:
    struct Storage
    {
        std::shared_ptr<void> owner;
        lt::file_storage const *files = nullptr;
        lt::sha1_hash info_hash;
        std::map<lt::piece_index_t, std::vector<char>> pieces;
    };

    /* Buffers handed out by async_read() are freed here. */
    struct Allocator final : lt::buffer_allocator_interface
    {
        void free_disk_buffer(char *b) override { delete[] b; }
        void free_multiple_buffers(lt::span<char *> bufs) override
        {
            for (char *b : bufs) delete[] b;
        }
#if TORRENT_DEBUG_BUFFER_POOL
        void rename_buffer(char *, char const *) override {}
#endif
    };

    Storage *Find(lt::storage_index_t idx)
    {
        auto it = storage_.find(idx);
        return it != storage_.end() ? it->second.get() : nullptr;
    }

    Storage *FindByHash(const lt::sha1_hash &hash)
    {
        if (hash.is_all_zeros())
            return nullptr;
        auto h = by_hash_.find(hash);
        if (h == by_hash_.end())
            return nullptr;
        return Find(h->second);
    }

    static lt::storage_error InvalidStorage()
    {
        return lt::storage_error(lt::error_code(
            boost::system::errc::invalid_argument,
            boost::system::generic_category()));
    }

    static lt::storage_error EvictedStorage()
    {
        return lt::storage_error(lt::error_code(
            boost::system::errc::no_such_file_or_directory,
            boost::system::generic_category()));
    }

    template<typename F> void Post(F &&f) { boost::asio::post(ios_, std::forward<F>(f)); }

    /* Copies a byte range of a piece out of (or into) the per-piece buffers.
     * A piece that has not been written yet reads back as zeroes (used by the
     * hash paths); async_read() rejects absent pieces explicitly. */
    static void CopyOut(Storage const &st, lt::piece_index_t piece,
                        int64_t offset, int len, char *out)
    {
        const size_t length = static_cast<size_t>(len);
        auto it = st.pieces.find(piece);
        if (it == st.pieces.end())
        {
            std::memset(out, 0, length);
            return;
        }
        const std::vector<char> &buf = it->second;
        const size_t off = static_cast<size_t>(offset);
        const size_t avail = buf.size() > off ? buf.size() - off : 0;
        const size_t n = std::min(avail, length);
        if (n > 0)
            std::memcpy(out, buf.data() + off, n);
        if (n < length)
            std::memset(out + n, 0, length - n);
    }

    static void CopyIn(Storage &st, lt::piece_index_t piece,
                       int64_t offset, int len, char const *in)
    {
        std::vector<char> &buf = st.pieces[piece];
        if (buf.empty())
            buf.resize(static_cast<size_t>(st.files->piece_size(piece)));
        const size_t end = static_cast<size_t>(offset) + static_cast<size_t>(len);
        if (end > buf.size())
            buf.resize(end);
        std::memcpy(buf.data() + offset, in, static_cast<size_t>(len));
    }

    lt::io_context &ios_;
    Allocator alloc_;
    std::mutex mutex_;
    int next_ = 0;
    std::map<lt::storage_index_t, std::unique_ptr<Storage>> storage_;
    std::map<lt::sha1_hash, lt::storage_index_t> by_hash_;
};

} // namespace vlc_torrent

#endif /* VLC_TORRENT_MEMORY_HPP */
