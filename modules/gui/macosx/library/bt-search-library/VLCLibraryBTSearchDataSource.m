/*****************************************************************************
 * VLCLibraryBTSearchDataSource.m: MacOS X interface module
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

#import "VLCLibraryBTSearchDataSource.h"

#import "VLCBTSearchResult.h"
#import "VLCTorrentSearchProvider.h"

#import "extensions/NSString+Helpers.h"
#import "main/VLCMain.h"
#import "playqueue/VLCPlayQueueController.h"
#import "windows/VLCOpenInputMetadata.h"

NSString * const VLCLibraryBTSearchDataSourceDidReloadNotification =
    @"VLCLibraryBTSearchDataSourceDidReloadNotification";

static NSString * const kColumnName = @"name";
static NSString * const kColumnSize = @"size";
static NSString * const kColumnSeeds = @"seeds";
static NSString * const kColumnLeechers = @"leechers";
static NSString * const kColumnSource = @"source";

@implementation VLCLibraryBTSearchDataSource
{
    NSArray<VLCBTSearchResult *> *_results;
    NSString *_currentQuery;
}

- (instancetype)initWithProviders:(NSArray<VLCTorrentSearchProvider *> *)providers
{
    self = [super init];
    if (self) {
        _providers = [providers copy];
        _results = @[];
        for (VLCTorrentSearchProvider *provider in providers) {
            [NSNotificationCenter.defaultCenter addObserver:self
                                                   selector:@selector(providerDidUpdate:)
                                                       name:VLCTorrentSearchProviderResultsUpdated
                                                     object:provider];
        }
    }
    return self;
}

- (void)dealloc
{
    [NSNotificationCenter.defaultCenter removeObserver:self];
}

- (void)providerDidUpdate:(NSNotification *)notification
{
    [self reloadData];
}

- (NSArray<VLCTorrentSearchProvider *> *)providersInScope
{
    return self.activeProvider != nil ? @[self.activeProvider] : self.providers;
}

#pragma mark - Search driving

- (void)searchForString:(NSString *)string
{
    _currentQuery = [string copy];
    if (string.length == 0) {
        [self clearSearch];
        return;
    }
    for (VLCTorrentSearchProvider *provider in [self providersInScope]) {
        [provider searchForString:string];
    }
    [self reloadData];
}

- (void)clearSearch
{
    for (VLCTorrentSearchProvider *provider in self.providers) {
        [provider clearSearch];
    }
    _results = @[];
    [self.tableView reloadData];
    [self postReload];
}

- (BOOL)isSearching
{
    for (VLCTorrentSearchProvider *provider in [self providersInScope]) {
        if (provider.isSearching) {
            return YES;
        }
    }
    return NO;
}

- (void)postReload
{
    [NSNotificationCenter.defaultCenter postNotificationName:VLCLibraryBTSearchDataSourceDidReloadNotification
                                                      object:self];
}

- (void)reloadData
{
    NSMutableDictionary<NSString *, VLCBTSearchResult *> *unique = [NSMutableDictionary dictionary];
    for (VLCTorrentSearchProvider *provider in [self providersInScope]) {
        for (VLCBTSearchResult *result in provider.results) {
            if (result.magnetURI.length == 0) {
                continue;
            }
            NSString *key = result.infoHash.length > 0 ? result.infoHash : result.magnetURI;
            VLCBTSearchResult *existing = unique[key];
            if (existing == nil || result.seeds > existing.seeds) {
                unique[key] = result;
            }
        }
    }
    NSArray<VLCBTSearchResult *> *sorted =
        [unique.allValues sortedArrayUsingComparator:^NSComparisonResult(VLCBTSearchResult *a, VLCBTSearchResult *b) {
            if (a.seeds != b.seeds) {
                return a.seeds > b.seeds ? NSOrderedAscending : NSOrderedDescending;
            }
            return [a.name localizedCaseInsensitiveCompare:b.name];
        }];
    _results = sorted;
    [self.tableView reloadData];
    [self postReload];
}

#pragma mark - NSTableViewDataSource

- (NSInteger)numberOfRowsInTableView:(NSTableView *)tableView
{
    return self.results.count;
}

- (id)tableView:(NSTableView *)tableView objectValueForTableColumn:(NSTableColumn *)tableColumn row:(NSInteger)row
{
    if (row < 0 || row >= (NSInteger)self.results.count) {
        return nil;
    }
    VLCBTSearchResult *result = self.results[row];
    NSString *identifier = tableColumn.identifier;
    if ([identifier isEqualToString:kColumnName]) {
        return result.name;
    } else if ([identifier isEqualToString:kColumnSize]) {
        return result.displaySize;
    } else if ([identifier isEqualToString:kColumnSeeds]) {
        return result.displaySeeds;
    } else if ([identifier isEqualToString:kColumnLeechers]) {
        return result.displayLeechers;
    } else if ([identifier isEqualToString:kColumnSource]) {
        return result.sourceTitle;
    }
    return nil;
}

#pragma mark - NSTableViewDelegate

- (void)tableView:(NSTableView *)tableView willDisplayCell:(id)cell forTableColumn:(NSTableColumn *)tableColumn row:(NSInteger)row
{
    if (![cell isKindOfClass:NSTextFieldCell.class]) {
        return;
    }
    NSTextFieldCell *textCell = cell;
    NSString *identifier = tableColumn.identifier;
    if ([identifier isEqualToString:kColumnSize] ||
        [identifier isEqualToString:kColumnSeeds] ||
        [identifier isEqualToString:kColumnLeechers]) {
        textCell.alignment = NSTextAlignmentRight;
    } else {
        textCell.alignment = NSTextAlignmentLeft;
    }
    textCell.lineBreakMode = NSLineBreakByTruncatingTail;
}

- (BOOL)tableView:(NSTableView *)tableView shouldSelectRow:(NSInteger)row
{
    return row >= 0 && row < (NSInteger)self.results.count;
}

#pragma mark - Actions

- (nullable VLCBTSearchResult *)resultAtIndex:(NSInteger)index
{
    if (index < 0 || index >= (NSInteger)self.results.count) {
        return nil;
    }
    return self.results[index];
}

- (VLCOpenInputMetadata *)metadataForResult:(VLCBTSearchResult *)result
{
    VLCOpenInputMetadata *metadata = [[VLCOpenInputMetadata alloc] init];
    metadata.MRLString = result.magnetURI;
    metadata.itemName = result.name;
    // No per-item torrent options: the torrent access module inherits the
    // app's global torrent settings (memory-only, cache resolution, …).
    return metadata;
}

- (void)playResultAtIndex:(NSInteger)index
{
    VLCBTSearchResult *result = [self resultAtIndex:index];
    if (result == nil) {
        return;
    }
    [VLCMain.sharedInstance.playQueueController addPlayQueueItems:@[[self metadataForResult:result]]
                                                     atPosition:(size_t)-1
                                                  startPlayback:YES];
}

- (void)addResultAtIndexToPlaylist:(NSInteger)index
{
    VLCBTSearchResult *result = [self resultAtIndex:index];
    if (result == nil) {
        return;
    }
    [VLCMain.sharedInstance.playQueueController addPlayQueueItems:@[[self metadataForResult:result]]
                                                     atPosition:(size_t)-1
                                                  startPlayback:NO];
}

- (void)playClickedRow:(id)sender
{
    [self playResultAtIndex:self.tableView.clickedRow];
}

- (void)addClickedRowToPlaylist:(id)sender
{
    [self addResultAtIndexToPlaylist:self.tableView.clickedRow];
}

- (void)copyMagnetLinkClickedRow:(id)sender
{
    VLCBTSearchResult *result = [self resultAtIndex:self.tableView.clickedRow];
    if (result == nil) {
        return;
    }
    NSPasteboard *pasteboard = NSPasteboard.generalPasteboard;
    [pasteboard clearContents];
    [pasteboard setString:result.magnetURI forType:NSPasteboardTypeString];
}

#pragma mark - Context menu

- (NSMenu *)contextMenu
{
    NSMenu *menu = [[NSMenu alloc] initWithTitle:@""];
    menu.delegate = self;

    NSMenuItem *playItem = [[NSMenuItem alloc] initWithTitle:_NS("Play")
                                                      action:@selector(playClickedRow:)
                                               keyEquivalent:@""];
    playItem.target = self;
    [menu addItem:playItem];

    NSMenuItem *addItem = [[NSMenuItem alloc] initWithTitle:_NS("Add to Playlist")
                                                     action:@selector(addClickedRowToPlaylist:)
                                              keyEquivalent:@""];
    addItem.target = self;
    [menu addItem:addItem];

    [menu addItem:NSMenuItem.separatorItem];

    NSMenuItem *copyItem = [[NSMenuItem alloc] initWithTitle:_NS("Copy Magnet Link")
                                                      action:@selector(copyMagnetLinkClickedRow:)
                                               keyEquivalent:@""];
    copyItem.target = self;
    [menu addItem:copyItem];

    return menu;
}

- (void)menuNeedsUpdate:(NSMenu *)menu
{
    const BOOL validRow = self.tableView.clickedRow >= 0 &&
                          self.tableView.clickedRow < (NSInteger)self.results.count;
    for (NSMenuItem *item in menu.itemArray) {
        item.enabled = validRow;
    }
}

@end
