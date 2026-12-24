/*****************************************************************************
 * VLCBTSearchResult.m: MacOS X interface module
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

#import "VLCBTSearchResult.h"

@implementation VLCBTSearchResult

- (instancetype)init
{
    self = [super init];
    if (self) {
        _name = @"";
        _magnetURI = @"";
        _sourceTitle = @"";
        _sizeBytes = 0;
        _seeds = -1;
        _leechers = -1;
    }
    return self;
}

- (NSString *)displaySize
{
    if (self.sizeBytes <= 0) {
        return @"—";
    }
    static NSString * const units[] = { @"B", @"KB", @"MB", @"GB", @"TB" };
    double value = (double)self.sizeBytes;
    NSUInteger unit = 0;
    while (value >= 1024.0 && unit < 4) {
        value /= 1024.0;
        unit++;
    }
    if (unit == 0) {
        return [NSString stringWithFormat:@"%.0f %@", value, units[unit]];
    }
    return [NSString stringWithFormat:@"%.1f %@", value, units[unit]];
}

- (NSString *)displaySeeds
{
    return self.seeds >= 0 ? [NSString stringWithFormat:@"%ld", (long)self.seeds] : @"—";
}

- (NSString *)displayLeechers
{
    return self.leechers >= 0 ? [NSString stringWithFormat:@"%ld", (long)self.leechers] : @"—";
}

@end
