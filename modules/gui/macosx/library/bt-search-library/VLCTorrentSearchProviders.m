/*****************************************************************************
 * VLCTorrentSearchProviders.m: MacOS X interface module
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

#import "VLCTorrentSearchProviders.h"

#import "VLCBTSearchResult.h"
#import "extensions/NSString+Helpers.h"

static NSImage *providerImage(NSString *symbolName, NSString *fallbackName)
{
    if (@available(macOS 11.0, *)) {
        NSImage *image = [NSImage imageWithSystemSymbolName:symbolName
                                 accessibilityDescription:symbolName];
        if (image != nil) {
            return image;
        }
    }
    NSImage *fallback = [NSImage imageNamed:fallbackName];
    fallback.template = YES;
    return fallback;
}

static NSInteger integerValue(id value)
{
    if ([value isKindOfClass:NSNumber.class]) {
        return ((NSNumber *)value).integerValue;
    }
    if ([value isKindOfClass:NSString.class]) {
        return ((NSString *)value).integerValue;
    }
    return -1;
}

static int64_t int64Value(id value)
{
    if ([value isKindOfClass:NSNumber.class]) {
        return ((NSNumber *)value).longLongValue;
    }
    if ([value isKindOfClass:NSString.class]) {
        return ((NSString *)value).longLongValue;
    }
    return 0;
}

static VLCBTSearchResult *makeResult(NSString *name, NSString *magnet, NSString *hash,
                                     NSString *source, int64_t size, NSInteger seeds,
                                     NSInteger leechers, NSString *category)
{
    VLCBTSearchResult *result = [[VLCBTSearchResult alloc] init];
    result.name = name ?: @"";
    result.magnetURI = magnet ?: @"";
    result.infoHash = hash.lowercaseString;
    result.sourceTitle = source;
    result.sizeBytes = size;
    result.seeds = seeds;
    result.leechers = leechers;
    result.category = category;
    return result;
}

#pragma mark - The Pirate Bay (apibay JSON)

@implementation VLCTorrentSearchTPBProvider

- (instancetype)init
{
    return [super initWithDisplayTitle:_NS("The Pirate Bay")
                            identifier:@"apibay"
                          displayImage:providerImage(@"globe", NSImageNameNetwork)];
}

- (NSArray<VLCBTSearchResult *> *)fetchResultsForQuery:(NSString *)query error:(NSError **)error
{
    NSString *urlString = [NSString stringWithFormat:@"https://apibay.org/q.php?q=%@&cat=0",
                           [VLCTorrentSearchProvider stringByEncodingQuery:query]];
    NSURL *url = [NSURL URLWithString:urlString];
    NSData *data = [self fetchDataForURL:url error:error];
    if (data == nil) {
        return @[];
    }
    id json = [NSJSONSerialization JSONObjectWithData:data options:0 error:error];
    if (![json isKindOfClass:NSArray.class]) {
        return @[];
    }
    NSMutableArray<VLCBTSearchResult *> *results = [NSMutableArray array];
    for (id entry in (NSArray *)json) {
        if (![entry isKindOfClass:NSDictionary.class]) {
            continue;
        }
        NSDictionary *dict = entry;
        // apibay signals "no results" with a sentinel row (id 0, all-zero hash).
        if ([[dict[@"id"] description] isEqualToString:@"0"]) {
            continue;
        }
        NSString *hash = dict[@"info_hash"];
        if (![hash isKindOfClass:NSString.class] || hash.length < 32) {
            continue;
        }
        if ([hash stringByTrimmingCharactersInSet:
             [NSCharacterSet characterSetWithCharactersInString:@"0"]].length == 0) {
            continue;
        }
        NSString *name = [dict[@"name"] isKindOfClass:NSString.class] ? dict[@"name"] : hash;
        NSString *magnet = [VLCTorrentSearchProvider magnetURIWithInfoHash:hash name:name];
        [results addObject:makeResult(name, magnet, hash, self.displayTitle,
                                      int64Value(dict[@"size"]),
                                      integerValue(dict[@"seeders"]),
                                      integerValue(dict[@"leechers"]),
                                      @"General")];
    }
    return results.copy;
}

@end

#pragma mark - YTS (JSON API, movies)

@implementation VLCTorrentSearchYTSProvider

- (instancetype)init
{
    return [super initWithDisplayTitle:_NS("YTS")
                            identifier:@"yts"
                          displayImage:providerImage(@"film", NSImageNameApplicationIcon)];
}

- (NSArray<VLCBTSearchResult *> *)fetchResultsForQuery:(NSString *)query error:(NSError **)error
{
    NSString *urlString = [NSString stringWithFormat:
                           @"https://yts.mx/api/v2/list_movies.json?query_term=%@&limit=20",
                           [VLCTorrentSearchProvider stringByEncodingQuery:query]];
    NSData *data = [self fetchDataForURL:[NSURL URLWithString:urlString] error:error];
    if (data == nil) {
        return @[];
    }
    id json = [NSJSONSerialization JSONObjectWithData:data options:0 error:error];
    if (![json isKindOfClass:NSDictionary.class]) {
        return @[];
    }
    NSDictionary *dataDict = ((NSDictionary *)json)[@"data"];
    if (![dataDict isKindOfClass:NSDictionary.class]) {
        return @[];
    }
    NSArray *movies = dataDict[@"movies"];
    if (![movies isKindOfClass:NSArray.class]) {
        return @[];
    }
    NSMutableArray<VLCBTSearchResult *> *results = [NSMutableArray array];
    for (id movieEntry in movies) {
        if (![movieEntry isKindOfClass:NSDictionary.class]) {
            continue;
        }
        NSDictionary *movie = movieEntry;
        NSString *title = [movie[@"title"] isKindOfClass:NSString.class] ? movie[@"title"] : @"";
        NSInteger year = integerValue(movie[@"year"]);
        NSArray *torrents = movie[@"torrents"];
        if (![torrents isKindOfClass:NSArray.class]) {
            continue;
        }
        for (id torrentEntry in torrents) {
            if (![torrentEntry isKindOfClass:NSDictionary.class]) {
                continue;
            }
            NSDictionary *torrent = torrentEntry;
            NSString *hash = torrent[@"hash"];
            if (![hash isKindOfClass:NSString.class] || hash.length < 32) {
                continue;
            }
            NSString *quality = [torrent[@"quality"] isKindOfClass:NSString.class] ? torrent[@"quality"] : @"";
            NSString *type = [torrent[@"type"] isKindOfClass:NSString.class] ? torrent[@"type"] : @"";
            NSString *name = [NSString stringWithFormat:@"%@ (%ld) [%@] [%@]",
                              title, (long)year, quality, type];
            int64_t size = int64Value(torrent[@"size_bytes"]);
            if (size == 0) {
                size = [VLCTorrentSearchProvider bytesFromSizeString:torrent[@"size"]];
            }
            NSString *magnet = [VLCTorrentSearchProvider magnetURIWithInfoHash:hash name:name];
            [results addObject:makeResult(name, magnet, hash, self.displayTitle, size,
                                          integerValue(torrent[@"seeds"]),
                                          integerValue(torrent[@"peers"]),
                                          @"Movies")];
        }
    }
    return results.copy;
}

@end

#pragma mark - Nyaa (RSS)

@implementation VLCTorrentSearchNyaaProvider

- (instancetype)init
{
    return [super initWithDisplayTitle:_NS("Nyaa")
                            identifier:@"nyaa"
                          displayImage:providerImage(@"sparkles", NSImageNameApplicationIcon)];
}

- (NSArray<VLCBTSearchResult *> *)fetchResultsForQuery:(NSString *)query error:(NSError **)error
{
    NSString *urlString = [NSString stringWithFormat:
                           @"https://nyaa.si/?page=rss&q=%@&c=0_0&f=0",
                           [VLCTorrentSearchProvider stringByEncodingQuery:query]];
    NSString *rss = [self fetchStringForURL:[NSURL URLWithString:urlString] error:error];
    if (rss == nil) {
        return @[];
    }
    NSArray<NSString *> *items =
        [VLCTorrentSearchProvider allMatchesForPattern:@"<item>(.*?)</item>" inString:rss group:1];
    NSMutableArray<VLCBTSearchResult *> *results = [NSMutableArray array];
    for (NSString *item in items) {
        NSString *hash = [VLCTorrentSearchProvider firstMatchForPattern:
                          @"<(?:nyaa:)?infoHash>\\s*([0-9a-fA-F]{32,40})" inString:item group:1];
        if (hash == nil) {
            continue;
        }
        NSString *rawTitle = [VLCTorrentSearchProvider firstMatchForPattern:
                              @"<title>(.*?)</title>" inString:item group:1] ?: hash;
        NSString *title = [VLCTorrentSearchProvider stringByStrippingHTML:
                           [rawTitle stringByReplacingOccurrencesOfString:@"<![CDATA[" withString:@""]];
        title = [title stringByReplacingOccurrencesOfString:@"]]>" withString:@""];
        NSInteger seeds = integerValue([VLCTorrentSearchProvider firstMatchForPattern:
                                        @"<(?:nyaa:)?seeders>\\s*([0-9]+)" inString:item group:1]);
        NSInteger leechers = integerValue([VLCTorrentSearchProvider firstMatchForPattern:
                                           @"<(?:nyaa:)?leechers>\\s*([0-9]+)" inString:item group:1]);
        NSString *sizeString = [VLCTorrentSearchProvider firstMatchForPattern:
                                @"<(?:nyaa:)?size>\\s*([^<]+)" inString:item group:1];
        int64_t size = [VLCTorrentSearchProvider bytesFromSizeString:sizeString ?: @""];
        NSString *category = [VLCTorrentSearchProvider firstMatchForPattern:
                              @"<(?:nyaa:)?category>\\s*([^<]+)" inString:item group:1];
        NSString *magnet = [VLCTorrentSearchProvider magnetURIWithInfoHash:hash name:title];
        [results addObject:makeResult(title, magnet, hash, self.displayTitle, size,
                                      seeds, leechers, category)];
    }
    return results.copy;
}

@end

#pragma mark - 1337x (HTML scraper + detail magnet)

@implementation VLCTorrentSearch1337xProvider

- (instancetype)init
{
    return [super initWithDisplayTitle:_NS("1337x")
                            identifier:@"1337x"
                          displayImage:providerImage(@"number", NSImageNameNetwork)];
}

- (NSArray<VLCBTSearchResult *> *)fetchResultsForQuery:(NSString *)query error:(NSError **)error
{
    NSString *urlString = [NSString stringWithFormat:@"https://1337x.to/search/%@/1/",
                           [VLCTorrentSearchProvider stringByEncodingQuery:query]];
    NSString *html = [self fetchStringForURL:[NSURL URLWithString:urlString] error:error];
    if (html == nil) {
        return @[];
    }
    NSArray<NSString *> *rows =
        [VLCTorrentSearchProvider allMatchesForPattern:@"<tr>(.*?)</tr>" inString:html group:1];
    NSMutableArray<VLCBTSearchResult *> *results = [NSMutableArray array];
    NSUInteger resolved = 0;
    for (NSString *row in rows) {
        NSString *link = [VLCTorrentSearchProvider firstMatchForPattern:
                          @"href=\"(/torrent/[^\"]+)\"" inString:row group:1];
        if (link == nil) {
            continue;
        }
        NSString *name = [VLCTorrentSearchProvider stringByStrippingHTML:
                          [VLCTorrentSearchProvider firstMatchForPattern:
                           @"href=\"/torrent/[^\"]+\">([^<]+)</a>" inString:row group:1] ?: @""];
        NSInteger seeds = integerValue([VLCTorrentSearchProvider firstMatchForPattern:
                                        @"coll-2 seeds\">([0-9]+)" inString:row group:1]);
        NSInteger leechers = integerValue([VLCTorrentSearchProvider firstMatchForPattern:
                                           @"coll-3 leeches\">([0-9]+)" inString:row group:1]);
        NSString *sizeString = [VLCTorrentSearchProvider firstMatchForPattern:
                                @"coll-4 size[^>]*>([^<]+)" inString:row group:1];
        int64_t size = [VLCTorrentSearchProvider bytesFromSizeString:sizeString ?: @""];

        if (resolved >= 12) {
            break; // bound the number of detail-page fetches
        }
        NSString *detailURL = [NSString stringWithFormat:@"https://1337x.to%@", link];
        NSError *detailError = nil;
        NSString *detail = [self fetchStringForURL:[NSURL URLWithString:detailURL] error:&detailError];
        NSString *magnet = [VLCTorrentSearchProvider firstMatchForPattern:
                            @"href=\"(magnet:\\?xt=urn:btih:[^\"]+)\"" inString:detail ?: @"" group:1];
        if (magnet == nil) {
            continue;
        }
        magnet = [magnet stringByReplacingOccurrencesOfString:@"&amp;" withString:@"&"];
        NSString *hash = [VLCTorrentSearchProvider firstMatchForPattern:
                          @"btih:([0-9a-zA-Z]{32,40})" inString:magnet group:1];
        [results addObject:makeResult(name, magnet, hash, self.displayTitle, size,
                                      seeds, leechers, @"General")];
        resolved++;
    }
    return results.copy;
}

@end

#pragma mark - LimeTorrents (HTML scraper)

@implementation VLCTorrentSearchLimeProvider

- (instancetype)init
{
    return [super initWithDisplayTitle:_NS("LimeTorrents")
                            identifier:@"limetorrents"
                          displayImage:providerImage(@"leaf", NSImageNameNetwork)];
}

- (NSArray<VLCBTSearchResult *> *)fetchResultsForQuery:(NSString *)query error:(NSError **)error
{
    NSString *urlString = [NSString stringWithFormat:@"https://www.limetorrents.lol/search/all/%@/",
                           [VLCTorrentSearchProvider stringByEncodingQuery:query]];
    NSString *html = [self fetchStringForURL:[NSURL URLWithString:urlString] error:error];
    if (html == nil) {
        return @[];
    }
    NSArray<NSString *> *rows =
        [VLCTorrentSearchProvider allMatchesForPattern:@"<tr>(.*?)</tr>" inString:html group:1];
    NSMutableArray<VLCBTSearchResult *> *results = [NSMutableArray array];
    for (NSString *row in rows) {
        NSString *hash = [VLCTorrentSearchProvider firstMatchForPattern:
                          @"itorrents\\.org/torrent/([0-9a-fA-F]{40})\\.torrent" inString:row group:1];
        if (hash == nil) {
            continue;
        }
        NSString *name = [VLCTorrentSearchProvider stringByStrippingHTML:
                          [VLCTorrentSearchProvider firstMatchForPattern:
                           @"tt-name\"[^>]*>.*?<a[^>]*>(.*?)</a>" inString:row group:1] ?: @""];
        if (name.length == 0) {
            name = [VLCTorrentSearchProvider stringByStrippingHTML:
                    [VLCTorrentSearchProvider firstMatchForPattern:
                     @"href=\"/[^\"]*-torrent-[0-9]+\\.html\">([^<]+)</a>" inString:row group:1] ?: hash];
        }
        NSInteger seeds = integerValue([VLCTorrentSearchProvider firstMatchForPattern:
                                        @"tdseed\">([0-9]+)" inString:row group:1]);
        NSInteger leechers = integerValue([VLCTorrentSearchProvider firstMatchForPattern:
                                           @"tdleech\">([0-9]+)" inString:row group:1]);
        NSString *sizeString = [VLCTorrentSearchProvider firstMatchForPattern:
                                @"tdnormal\">([0-9.,]+ ?[a-zA-Z]+)" inString:row group:1];
        int64_t size = [VLCTorrentSearchProvider bytesFromSizeString:sizeString ?: @""];
        NSString *magnet = [VLCTorrentSearchProvider magnetURIWithInfoHash:hash name:name];
        [results addObject:makeResult(name, magnet, hash, self.displayTitle, size,
                                      seeds, leechers, @"General")];
    }
    return results.copy;
}

@end
