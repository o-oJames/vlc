/*****************************************************************************
 * VLCLibraryBTSearchViewController.m: MacOS X interface module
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

#import "VLCLibraryBTSearchViewController.h"

#import "VLCLibraryBTSearchDataSource.h"
#import "VLCTorrentSearchProvider.h"

#import "extensions/NSFont+VLCAdditions.h"
#import "extensions/NSScrollView+VLCAdditions.h"
#import "extensions/NSString+Helpers.h"
#import "extensions/NSView+VLCAdditions.h"

#import "library/VLCLibraryPage.h"
#import "library/VLCLibraryWindow.h"

#import "views/VLCUIUnits.h"

@interface VLCLibraryBTSearchViewController ()
@property (readwrite, strong) NSView *contentView;
@property (readwrite, strong) NSSearchField *searchField;
@property (readwrite, strong) NSPopUpButton *providerPopup;
@property (readwrite, strong) NSTableView *tableView;
@property (readwrite, strong) NSScrollView *scrollView;
@property (readwrite, strong) NSTextField *statusLabel;
@property (readwrite, copy, nullable) NSString *currentQuery;
@property (readwrite, strong, nullable) NSTimer *debounceTimer;
@end

@implementation VLCLibraryBTSearchViewController

- (instancetype)initWithLibraryWindow:(VLCLibraryWindow *)libraryWindow
{
    self = [super initWithLibraryWindow:libraryWindow];
    if (self) {
        _dataSource = [[VLCLibraryBTSearchDataSource alloc]
                       initWithProviders:VLCTorrentSearchProvider.defaultProviders];
        [NSNotificationCenter.defaultCenter addObserver:self
                                               selector:@selector(dataSourceDidReload:)
                                                   name:VLCLibraryBTSearchDataSourceDidReloadNotification
                                                 object:self.dataSource];
    }
    return self;
}

- (void)dealloc
{
    [NSNotificationCenter.defaultCenter removeObserver:self];
    [_debounceTimer invalidate];
}

#pragma mark - Setup

- (void)setupContentView
{
    self.contentView = [[NSView alloc] init];
    self.contentView.translatesAutoresizingMaskIntoConstraints = NO;

    // Top bar: search field + provider picker.
    NSView *topBar = [[NSView alloc] init];
    topBar.translatesAutoresizingMaskIntoConstraints = NO;
    [self.contentView addSubview:topBar];

    self.searchField = [[NSSearchField alloc] init];
    self.searchField.translatesAutoresizingMaskIntoConstraints = NO;
    self.searchField.placeholderString = _NS("Search torrents");
    self.searchField.accessibilityLabel = _NS("Search torrents");
    self.searchField.sendsSearchStringImmediately = YES;
    self.searchField.target = self;
    self.searchField.action = @selector(searchFieldChanged:);
    [topBar addSubview:self.searchField];

    self.providerPopup = [[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:NO];
    self.providerPopup.translatesAutoresizingMaskIntoConstraints = NO;
    [self.providerPopup addItemWithTitle:_NS("All sources")];
    self.providerPopup.lastItem.representedObject = nil;
    for (VLCTorrentSearchProvider *provider in self.dataSource.providers) {
        [self.providerPopup addItemWithTitle:provider.displayTitle];
        self.providerPopup.lastItem.representedObject = provider;
    }
    self.providerPopup.target = self;
    self.providerPopup.action = @selector(providerChanged:);
    [topBar addSubview:self.providerPopup];

    // Results table.
    self.tableView = [[NSTableView alloc] init];
    self.tableView.rowHeight = VLCUIUnits.smallTableViewRowHeight;
    self.tableView.usesAlternatingRowBackgroundColors = YES;
    self.tableView.focusRingType = NSFocusRingTypeNone;
    self.tableView.allowsMultipleSelection = NO;
    self.tableView.columnAutoresizingStyle = NSTableViewLastColumnOnlyAutoresizingStyle;
    self.tableView.doubleAction = @selector(playClickedRow:);
    self.tableView.target = self.dataSource;
    self.tableView.menu = [self.dataSource contextMenu];

    [self addColumnWithIdentifier:@"name" title:_NS("Name") width:320 minWidth:200 resizable:YES];
    [self addColumnWithIdentifier:@"size" title:_NS("Size") width:90 minWidth:70 resizable:YES];
    [self addColumnWithIdentifier:@"seeds" title:_NS("Seeds") width:60 minWidth:50 resizable:YES];
    [self addColumnWithIdentifier:@"leechers" title:_NS("Leechers") width:75 minWidth:60 resizable:YES];
    [self addColumnWithIdentifier:@"source" title:_NS("Source") width:120 minWidth:90 resizable:YES];

    self.tableView.dataSource = self.dataSource;
    self.tableView.delegate = self.dataSource;
    self.dataSource.tableView = self.tableView;

    self.scrollView = [NSScrollView libraryScrollViewWithDocumentView:self.tableView];
    self.scrollView.translatesAutoresizingMaskIntoConstraints = NO;
    self.scrollView.hasVerticalScroller = YES;
    self.scrollView.drawsBackground = NO;
    self.scrollView.focusRingType = NSFocusRingTypeNone;
    // This scroll view is nested below the search bar, so it must not add the
    // window toolbar top inset (the library helper's default does). Keep the
    // header pinned to the very top and inset the clip view by the header
    // height so rows begin below the header instead of overflowing above it
    // (mirrors the audio songs table). The bottom inset clears the floating
    // controls bar.
    const CGFloat controlsBarInset =
        VLCUIUnits.libraryWindowControlsBarHeight + VLCUIUnits.largeSpacing * 2;
    self.scrollView.automaticallyAdjustsContentInsets = NO;
    self.scrollView.contentInsets = NSEdgeInsetsMake(0, 0, controlsBarInset, 0);
    self.scrollView.scrollerInsets = NSEdgeInsetsMake(0, 0, -controlsBarInset, 0);
    CGFloat headerHeight = self.tableView.headerView.frame.size.height;
    if (headerHeight <= 0) {
        headerHeight = 28.0;
    }
    self.scrollView.contentView.automaticallyAdjustsContentInsets = NO;
    self.scrollView.contentView.contentInsets = NSEdgeInsetsMake(headerHeight, 0, 0, 0);
    [self.contentView addSubview:self.scrollView];

    self.statusLabel = [NSTextField labelWithString:_NS("Search torrents")];
    self.statusLabel.translatesAutoresizingMaskIntoConstraints = NO;
    self.statusLabel.font = NSFont.VLClibrarySectionHeaderFont;
    self.statusLabel.alignment = NSTextAlignmentCenter;
    self.statusLabel.textColor = NSColor.secondaryLabelColor;
    [self.contentView addSubview:self.statusLabel];

    const CGFloat padding = VLCUIUnits.largeSpacing;
    const CGFloat spacing = VLCUIUnits.mediumSpacing;
    NSLayoutYAxisAnchor *topAnchor = self.contentView.topAnchor;
    CGFloat topInset = padding;
    if (@available(macOS 11.0, *)) {
        topAnchor = self.contentView.safeAreaLayoutGuide.topAnchor;
    } else {
        topInset += VLCUIUnits.libraryWindowContentSafeTopInset;
    }

    [NSLayoutConstraint activateConstraints:@[
        [topBar.topAnchor constraintEqualToAnchor:topAnchor constant:topInset],
        [topBar.leadingAnchor constraintEqualToAnchor:self.contentView.leadingAnchor constant:padding],
        [topBar.trailingAnchor constraintEqualToAnchor:self.contentView.trailingAnchor constant:-padding],

        [self.searchField.leadingAnchor constraintEqualToAnchor:topBar.leadingAnchor],
        [self.searchField.topAnchor constraintEqualToAnchor:topBar.topAnchor],
        [self.searchField.bottomAnchor constraintEqualToAnchor:topBar.bottomAnchor],
        [self.searchField.trailingAnchor constraintEqualToAnchor:self.providerPopup.leadingAnchor constant:-spacing],

        [self.providerPopup.trailingAnchor constraintEqualToAnchor:topBar.trailingAnchor],
        [self.providerPopup.centerYAnchor constraintEqualToAnchor:self.searchField.centerYAnchor],
        [self.providerPopup.widthAnchor constraintEqualToConstant:170.0],

        [self.scrollView.topAnchor constraintEqualToAnchor:topBar.bottomAnchor constant:spacing],
        [self.scrollView.leadingAnchor constraintEqualToAnchor:self.contentView.leadingAnchor],
        [self.scrollView.trailingAnchor constraintEqualToAnchor:self.contentView.trailingAnchor],
        [self.scrollView.bottomAnchor constraintEqualToAnchor:self.contentView.bottomAnchor],

        [self.statusLabel.centerXAnchor constraintEqualToAnchor:self.scrollView.centerXAnchor],
        [self.statusLabel.centerYAnchor constraintEqualToAnchor:self.scrollView.centerYAnchor],
    ]];
}

- (void)addColumnWithIdentifier:(NSString *)identifier
                          title:(NSString *)title
                          width:(CGFloat)width
                       minWidth:(CGFloat)minWidth
                      resizable:(BOOL)resizable
{
    NSTableColumn *column = [[NSTableColumn alloc] initWithIdentifier:identifier];
    column.title = title;
    column.width = width;
    column.minWidth = minWidth;
    column.resizingMask = resizable ? NSTableColumnAutoresizingMask | NSTableColumnUserResizingMask
                                    : NSTableColumnNoResizing;
    [self.tableView addTableColumn:column];
}

#pragma mark - Presentation

- (void)presentBTSearchView
{
    if (self.contentView == nil) {
        [self setupContentView];
    }
    const BOOL install = self.contentView.superview != self.libraryTargetView;
    if (install) {
        VLCLibraryPage *page = [[VLCLibraryPage alloc] initWithView:self.contentView
                                                     showsPageTitle:NO];
        [self.libraryWindow displayLibraryPage:page];
    }
    [self updateStatus];
    if (install && !self.libraryWindow.embeddedVideoPlaybackActive) {
        [self focusSearchField];
    }
}

- (void)focusSearchField
{
    [self.searchField.window makeFirstResponder:self.searchField];
}

- (void)updateStatus
{
    const BOOL hasQuery = self.currentQuery.length > 0;
    const BOOL hasResults = self.dataSource.results.count > 0;
    self.statusLabel.hidden = hasResults;
    if (hasResults) {
        return;
    }
    if (!hasQuery) {
        self.statusLabel.stringValue = _NS("Search torrents");
    } else if (self.dataSource.isSearching) {
        self.statusLabel.stringValue = _NS("Searching…");
    } else {
        self.statusLabel.stringValue = _NS("No results");
    }
}

- (void)dataSourceDidReload:(NSNotification *)notification
{
    [self updateStatus];
}

#pragma mark - Search driving

- (void)searchFieldChanged:(NSSearchField *)sender
{
    [self searchForString:sender.stringValue];
}

- (void)providerChanged:(NSPopUpButton *)sender
{
    self.dataSource.activeProvider = sender.selectedItem.representedObject;
    if (self.currentQuery.length > 0) {
        [self.dataSource searchForString:self.currentQuery];
    } else {
        [self.dataSource reloadData];
    }
    [self updateStatus];
}

- (void)searchForString:(NSString *)searchString
{
    if (searchString.length == 0) {
        [self clearSearch];
        return;
    }
    if ([searchString isEqualToString:self.currentQuery]) {
        return;
    }
    self.currentQuery = searchString;
    [self updateStatus];
    [self.debounceTimer invalidate];
    self.debounceTimer = [NSTimer scheduledTimerWithTimeInterval:0.3
                                                          target:self
                                                        selector:@selector(performPendingSearch)
                                                        userInfo:nil
                                                         repeats:NO];
}

- (void)performPendingSearch
{
    self.debounceTimer = nil;
    if (self.currentQuery.length > 0) {
        [self.dataSource searchForString:self.currentQuery];
        [self updateStatus];
    }
}

- (void)clearSearch
{
    [self.debounceTimer invalidate];
    self.debounceTimer = nil;
    self.currentQuery = nil;
    [self.dataSource clearSearch];
    [self updateStatus];
}

#pragma mark - VLCLibraryDynamicToolbarFlagsCapable

- (VLCLibraryWindowToolbarDisplayFlags)toolbarDisplayFlags
{
    // Self-contained page with its own search field and provider picker.
    return 0;
}

@end
