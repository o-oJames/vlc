# Building this VLC fork

This fork adds **BitTorrent streaming** to VLC (see
`modules/access/torrent.cpp` and `modules/demux/playlist/torrent.cpp`):
`.torrent` files, magnet links, progressive ("on air") playback and an
optional RAM-only mode. The torrent modules are enabled automatically
when `libtorrent-rasterbar >= 2.0.6` is found by pkg-config, and silently
skipped otherwise — every platform builds with or without them.

Upstream build documentation still applies: see `INSTALL` and
<https://wiki.videolan.org/Compile_VLC>. This file records the practical,
tested steps and the toolchain quirks we hit (as of late 2026,
Xcode 26/27-era SDKs).

---

## macOS (Apple Silicon and Intel)

### Prerequisites

- Xcode + Command Line Tools (`xcode-select --install`)
- Homebrew packages:
  ```bash
  brew install autoconf automake libtool gettext pkg-config cmake meson ninja flex bison
  brew install python make            # python >= 3.10, GNU make >= 4.4
  brew install libtorrent-rasterbar   # optional: enables the torrent modules
  ```
- Rust (`rustup`; the repo pins a toolchain via `rust-toolchain.toml`)

### Build

```bash
VLC_PATH="$(brew --prefix)/opt/make/libexec/gnubin:$(brew --prefix)/bin" \
PKG_CONFIG_PATH="$(brew --prefix)/lib/pkgconfig" \
    ./extras/package/macosx/build.sh
```

The script bootstraps autotools, builds `extras/tools` and all contribs,
configures, compiles and produces **`VLC.app`** in the repo root. The
first run takes a long time (contribs from source can take hours).

Run it:
```bash
open VLC.app
# or with console output:
./VLC.app/Contents/MacOS/VLC
```

### Why `VLC_PATH` and `PKG_CONFIG_PATH` are needed

`extras/package/macosx/env.build.sh` **replaces** your `PATH` with
`extras/tools/build/bin` + system dirs. Homebrew is not included, so
without `VLC_PATH`:

- meson picks up Apple's Python 3.9 and fails
  (`Meson works correctly only with python 3.10+`);
- Xcode's GNU make 3.81 is used, whose *pipe* jobserver modern ninja
  rejects (`Could not initialize jobserver`). GNU make >= 4.4 uses a
  *fifo* jobserver that works.

`PKG_CONFIG_PATH` lets the contrib pkg-config see Homebrew's
`libtorrent-rasterbar.pc` (otherwise the torrent modules are disabled).

### Boost include workaround (torrent modules only)

Homebrew's `libtorrent-rasterbar.pc` does not list the Boost include
path. If compilation fails with `'boost/config.hpp' file not found`,
re-run make with the include added (adjust the prefix: `/opt/homebrew`
on Apple Silicon, `/usr/local` on Intel):

```bash
make LIBTORRENT_CFLAGS="$(pkg-config --cflags libtorrent-rasterbar) -I$(brew --prefix)/include"
```

### Toolchain quirks already fixed in this repo

- **Minimum macOS version is 12.0** (`MINIMAL_OSX_VERSION` in
  `env.build.sh`). Recent Xcode/SDKs reject deployment targets below
  12.0; with 10.13 the Sparkle contrib fails to build and configure
  later errors with `Sparkle framework is required and was not found`.
  The resulting app requires macOS 12+.
- **Apple linker `ld -r` bug** (Xcode 26+): chained relocatable merges
  drop hidden-visibility symbol definitions, breaking the `libvlccore`
  link with hundreds of undefined `_vout_*`/`_aout_*` symbols. Fixed
  permanently by `extras/tools/libtool-2.5.4-darwin-keep-private-externs.patch`
  (applied automatically when `extras/tools` builds libtool). Existing
  checkouts from before the fix need `build.sh -r` (or a clean of
  `extras/tools`) to pick it up. Emergency manual patch for a generated
  `libtool`:
  ```bash
  sed -i '' 's/-r -o \$output\$reload_objs/-r \$wl-keep_private_externs -o \$output\$reload_objs/' libtool
  ```
