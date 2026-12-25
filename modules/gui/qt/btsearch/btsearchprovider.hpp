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

#ifndef VLC_QT_BTSEARCHPROVIDER_HPP
#define VLC_QT_BTSEARCHPROVIDER_HPP

#include "btsearchresult.hpp"

#include <QString>
#include <QStringList>
#include <QList>
#include <QByteArray>

class QUrl;

/**
 * Base class for a torrent indexer search "add-on", modelled on the macOS
 * VLCTorrentSearchProvider (itself inspired by QNAP Download Station's per-site
 * search modules). Each concrete provider queries one indexer and parses the
 * response into BTSearchResult rows.
 *
 * fetchResults() runs synchronously on a worker thread; the model dispatches it
 * off the GUI thread and merges the results.
 */
class BTSearchProvider
{
public:
    BTSearchProvider( QString displayTitle, QString identifier );
    virtual ~BTSearchProvider() = default;

    const QString &displayTitle() const { return m_displayTitle; }
    const QString &identifier() const { return m_identifier; }

    /** Override: perform the search synchronously on a worker thread. */
    virtual QList<BTSearchResult> fetchResults( const QString &query, QString *error ) = 0;

protected:
    /** Synchronous HTTP GET (call only from a worker thread). */
    QByteArray fetchUrl( const QUrl &url, QString *error );
    QString fetchString( const QUrl &url, QString *error );

public:
    /* Parsing helpers shared by providers (and unit tests). */
    static QString magnetURI( const QString &infoHash, const QString &name );
    static qint64 bytesFromSizeString( const QString &sizeString );
    static QString stripHTML( const QString &html );
    static QString encodeQuery( const QString &query );
    static QString firstMatch( const QString &pattern, const QString &string, int group = 1 );
    static QStringList allMatches( const QString &pattern, const QString &string, int group = 1 );

private:
    QString m_displayTitle;
    QString m_identifier;
};

#endif // VLC_QT_BTSEARCHPROVIDER_HPP
