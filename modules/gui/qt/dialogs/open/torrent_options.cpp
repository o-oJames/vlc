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

#include "torrent_options.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QVBoxLayout>
#include <QHBoxLayout>

#include "qt.hpp"

TorrentOptionsWidget::TorrentOptionsWidget( QWidget *parent )
    : QWidget( parent )
{
    m_memoryOnly = new QCheckBox( qtr( "Play in memory only (don't save to disk)" ), this );

    m_resolutionLabel = new QLabel( qtr( "Cache resolution:" ), this );
    m_resolution = new QComboBox( this );
    m_resolution->addItem( qtr( "Original" ), 0 );
    const int heights[] = { 2160, 1440, 1080, 720, 480, 360 };
    for( int h : heights )
        m_resolution->addItem( QString( "%1p" ).arg( h ), h );

    QVBoxLayout *layout = new QVBoxLayout( this );
    layout->setContentsMargins( 0, 0, 0, 0 );
    layout->addWidget( m_memoryOnly );

    QHBoxLayout *resRow = new QHBoxLayout();
    resRow->addWidget( m_resolutionLabel );
    resRow->addWidget( m_resolution );
    resRow->addStretch();
    layout->addLayout( resRow );

    connect( m_memoryOnly, &QCheckBox::toggled, this, [this]() {
        updateVisibility();
        emit optionsChanged();
    } );
    connect( m_resolution, QOverload<int>::of( &QComboBox::currentIndexChanged ),
             this, &TorrentOptionsWidget::optionsChanged );

    hide();
    updateVisibility();
}

bool TorrentOptionsWidget::memoryOnly() const
{
    return m_memoryOnly->isChecked();
}

int TorrentOptionsWidget::resolution() const
{
    return m_resolution->currentData().toInt();
}

QString TorrentOptionsWidget::options() const
{
    if( memoryOnly() )
        return QStringLiteral( " :torrent-memory-only=1" );

    const int res = resolution();
    QString opts = QString( " :torrent-cache-resolution=%1" ).arg( res );
    if( res > 0 )
        opts += QStringLiteral( " :torrent-keep-download=0" );
    return opts;
}

void TorrentOptionsWidget::setTorrentVisible( bool visible )
{
    setVisible( visible );
}

void TorrentOptionsWidget::updateVisibility()
{
    const bool disk = !m_memoryOnly->isChecked();
    m_resolutionLabel->setVisible( disk );
    m_resolution->setVisible( disk );
    m_resolution->setEnabled( disk );
}
