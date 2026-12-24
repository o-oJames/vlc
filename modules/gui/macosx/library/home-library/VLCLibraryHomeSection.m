/*****************************************************************************
 * VLCLibraryHomeSection.m: MacOS X interface module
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

#import "VLCLibraryHomeSection.h"

#import "extensions/NSString+Helpers.h"

NSString * const VLCLibraryHomeSectionsKey = @"VLCLibraryHomeSections";
NSNotificationName const VLCLibraryHomeSectionsDidChangeNotification = @"VLCLibraryHomeSectionsDidChangeNotification";

@implementation VLCLibraryHomeSection

+ (NSArray<NSNumber *> *)allSections
{
    return @[
        @(VLCLibraryHomeSectionRecentlyWatched),
        @(VLCLibraryHomeSectionRecentlyListened),
        @(VLCLibraryHomeSectionRecentlyAddedVideos),
        @(VLCLibraryHomeSectionRecentlyAddedMusic),
        @(VLCLibraryHomeSectionBrowse),
        @(VLCLibraryHomeSectionVideoLibrary),
    ];
}

+ (NSString *)identifierForSection:(VLCLibraryHomeSectionType)section
{
    switch (section) {
        case VLCLibraryHomeSectionRecentlyWatched:
            return @"recently-watched";
        case VLCLibraryHomeSectionRecentlyListened:
            return @"recently-listened";
        case VLCLibraryHomeSectionRecentlyAddedVideos:
            return @"recently-added-videos";
        case VLCLibraryHomeSectionRecentlyAddedMusic:
            return @"recently-added-music";
        case VLCLibraryHomeSectionBrowse:
            return @"browse";
        case VLCLibraryHomeSectionVideoLibrary:
            return @"video-library";
    }
    return @"";
}

+ (NSString *)displayNameForSection:(VLCLibraryHomeSectionType)section
{
    switch (section) {
        case VLCLibraryHomeSectionRecentlyWatched:
            return _NS("Recently watched");
        case VLCLibraryHomeSectionRecentlyListened:
            return _NS("Recently listened to");
        case VLCLibraryHomeSectionRecentlyAddedVideos:
            return _NS("Recently added videos");
        case VLCLibraryHomeSectionRecentlyAddedMusic:
            return _NS("Recently added music");
        case VLCLibraryHomeSectionBrowse:
            return _NS("Browse");
        case VLCLibraryHomeSectionVideoLibrary:
            return _NS("Video library");
    }
    return @"";
}

+ (NSArray<NSString *> *)defaultEnabledIdentifiers
{
    NSMutableArray<NSString *> * const identifiers = [NSMutableArray array];
    for (NSNumber * const section in self.allSections) {
        // "Recently watched" is opt-in: it is not shown on Home by default.
        if (section.unsignedIntegerValue == VLCLibraryHomeSectionRecentlyWatched) {
            continue;
        }
        [identifiers addObject:[self identifierForSection:section.unsignedIntegerValue]];
    }
    return identifiers;
}

+ (NSArray<NSString *> *)enabledIdentifiers
{
    NSArray<NSString *> * const stored =
        [NSUserDefaults.standardUserDefaults stringArrayForKey:VLCLibraryHomeSectionsKey];
    if (stored == nil) {
        return [self defaultEnabledIdentifiers];
    }

    // Keep only known identifiers, de-duplicated, in presentation order.
    NSMutableArray<NSString *> * const identifiers = [NSMutableArray array];
    for (NSNumber * const section in self.allSections) {
        NSString * const identifier = [self identifierForSection:section.unsignedIntegerValue];
        if ([stored containsObject:identifier]) {
            [identifiers addObject:identifier];
        }
    }
    return identifiers;
}

+ (BOOL)isSectionEnabled:(VLCLibraryHomeSectionType)section
{
    return [[self enabledIdentifiers] containsObject:[self identifierForSection:section]];
}

+ (void)setSection:(VLCLibraryHomeSectionType)section enabled:(BOOL)enabled
{
    NSString * const identifier = [self identifierForSection:section];
    NSMutableArray<NSString *> * const identifiers = [[self enabledIdentifiers] mutableCopy];
    const BOOL contained = [identifiers containsObject:identifier];
    if (enabled == contained) {
        return;
    }
    if (enabled) {
        [identifiers addObject:identifier];
    } else {
        [identifiers removeObject:identifier];
    }

    // Persist in presentation order regardless of the toggle order.
    NSMutableArray<NSString *> * const ordered = [NSMutableArray array];
    for (NSNumber * const sectionNumber in self.allSections) {
        NSString * const sectionIdentifier = [self identifierForSection:sectionNumber.unsignedIntegerValue];
        if ([identifiers containsObject:sectionIdentifier]) {
            [ordered addObject:sectionIdentifier];
        }
    }
    [NSUserDefaults.standardUserDefaults setObject:ordered forKey:VLCLibraryHomeSectionsKey];
    [NSNotificationCenter.defaultCenter postNotificationName:VLCLibraryHomeSectionsDidChangeNotification
                                                      object:self];
}

+ (void)restoreDefaultSections
{
    [NSUserDefaults.standardUserDefaults removeObjectForKey:VLCLibraryHomeSectionsKey];
    [NSNotificationCenter.defaultCenter postNotificationName:VLCLibraryHomeSectionsDidChangeNotification
                                                      object:self];
}

@end
