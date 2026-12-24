/*****************************************************************************
 * VLCLibraryHomeSectionTest.m: Home section selection tests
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
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/

#import "VLCAppKitMockingTestCase.h"

#import "library/home-library/VLCLibraryHomeSection.h"

@interface VLCLibraryHomeSectionTest : VLCAppKitMockingTestCase
@end

@implementation VLCLibraryHomeSectionTest

- (void)testDefaultSelectionExcludesRecentlyWatched
{
    XCTAssertFalse([VLCLibraryHomeSection isSectionEnabled:VLCLibraryHomeSectionRecentlyWatched]);
    for (NSNumber * const section in VLCLibraryHomeSection.allSections) {
        if (section.unsignedIntegerValue == VLCLibraryHomeSectionRecentlyWatched) {
            continue;
        }
        XCTAssertTrue([VLCLibraryHomeSection isSectionEnabled:section.unsignedIntegerValue],
                      @"Section %@ should be enabled by default", section);
    }
}

- (void)testEnableAndDisablePersist
{
    [VLCLibraryHomeSection setSection:VLCLibraryHomeSectionRecentlyWatched enabled:YES];
    XCTAssertTrue([VLCLibraryHomeSection isSectionEnabled:VLCLibraryHomeSectionRecentlyWatched]);

    [VLCLibraryHomeSection setSection:VLCLibraryHomeSectionBrowse enabled:NO];
    XCTAssertFalse([VLCLibraryHomeSection isSectionEnabled:VLCLibraryHomeSectionBrowse]);

    // The selection is stored as an array of identifiers.
    NSArray<NSString *> * const stored = [self.defaults stringArrayForKey:VLCLibraryHomeSectionsKey];
    XCTAssertNotNil(stored);
    XCTAssertTrue([stored containsObject:[VLCLibraryHomeSection identifierForSection:VLCLibraryHomeSectionRecentlyWatched]]);
    XCTAssertFalse([stored containsObject:[VLCLibraryHomeSection identifierForSection:VLCLibraryHomeSectionBrowse]]);
}

- (void)testRestoreDefaults
{
    [VLCLibraryHomeSection setSection:VLCLibraryHomeSectionRecentlyWatched enabled:YES];
    [VLCLibraryHomeSection setSection:VLCLibraryHomeSectionVideoLibrary enabled:NO];
    [VLCLibraryHomeSection restoreDefaultSections];

    XCTAssertFalse([VLCLibraryHomeSection isSectionEnabled:VLCLibraryHomeSectionRecentlyWatched]);
    XCTAssertTrue([VLCLibraryHomeSection isSectionEnabled:VLCLibraryHomeSectionVideoLibrary]);
    XCTAssertNil([self.defaults objectForKey:VLCLibraryHomeSectionsKey]);
}

- (void)testStoredSelectionIgnoresUnknownIdentifiers
{
    [self.defaults setObject:@[
        @"video-library",
        @"not-a-real-section",
        @"browse",
        @"recently-watched",
    ]
                  forKey:VLCLibraryHomeSectionsKey];

    XCTAssertTrue([VLCLibraryHomeSection isSectionEnabled:VLCLibraryHomeSectionVideoLibrary]);
    XCTAssertTrue([VLCLibraryHomeSection isSectionEnabled:VLCLibraryHomeSectionBrowse]);
    XCTAssertTrue([VLCLibraryHomeSection isSectionEnabled:VLCLibraryHomeSectionRecentlyWatched]);
    XCTAssertFalse([VLCLibraryHomeSection isSectionEnabled:VLCLibraryHomeSectionRecentlyAddedVideos]);
    XCTAssertFalse([VLCLibraryHomeSection isSectionEnabled:VLCLibraryHomeSectionRecentlyListened]);
}

- (void)testEmptyStoredSelectionDisablesEverything
{
    [self.defaults setObject:@[] forKey:VLCLibraryHomeSectionsKey];
    for (NSNumber * const section in VLCLibraryHomeSection.allSections) {
        XCTAssertFalse([VLCLibraryHomeSection isSectionEnabled:section.unsignedIntegerValue]);
    }
}

- (void)testSelectionIsPersistedInPresentationOrder
{
    // Toggle in a non-canonical order; the persisted array must stay canonical.
    [VLCLibraryHomeSection setSection:VLCLibraryHomeSectionVideoLibrary enabled:NO];
    [VLCLibraryHomeSection setSection:VLCLibraryHomeSectionRecentlyWatched enabled:YES];
    [VLCLibraryHomeSection setSection:VLCLibraryHomeSectionBrowse enabled:NO];
    [VLCLibraryHomeSection setSection:VLCLibraryHomeSectionRecentlyWatched enabled:NO];

    NSArray<NSString *> * const stored = [self.defaults stringArrayForKey:VLCLibraryHomeSectionsKey];
    NSMutableArray<NSString *> * const expected = [NSMutableArray array];
    for (NSNumber * const section in VLCLibraryHomeSection.allSections) {
        if ([VLCLibraryHomeSection isSectionEnabled:section.unsignedIntegerValue]) {
            [expected addObject:[VLCLibraryHomeSection identifierForSection:section.unsignedIntegerValue]];
        }
    }
    XCTAssertEqualObjects(stored, expected);
}

- (void)testIdentifiersAndDisplayNamesAreNonEmpty
{
    NSMutableSet<NSString *> * const identifiers = [NSMutableSet set];
    for (NSNumber * const section in VLCLibraryHomeSection.allSections) {
        NSString * const identifier = [VLCLibraryHomeSection identifierForSection:section.unsignedIntegerValue];
        NSString * const name = [VLCLibraryHomeSection displayNameForSection:section.unsignedIntegerValue];
        XCTAssertGreaterThan(identifier.length, (NSUInteger)0);
        XCTAssertGreaterThan(name.length, (NSUInteger)0);
        XCTAssertFalse([identifiers containsObject:identifier], @"Duplicate identifier %@", identifier);
        [identifiers addObject:identifier];
    }
    XCTAssertEqual(identifiers.count, VLCLibraryHomeSection.allSections.count);
}

@end
