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

#include "btsearchprovider.hpp"

#include <QUrl>
#include <QRegularExpression>
#include <QRegularExpressionMatch>
#include <QRegularExpressionMatchIterator>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QEventLoop>
#include <QTimer>

namespace {

const char *kUserAgent =
    "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 "
    "(KHTML, like Gecko) Version/17.0 Safari/605.1.15";

QStringList defaultTrackers()
{
    return {
        QStringLiteral( "udp://tracker.opentrackr.org:1337/announce" ),
        QStringLiteral( "udp://open.tracker.cl:1337/announce" ),
        QStringLiteral( "udp://tracker.openbittorrent.com:6969/announce" ),
        QStringLiteral( "udp://tracker.torrent.eu.org:451/announce" ),
        QStringLiteral( "udp://exodus.desync.com:6969/announce" ),
        QStringLiteral( "udp://open.stealth.si:80/announce" ),
    };
}

QRegularExpression makeRegex( const QString &pattern )
{
    return QRegularExpression( pattern,
        QRegularExpression::CaseInsensitiveOption |
        QRegularExpression::DotMatchesEverythingOption );
}

} // anonymous namespace

BTSearchProvider::BTSearchProvider( QString displayTitle, QString identifier )
    : m_displayTitle( std::move( displayTitle ) )
    , m_identifier( std::move( identifier ) )
{
}

QByteArray BTSearchProvider::fetchUrl( const QUrl &url, QString *error )
{
    QNetworkAccessManager nam;
    QNetworkRequest req( url );
    req.setHeader( QNetworkRequest::UserAgentHeader, QString::fromLatin1( kUserAgent ) );
    req.setRawHeader( "Accept-Language", "en-US,en;q=0.9" );
    req.setTransferTimeout( 12000 );

    QNetworkReply *reply = nam.get( req );
    QEventLoop loop;
    QObject::connect( reply, &QNetworkReply::finished, &loop, &QEventLoop::quit );
    QTimer::singleShot( 20000, &loop, &QEventLoop::quit );
    loop.exec();

    QByteArray data;
    if( reply->error() != QNetworkReply::NoError )
    {
        if( error ) *error = reply->errorString();
    }
    else
    {
        const int status = reply->attribute( QNetworkRequest::HttpStatusCodeAttribute ).toInt();
        if( status < 200 || status >= 300 )
        {
            if( error ) *error = QString( "HTTP %1" ).arg( status );
        }
        else
        {
            data = reply->readAll();
        }
    }
    delete reply;
    return data;
}

QString BTSearchProvider::fetchString( const QUrl &url, QString *error )
{
    const QByteArray data = fetchUrl( url, error );
    if( data.isEmpty() )
        return QString();
    QString string = QString::fromUtf8( data );
    if( string.isEmpty() )
        string = QString::fromLatin1( data );
    return string;
}

QString BTSearchProvider::firstMatch( const QString &pattern, const QString &string, int group )
{
    if( string.isEmpty() )
        return QString();
    const QRegularExpressionMatch match = makeRegex( pattern ).match( string );
    if( !match.hasMatch() || group > match.lastCapturedIndex() )
        return QString();
    return match.captured( group );
}

QStringList BTSearchProvider::allMatches( const QString &pattern, const QString &string, int group )
{
    QStringList results;
    if( string.isEmpty() )
        return results;
    QRegularExpressionMatchIterator it = makeRegex( pattern ).globalMatch( string );
    while( it.hasNext() )
    {
        const QRegularExpressionMatch match = it.next();
        if( group <= match.lastCapturedIndex() )
            results << match.captured( group );
    }
    return results;
}

qint64 BTSearchProvider::bytesFromSizeString( const QString &sizeString )
{
    if( sizeString.isEmpty() )
        return 0;
    QString cleaned = sizeString;
    cleaned.remove( ',' ).remove( ' ' );
    const QString number = firstMatch( "([0-9]+(?:\\.[0-9]+)?)", cleaned );
    const QString unit = firstMatch( "([a-zA-Z]+)", cleaned );
    if( number.isEmpty() )
        return 0;
    const double value = number.toDouble();
    double multiplier = 1.0;
    const QString u = unit.toUpper();
    if( u.startsWith( "TB" ) || u.startsWith( "TIB" ) )
        multiplier = 1024.0 * 1024.0 * 1024.0 * 1024.0;
    else if( u.startsWith( "GB" ) || u.startsWith( "GIB" ) )
        multiplier = 1024.0 * 1024.0 * 1024.0;
    else if( u.startsWith( "MB" ) || u.startsWith( "MIB" ) )
        multiplier = 1024.0 * 1024.0;
    else if( u.startsWith( "KB" ) || u.startsWith( "KIB" ) )
        multiplier = 1024.0;
    return qint64( value * multiplier );
}

QString BTSearchProvider::magnetURI( const QString &infoHash, const QString &name )
{
    QString magnet = QString( "magnet:?xt=urn:btih:%1" ).arg( infoHash.toLower() );
    if( !name.isEmpty() )
        magnet += QString( "&dn=%1" ).arg( encodeQuery( name ) );
    const auto trackers = defaultTrackers();
    for( const QString &tracker : trackers )
        magnet += QString( "&tr=%1" ).arg( encodeQuery( tracker ) );
    return magnet;
}

QString BTSearchProvider::stripHTML( const QString &html )
{
    if( html.isEmpty() )
        return QString();
    QString stripped = html;
    stripped.remove( makeRegex( "<[^>]+>" ) );

    static const QPair<const char *, const char *> entities[] = {
        { "&amp;", "&" }, { "&lt;", "<" }, { "&gt;", ">" },
        { "&quot;", "\"" }, { "&#39;", "'" }, { "&apos;", "'" },
        { "&nbsp;", " " }, { "&#x27;", "'" }, { "&#x2F;", "/" },
    };
    for( const auto &entity : entities )
        stripped.replace( QLatin1String( entity.first ), QLatin1String( entity.second ) );

    /* Decode remaining numeric entities (decimal and hex). */
    const QRegularExpression numeric( "&#(x?)([0-9a-fA-F]+);" );
    QRegularExpressionMatchIterator it = numeric.globalMatch( stripped );
    QList<QRegularExpressionMatch> matches;
    while( it.hasNext() )
        matches << it.next();
    for( auto m = matches.rbegin(); m != matches.rend(); ++m )
    {
        const bool hex = !m->captured( 1 ).isEmpty();
        const QString digits = m->captured( 2 );
        bool ok = false;
        uint code = hex ? digits.toUInt( &ok, 16 ) : digits.toUInt( &ok, 10 );
        if( ok && code > 0 && code <= 0x10FFFF )
        {
            const QString replacement = QString::fromUcs4( &code, 1 );
            stripped.replace( m->capturedStart( 0 ), m->capturedLength( 0 ), replacement );
        }
    }
    return stripped.trimmed();
}

QString BTSearchProvider::encodeQuery( const QString &query )
{
    return QString::fromLatin1( QUrl::toPercentEncoding( query, QByteArrayLiteral( "-._~" ) ) );
}
