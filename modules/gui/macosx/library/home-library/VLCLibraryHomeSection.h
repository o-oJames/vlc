/*****************************************************************************
 * VLCLibraryHomeSection.h: MacOS X interface module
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

// The configurable content sections of the Home library page, in the order
// they are presented. The quick-actions hero row is page chrome and is not
// configurable.
typedef NS_ENUM(NSUInteger, VLCLibraryHomeSectionType) {
    VLCLibraryHomeSectionRecentlyWatched,
    VLCLibraryHomeSectionRecentlyListened,
    VLCLibraryHomeSectionRecentlyAddedVideos,
    VLCLibraryHomeSectionRecentlyAddedMusic,
    VLCLibraryHomeSectionBrowse,
    VLCLibraryHomeSectionVideoLibrary,
};

// NSUserDefaults key holding the array of enabled section identifiers.
extern NSString * const VLCLibraryHomeSectionsKey;
// Posted after the enabled section set is changed through this class.
extern NSNotificationName const VLCLibraryHomeSectionsDidChangeNotification;

@interface VLCLibraryHomeSection : NSObject

// All known sections, wrapped as NSNumber, in presentation order.
@property (class, readonly, copy) NSArray<NSNumber *> *allSections;

+ (NSString *)identifierForSection:(VLCLibraryHomeSectionType)section;
+ (NSString *)displayNameForSection:(VLCLibraryHomeSectionType)section;

+ (BOOL)isSectionEnabled:(VLCLibraryHomeSectionType)section;
+ (void)setSection:(VLCLibraryHomeSectionType)section enabled:(BOOL)enabled;

// Resets the stored selection to the default set (everything except
// "Recently watched").
+ (void)restoreDefaultSections;

@end

NS_ASSUME_NONNULL_END
