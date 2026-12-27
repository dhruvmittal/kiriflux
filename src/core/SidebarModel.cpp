// SPDX-License-Identifier: GPL-3.0-or-later
#include "SidebarModel.h"
#include "SyncEngine.h"
#include <KLocalizedString>
#include <QHash>

SidebarModel::SidebarModel(SyncEngine *syncEngine, DatabaseManager *db, QObject *parent)
    : QAbstractListModel(parent)
    , m_syncEngine(syncEngine)
    , m_db(db ? db : &DatabaseManager::instance())
{
    if (m_syncEngine) {
        connect(m_syncEngine, &SyncEngine::articlesUpdated, this, &SidebarModel::refresh);
        connect(m_syncEngine, &SyncEngine::feedIconUpdated, this, &SidebarModel::onFeedIconUpdated);
    }

    m_unreadUpdateTimer.setInterval(50);
    m_unreadUpdateTimer.setSingleShot(true);
    connect(m_db, &DatabaseManager::unreadCountsChanged, &m_unreadUpdateTimer, qOverload<>(&QTimer::start));
    connect(&m_unreadUpdateTimer, &QTimer::timeout, this, &SidebarModel::updateUnreadCounts);

    refresh();
}

int SidebarModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return m_rows.count();
}

QVariant SidebarModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.count()) {
        return {};
    }

    const SidebarRow &row = m_rows.at(index.row());
    switch (role) {
    case RowTypeRole: return static_cast<int>(row.type);
    case ItemIdRole: return qlonglong(row.itemId);
    case TitleRole: return row.title;
    case UnreadCountRole: return row.unreadCount;
    case ExpandedRole: return row.expanded;
    case IconIdRole: return qlonglong(row.iconId);
    case HasIconRole: return row.hasIcon;
    case CategoryIdRole: return qlonglong(row.categoryId);
    case Qt::DisplayRole: return row.title;
    }
    return {};
}

QHash<int, QByteArray> SidebarModel::roleNames() const
{
    static const QHash<int, QByteArray> roles = {
        {RowTypeRole, "rowType"},
        {ItemIdRole, "itemId"},
        {TitleRole, "title"},
        {UnreadCountRole, "unreadCount"},
        {ExpandedRole, "expanded"},
        {IconIdRole, "iconId"},
        {HasIconRole, "hasIcon"},
        {CategoryIdRole, "categoryId"}
    };
    return roles;
}

QList<SidebarModel::SidebarRow> SidebarModel::buildNestedFeedRows(qint64 categoryId) const
{
    QList<SidebarRow> nested;
    for (const Feed &feed : m_feeds) {
        if (feed.categoryId != categoryId) {
            continue;
        }
        SidebarRow row;
        row.type = NestedFeedRow;
        row.itemId = feed.id;
        row.categoryId = categoryId;
        row.title = feed.title;
        row.unreadCount = feed.unreadCount;
        row.iconId = feed.iconId;
        row.hasIcon = feed.hasIcon;
        nested.append(std::move(row));
    }
    return nested;
}

