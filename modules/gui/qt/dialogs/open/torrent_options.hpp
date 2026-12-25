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

#ifndef VLC_QT_TORRENT_OPTIONS_HPP
#define VLC_QT_TORRENT_OPTIONS_HPP

#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;

/**
 * Torrent-specific options shown in the Open dialog (File and Network panels)
 * when the selected MRL is a torrent / magnet link. Mirrors the macOS open
 * window's torrent options: a "play in memory only" checkbox and a cache
 * resolution selector (used when caching a reduced-resolution copy to disk).
 */
class TorrentOptionsWidget : public QWidget
{
    Q_OBJECT
public:
    explicit TorrentOptionsWidget( QWidget *parent = nullptr );

    bool memoryOnly() const;
    int resolution() const;

    /** Input options string (colon-prefixed, space separated), or empty. */
    QString options() const;

    /** Show/hide the whole group depending on whether a torrent is selected. */
    void setTorrentVisible( bool visible );

signals:
    void optionsChanged();

private:
    void updateVisibility();

    QCheckBox *m_memoryOnly;
    QLabel *m_resolutionLabel;
    QComboBox *m_resolution;
};

#endif // VLC_QT_TORRENT_OPTIONS_HPP
