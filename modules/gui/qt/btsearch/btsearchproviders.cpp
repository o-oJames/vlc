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

#include "btsearchproviders.hpp"
#include "qt.hpp"

#include <QUrl>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QJsonValue>

namespace {

int intValue( const QJsonValue &value )
{
    if( value.isDouble() )
        return int( value.toDouble() );
    if( value.isString() )
        return value.toString().toInt();
    return -1;
}

qint64 int64Value( const QJsonValue &value )
{
    if( value.isDouble() )
        return qint64( value.toDouble() );
    if( value.isString() )
        return value.toString().toLongLong();
    return 0;
}

BTSearchResult makeResult( const QString &name, const QString &magnet, const QString &hash,
                           const QString &source, qint64 size, int seeds, int leechers,
                           const QString &category )
{
    BTSearchResult result;
    result.name = name;
    result.magnetURI = magnet;
    result.infoHash = hash.toLower();
    result.sourceTitle = source;
    result.sizeBytes = size;
    result.seeds = seeds;
    result.leechers = leechers;
    result.category = category;
    return result;
}

} // anonymous namespace

/* The Pirate Bay (apibay JSON) */

BTSearchTPBProvider::BTSearchTPBProvider()
    : BTSearchProvider( qtr( "The Pirate Bay" ), QStringLiteral( "apibay" ) )
{
}

QList<BTSearchResult> BTSearchTPBProvider::fetchResults( const QString &query, QString *error )
{
    const QUrl url( QString( "https://apibay.org/q.php?q=%1&cat=0" ).arg( encodeQuery( query ) ) );
    return parseResponse( fetchUrl( url, error ) );
}

QList<BTSearchResult> BTSearchTPBProvider::parseResponse( const QByteArray &data ) const
{
    if( data.isEmpty() )
        return {};

    const QJsonDocument doc = QJsonDocument::fromJson( data );
    if( !doc.isArray() )
        return {};

    QList<BTSearchResult> results;
    const QJsonArray array = doc.array();
    for( const QJsonValue &entry : array )
    {
        if( !entry.isObject() )
            continue;
        const QJsonObject dict = entry.toObject();
        /* apibay signals "no results" with a sentinel row (id 0, all-zero hash). */
        if( dict.value( "id" ).toString() == QLatin1String( "0" ) )
            continue;
        const QString hash = dict.value( "info_hash" ).toString();
        if( hash.size() < 32 )
            continue;
        QString trimmed = hash;
        trimmed.remove( '0' );
        if( trimmed.isEmpty() )
            continue;
        QString name = dict.value( "name" ).toString();
        if( name.isEmpty() )
            name = hash;
        const QString magnet = magnetURI( hash, name );
        results << makeResult( name, magnet, hash, displayTitle(),
                               int64Value( dict.value( "size" ) ),
                               intValue( dict.value( "seeders" ) ),
                               intValue( dict.value( "leechers" ) ),
                               QStringLiteral( "General" ) );
    }
    return results;
}

/* YTS (JSON API, movies) */

BTSearchYTSProvider::BTSearchYTSProvider()
    : BTSearchProvider( qtr( "YTS" ), QStringLiteral( "yts" ) )
{
}

QList<BTSearchResult> BTSearchYTSProvider::fetchResults( const QString &query, QString *error )
{
    const QUrl url( QString( "https://yts.mx/api/v2/list_movies.json?query_term=%1&limit=20" )
                        .arg( encodeQuery( query ) ) );
    return parseResponse( fetchUrl( url, error ) );
}

QList<BTSearchResult> BTSearchYTSProvider::parseResponse( const QByteArray &data ) const
{
    if( data.isEmpty() )
        return {};

    const QJsonDocument doc = QJsonDocument::fromJson( data );
    if( !doc.isObject() )
        return {};
    const QJsonObject dataDict = doc.object().value( "data" ).toObject();
    const QJsonArray movies = dataDict.value( "movies" ).toArray();

    QList<BTSearchResult> results;
    for( const QJsonValue &movieEntry : movies )
    {
        if( !movieEntry.isObject() )
            continue;
        const QJsonObject movie = movieEntry.toObject();
        const QString title = movie.value( "title" ).toString();
        const int year = intValue( movie.value( "year" ) );
        const QJsonArray torrents = movie.value( "torrents" ).toArray();
        for( const QJsonValue &torrentEntry : torrents )
        {
            if( !torrentEntry.isObject() )
                continue;
            const QJsonObject torrent = torrentEntry.toObject();
            const QString hash = torrent.value( "hash" ).toString();
            if( hash.size() < 32 )
                continue;
            const QString quality = torrent.value( "quality" ).toString();
            const QString type = torrent.value( "type" ).toString();
            const QString name = QString( "%1 (%2) [%3] [%4]" )
                                     .arg( title ).arg( year ).arg( quality, type );
            qint64 size = int64Value( torrent.value( "size_bytes" ) );
            if( size == 0 )
                size = bytesFromSizeString( torrent.value( "size" ).toString() );
            const QString magnet = magnetURI( hash, name );
            results << makeResult( name, magnet, hash, displayTitle(), size,
                                   intValue( torrent.value( "seeds" ) ),
                                   intValue( torrent.value( "peers" ) ),
                                   QStringLiteral( "Movies" ) );
        }
    }
    return results;
}

/* Nyaa (RSS) */

BTSearchNyaaProvider::BTSearchNyaaProvider()
    : BTSearchProvider( qtr( "Nyaa" ), QStringLiteral( "nyaa" ) )
{
}

QList<BTSearchResult> BTSearchNyaaProvider::fetchResults( const QString &query, QString *error )
{
    const QUrl url( QString( "https://nyaa.si/?page=rss&q=%1&c=0_0&f=0" ).arg( encodeQuery( query ) ) );
    return parseResponse( fetchUrl( url, error ) );
}

