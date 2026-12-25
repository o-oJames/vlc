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

#ifndef VLC_QT_BTSEARCHMODEL_HPP
#define VLC_QT_BTSEARCHMODEL_HPP

#include "btsearchresult.hpp"

#include <QAbstractListModel>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QThreadPool>
#include <QtQml/qqmlregistration.h>

#include <memory>
#include <vector>

class BTSearchProvider;

/**
 * List model driving the BT Search page. Queries the torrent indexer providers
 * off the GUI thread, merges their hits (de-duplicated by info hash, keeping
 * the highest seed count), and sorts by seeds then name. Mirrors the macOS
 * VLCLibraryBTSearchDataSource.
 */
class BTSearchModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT

    friend class TestBTSearch;

public:
    enum Roles
    {
        NameRole = Qt::UserRole + 1,
        MagnetRole,
        SourceRole,
        SizeRole,        /* formatted display size */
        SeedsRole,       /* formatted display seeds */
        LeechersRole,    /* formatted display leechers */
        CategoryRole,
        InfoHashRole,
        SizeBytesRole,
        SeedsValueRole,
    };
    Q_ENUM( Roles )

    explicit BTSearchModel( QObject *parent = nullptr );
    ~BTSearchModel() override;

    Q_PROPERTY( bool searching READ isSearching NOTIFY searchingChanged FINAL )
    Q_PROPERTY( QString providerFilter READ providerFilter WRITE setProviderFilter NOTIFY providerFilterChanged FINAL )
    Q_PROPERTY( QVariantList providerList READ providerList CONSTANT FINAL )
    Q_PROPERTY( int count READ rowCount NOTIFY resultsChanged FINAL )

    int rowCount( const QModelIndex &parent = QModelIndex() ) const override;
    QVariant data( const QModelIndex &index, int role ) const override;
    QHash<int, QByteArray> roleNames() const override;

    bool isSearching() const { return m_searching; }
    QString providerFilter() const { return m_providerFilter; }
    void setProviderFilter( const QString &filter );
    QVariantList providerList() const;

    Q_INVOKABLE void search( const QString &query );
    Q_INVOKABLE void clear();
    Q_INVOKABLE QString magnetAt( int index ) const;

signals:
    void searchingChanged( bool searching );
    void providerFilterChanged();
    void resultsChanged();

private:
    void onProviderResults( int generation, const QString &identifier,
                            const QList<BTSearchResult> &results );
    void rebuild();
    void setSearching( bool searching );
    QList<BTSearchProvider *> providersInScope() const;

    std::vector<std::unique_ptr<BTSearchProvider>> m_providers;
    QMap<QString, QList<BTSearchResult>> m_providerResults;
    QList<BTSearchResult> m_results;
    QString m_providerFilter;   /* empty = all providers */
    QString m_currentQuery;
    int m_generation = 0;
    int m_pending = 0;
    bool m_searching = false;
    QThreadPool m_pool;
};

#endif // VLC_QT_BTSEARCHMODEL_HPP
