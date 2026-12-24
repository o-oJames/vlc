/*****************************************************************************
 * VLCBTSearchResult.h: MacOS X interface module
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

#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

/**
 * A single torrent search hit returned by a VLCTorrentSearchProvider.
 *
 * The model is intentionally plain (no media-library dependency): the BT Search
 * segment lists these rows and turns the chosen one into a magnet input item.
 */
@interface VLCBTSearchResult : NSObject

/** Human readable torrent name. */
@property (readwrite, copy) NSString *name;
/** Full magnet URI (xt=urn:btih:… plus dn/tr) used as the input item MRL. */
@property (readwrite, copy) NSString *magnetURI;
/** Lower-case hex info hash, used to de-duplicate hits across providers. */
@property (readwrite, copy, nullable) NSString *infoHash;
/** Display title of the provider that produced this hit. */
@property (readwrite, copy) NSString *sourceTitle;
/** Total payload size in bytes (0 when unknown). */
@property (readwrite, assign) int64_t sizeBytes;
/** Seeders count (-1 when unknown). */
@property (readwrite, assign) NSInteger seeds;
/** Leechers count (-1 when unknown). */
@property (readwrite, assign) NSInteger leechers;
/** Optional category label (e.g. "Movies", "TV"). */
@property (readwrite, copy, nullable) NSString *category;
/** Optional upload date. */
@property (readwrite, strong, nullable) NSDate *dateAdded;

/** Human readable size string (e.g. "1.4 GB"), or "—" when unknown. */
- (NSString *)displaySize;
/** Seeders string, or "—" when unknown. */
- (NSString *)displaySeeds;
/** Leechers string, or "—" when unknown. */
- (NSString *)displayLeechers;

@end

NS_ASSUME_NONNULL_END