void SidebarModel::refresh()
{
    const QList<Category> newCategories = m_db->getAllCategories();
    const QList<Feed> newFeeds = m_db->getAllFeeds();

    bool sameStructure = !m_rows.isEmpty()
        && newCategories.size() == m_categories.size()
        && newFeeds.size() == m_feeds.size();

    if (sameStructure) {
        for (int i = 0; i < m_categories.size(); ++i) {
            if (m_categories[i].id != newCategories[i].id) {
                sameStructure = false;
                break;
            }
        }
    }
    if (sameStructure) {
        for (int i = 0; i < m_feeds.size(); ++i) {
            if (m_feeds[i].id != newFeeds[i].id || m_feeds[i].categoryId != newFeeds[i].categoryId) {
                sameStructure = false;
                break;
            }
        }
    }

    if (!sameStructure) {
        m_categories = newCategories;
        m_feeds = newFeeds;
        rebuild();
        return;
    }

    QHash<qint64, const Category *> catById;
    catById.reserve(newCategories.size());
    QSet<qint64> changedCategoryIds;
    for (int i = 0; i < newCategories.size(); ++i) {
        if (m_categories[i].title != newCategories[i].title
            || m_categories[i].unreadCount != newCategories[i].unreadCount) {
            changedCategoryIds.insert(newCategories[i].id);
        }
        m_categories[i] = newCategories[i];
        catById.insert(m_categories[i].id, &m_categories[i]);
    }

    QHash<qint64, const Feed *> feedById;
    feedById.reserve(newFeeds.size());
    QSet<qint64> changedFeedIds;
    for (int i = 0; i < newFeeds.size(); ++i) {
        if (m_feeds[i].title != newFeeds[i].title
            || m_feeds[i].unreadCount != newFeeds[i].unreadCount
            || m_feeds[i].iconId != newFeeds[i].iconId
            || m_feeds[i].hasIcon != newFeeds[i].hasIcon) {
            changedFeedIds.insert(newFeeds[i].id);
        }
        m_feeds[i] = newFeeds[i];
        feedById.insert(m_feeds[i].id, &m_feeds[i]);
    }

    if (changedCategoryIds.isEmpty() && changedFeedIds.isEmpty()) {
        return;
    }

    for (int i = 0; i < m_rows.size(); ++i) {
        SidebarRow &row = m_rows[i];
        if (row.type == CategoryRow && changedCategoryIds.contains(row.itemId)) {
            const Category *cat = catById.value(row.itemId, nullptr);
            if (!cat) continue;
            QList<int> roles;
            if (row.title != cat->title) {
                row.title = cat->title;
                roles.append(TitleRole);
            }
            if (row.unreadCount != cat->unreadCount) {
                row.unreadCount = cat->unreadCount;
                roles.append(UnreadCountRole);
            }
            if (!roles.isEmpty()) {
                const QModelIndex qidx = index(i, 0);
                emit dataChanged(qidx, qidx, roles);
            }
        } else if ((row.type == NestedFeedRow || row.type == FlatFeedRow) && changedFeedIds.contains(row.itemId)) {
            const Feed *feed = feedById.value(row.itemId, nullptr);
            if (!feed) continue;
            QList<int> roles;
            if (row.title != feed->title) {
                row.title = feed->title;
                roles.append(TitleRole);
            }
            if (row.unreadCount != feed->unreadCount) {
                row.unreadCount = feed->unreadCount;
                roles.append(UnreadCountRole);
            }
            if (row.iconId != feed->iconId) {
                row.iconId = feed->iconId;
                roles.append(IconIdRole);
            }
            if (row.hasIcon != feed->hasIcon) {
                row.hasIcon = feed->hasIcon;
                roles.append(HasIconRole);
            }
            if (!roles.isEmpty()) {
                const QModelIndex qidx = index(i, 0);
                emit dataChanged(qidx, qidx, roles);
            }
        }
    }
}

void SidebarModel::updateUnreadCounts()
{
    const QHash<qint64, int> unreadByCategory = m_db->getUnreadCountsByCategory();
    const QHash<qint64, int> unreadByFeed = m_db->getUnreadCountsByFeed();

    for (Category &cat : m_categories) {
        cat.unreadCount = unreadByCategory.value(cat.id, 0);
    }
    for (Feed &feed : m_feeds) {
        feed.unreadCount = unreadByFeed.value(feed.id, 0);
    }

    for (int i = 0; i < m_rows.size(); ++i) {
        SidebarRow &row = m_rows[i];
        int count = row.unreadCount;
        if (row.type == CategoryRow) {
            count = unreadByCategory.value(row.itemId, 0);
        } else if (row.type == NestedFeedRow || row.type == FlatFeedRow) {
            count = unreadByFeed.value(row.itemId, 0);
        } else {
            continue;
        }
        if (row.unreadCount != count) {
            row.unreadCount = count;
            const QModelIndex qidx = index(i, 0);
            emit dataChanged(qidx, qidx, {UnreadCountRole});
        }
    }
}

void SidebarModel::onFeedIconUpdated(qint64 feedId)
{
    for (Feed &feed : m_feeds) {
        if (feed.id == feedId) {
            feed.hasIcon = true;
            break;
        }
    }
    for (int i = 0; i < m_rows.size(); ++i) {
        SidebarRow &row = m_rows[i];
        if ((row.type == NestedFeedRow || row.type == FlatFeedRow) && row.itemId == feedId && !row.hasIcon) {
            row.hasIcon = true;
            const QModelIndex qidx = index(i, 0);
            emit dataChanged(qidx, qidx, {HasIconRole});
        }
    }
}