- **Reconfiguring**: always go through
  `extras/package/macosx/configure.sh` (or `build.sh`), never plain
  `./configure`. The wrapper exports `ac_cv_*` overrides (notably
  `ac_cv_prog_cc_c23=no`, without which libtool's ObjC handling breaks)
  and sets the compiler environment.

### Intel (x86_64) builds

- **On an Intel Mac**: same commands; Homebrew lives in `/usr/local`
  and its bottles are x86_64, so the torrent modules link normally.
- **Cross-compiling from Apple Silicon**:
  ```bash
  softwareupdate --install-rosetta --agree-to-license   # to run/test the result
  VLC_PATH="..." ./extras/package/macosx/build.sh -a x86_64 -C build-x86_64
  ```
  `-C` keeps a separate build/contrib tree. **Caveat**: `/opt/homebrew`
  libraries are arm64-only and will not link into an x86_64 build.
  Either leave `PKG_CONFIG_PATH` unset (torrent modules cleanly
  disabled — do *not* point it at `/opt/homebrew`, or configure says
  "yes" and the link fails), or install Intel Homebrew under Rosetta in
  `/usr/local` and use its `libtorrent-rasterbar`.

---

## Windows

Two supported routes; nothing in this fork is macOS-specific outside
`extras/package/macosx/` and the Darwin-only libtool patch.

### MSYS2 / MinGW64 (native, on Windows)

Follow the upstream guide: <https://wiki.videolan.org/Win32CompileMSYS>.
In an MSYS2 MINGW64 shell, install the toolchain and dependencies listed
there, then `./bootstrap`, `./configure`, `make`.

To enable the torrent modules, install libtorrent from MSYS2:
```bash
pacman -S mingw-w64-x86_64-libtorrent-rasterbar
```
pkg-config then finds it and the modules build (`pkg-config --static`
pulls the required Windows system libraries). Note: the torrent modules
are compile-verified on macOS; the Windows path is untested.

### Cross-compile from Linux / WSL (official release route)

```bash
./extras/package/win32/build.sh -a x86_64
```
Requires mingw-w64 and the usual contrib prerequisites (see the script
and upstream wiki). There is **no libtorrent/boost recipe in
`contrib/src`**, so the torrent modules are automatically disabled in
this route; everything else builds normally. Adding a
`contrib/src/libtorrent` recipe is the way to enable them for release
builds.

---

## Linux / other Unix

Standard upstream flow:
```bash
./bootstrap
./configure        # add --with-contrib=... if you built contribs
make -j$(nproc)
./vlc
```
Install `libtorrent-rasterbar-dev` (>= 2.0.6, plus Boost headers) to
enable the torrent modules.

---

## Using the torrent features

Entry points (no dedicated menu):

- **`.torrent` file**: File → Open File (⌘O), or drag onto the playlist.
  Each media file inside becomes a playlist item.
- **Magnet link**: File → Open Network (⌘N), paste
  `magnet:?xt=urn:btih:<hash>`. Without `&file=N` it acts as a playlist
  node: metadata is fetched from the swarm, then media files are listed.
- **MRLs** (what playlist items use internally):
  ```
  torrent:///path/to/file.torrent?file=<index>
  magnet:?xt=urn:btih:<hash>&file=<index>
  ```

Options (Preferences / command line):

| Option | Default | Meaning |
|---|---|---|
| `torrent-save-path` | user Downloads dir | where disk-backed data is kept |
| `torrent-download-rate` | 0 (unlimited) | max download rate, KiB/s |
| `torrent-upload-rate` | 0 (unlimited) | max upload/seeding rate, KiB/s |
| `torrent-keep-download` | on | keep data on disk for replay |
| `torrent-memory-only` | off | buffer the original in a sliding RAM window; nothing touches disk |
| `torrent-cache-resolution` | 0 (original) | keep the original in RAM and transcode a reduced-resolution copy to disk at this height (360/480/720/1080/1440/2160) |
| `torrent-buffer-window` | 20 | length of one buffer section; the RAM buffer keeps two sections ahead of playback and one behind |

Playback is progressive and the download always follows the playback
position. The RAM buffer is managed in *sections* of `torrent-buffer-window`
seconds of media (sized from the bitrate, 8 MiB until the duration is known):
**two sections ahead** of the read position are kept downloaded, with urgent
piece deadlines ordered by distance from the read position, and **one section
behind** is retained so a modest backward seek is served from RAM. Already
played sections further back are discarded from the RAM buffer, so memory use
stays bounded while playing. Only once the two sections ahead are complete does
the focus shift to the rest of the content — the file tail, where container
indexes (MP4 `moov`, MKV cues, AVI index) usually live, and the head/tail of the
next media file. As playback eats into the window, the background work is
dropped again. A seek (time-bar click) moves the window to the new position
immediately and gives it exclusive focus; the peer request queue is kept shallow
so the shift is not delayed by blocks already queued for the old position.

The original payload lives in this RAM window whenever *Play in memory only* is
on, or a reduced-resolution disk cache is requested. libtorrent has no public
per-piece "forget" call, so a backward seek beyond the retained section
re-downloads the discarded pieces: the torrent is removed and re-added with
resume data listing only the pieces still resident in RAM, which keeps those
pieces and re-requests the discarded ones from the swarm.
Magnet metadata is cached in the user cache dir (`torrents/`).

### Reduced-resolution disk cache

When opening a `.torrent` or magnet link with disk caching enabled (i.e.
*Play in memory only* is off), the Open dialog offers a **Cache resolution**
popup. Choosing a height other than *Original* makes VLC transcode the media
to that height while it plays, and keeps the smaller transcoded copy in
`<download dir>/.vlc-torrent-cache/`. The original torrent payload is buffered
in the sliding RAM window (two sections ahead, one behind) and is **never
written to disk**, so the only disk footprint is the reduced-resolution cache
rather than the full payload.

The transcode records a reusable time prefix in a `.idx` sidecar and writes a
`.done` marker on a clean end-of-stream. **Partial caches are kept**: on a later
open, if the requested position falls inside the cached prefix, VLC plays the
cached low-resolution part first (via the `torrent_cache` demux filter) while it
fetches the original torrent pieces for the switch point. When the cached prefix
runs out, playback switches to the original torrent payload, so the picture
becomes clearer as the source changes from the reduced cache to the original
resolution. Seeking past the cached prefix goes straight to the original.
Audio-only files are passed through the same path; pick *Original* to keep the
untouched torrent payload.

Note: a dev `VLC.app` may not be registered as the system `magnet:`
scheme handler; pasting into Open Network always works.

---

## Troubleshooting quick table

| Symptom | Cause / fix |
|---|---|
| `Meson works correctly only with python 3.10+` | Homebrew python not in build PATH → set `VLC_PATH` |
| `ninja: Could not initialize jobserver` | GNU make 3.81 (Xcode) → use make >= 4.4 via `VLC_PATH` |
| `Sparkle framework is required and was not found` | Sparkle contrib failed (deployment target < 12 on new Xcode) → this repo bumps to 12.0; rebuild contribs |
| `'time.h' file not found` compiling modules | `SDKROOT` not exported — run via `build.sh`, or `export SDKROOT=$(xcrun --sdk macosx --show-sdk-path)` |
| Hundreds of undefined `_vout_*` symbols linking `libvlccore` | Apple `ld -r` bug → libtool patch (in `extras/tools`; rebuild tools on old checkouts) |
| `'boost/config.hpp' file not found` | Homebrew `.pc` missing Boost include → `LIBTORRENT_CFLAGS` override above |
| `install: .libs/libtorrent_playlist_plugin.lai: No such file` | plugin built as static archive — missing `$(demux_RPATH)` (fixed in this repo) |
| GUI aborts: `config_GetInt ... 'freetype-color'` | freetype contrib never finished building → re-run the contrib make / `build.sh` so all contribs complete, then reconfigure and rebuild |