QList<BTSearchResult> BTSearchNyaaProvider::parseResponse( const QByteArray &data ) const
{
    const QString rss = QString::fromUtf8( data );
    if( rss.isEmpty() )
        return {};

    const QStringList items = allMatches( "<item>(.*?)</item>", rss );
    QList<BTSearchResult> results;
    for( const QString &item : items )
    {
        const QString hash = firstMatch( "<(?:nyaa:)?infoHash>\\s*([0-9a-fA-F]{32,40})", item );
        if( hash.isEmpty() )
            continue;
        QString rawTitle = firstMatch( "<title>(.*?)</title>", item );
        if( rawTitle.isEmpty() )
            rawTitle = hash;
        rawTitle.remove( "<![CDATA[" ).remove( "]]>" );
        const QString title = stripHTML( rawTitle );
        const int seeds = intValue( firstMatch( "<(?:nyaa:)?seeders>\\s*([0-9]+)", item ) );
        const int leechers = intValue( firstMatch( "<(?:nyaa:)?leechers>\\s*([0-9]+)", item ) );
        const QString sizeString = firstMatch( "<(?:nyaa:)?size>\\s*([^<]+)", item );
        const qint64 size = bytesFromSizeString( sizeString );
        const QString category = firstMatch( "<(?:nyaa:)?category>\\s*([^<]+)", item );
        const QString magnet = magnetURI( hash, title );
        results << makeResult( title, magnet, hash, displayTitle(), size, seeds, leechers, category );
    }
    return results;
}

/* 1337x (HTML scraper + detail magnet) */

BTSearch1337xProvider::BTSearch1337xProvider()
    : BTSearchProvider( qtr( "1337x" ), QStringLiteral( "1337x" ) )
{
}

QList<BTSearchResult> BTSearch1337xProvider::fetchResults( const QString &query, QString *error )
{
    const QUrl url( QString( "https://1337x.to/search/%1/1/" ).arg( encodeQuery( query ) ) );
    const QString html = fetchString( url, error );
    if( html.isEmpty() )
        return {};

    const QStringList rows = allMatches( "<tr>(.*?)</tr>", html );
    QList<BTSearchResult> results;
    int resolved = 0;
    for( const QString &row : rows )
    {
        const QString link = firstMatch( "href=\"(/torrent/[^\"]+)\"", row );
        if( link.isEmpty() )
            continue;
        const QString name = stripHTML( firstMatch( "href=\"/torrent/[^\"]+\">([^<]+)</a>", row ) );
        const int seeds = intValue( firstMatch( "coll-2 seeds\">([0-9]+)", row ) );
        const int leechers = intValue( firstMatch( "coll-3 leeches\">([0-9]+)", row ) );
        const QString sizeString = firstMatch( "coll-4 size[^>]*>([^<]+)", row );
        const qint64 size = bytesFromSizeString( sizeString );

        if( resolved >= 12 )
            break; /* bound the number of detail-page fetches */
        const QUrl detailURL( QString( "https://1337x.to%1" ).arg( link ) );
        QString detailError;
        const QString detail = fetchString( detailURL, &detailError );
        QString magnet = firstMatch( "href=\"(magnet:\\?xt=urn:btih:[^\"]+)\"", detail );
        if( magnet.isEmpty() )
            continue;
        magnet.replace( "&amp;", "&" );
        const QString hash = firstMatch( "btih:([0-9a-zA-Z]{32,40})", magnet );
        results << makeResult( name, magnet, hash, displayTitle(), size, seeds, leechers,
                               QStringLiteral( "General" ) );
        resolved++;
    }
    return results;
}

/* LimeTorrents (HTML scraper) */

BTSearchLimeProvider::BTSearchLimeProvider()
    : BTSearchProvider( qtr( "LimeTorrents" ), QStringLiteral( "limetorrents" ) )
{
}

QList<BTSearchResult> BTSearchLimeProvider::fetchResults( const QString &query, QString *error )
{
    const QUrl url( QString( "https://www.limetorrents.lol/search/all/%1/" ).arg( encodeQuery( query ) ) );
    return parseResponse( fetchUrl( url, error ) );
}

QList<BTSearchResult> BTSearchLimeProvider::parseResponse( const QByteArray &data ) const
{
    const QString html = QString::fromUtf8( data );
    if( html.isEmpty() )
        return {};

    const QStringList rows = allMatches( "<tr>(.*?)</tr>", html );
    QList<BTSearchResult> results;
    for( const QString &row : rows )
    {
        const QString hash = firstMatch( "itorrents\\.org/torrent/([0-9a-fA-F]{40})\\.torrent", row );
        if( hash.isEmpty() )
            continue;
        QString name = stripHTML( firstMatch( "tt-name\"[^>]*>.*?<a[^>]*>(.*?)</a>", row ) );
        if( name.isEmpty() )
        {
            name = stripHTML( firstMatch( "href=\"/[^\"]*-torrent-[0-9]+\\.html\">([^<]+)</a>", row ) );
            if( name.isEmpty() )
                name = hash;
        }
        const int seeds = intValue( firstMatch( "tdseed\">([0-9]+)", row ) );
        const int leechers = intValue( firstMatch( "tdleech\">([0-9]+)", row ) );
        const QString sizeString = firstMatch( "tdnormal\">([0-9.,]+ ?[a-zA-Z]+)", row );
        const qint64 size = bytesFromSizeString( sizeString );
        const QString magnet = magnetURI( hash, name );
        results << makeResult( name, magnet, hash, displayTitle(), size, seeds, leechers,
                               QStringLiteral( "General" ) );
    }
    return results;
}