void SidebarModel::rebuild()
{
    QList<SidebarRow> nextRows;

    SidebarRow allRow;
    allRow.type = AllArticlesRow;
    allRow.title = i18n("All Articles");
    nextRows.append(std::move(allRow));

    SidebarRow catHeader;
    catHeader.type = SectionHeaderRow;
    catHeader.title = i18n("Categories");
    nextRows.append(std::move(catHeader));

    for (const Category &cat : m_categories) {
        const bool expanded = m_expandedCategoryIds.contains(cat.id);

        SidebarRow catRow;
        catRow.type = CategoryRow;
        catRow.itemId = cat.id;
        catRow.categoryId = cat.id;
        catRow.title = cat.title;
        catRow.unreadCount = cat.unreadCount;
        catRow.expanded = expanded;
        nextRows.append(std::move(catRow));

        if (expanded) {
            nextRows.append(buildNestedFeedRows(cat.id));
        }
    }

    SidebarRow feedHeader;
    feedHeader.type = SectionHeaderRow;
    feedHeader.title = i18n("Feeds");
    nextRows.append(std::move(feedHeader));

    for (const Feed &feed : m_feeds) {
        SidebarRow feedRow;
        feedRow.type = FlatFeedRow;
        feedRow.itemId = feed.id;
        feedRow.categoryId = feed.categoryId;
        feedRow.title = feed.title;
        feedRow.unreadCount = feed.unreadCount;
        feedRow.iconId = feed.iconId;
        feedRow.hasIcon = feed.hasIcon;
        nextRows.append(std::move(feedRow));
    }

    beginResetModel();
    m_rows = std::move(nextRows);
    endResetModel();
}

void SidebarModel::toggleCategoryExpanded(qint64 categoryId)
{
    int catRowIdx = -1;
    for (int i = 0; i < m_rows.size(); ++i) {
        if (m_rows[i].type == CategoryRow && m_rows[i].itemId == categoryId) {
            catRowIdx = i;
            break;
        }
    }
    if (catRowIdx < 0) {
        return;
    }

    if (m_expandedCategoryIds.contains(categoryId)) {
        m_expandedCategoryIds.remove(categoryId);
        m_rows[catRowIdx].expanded = false;
        const QModelIndex catIdx = index(catRowIdx, 0);
        emit dataChanged(catIdx, catIdx, {ExpandedRole});

        int removeCount = 0;
        while (catRowIdx + 1 + removeCount < m_rows.size()
               && m_rows[catRowIdx + 1 + removeCount].type == NestedFeedRow
               && m_rows[catRowIdx + 1 + removeCount].categoryId == categoryId) {
            ++removeCount;
        }
        if (removeCount > 0) {
            beginRemoveRows(QModelIndex(), catRowIdx + 1, catRowIdx + removeCount);
            m_rows.erase(m_rows.begin() + catRowIdx + 1, m_rows.begin() + catRowIdx + 1 + removeCount);
            endRemoveRows();
        }
    } else {
        m_expandedCategoryIds.insert(categoryId);
        const QList<SidebarRow> nested = buildNestedFeedRows(categoryId);
        m_rows[catRowIdx].expanded = true;
        const QModelIndex catIdx = index(catRowIdx, 0);
        emit dataChanged(catIdx, catIdx, {ExpandedRole});

        if (!nested.isEmpty()) {
            beginInsertRows(QModelIndex(), catRowIdx + 1, catRowIdx + nested.size());
            for (int i = 0; i < nested.size(); ++i) {
                m_rows.insert(catRowIdx + 1 + i, nested.at(i));
            }
            endInsertRows();
        }
    }
}

qint64 SidebarModel::adjacentCategoryId(qint64 currentCategoryId, int delta) const
{
    if (m_categories.isEmpty()) {
        return -1;
    }
    if (currentCategoryId == -1) {
        return (delta > 0) ? m_categories.first().id : m_categories.last().id;
    }
    for (int i = 0; i < m_categories.size(); ++i) {
        if (m_categories[i].id == currentCategoryId) {
            const int target = i + delta;
            if (target >= 0 && target < m_categories.size()) {
                return m_categories[target].id;
            }
            return -1;
        }
    }
    return -1;
}

qint64 SidebarModel::getNextCategoryId(qint64 currentCategoryId) const
{
    return adjacentCategoryId(currentCategoryId, 1);
}

qint64 SidebarModel::getPreviousCategoryId(qint64 currentCategoryId) const
{
    return adjacentCategoryId(currentCategoryId, -1);
}
