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

#ifndef VLC_QT_BTSEARCHRESULT_HPP
#define VLC_QT_BTSEARCHRESULT_HPP

#include <QString>
#include <QDateTime>
#include <QtGlobal>

/**
 * A single torrent search hit. Plain model (no media-library dependency): the
 * BT Search page lists these rows and turns the chosen one into a magnet input
 * item. Mirrors the macOS VLCBTSearchResult.
 */
struct BTSearchResult
{
    QString name;
    QString magnetURI;
    QString infoHash;      /* lower-case hex, used to de-duplicate across providers */
    QString sourceTitle;   /* display title of the provider that produced the hit */
    qint64 sizeBytes = 0;  /* 0 when unknown */
    int seeds = -1;        /* -1 when unknown */
    int leechers = -1;     /* -1 when unknown */
    QString category;
    QDateTime dateAdded;

    QString displaySize() const;
    QString displaySeeds() const;
    QString displayLeechers() const;
};

#endif // VLC_QT_BTSEARCHRESULT_HPP
