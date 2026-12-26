# VLC media player

> **This is a community fork of [VideoLAN VLC](https://www.videolan.org/vlc/), not the official release.**
> It tracks upstream VLC and adds **BitTorrent streaming** plus a few **macOS interface** enhancements.
> See [About this fork](#about-this-fork) below and [BUILD.md](BUILD.md) for details.

**VLC** is a libre and open source **media player** and **multimedia engine**,
focused on **playing everything**, and **running everywhere**.

**VLC** can play most multimedia files, discs, streams, devices and is also able to
convert, encode, **stream** and manipulate streams into numerous formats.

VLC is used by many over the world, on numerous platforms, for very different use cases.

The **engine of VLC** can be embedded into 3rd party applications, and is called *libVLC*.

**VLC** is part of the [VideoLAN project](https://videolan.org) and
is developed and supported by a community of volunteers.

The VideoLAN project was started at the university [École Centrale Paris](https://www.centralesupelec.fr/) who
relicensed VLC under the GPLv2 license in February 2001. Since then, VLC has
been downloaded **billions** of times.

---

## About this fork

This repository is a **modified fork of VideoLAN's official VLC**. It follows
upstream VLC and layers extra features on top; everything the official player
does still works. The differences are summarised below — see
[BUILD.md](BUILD.md) for tested build steps and the full torrent option/usage
reference.

### 1. BitTorrent streaming (all platforms)

Official VLC has no BitTorrent support. This fork adds a `torrent://` access
module, a torrent playlist demux and a torrent cache filter, built on
**libtorrent-rasterbar (>= 2.0.6)**. They are enabled automatically when the
library is found by pkg-config and silently skipped otherwise, so every
platform still builds with or without them.

- **Open `.torrent` files and `magnet:` links.** Each media file inside a
  torrent is listed as a playlist (sub)item, so multi-file torrents play like
  a playlist.
- **Progressive ("on air") playback.** Playback starts as soon as the first
  pieces arrive. The download stays focused on the current playback position:
  a window of `torrent-buffer-window` seconds of media (20 by default) is
  fetched first, and only when it is complete does the rest of the torrent
  (file tail with the container index, next playlist file) get bandwidth.
  Seeking moves the window — and the focus — to the new position at once.
- **Loading feedback.** A cancellable progress dialog shows download
  percentage, rate, peer count and estimated time to playback, and the seek
  bar marks which parts are already downloaded and can be seeked to instantly.
- **Fast switching.** The swarm and on-disk data are kept warm between files
  of the same torrent, the next file is prefetched in the background once the
  playback window is full, and resume data is saved to avoid
  re-checking/re-downloading.
- **RAM-only mode** (`torrent-memory-only`): buffer entirely in memory, with
  nothing written to disk.
- **Reduced-resolution disk cache** (`torrent-cache-resolution`): optionally
  transcode the cached copy to a chosen height (360/480/720/1080/1440/2160) to
  shrink the disk footprint. Partial caches are reusable, and playback switches
  on the fly from the low-resolution cache to the original torrent payload as
  more data arrives (via the `torrent_cache` demux filter).
- **Controls:** download/upload rate limits, download directory, keep-download
  toggle, and SOCKS4/SOCKS5/HTTP **proxy** settings (host, port, auth, and
  whether to route trackers and DNS through the proxy).

### 2. macOS interface additions

- **BT Search library segment.** Search torrent indexers — **The Pirate Bay,
  YTS, Nyaa, 1337x and LimeTorrents** — from inside the VLC library and stream a
  result directly, without leaving the app.
- **Customizable Home page.** Choose which Home sections appear (Recently
  Watched, Recently Listened, Recently Added Videos, Recently Added Music,
  Browse, Video Library) through a checkbox popover; changes apply immediately.
- **Torrent options in the Open dialog.** The Open panel exposes torrent
  controls such as a *Cache resolution* popup and a *play in memory only*
  toggle.

### 3. Build & platform differences

- **macOS minimum is 12.0** (upstream still targets 10.10). Recent Xcode/SDKs
  reject lower deployment targets and the Sparkle contrib fails to build below
  12.0, so the resulting app requires macOS 12+.
- **Darwin libtool patch.** `extras/tools` patches libtool to keep
  private-extern symbols in `ld -r` merges, working around an Apple linker bug
  in recent Xcode that otherwise breaks the `libvlccore` link with hundreds of
  undefined symbols.
- **Extra build documentation.** [BUILD.md](BUILD.md) records practical,
  tested macOS/Windows/Linux build steps and the toolchain quirks fixed in this
  fork.

Everything else — codecs, demuxers, the libVLC engine, the Qt interface, other
platforms and the license — is unchanged from upstream VLC.

## License

**VLC** is released under the GPLv2 *(or later)* license.
*On some platforms, it is de facto GPLv3, because of the licenses of dependencies*.

**libVLC**, the engine is released under the LGPLv2 *(or later)* license. \
This allows embedding the engine in 3rd party applications, while letting them to be licensed under other licenses.

# Platforms

VLC is available for the following platforms:
- [Windows] *(from 7 and later, including UWP platforms and all versions of Windows 10)*
- [macOS] *(10.10 and later)*
- [GNU/Linux] and affiliated
- [BSD] and affiliated
- [Android] *(4.2 and later)*, including Android TV and Android Auto
- [iOS] *(9 and later)*, including AppleTV and iPadOS
- Haiku, OS/2 and a few others.

[Windows]: https://www.videolan.org/vlc/download-windows.html
[macOS]: https://www.videolan.org/vlc/download-macosx.html
[GNU/Linux]: https://www.videolan.org/vlc/#download
[BSD]: https://www.videolan.org/vlc/download-freebsd.html
[Android]: https://www.videolan.org/vlc/download-android.html
[iOS]: https://www.videolan.org/vlc/download-ios.html

Not all platforms receive the same amount of care, due to our limited resources.

**Nota Bene**: The [Android app](https://code.videolan.org/videolan/vlc-android/) and
the [iOS app](https://code.videolan.org/videolan/vlc-ios/) are located in different repositories
than the main one.

# Contributing & Community

**VLC** is maintained by a community of people, and VideoLAN is not paying any of them.\
The community is composed of developers, helpers, maintainers, designers and writers that want
this open source project to thrive.

The main development of VLC is done in the C language, but this repository also contains
plenty of C++, Obj-C, asm and Rust.

Other repositories linked to vlc are done in languages including Kotlin/Java [(Android)](https://code.videolan.org/videolan/vlc-android/),
Swift [(iOS)](https://code.videolan.org/videolan/vlc-ios/), and C# [(libVLCSharp)](https://code.videolan.org/videolan/libvlcsharp/).

We need help with the following tasks:
- Coding
- Packaging for Windows, macOS and Linux distributions
- Technical writing for the documentation
- Design
- Support
- Community management and communication.

Please contribute :)

We are on IRC. You can find us on the **#videolan** channel on *[Libera.chat]*.

[Libera.chat]: https://libera.chat

## Contributions

Contributions are now done through Merge Requests on our [GitLab repository](https://code.videolan.org/videolan/vlc/).

CI and discussions should be resolved before a Merge Request can be merged.

# libVLC

**libVLC** is an embeddable engine for 3rd party applications and frameworks.

It runs on the same platforms as VLC *(and sometimes on more)* and can provide playback,
streaming and conversion of multimedia files and streams.


**libVLC** has numerous bindings for other languages, such as C++, Python and C#.

# Support

## Links

Some useful links that might help you:

- [VLC web site](https://www.videolan.org/vlc/)
- [Support](https://www.videolan.org/support/)
- [Forums](https://forum.videolan.org/)
- [Wiki](https://wiki.videolan.org/)
- [Developer's Corner](https://wiki.videolan.org/Developers_Corner)
- [VLC hacking guide](https://wiki.videolan.org/Hacker_Guide)
- [Bugtracker](https://code.videolan.org/videolan/vlc/-/issues)
- [VideoLAN web site](https://www.videolan.org/)

## Source Code sitemap
```
ABOUT-NLS          - Notes on the Free Translation Project.
AUTHORS            - VLC authors.
COPYING            - The GPL license.
COPYING.LIB        - The LGPL license.
INSTALL            - Installation and building instructions.
NEWS               - Important modifications between the releases.
README             - Project summary.
THANKS             - VLC contributors.

bin/               - VLC binaries.
bindings/          - libVLC bindings to other languages.
compat/            - compatibility library for operating systems missing
                     essential functionalities.
contrib/           - Facilities for retrieving external libraries and building
                     them for systems that don't have the right versions.
doc/               - Miscellaneous documentation.
extras/analyser    - Code analyser and editor specific files.
extras/buildsystem - Different build system specific files.
extras/misc        - Files that don't fit in the other extras/ categories.
extras/package     - VLC packaging specific files such as spec files.
extras/tools/      - Facilities for retrieving external building tools needed
                     for systems that don't have the right versions.
include/           - Header files.
lib/               - libVLC source code.
modules/           - VLC plugins and modules. Most of the code is here.
po/                - VLC translations.
share/             - Common resource files.
src/               - libvlccore source code.
test/              - Testing system.
```
