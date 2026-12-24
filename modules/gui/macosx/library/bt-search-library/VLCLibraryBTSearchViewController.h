/*****************************************************************************
 * VLCLibraryBTSearchViewController.h: MacOS X interface module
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

#import "library/VLCLibraryAbstractSegmentViewController.h"
#import "library/VLCLibraryDynamicToolbarFlagsCapable.h"

@class VLCLibraryBTSearchDataSource;
@class VLCLibraryWindow;

NS_ASSUME_NONNULL_BEGIN

/**
 * The "BT Search" segment (Explore ▸ Streams ▸ BT Search): search torrent
 * indexers from the main window, list the hits, double-click to play and
 * right-click to add to the playlist.
 */
@interface VLCLibraryBTSearchViewController : VLCLibraryAbstractSegmentViewController <VLCLibraryDynamicToolbarFlagsCapable>

@property (readonly, strong) VLCLibraryBTSearchDataSource *dataSource;

- (instancetype)initWithLibraryWindow:(VLCLibraryWindow *)libraryWindow;

- (void)presentBTSearchView;
- (void)focusSearchField;
- (void)searchForString:(NSString *)searchString;
- (void)clearSearch;

@end

NS_ASSUME_NONNULL_END
