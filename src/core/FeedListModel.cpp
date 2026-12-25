// SPDX-License-Identifier: GPL-3.0-or-later
#include "FeedListModel.h"
#include "SyncEngine.h"
#include <QHash>

FeedListModel::FeedListModel(SyncEngine *syncEngine, QObject *parent)
    : QAbstractListModel(parent)
    , m_syncEngine(syncEngine)
{
    if (m_syncEngine) {
        connect(m_syncEngine, &SyncEngine::articlesUpdated, this, &FeedListModel::refresh);
        connect(m_syncEngine, &SyncEngine::feedIconUpdated, this, &FeedListModel::onFeedIconUpdated);
    }
    
    m_unreadUpdateTimer.setInterval(50);
    m_unreadUpdateTimer.setSingleShot(true);
    connect(&DatabaseManager::instance(), &DatabaseManager::unreadCountsChanged, &m_unreadUpdateTimer, qOverload<>(&QTimer::start));
    connect(&m_unreadUpdateTimer, &QTimer::timeout, this, &FeedListModel::updateUnreadCounts);
    
    refresh();
}

void FeedListModel::refresh()
{
    const auto newFeeds = DatabaseManager::instance().getAllFeeds();
    bool sameOrder = (newFeeds.size() == m_feeds.size());
    if (sameOrder) {
        for (int i = 0; i < m_feeds.size(); ++i) {
            if (m_feeds[i].id != newFeeds[i].id) {
                sameOrder = false;
                break;
            }
        }
    }

    if (sameOrder) {
        for (int i = 0; i < m_feeds.size(); ++i) {
            QList<int> changedRoles;
            if (m_feeds[i].title != newFeeds[i].title) changedRoles.append(TitleRole);
            if (m_feeds[i].siteUrl != newFeeds[i].siteUrl) changedRoles.append(SiteUrlRole);
            if (m_feeds[i].feedUrl != newFeeds[i].feedUrl) changedRoles.append(FeedUrlRole);
            if (m_feeds[i].categoryId != newFeeds[i].categoryId) changedRoles.append(CategoryIdRole);
            if (m_feeds[i].unreadCount != newFeeds[i].unreadCount) changedRoles.append(UnreadCountRole);
            if (m_feeds[i].iconId != newFeeds[i].iconId) changedRoles.append(IconIdRole);
            if (m_feeds[i].hasIcon != newFeeds[i].hasIcon) changedRoles.append(HasIconRole);
            if (!changedRoles.isEmpty()) {
                m_feeds[i] = newFeeds[i];
                const QModelIndex qidx = index(i, 0);
                emit dataChanged(qidx, qidx, changedRoles);
            }
        }
        return;
    }

    beginResetModel();
    m_feeds = newFeeds;
    endResetModel();
}

void FeedListModel::updateUnreadCounts()
{
    const QHash<qint64, int> unreadById = DatabaseManager::instance().getUnreadCountsByFeed();

    for (int i = 0; i < m_feeds.size(); ++i) {
        const int count = unreadById.value(m_feeds[i].id, 0);
        if (m_feeds[i].unreadCount != count) {
            m_feeds[i].unreadCount = count;
            const QModelIndex qidx = index(i, 0);
            emit dataChanged(qidx, qidx, {UnreadCountRole});
        }
    }
}

void FeedListModel::onFeedIconUpdated(qint64 feedId)
{
    for (int i = 0; i < m_feeds.size(); ++i) {
        if (m_feeds[i].id == feedId && !m_feeds[i].hasIcon) {
            m_feeds[i].hasIcon = true;
            const QModelIndex qidx = index(i, 0);
            emit dataChanged(qidx, qidx, {HasIconRole});
            return;
        }
    }
}

int FeedListModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid()) return 0;
    return m_feeds.count();
}

QVariant FeedListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_feeds.count()) return {};

    const auto &feed = m_feeds.at(index.row());
    switch (role) {
    case IdRole: return qint64(feed.id);
    case TitleRole: return feed.title;
    case SiteUrlRole: return feed.siteUrl;
    case FeedUrlRole: return feed.feedUrl;
    case CategoryIdRole: return qint64(feed.categoryId);
    case UnreadCountRole: return feed.unreadCount;
    case IconIdRole: return qlonglong(feed.iconId);
    case HasIconRole: return feed.hasIcon;
    case Qt::DisplayRole: return feed.title;
    }
    return {};
}

QHash<int, QByteArray> FeedListModel::roleNames() const
{
    static const QHash<int, QByteArray> roles = {
        {IdRole, "id"},
        {TitleRole, "title"},
        {SiteUrlRole, "siteUrl"},
        {FeedUrlRole, "feedUrl"},
        {CategoryIdRole, "categoryId"},
        {UnreadCountRole, "unreadCount"},
        {IconIdRole, "iconId"},
        {HasIconRole, "hasIcon"}
    };
    return roles;
}
