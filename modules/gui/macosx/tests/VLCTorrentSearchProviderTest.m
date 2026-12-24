/****************************************************************************
 * VLCTorrentSearchProviderTest.m: BT Search provider parsing tests
 ****************************************************************************
 * Copyright (C) 2026 VLC authors and VideoLAN
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation; either version 2 of the License, or (at your
 * option) any later version.
 *****************************************************************************/

#import <XCTest/XCTest.h>

#import "library/bt-search-library/VLCBTSearchResult.h"
#import "library/bt-search-library/VLCTorrentSearchProvider.h"
#import "library/bt-search-library/VLCTorrentSearchProviders.h"

#pragma mark - Fixture-backed providers (no network)

@interface VLCTorrentSearchTPBFixture : VLCTorrentSearchTPBProvider
- (instancetype)init;
@end
@implementation VLCTorrentSearchTPBFixture
- (instancetype)init { return [super init]; }
- (NSData *)fetchDataForURL:(NSURL *)url error:(NSError **)error
{
    NSString *json =
        @"[{\"id\":\"1\",\"name\":\"Ubuntu 24.04\",\"info_hash\":\"0123456789abcdef0123456789abcdef01234567\",\"leechers\":\"5\",\"seeders\":\"42\",\"size\":\"1610612736\"},"
         "{\"id\":\"2\",\"name\":\"Debian 12\",\"info_hash\":\"fedcba9876543210fedcba9876543210fedcba98\",\"leechers\":\"2\",\"seeders\":\"10\",\"size\":\"734003200\"},"
         "{\"id\":\"0\",\"name\":\"No results returned\",\"info_hash\":\"0000000000000000000000000000000000000000\",\"seeders\":\"0\",\"leechers\":\"0\",\"size\":\"0\"}]";
    return [json dataUsingEncoding:NSUTF8StringEncoding];
}
@end

@interface VLCTorrentSearchYTSFixture : VLCTorrentSearchYTSProvider
- (instancetype)init;
@end
@implementation VLCTorrentSearchYTSFixture
- (instancetype)init { return [super init]; }
- (NSData *)fetchDataForURL:(NSURL *)url error:(NSError **)error
{
    NSString *json =
        @"{\"status\":\"ok\",\"data\":{\"movie_count\":1,\"movies\":[{\"title\":\"Big Buck Bunny\",\"year\":2008,\"torrents\":["
         "{\"hash\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"quality\":\"1080p\",\"type\":\"bluray\",\"size_bytes\":1503238553,\"seeds\":30,\"peers\":7},"
         "{\"hash\":\"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\",\"quality\":\"720p\",\"type\":\"web\",\"size\":\"700 MB\",\"seeds\":12,\"peers\":3}]}]}}";
    return [json dataUsingEncoding:NSUTF8StringEncoding];
}
@end

@interface VLCTorrentSearchNyaaFixture : VLCTorrentSearchNyaaProvider
- (instancetype)init;
@end
@implementation VLCTorrentSearchNyaaFixture
- (instancetype)init { return [super init]; }
- (NSString *)fetchStringForURL:(NSURL *)url error:(NSError **)error
{
    return @"<rss><channel>"
            "<item><title><![CDATA[Some Anime - 01 [1080p]]]></title><nyaa:infoHash>cccccccccccccccccccccccccccccccccccccccc</nyaa:infoHash><nyaa:seeders>15</nyaa:seeders><nyaa:leechers>4</nyaa:leechers><nyaa:size>1.4 GiB</nyaa:size></item>"
            "<item><title>Other Show - 02</title><nyaa:infoHash>dddddddddddddddddddddddddddddddddddddddd</nyaa:infoHash><nyaa:seeders>8</nyaa:seeders><nyaa:leechers>1</nyaa:leechers><nyaa:size>500 MiB</nyaa:size></item>"
            "</channel></rss>";
}
@end

@interface VLCTorrentSearchLimeFixture : VLCTorrentSearchLimeProvider
- (instancetype)init;
@end
@implementation VLCTorrentSearchLimeFixture
- (instancetype)init { return [super init]; }
- (NSString *)fetchStringForURL:(NSURL *)url error:(NSError **)error
{
    return @"<table>"
            "<tr><td class=\"tdleft\"><div class=\"tt-name\"><a href=\"/some-torrent-123.html\">Movie A 2020</a></div></td><td class=\"tdnormal\">1.5 GB</td><td class=\"tdseed\">20</td><td class=\"tdleech\">6</td><td><a href=\"http://itorrents.org/torrent/eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee.torrent\">dl</a></td></tr>"
            "<tr><td class=\"tdleft\"><div class=\"tt-name\"><a href=\"/other-torrent-456.html\">Movie B 2021</a></div></td><td class=\"tdnormal\">700 MB</td><td class=\"tdseed\">9</td><td class=\"tdleech\">2</td><td><a href=\"http://itorrents.org/torrent/ffffffffffffffffffffffffffffffffffffffff.torrent\">dl</a></td></tr>"
            "</table>";
}
@end

