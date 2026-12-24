/*****************************************************************************
 * VLCTorrentSearchProvider.h: MacOS X interface module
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

#import <Cocoa/Cocoa.h>

@class VLCBTSearchResult;

NS_ASSUME_NONNULL_BEGIN

/** Posted (on the main thread) whenever a provider's results/state change. */
extern NSString * const VLCTorrentSearchProviderResultsUpdated;

/**
 * Base class for a torrent indexer search "add-on", modelled on QNAP Download
 * Station's per-site search modules. Each concrete provider knows how to query
 * one indexer and parse its response into VLCBTSearchResult rows.
 *
 * The base class handles asynchronous dispatch, stale-result cancellation,
 * state tracking and provides HTTP/parsing helpers. Subclasses override
 * -fetchResultsForQuery:error: which runs on a background queue.
 */
@interface VLCTorrentSearchProvider : NSObject

@property (readonly, copy) NSString *displayTitle;
@property (readonly, copy) NSString *identifier;
@property (readonly, strong) NSImage *displayImage;
@property (readonly, copy) NSArray<VLCBTSearchResult *> *results;
@property (readonly, getter=isSearching) BOOL searching;
@property (readonly, strong, nullable) NSError *lastError;

- (instancetype)initWithDisplayTitle:(NSString *)displayTitle
                          identifier:(NSString *)identifier
                        displayImage:(NSImage *)displayImage NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

/** Built-in providers shipped with the BT Search segment. */
+ (NSArray<VLCTorrentSearchProvider *> *)defaultProviders;

- (void)searchForString:(NSString *)string;
- (void)clearSearch;

#pragma mark - Subclass hooks

/** Override: perform the search synchronously on a background queue. */
- (NSArray<VLCBTSearchResult *> *)fetchResultsForQuery:(NSString *)query
                                                 error:(NSError **)error;

#pragma mark - Helpers for subclasses

/** Synchronous HTTP GET (call only from a background queue). */
- (nullable NSData *)fetchDataForURL:(NSURL *)url error:(NSError **)error;
- (nullable NSString *)fetchStringForURL:(NSURL *)url error:(NSError **)error;

+ (nullable NSString *)firstMatchForPattern:(NSString *)pattern
                                   inString:(NSString *)string
                                      group:(NSUInteger)group;
+ (NSArray<NSString *> *)allMatchesForPattern:(NSString *)pattern
                                     inString:(NSString *)string
                                        group:(NSUInteger)group;
/** Parse "1.4 GB", "1,024 MB", "2.1 GiB" … into bytes (0 on failure). */
+ (int64_t)bytesFromSizeString:(NSString *)sizeString;
/** Build a magnet URI from a hex info hash, name and the default tracker set. */
+ (NSString *)magnetURIWithInfoHash:(NSString *)infoHash name:(NSString *)name;
/** Remove HTML tags and decode the common entities. */
+ (NSString *)stringByStrippingHTML:(NSString *)html;
/** Percent-encode a query for use in a URL path/query component. */
+ (NSString *)stringByEncodingQuery:(NSString *)query;

@end

NS_ASSUME_NONNULL_END
