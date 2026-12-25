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

#ifndef VLC_QT_BTSEARCHPROVIDERS_HPP
#define VLC_QT_BTSEARCHPROVIDERS_HPP

#include "btsearchprovider.hpp"

/** The Pirate Bay — apibay.org JSON endpoint (general). */
class BTSearchTPBProvider : public BTSearchProvider
{
public:
    BTSearchTPBProvider();
    QList<BTSearchResult> fetchResults( const QString &query, QString *error ) override;
    /** Parse a raw indexer response (exposed for unit tests). */
    QList<BTSearchResult> parseResponse( const QByteArray &data ) const;
};

/** 1337x — HTML scraper with detail-page magnet resolution (general). */
class BTSearch1337xProvider : public BTSearchProvider
{
public:
    BTSearch1337xProvider();
    QList<BTSearchResult> fetchResults( const QString &query, QString *error ) override;
};

/** YTS — yts.mx JSON API (movies). */
class BTSearchYTSProvider : public BTSearchProvider
{
public:
    BTSearchYTSProvider();
    QList<BTSearchResult> fetchResults( const QString &query, QString *error ) override;
    /** Parse a raw indexer response (exposed for unit tests). */
    QList<BTSearchResult> parseResponse( const QByteArray &data ) const;
};

/** Nyaa — nyaa.si RSS (anime / East Asian media). */
class BTSearchNyaaProvider : public BTSearchProvider
{
public:
    BTSearchNyaaProvider();
    QList<BTSearchResult> fetchResults( const QString &query, QString *error ) override;
    /** Parse a raw indexer response (exposed for unit tests). */
    QList<BTSearchResult> parseResponse( const QByteArray &data ) const;
};

/** LimeTorrents — HTML scraper (general). */
class BTSearchLimeProvider : public BTSearchProvider
{
public:
    BTSearchLimeProvider();
    QList<BTSearchResult> fetchResults( const QString &query, QString *error ) override;
    /** Parse a raw indexer response (exposed for unit tests). */
    QList<BTSearchResult> parseResponse( const QByteArray &data ) const;
};

#endif // VLC_QT_BTSEARCHPROVIDERS_HPP
