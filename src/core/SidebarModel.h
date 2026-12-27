// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QAbstractListModel>
#include <QList>
#include <QSet>
#include <QString>
#include <QTimer>
#include "DatabaseManager.h"

class SyncEngine;

class SidebarModel : public QAbstractListModel
{
    Q_OBJECT
public:
    enum RowType {
        AllArticlesRow = 0,
        SectionHeaderRow = 1,
        CategoryRow = 2,
        NestedFeedRow = 3,
        FlatFeedRow = 4
    };
    Q_ENUM(RowType)

    enum Roles {
        RowTypeRole = Qt::UserRole + 1,
        ItemIdRole,
        TitleRole,
        UnreadCountRole,
        ExpandedRole,
        IconIdRole,
        HasIconRole,
        CategoryIdRole
    };
    Q_ENUM(Roles)

    explicit SidebarModel(SyncEngine *syncEngine = nullptr,
                          DatabaseManager *db = &DatabaseManager::instance(),
                          QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    Q_INVOKABLE void toggleCategoryExpanded(qint64 categoryId);
    Q_INVOKABLE qint64 getNextCategoryId(qint64 currentCategoryId) const;
    Q_INVOKABLE qint64 getPreviousCategoryId(qint64 currentCategoryId) const;

public slots:
    void refresh();
    void onFeedIconUpdated(qint64 feedId);

private:
    struct SidebarRow {
        RowType type = AllArticlesRow;
        qint64 itemId = -1;
        qint64 categoryId = -1;
        QString title;
        int unreadCount = 0;
        bool expanded = false;
        qint64 iconId = 0;
        bool hasIcon = false;
    };

    void rebuild();
    void updateUnreadCounts();
    qint64 adjacentCategoryId(qint64 currentCategoryId, int delta) const;
    QList<SidebarRow> buildNestedFeedRows(qint64 categoryId) const;

    SyncEngine *m_syncEngine{nullptr};
    DatabaseManager *m_db{nullptr};
    QTimer m_unreadUpdateTimer;
    QList<Category> m_categories;
    QList<Feed> m_feeds;
    QSet<qint64> m_expandedCategoryIds;
    QList<SidebarRow> m_rows;
};
