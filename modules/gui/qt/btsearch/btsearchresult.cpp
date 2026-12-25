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

#include "btsearchresult.hpp"

QString BTSearchResult::displaySize() const
{
    if( sizeBytes <= 0 )
        return QStringLiteral( "—" );
    static const char *units[] = { "B", "KB", "MB", "GB", "TB" };
    double value = double( sizeBytes );
    int unit = 0;
    while( value >= 1024.0 && unit < 4 )
    {
        value /= 1024.0;
        unit++;
    }
    if( unit == 0 )
        return QString( "%1 %2" ).arg( value, 0, 'f', 0 ).arg( units[unit] );
    return QString( "%1 %2" ).arg( value, 0, 'f', 1 ).arg( units[unit] );
}

QString BTSearchResult::displaySeeds() const
{
    return seeds >= 0 ? QString::number( seeds ) : QStringLiteral( "—" );
}

QString BTSearchResult::displayLeechers() const
{
    return leechers >= 0 ? QString::number( leechers ) : QStringLiteral( "—" );
}
