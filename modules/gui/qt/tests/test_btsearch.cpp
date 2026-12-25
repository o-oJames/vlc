/*****************************************************************************
 * Copyright (C) 2026 VLC authors and VideoLAN
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation; either version 2.1 of the License, or
 * ( at your option ) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "../util/torrent.hpp"
#include "../btsearch/btsearchprovider.hpp"
#include "../btsearch/btsearchproviders.hpp"
#include "../btsearch/btsearchmodel.hpp"

#include <QtTest>
#include <QCoreApplication>

class TestBTSearch : public QObject
{
    Q_OBJECT
private slots:
    void testIsTorrentMRL();
    void testParseMap();
    void testBytesFromSize();
    void testStripHTML();
    void testMagnetURI();
    void testEncodeQuery();
    void testRegexHelpers();
    void testTPBParse();
    void testYTSAParse();
    void testNyaaParse();
    void testLimeParse();
    void testModelDedupSort();
};

using namespace vlc::qt;

void TestBTSearch::testIsTorrentMRL()
{
    QVERIFY( torrent::isTorrentMRL( "magnet:?xt=urn:btih:abc" ) );
    QVERIFY( torrent::isTorrentMRL( "torrent:///path/file.torrent?file=0" ) );
    QVERIFY( torrent::isTorrentMRL( "/path/to/file.torrent" ) );
    QVERIFY( torrent::isTorrentMRL( "file:///path/to/file.torrent" ) );
    QVERIFY( !torrent::isTorrentMRL( "http://example.com/video.mp4" ) );
    QVERIFY( !torrent::isTorrentMRL( "" ) );
}

void TestBTSearch::testParseMap()
{
    const auto ranges = torrent::parseMap( "10;0-2,5" );
    QCOMPARE( ranges.size(), 2 );
    QCOMPARE( ranges[0].first, 0.0 );
    QCOMPARE( ranges[0].second, 0.3 );
    QCOMPARE( ranges[1].first, 0.5 );
    QCOMPARE( ranges[1].second, 0.6 );

    QVERIFY( torrent::parseMap( "" ).isEmpty() );
    QVERIFY( torrent::parseMap( "0;0-1" ).isEmpty() );
    QVERIFY( torrent::parseMap( "garbage" ).isEmpty() );
    QCOMPARE( torrent::parseMap( "4;0-3" ).size(), 1 );
}

void TestBTSearch::testBytesFromSize()
{
    QCOMPARE( BTSearchProvider::bytesFromSizeString( "1.4 GB" ), qint64( 1.4 * 1024 * 1024 * 1024 ) );
    QCOMPARE( BTSearchProvider::bytesFromSizeString( "1,024 MB" ), qint64( 1024 * 1024 * 1024 ) );
    QCOMPARE( BTSearchProvider::bytesFromSizeString( "2.1 GiB" ), qint64( 2.1 * 1024 * 1024 * 1024 ) );
    QCOMPARE( BTSearchProvider::bytesFromSizeString( "700 MB" ), qint64( 700 * 1024 * 1024 ) );
    QCOMPARE( BTSearchProvider::bytesFromSizeString( "" ), 0 );
}

void TestBTSearch::testStripHTML()
{
    QCOMPARE( BTSearchProvider::stripHTML( "<b>Hello</b> &amp; welcome" ), QString( "Hello & welcome" ) );
    QCOMPARE( BTSearchProvider::stripHTML( "A&lt;B&gt;C" ), QString( "A<B>C" ) );
    QCOMPARE( BTSearchProvider::stripHTML( "&#65;&#x42;" ), QString( "AB" ) );
    QCOMPARE( BTSearchProvider::stripHTML( "" ), QString() );
}

void TestBTSearch::testMagnetURI()
{
    const QString magnet = BTSearchProvider::magnetURI( "ABCDEF", "My Name" );
    QVERIFY( magnet.startsWith( "magnet:?xt=urn:btih:abcdef" ) );
    QVERIFY( magnet.contains( "&dn=My%20Name" ) );
    QVERIFY( magnet.contains( "&tr=" ) );
}

void TestBTSearch::testEncodeQuery()
{
    QCOMPARE( BTSearchProvider::encodeQuery( "a b&c" ), QString( "a%20b%26c" ) );
    QCOMPARE( BTSearchProvider::encodeQuery( "keep-._~" ), QString( "keep-._~" ) );
}

void TestBTSearch::testRegexHelpers()
{
    QCOMPARE( BTSearchProvider::firstMatch( "foo([0-9]+)", "foo123 bar" ), QString( "123" ) );
    QVERIFY( BTSearchProvider::firstMatch( "foo([0-9]+)", "nothing" ).isEmpty() );
    const auto all = BTSearchProvider::allMatches( "<i>(.*?)</i>", "<i>a</i><i>b</i>" );
    QCOMPARE( all.size(), 2 );
    QCOMPARE( all[0], QString( "a" ) );
    QCOMPARE( all[1], QString( "b" ) );
}

void TestBTSearch::testTPBParse()
{
    const QByteArray data = R"([
        {"id":"1","name":"Test Movie","info_hash":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","size":"1073741824","seeders":"10","leechers":"5"},
        {"id":"0","name":"no results","info_hash":"0000000000000000000000000000000000000000"}
    ])";
    BTSearchTPBProvider provider;
    const auto results = provider.parseResponse( data );
    QCOMPARE( results.size(), 1 );
    QCOMPARE( results[0].name, QString( "Test Movie" ) );
    QCOMPARE( results[0].sizeBytes, qint64( 1073741824 ) );
    QCOMPARE( results[0].seeds, 10 );
    QCOMPARE( results[0].leechers, 5 );
    QVERIFY( results[0].magnetURI.startsWith( "magnet:?xt=urn:btih:aaaa" ) );
}

void TestBTSearch::testYTSAParse()
{
    const QByteArray data = R"({"data":{"movies":[
        {"title":"Movie","year":2020,"torrents":[
            {"hash":"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb","quality":"1080p","type":"web","size_bytes":2147483648,"seeds":20,"peers":3}
        ]}
    ]}})";
    BTSearchYTSProvider provider;
    const auto results = provider.parseResponse( data );
    QCOMPARE( results.size(), 1 );
    QCOMPARE( results[0].name, QString( "Movie (2020) [1080p] [web]" ) );
    QCOMPARE( results[0].sizeBytes, qint64( 2147483648 ) );
    QCOMPARE( results[0].seeds, 20 );
    QCOMPARE( results[0].leechers, 3 );
}

void TestBTSearch::testNyaaParse()
{
    const QByteArray data = R"(<rss><channel><item>
        <title><![CDATA[Anime Ep 1]]></title>
        <nyaa:infoHash>cccccccccccccccccccccccccccccccccccccccc</nyaa:infoHash>
        <nyaa:seeders>15</nyaa:seeders>
        <nyaa:leechers>2</nyaa:leechers>
        <nyaa:size>1.4 GB</nyaa:size>
        <nyaa:category>Anime</nyaa:category>
    </item></channel></rss>)";
    BTSearchNyaaProvider provider;
    const auto results = provider.parseResponse( data );
    QCOMPARE( results.size(), 1 );
    QCOMPARE( results[0].name, QString( "Anime Ep 1" ) );
    QCOMPARE( results[0].seeds, 15 );
    QCOMPARE( results[0].leechers, 2 );
    QCOMPARE( results[0].category, QString( "Anime" ) );
    QCOMPARE( results[0].sizeBytes, qint64( 1.4 * 1024 * 1024 * 1024 ) );
}

void TestBTSearch::testLimeParse()
{
    const QByteArray data = R"(<table><tr>
        <td class="tt-name"><a href="/x-torrent-123.html">My Torrent</a></td>
        <td>https://itorrents.org/torrent/dddddddddddddddddddddddddddddddddddddddd.torrent</td>
        <td class="tdseed">8</td>
        <td class="tdleech">1</td>
        <td class="tdnormal">700 MB</td>
    </tr></table>)";
    BTSearchLimeProvider provider;
    const auto results = provider.parseResponse( data );
    QCOMPARE( results.size(), 1 );
    QCOMPARE( results[0].name, QString( "My Torrent" ) );
    QCOMPARE( results[0].seeds, 8 );
    QCOMPARE( results[0].leechers, 1 );
    QCOMPARE( results[0].sizeBytes, qint64( 700 * 1024 * 1024 ) );
}

void TestBTSearch::testModelDedupSort()
{
    BTSearchModel model;

    BTSearchResult a;
    a.name = "Alpha"; a.infoHash = "hash1"; a.magnetURI = "magnet:?xt=urn:btih:hash1";
    a.seeds = 5; a.sourceTitle = "apibay";
    BTSearchResult b;
    b.name = "Alpha (dup)"; b.infoHash = "hash1"; b.magnetURI = "magnet:?xt=urn:btih:hash1";
    b.seeds = 50; b.sourceTitle = "yts";
    BTSearchResult c;
    c.name = "Beta"; c.infoHash = "hash2"; c.magnetURI = "magnet:?xt=urn:btih:hash2";
    c.seeds = 20; c.sourceTitle = "apibay";

    model.m_providerResults["apibay"] = { a, c };
    model.m_providerResults["yts"] = { b };
    model.rebuild();

    /* hash1 de-duplicated keeping the higher-seed hit (50), then hash2 (20). */
    QCOMPARE( model.rowCount(), 2 );
    QCOMPARE( model.data( model.index( 0, 0 ), BTSearchModel::SeedsValueRole ).toInt(), 50 );
    QCOMPARE( model.data( model.index( 0, 0 ), BTSearchModel::NameRole ).toString(), QString( "Alpha (dup)" ) );
    QCOMPARE( model.data( model.index( 1, 0 ), BTSearchModel::SeedsValueRole ).toInt(), 20 );
}

QTEST_MAIN( TestBTSearch )
#include "test_btsearch.moc"
