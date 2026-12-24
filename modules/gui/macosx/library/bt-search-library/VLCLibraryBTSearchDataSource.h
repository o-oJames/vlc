/*****************************************************************************
 * VLCLibraryBTSearchDataSource.h: MacOS X interface module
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
@class VLCTorrentSearchProvider;

NS_ASSUME_NONNULL_BEGIN

extern NSString * const VLCLibraryBTSearchDataSourceDidReloadNotification;

/**
 * Aggregates torrent search providers into a single, de-duplicated, seed-sorted
 * table. Double-click plays a hit; the right-click menu adds it to the playlist.
 * Both routes create a magnet input item and rely on the existing torrent
 * access module (which inherits the app's global torrent settings).
 */
@interface VLCLibraryBTSearchDataSource : NSObject <NSTableViewDataSource, NSTableViewDelegate, NSMenuDelegate>

@property (readwrite, weak, nullable) NSTableView *tableView;
@property (readonly, copy) NSArray<VLCTorrentSearchProvider *> *providers;
/** nil means "All sources". */
@property (readwrite, strong, nullable) VLCTorrentSearchProvider *activeProvider;
@property (readonly, copy) NSArray<VLCBTSearchResult *> *results;
@property (readonly, copy, nullable) NSString *currentQuery;
@property (readonly, getter=isSearching) BOOL searching;

- (instancetype)initWithProviders:(NSArray<VLCTorrentSearchProvider *> *)providers;

- (void)searchForString:(NSString *)string;
- (void)clearSearch;
- (void)reloadData;

/** Context menu for the results table (Play / Add to Playlist / Copy Magnet). */
- (NSMenu *)contextMenu;

/** Table double-click action: play the clicked row. */
- (void)playClickedRow:(nullable id)sender;
/** Context-menu action: append the clicked row to the playlist. */
- (void)addClickedRowToPlaylist:(nullable id)sender;

@end

NS_ASSUME_NONNULL_END
