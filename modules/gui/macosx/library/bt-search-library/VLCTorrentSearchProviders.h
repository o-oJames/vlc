/*****************************************************************************
 * VLCTorrentSearchProviders.h: MacOS X interface module
 *****************************************************************************
 * Copyright (C) 2026 VLC authors and VideoLAN
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/

#import "VLCTorrentSearchProvider.h"

NS_ASSUME_NONNULL_BEGIN

/** The Pirate Bay — apibay.org JSON endpoint (general). */
@interface VLCTorrentSearchTPBProvider : VLCTorrentSearchProvider
- (instancetype)init;
@end

/** 1337x — HTML scraper with detail-page magnet resolution (general). */
@interface VLCTorrentSearch1337xProvider : VLCTorrentSearchProvider
- (instancetype)init;
@end

/** YTS — yts.mx JSON API (movies). */
@interface VLCTorrentSearchYTSProvider : VLCTorrentSearchProvider
- (instancetype)init;
@end

/** Nyaa — nyaa.si RSS (anime / East Asian media). */
@interface VLCTorrentSearchNyaaProvider : VLCTorrentSearchProvider
- (instancetype)init;
@end

/** LimeTorrents — HTML scraper (general). */
@interface VLCTorrentSearchLimeProvider : VLCTorrentSearchProvider
- (instancetype)init;
@end

NS_ASSUME_NONNULL_END
