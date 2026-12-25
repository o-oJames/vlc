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

#ifndef VLC_QT_TORRENT_HPP
#define VLC_QT_TORRENT_HPP

#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include <QString>
#include <QStringList>
#include <QVector>
#include <QPair>
#include <QUrl>
#include <QtGlobal>

#include <vlc_common.h>
#include <vlc_input_item.h>
#include <vlc_cxx_helpers.hpp>

/**
 * Helpers shared by the Qt torrent UI (seek-bar piece map, play-queue
 * download progress, torrent-aware open dialog). They mirror the contract
 * published by the BitTorrent access module (modules/access/torrent.cpp):
 *
 *  - hidden ".torrent" info category:
 *      "map"     -> "<total>;<a>-<b>,<c>,<d>-<e>" piece indices (file relative)
 *      "percent" -> integer download percentage
 *  - human readable "Torrent" info category (Progress / Download rate / Peers)
 */

namespace vlc { namespace qt { namespace torrent {

/**
 * Returns true for MRLs handled by the BitTorrent access module: magnet:
 * links, torrent:// URLs and local .torrent files. Mirrors the macOS
 * interface's -isTorrentMRL:.
 */
inline bool isTorrentMRL(const QString &mrl)
{
    if (mrl.isEmpty())
        return false;
    const QString lower = mrl.toLower();
    if (lower.startsWith(QLatin1String("magnet:")) ||
        lower.startsWith(QLatin1String("torrent://")))
        return true;

    const QUrl url(mrl);
    const QString path = url.isLocalFile() ? url.toLocalFile() : mrl;
    return path.endsWith(QLatin1String(".torrent"), Qt::CaseInsensitive);
}

/**
 * Parses the machine-readable piece map into normalized [start, end) ranges
 * in 0..1, suitable for drawing the downloaded portions on the seek bar.
 * Invalid / empty input yields an empty list.
 */
inline QVector<QPair<double, double>> parseMap(const QString &map)
{
    QVector<QPair<double, double>> ranges;
    const int sep = map.indexOf(QLatin1Char(';'));
    if (sep <= 0)
        return ranges;

    bool ok = false;
    const int total = map.left(sep).toInt(&ok);
    if (!ok || total <= 0)
        return ranges;

    const auto parts = map.mid(sep + 1).split(QLatin1Char(','), Qt::SkipEmptyParts);
    for (const QString &range : parts)
    {
        const int dash = range.indexOf(QLatin1Char('-'));
        bool okA = false, okB = false;
        const int a = (dash < 0 ? range : range.left(dash)).toInt(&okA);
        const int b = (dash < 0 ? range : range.mid(dash + 1)).toInt(&okB);
        if (!okA || !okB)
            continue;
        const double start = double(a) / double(total);
        const double end = double(b + 1) / double(total);
        if (end > start)
            ranges.append({ qBound(0.0, start, 1.0), qBound(0.0, end, 1.0) });
    }
    return ranges;
}

/**
 * Reads a string info entry from the input item. Returns a null QString when
 * the entry is absent or empty (input_item_GetInfo returns "" when missing).
 */
inline QString getInfo(input_item_t *item, const char *cat, const char *name)
{
    if (!item)
        return QString();
    const auto value = vlc::wrap_cptr(input_item_GetInfo(item, cat, name));
    if (!value || !*value)
        return QString();
    return QString::fromUtf8(value.get());
}

/**
 * Builds a short human readable summary from the "Torrent" info category,
 * e.g. "45.0% of 1.4 GB · 2.1 MB/s · 12 peers (4 seeds)".
 */
inline QString statsSummary(input_item_t *item)
{
    const QString progress = getInfo(item, "Torrent", "Progress");
    const QString rate = getInfo(item, "Torrent", "Download rate");
    const QString peers = getInfo(item, "Torrent", "Peers");
    QStringList parts;
    if (!progress.isEmpty()) parts << progress;
    if (!rate.isEmpty())     parts << rate;
    if (!peers.isEmpty())    parts << peers;
    return parts.join(QLatin1String(" · "));
}

}}} // namespace vlc::qt::torrent

#endif // VLC_QT_TORRENT_HPP