@interface VLCTorrentSearch1337xFixture : VLCTorrentSearch1337xProvider
- (instancetype)init;
@end
@implementation VLCTorrentSearch1337xFixture
- (instancetype)init { return [super init]; }
- (NSString *)fetchStringForURL:(NSURL *)url error:(NSError **)error
{
    if ([url.absoluteString containsString:@"/search/"]) {
        return @"<table><tbody>"
                "<tr><td class=\"coll-1 name\"><a href=\"/category/1/\"><i class=\"flaticon\"></i></a><a href=\"/torrent/111/Ubuntu-24-04/\">Ubuntu 24.04</a></td><td class=\"coll-2 seeds\">50</td><td class=\"coll-3 leeches\">8</td><td class=\"coll-date\">Dec. 1st</td><td class=\"coll-4 size mob-vip\">1.4 GB<span class=\"seeds\">x</span></td></tr>"
                "<tr><td class=\"coll-1 name\"><a href=\"/category/2/\"><i class=\"flaticon\"></i></a><a href=\"/torrent/222/Debian-12/\">Debian 12</a></td><td class=\"coll-2 seeds\">20</td><td class=\"coll-3 leeches\">3</td><td class=\"coll-date\">Dec. 2nd</td><td class=\"coll-4 size mob-vip\">700 MB<span class=\"seeds\">x</span></td></tr>"
                "</tbody></table>";
    }
    NSString *hash = [url.absoluteString containsString:@"111"]
        ? @"1111111111111111111111111111111111111111"
        : @"2222222222222222222222222222222222222222";
    return [NSString stringWithFormat:
            @"<div><a href=\"magnet:?xt=urn:btih:%@&amp;dn=test\">Magnet</a></div>", hash];
}
@end

#pragma mark - Tests

@interface VLCTorrentSearchProviderTest : XCTestCase
@end

@implementation VLCTorrentSearchProviderTest

- (void)testSizeParsing
{
    XCTAssertEqual([VLCTorrentSearchProvider bytesFromSizeString:@"1.4 GB"], (int64_t)(1.4 * 1024 * 1024 * 1024));
    XCTAssertEqual([VLCTorrentSearchProvider bytesFromSizeString:@"1,024 MB"], 1024LL * 1024 * 1024);
    XCTAssertEqual([VLCTorrentSearchProvider bytesFromSizeString:@"2.1 GiB"], (int64_t)(2.1 * 1024 * 1024 * 1024));
    XCTAssertEqual([VLCTorrentSearchProvider bytesFromSizeString:@"junk"], 0);
}

- (void)testMagnetBuilding
{
    NSString *magnet = [VLCTorrentSearchProvider magnetURIWithInfoHash:@"ABCDEF0123456789ABCDEF0123456789ABCDEF01"
                                                                  name:@"Hello World"];
    XCTAssertTrue([magnet hasPrefix:@"magnet:?xt=urn:btih:abcdef0123456789abcdef0123456789abcdef01"]);
    XCTAssertTrue([magnet containsString:@"&dn=Hello%20World"]);
    XCTAssertTrue([magnet containsString:@"&tr="]);
}

- (void)testHTMLStripping
{
    XCTAssertEqualObjects([VLCTorrentSearchProvider stringByStrippingHTML:@"<b>Hi</b> &amp; bye&#39;"], @"Hi & bye'");
}

- (void)testTPBParsing
{
    NSArray<VLCBTSearchResult *> *results = [[VLCTorrentSearchTPBFixture new] fetchResultsForQuery:@"ubuntu" error:NULL];
    XCTAssertEqual(results.count, 2); // sentinel row skipped
    XCTAssertEqualObjects(results[0].name, @"Ubuntu 24.04");
    XCTAssertEqual(results[0].seeds, 42);
    XCTAssertEqual(results[0].leechers, 5);
    XCTAssertEqual(results[0].sizeBytes, 1610612736LL);
    XCTAssertTrue([results[0].magnetURI hasPrefix:@"magnet:?xt=urn:btih:0123456789abcdef"]);
}

- (void)testYTSParsing
{
    NSArray<VLCBTSearchResult *> *results = [[VLCTorrentSearchYTSFixture new] fetchResultsForQuery:@"bunny" error:NULL];
    XCTAssertEqual(results.count, 2);
    XCTAssertTrue([results[0].name containsString:@"Big Buck Bunny (2008) [1080p]"]);
    XCTAssertEqual(results[0].seeds, 30);
    XCTAssertEqual(results[0].sizeBytes, 1503238553LL);
}

- (void)testNyaaParsing
{
    NSArray<VLCBTSearchResult *> *results = [[VLCTorrentSearchNyaaFixture new] fetchResultsForQuery:@"anime" error:NULL];
    XCTAssertEqual(results.count, 2);
    XCTAssertEqualObjects(results[0].name, @"Some Anime - 01 [1080p]");
    XCTAssertEqual(results[0].seeds, 15);
    XCTAssertEqual(results[0].sizeBytes, (int64_t)(1.4 * 1024 * 1024 * 1024));
}

- (void)testLimeParsing
{
    NSArray<VLCBTSearchResult *> *results = [[VLCTorrentSearchLimeFixture new] fetchResultsForQuery:@"movie" error:NULL];
    XCTAssertEqual(results.count, 2);
    XCTAssertEqualObjects(results[0].name, @"Movie A 2020");
    XCTAssertEqual(results[0].seeds, 20);
    XCTAssertEqualObjects(results[0].infoHash, @"eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee");
}

- (void)test1337xParsing
{
    NSArray<VLCBTSearchResult *> *results = [[VLCTorrentSearch1337xFixture new] fetchResultsForQuery:@"ubuntu" error:NULL];
    XCTAssertEqual(results.count, 2);
    XCTAssertEqualObjects(results[0].name, @"Ubuntu 24.04");
    XCTAssertEqual(results[0].seeds, 50);
    XCTAssertTrue([results[0].magnetURI hasPrefix:@"magnet:?xt=urn:btih:1111111111"]);
    XCTAssertFalse([results[0].magnetURI containsString:@"&amp;"]);
}

@end
