/*****************************************************************************
 * VLCTorrentSearchProvider.m: MacOS X interface module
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

#import "VLCTorrentSearchProvider.h"

#import "VLCBTSearchResult.h"
#import "VLCTorrentSearchProviders.h"

NSString * const VLCTorrentSearchProviderResultsUpdated = @"VLCTorrentSearchProviderResultsUpdated";

static NSString * const kUserAgent =
    @"Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 "
    @"(KHTML, like Gecko) Version/17.0 Safari/605.1.15";

static NSArray<NSString *> *defaultTrackers()
{
    return @[
        @"udp://tracker.opentrackr.org:1337/announce",
        @"udp://open.tracker.cl:1337/announce",
        @"udp://tracker.openbittorrent.com:6969/announce",
        @"udp://tracker.torrent.eu.org:451/announce",
        @"udp://exodus.desync.com:6969/announce",
        @"udp://open.stealth.si:80/announce",
    ];
}

@implementation VLCTorrentSearchProvider
{
    NSUInteger _generation;
}

- (instancetype)initWithDisplayTitle:(NSString *)displayTitle
                          identifier:(NSString *)identifier
                        displayImage:(NSImage *)displayImage
{
    self = [super init];
    if (self) {
        _displayTitle = [displayTitle copy];
        _identifier = [identifier copy];
        _displayImage = displayImage;
        _results = @[];
        _searching = NO;
    }
    return self;
}

+ (NSArray<VLCTorrentSearchProvider *> *)defaultProviders
{
    return @[
        [[VLCTorrentSearchTPBProvider alloc] init],
        [[VLCTorrentSearch1337xProvider alloc] init],
        [[VLCTorrentSearchYTSProvider alloc] init],
        [[VLCTorrentSearchNyaaProvider alloc] init],
        [[VLCTorrentSearchLimeProvider alloc] init],
    ];
}

#pragma mark - Search driving

- (void)postUpdate
{
    [NSNotificationCenter.defaultCenter postNotificationName:VLCTorrentSearchProviderResultsUpdated
                                                      object:self];
}

- (void)searchForString:(NSString *)string
{
    if (string.length == 0) {
        [self clearSearch];
        return;
    }

    const NSUInteger generation = ++_generation;
    _searching = YES;
    _lastError = nil;
    [self postUpdate];

    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSError *error = nil;
        NSArray<VLCBTSearchResult *> *results = [self fetchResultsForQuery:string error:&error];
        dispatch_async(dispatch_get_main_queue(), ^{
            if (generation != self->_generation) {
                return;
            }
            self->_results = results ?: @[];
            self->_lastError = error;
            self->_searching = NO;
            [self postUpdate];
        });
    });
}

- (void)clearSearch
{
    ++_generation;
    _results = @[];
    _searching = NO;
    _lastError = nil;
    [self postUpdate];
}

- (NSArray<VLCBTSearchResult *> *)fetchResultsForQuery:(NSString *)query
                                                 error:(NSError **)error
{
    return @[];
}

#pragma mark - HTTP helpers

+ (NSURLSession *)sharedSession
{
    static NSURLSession *session;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        NSURLSessionConfiguration *config = NSURLSessionConfiguration.defaultSessionConfiguration;
        config.timeoutIntervalForRequest = 12.0;
        config.timeoutIntervalForResource = 20.0;
        config.HTTPAdditionalHeaders = @{ @"User-Agent" : kUserAgent,
                                          @"Accept-Language" : @"en-US,en;q=0.9" };
        session = [NSURLSession sessionWithConfiguration:config];
    });
    return session;
}

- (nullable NSData *)fetchDataForURL:(NSURL *)url error:(NSError **)error
{
    __block NSData *data = nil;
    __block NSError *fetchError = nil;
    dispatch_semaphore_t semaphore = dispatch_semaphore_create(0);

    NSURLSessionDataTask *task =
        [[VLCTorrentSearchProvider sharedSession] dataTaskWithURL:url
                                                completionHandler:^(NSData *d, NSURLResponse *response, NSError *e) {
        data = d;
        fetchError = e;
        if (e == nil && [response isKindOfClass:NSHTTPURLResponse.class]) {
            const NSInteger status = ((NSHTTPURLResponse *)response).statusCode;
            if (status < 200 || status >= 300) {
                fetchError = [NSError errorWithDomain:@"VLCTorrentSearch"
                                                 code:status
                                             userInfo:@{NSLocalizedDescriptionKey:
                                                 [NSString stringWithFormat:@"HTTP %ld", (long)status]}];
            }
        }
        dispatch_semaphore_signal(semaphore);
    }];
    [task resume];
    dispatch_semaphore_wait(semaphore, DISPATCH_TIME_FOREVER);

    if (fetchError != nil && error != NULL) {
        *error = fetchError;
    }
    return data;
}

- (nullable NSString *)fetchStringForURL:(NSURL *)url error:(NSError **)error
{
    NSData *data = [self fetchDataForURL:url error:error];
    if (data == nil) {
        return nil;
    }
    NSString *string = [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
    if (string == nil) {
        string = [[NSString alloc] initWithData:data encoding:NSISOLatin1StringEncoding];
    }
    return string;
}

#pragma mark - Parsing helpers

+ (nullable NSRegularExpression *)regularExpressionForPattern:(NSString *)pattern
{
    NSError *error = nil;
    NSRegularExpression *regex =
        [NSRegularExpression regularExpressionWithPattern:pattern
                                                  options:NSRegularExpressionCaseInsensitive |
                                                          NSRegularExpressionDotMatchesLineSeparators
                                                    error:&error];
    if (error != nil) {
        NSLog(@"BT Search: invalid pattern %@: %@", pattern, error.localizedDescription);
        return nil;
    }
    return regex;
}

+ (nullable NSString *)firstMatchForPattern:(NSString *)pattern
                                   inString:(NSString *)string
                                      group:(NSUInteger)group
{
    if (string.length == 0) {
        return nil;
    }
    NSRegularExpression *regex = [self regularExpressionForPattern:pattern];
    NSTextCheckingResult *match =
        [regex firstMatchInString:string options:0 range:NSMakeRange(0, string.length)];
    if (match == nil || group >= match.numberOfRanges) {
        return nil;
    }
    const NSRange range = [match rangeAtIndex:group];
    if (range.location == NSNotFound) {
        return nil;
    }
    return [string substringWithRange:range];
}

+ (NSArray<NSString *> *)allMatchesForPattern:(NSString *)pattern
                                     inString:(NSString *)string
                                        group:(NSUInteger)group
{
    if (string.length == 0) {
        return @[];
    }
    NSRegularExpression *regex = [self regularExpressionForPattern:pattern];
    NSArray<NSTextCheckingResult *> *matches =
        [regex matchesInString:string options:0 range:NSMakeRange(0, string.length)];
    NSMutableArray<NSString *> *results = [NSMutableArray arrayWithCapacity:matches.count];
    for (NSTextCheckingResult *match in matches) {
        if (group >= match.numberOfRanges) {
            continue;
        }
        const NSRange range = [match rangeAtIndex:group];
        if (range.location == NSNotFound) {
            continue;
        }
        [results addObject:[string substringWithRange:range]];
    }
    return results.copy;
}

+ (int64_t)bytesFromSizeString:(NSString *)sizeString
{
    if (sizeString.length == 0) {
        return 0;
    }
    NSString *cleaned = [sizeString stringByReplacingOccurrencesOfString:@"," withString:@""];
    cleaned = [cleaned stringByReplacingOccurrencesOfString:@" " withString:@""];
    NSString *number = [self firstMatchForPattern:@"([0-9]+(?:\\.[0-9]+)?)" inString:cleaned group:1];
    NSString *unit = [self firstMatchForPattern:@"([a-zA-Z]+)" inString:cleaned group:1];
    if (number == nil) {
        return 0;
    }
    const double value = number.doubleValue;
    double multiplier = 1.0;
    const NSString *u = unit.uppercaseString ?: @"";
    if ([u hasPrefix:@"TB"] || [u hasPrefix:@"TIB"]) {
        multiplier = 1024.0 * 1024.0 * 1024.0 * 1024.0;
    } else if ([u hasPrefix:@"GB"] || [u hasPrefix:@"GIB"]) {
        multiplier = 1024.0 * 1024.0 * 1024.0;
    } else if ([u hasPrefix:@"MB"] || [u hasPrefix:@"MIB"]) {
        multiplier = 1024.0 * 1024.0;
    } else if ([u hasPrefix:@"KB"] || [u hasPrefix:@"KIB"]) {
        multiplier = 1024.0;
    }
    return (int64_t)(value * multiplier);
}

+ (NSString *)magnetURIWithInfoHash:(NSString *)infoHash name:(NSString *)name
{
    NSMutableString *magnet = [NSMutableString stringWithFormat:@"magnet:?xt=urn:btih:%@",
                               infoHash.lowercaseString];
    if (name.length > 0) {
        [magnet appendFormat:@"&dn=%@", [self stringByEncodingQuery:name]];
    }
    for (NSString *tracker in defaultTrackers()) {
        [magnet appendFormat:@"&tr=%@", [self stringByEncodingQuery:tracker]];
    }
    return magnet.copy;
}

+ (NSString *)stringByStrippingHTML:(NSString *)html
{
    if (html.length == 0) {
        return @"";
    }
    NSRegularExpression *tags = [self regularExpressionForPattern:@"<[^>]+>"];
    NSString *stripped =
        [tags stringByReplacingMatchesInString:html options:0
                                         range:NSMakeRange(0, html.length)
                                  withTemplate:@""];
    NSDictionary<NSString *, NSString *> *entities = @{
        @"&amp;" : @"&", @"&lt;" : @"<", @"&gt;" : @">",
        @"&quot;" : @"\"", @"&#39;" : @"'", @"&apos;" : @"'",
        @"&nbsp;" : @" ", @"&#x27;" : @"'", @"&#x2F;" : @"/",
    };
    for (NSString *entity in entities) {
        stripped = [stripped stringByReplacingOccurrencesOfString:entity withString:entities[entity]];
    }
    // Decode remaining numeric entities (decimal and hex).
    NSRegularExpression *numeric = [self regularExpressionForPattern:@"&#(x?)([0-9a-fA-F]+);"];
    NSArray<NSTextCheckingResult *> *matches =
        [numeric matchesInString:stripped options:0 range:NSMakeRange(0, stripped.length)];
    for (NSTextCheckingResult *match in matches.reverseObjectEnumerator) {
        const BOOL hex = [match rangeAtIndex:1].length > 0;
        NSString *digits = [stripped substringWithRange:[match rangeAtIndex:2]];
        unsigned int code = 0;
        [[NSScanner scannerWithString:digits] scanHexInt:&code];
        if (!hex) {
            code = (unsigned int)digits.integerValue;
        }
        if (code > 0 && code <= 0x10FFFF) {
            NSString *replacement = [[NSString alloc] initWithBytes:&code
                                                             length:sizeof(code)
                                                           encoding:NSUTF32LittleEndianStringEncoding];
            if (replacement != nil) {
                stripped = [stripped stringByReplacingCharactersInRange:match.range withString:replacement];
            }
        }
    }
    return [stripped stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
}

+ (NSString *)stringByEncodingQuery:(NSString *)query
{
    NSCharacterSet *allowed = [NSCharacterSet characterSetWithCharactersInString:
        @"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~"];
    return [query stringByAddingPercentEncodingWithAllowedCharacters:allowed] ?: query;
}

@end
