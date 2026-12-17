// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QAbstractListModel>
#include <QTimer>
#include "DatabaseManager.h"

class SyncEngine;

class FeedListModel : public QAbstractListModel
{
    Q_OBJECT
public:
    enum Roles {
        IdRole = Qt::UserRole + 1,
        TitleRole,
        SiteUrlRole,
        FeedUrlRole,
        CategoryIdRole,
        UnreadCountRole,
        IconIdRole,
        HasIconRole
    };

    explicit FeedListModel(SyncEngine *syncEngine = nullptr, QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

public slots:
    void refresh();
    void updateUnreadCounts();
    void onFeedIconUpdated(qint64 feedId);

private:
    SyncEngine *m_syncEngine{nullptr};
    QList<Feed> m_feeds;
    QTimer m_unreadUpdateTimer;
};
