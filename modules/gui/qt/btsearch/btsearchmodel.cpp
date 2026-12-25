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

#include "btsearchmodel.hpp"
#include "btsearchprovider.hpp"
#include "btsearchproviders.hpp"
#include "qt.hpp"

#include <QMetaObject>
#include <QModelIndex>

#include <algorithm>

BTSearchModel::BTSearchModel( QObject *parent )
    : QAbstractListModel( parent )
{
    m_providers.emplace_back( new BTSearchTPBProvider() );
    m_providers.emplace_back( new BTSearch1337xProvider() );
    m_providers.emplace_back( new BTSearchYTSProvider() );
    m_providers.emplace_back( new BTSearchNyaaProvider() );
    m_providers.emplace_back( new BTSearchLimeProvider() );
    m_pool.setMaxThreadCount( 5 );
}

BTSearchModel::~BTSearchModel()
{
    /* Ensure in-flight workers finish before the providers are destroyed. */
    m_pool.waitForDone();
}

QList<BTSearchProvider *> BTSearchModel::providersInScope() const
{
    QList<BTSearchProvider *> scope;
    for( const auto &provider : m_providers )
    {
        if( m_providerFilter.isEmpty() || provider->identifier() == m_providerFilter )
            scope << provider.get();
    }
    return scope;
}

QVariantList BTSearchModel::providerList() const
{
    QVariantList list;
    list << QVariantMap{ { "id", QString() }, { "title", qtr( "All providers" ) } };
    for( const auto &provider : m_providers )
        list << QVariantMap{ { "id", provider->identifier() }, { "title", provider->displayTitle() } };
    return list;
}

void BTSearchModel::setProviderFilter( const QString &filter )
{
    if( m_providerFilter == filter )
        return;
    m_providerFilter = filter;
    emit providerFilterChanged();
    if( !m_currentQuery.isEmpty() )
        search( m_currentQuery );
    else
        rebuild();
}

void BTSearchModel::setSearching( bool searching )
{
    if( m_searching == searching )
        return;
    m_searching = searching;
    emit searchingChanged( m_searching );
}

void BTSearchModel::search( const QString &query )
{
    m_currentQuery = query;
    if( query.trimmed().isEmpty() )
    {
        clear();
        return;
    }

    const int generation = ++m_generation;
    m_providerResults.clear();
    const auto scope = providersInScope();
    m_pending = int( scope.size() );
    setSearching( m_pending > 0 );

    for( BTSearchProvider *provider : scope )
    {
        const QString identifier = provider->identifier();
        m_pool.start( [this, provider, query, generation, identifier]() {
            const QList<BTSearchResult> results = provider->fetchResults( query, nullptr );
            QMetaObject::invokeMethod( this, [this, generation, identifier, results]() {
                onProviderResults( generation, identifier, results );
            }, Qt::QueuedConnection );
        } );
    }
    rebuild();
}

void BTSearchModel::clear()
{
    ++m_generation;
    m_currentQuery.clear();
    m_providerResults.clear();
    m_pending = 0;
    setSearching( false );
    rebuild();
}

void BTSearchModel::onProviderResults( int generation, const QString &identifier,
                                       const QList<BTSearchResult> &results )
{
    if( generation != m_generation )
        return; /* stale result from a superseded query */
    m_providerResults[identifier] = results;
    if( m_pending > 0 )
        m_pending--;
    rebuild();
    if( m_pending <= 0 )
        setSearching( false );
}

void BTSearchModel::rebuild()
{
    /* De-duplicate by info hash, keeping the hit with the most seeds. */
    QMap<QString, BTSearchResult> unique;
    const auto scope = providersInScope();
    for( const BTSearchProvider *provider : scope )
    {
        const auto results = m_providerResults.value( provider->identifier() );
        for( const BTSearchResult &result : results )
        {
            if( result.magnetURI.isEmpty() )
                continue;
            const QString key = !result.infoHash.isEmpty() ? result.infoHash : result.magnetURI;
            auto it = unique.find( key );
            if( it == unique.end() || result.seeds > it->seeds )
                unique[key] = result;
        }
    }

    QList<BTSearchResult> sorted = unique.values();
    std::sort( sorted.begin(), sorted.end(),
               []( const BTSearchResult &a, const BTSearchResult &b ) {
                   if( a.seeds != b.seeds )
                       return a.seeds > b.seeds;
                   return QString::compare( a.name, b.name, Qt::CaseInsensitive ) < 0;
               } );

    beginResetModel();
    m_results = std::move( sorted );
    endResetModel();
    emit resultsChanged();
}

int BTSearchModel::rowCount( const QModelIndex &parent ) const
{
    if( parent.isValid() )
        return 0;
    return int( m_results.size() );
}

QVariant BTSearchModel::data( const QModelIndex &index, int role ) const
{
    const int row = index.row();
    if( row < 0 || row >= int( m_results.size() ) )
        return {};
    const BTSearchResult &result = m_results[row];
    switch( role )
    {
    case NameRole:        return result.name;
    case MagnetRole:      return result.magnetURI;
    case SourceRole:      return result.sourceTitle;
    case SizeRole:        return result.displaySize();
    case SeedsRole:       return result.displaySeeds();
    case LeechersRole:    return result.displayLeechers();
    case CategoryRole:    return result.category;
    case InfoHashRole:    return result.infoHash;
    case SizeBytesRole:   return QVariant::fromValue( result.sizeBytes );
    case SeedsValueRole:  return result.seeds;
    default:              return {};
    }
}

QHash<int, QByteArray> BTSearchModel::roleNames() const
{
    return {
        { NameRole, QByteArrayLiteral( "name" ) },
        { MagnetRole, QByteArrayLiteral( "magnet" ) },
        { SourceRole, QByteArrayLiteral( "source" ) },
        { SizeRole, QByteArrayLiteral( "size" ) },
        { SeedsRole, QByteArrayLiteral( "seeds" ) },
        { LeechersRole, QByteArrayLiteral( "leechers" ) },
        { CategoryRole, QByteArrayLiteral( "category" ) },
        { InfoHashRole, QByteArrayLiteral( "infoHash" ) },
        { SizeBytesRole, QByteArrayLiteral( "sizeBytes" ) },
        { SeedsValueRole, QByteArrayLiteral( "seedsValue" ) },
    };
}

QString BTSearchModel::magnetAt( int index ) const
{
    if( index < 0 || index >= int( m_results.size() ) )
        return QString();
    return m_results[index].magnetURI;
}
