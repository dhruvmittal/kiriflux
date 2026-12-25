// SPDX-License-Identifier: GPL-3.0-or-later
#include "SidebarModel.h"
#include "CategoryListModel.h"
#include "FeedListModel.h"
#include <KLocalizedString>

SidebarModel::SidebarModel(CategoryListModel *categories, FeedListModel *feeds, QObject *parent)
    : QAbstractListModel(parent)
    , m_categories(categories)
    , m_feeds(feeds)
{
    if (m_categories) {
        connect(m_categories, &QAbstractItemModel::modelReset, this, &SidebarModel::rebuild);
        connect(m_categories, &QAbstractItemModel::rowsInserted, this, &SidebarModel::rebuild);
        connect(m_categories, &QAbstractItemModel::rowsRemoved, this, &SidebarModel::rebuild);
        connect(m_categories, &QAbstractItemModel::dataChanged, this, &SidebarModel::onCategoryDataChanged);
    }

    if (m_feeds) {
        connect(m_feeds, &QAbstractItemModel::modelReset, this, &SidebarModel::rebuild);
        connect(m_feeds, &QAbstractItemModel::rowsInserted, this, &SidebarModel::rebuild);
        connect(m_feeds, &QAbstractItemModel::rowsRemoved, this, &SidebarModel::rebuild);
        connect(m_feeds, &QAbstractItemModel::dataChanged, this, &SidebarModel::onFeedDataChanged);
    }

    rebuild();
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
    if (!m_feeds) {
        return nested;
    }
    const int feedCount = m_feeds->rowCount();
    for (int i = 0; i < feedCount; ++i) {
        const QModelIndex fIdx = m_feeds->index(i, 0);
        if (m_feeds->data(fIdx, FeedListModel::CategoryIdRole).toLongLong() != categoryId) {
            continue;
        }
        SidebarRow row;
        row.type = NestedFeedRow;
        row.itemId = m_feeds->data(fIdx, FeedListModel::IdRole).toLongLong();
        row.categoryId = categoryId;
        row.title = m_feeds->data(fIdx, FeedListModel::TitleRole).toString();
        row.unreadCount = m_feeds->data(fIdx, FeedListModel::UnreadCountRole).toInt();
        row.iconId = m_feeds->data(fIdx, FeedListModel::IconIdRole).toLongLong();
        row.hasIcon = m_feeds->data(fIdx, FeedListModel::HasIconRole).toBool();
        nested.append(std::move(row));
    }
    return nested;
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

    if (m_categories) {
        const int catCount = m_categories->rowCount();
        for (int i = 0; i < catCount; ++i) {
            const QModelIndex cIdx = m_categories->index(i, 0);
            const qint64 catId = m_categories->data(cIdx, CategoryListModel::IdRole).toLongLong();
            const bool expanded = m_expandedCategoryIds.contains(catId);

            SidebarRow catRow;
            catRow.type = CategoryRow;
            catRow.itemId = catId;
            catRow.categoryId = catId;
            catRow.title = m_categories->data(cIdx, CategoryListModel::TitleRole).toString();
            catRow.unreadCount = m_categories->data(cIdx, CategoryListModel::UnreadCountRole).toInt();
            catRow.expanded = expanded;
            nextRows.append(std::move(catRow));

            if (expanded) {
                nextRows.append(buildNestedFeedRows(catId));
            }
        }
    }

    SidebarRow feedHeader;
    feedHeader.type = SectionHeaderRow;
    feedHeader.title = i18n("Feeds");
    nextRows.append(std::move(feedHeader));

    if (m_feeds) {
        const int feedCount = m_feeds->rowCount();
        for (int i = 0; i < feedCount; ++i) {
            const QModelIndex fIdx = m_feeds->index(i, 0);
            SidebarRow feedRow;
            feedRow.type = FlatFeedRow;
            feedRow.itemId = m_feeds->data(fIdx, FeedListModel::IdRole).toLongLong();
            feedRow.categoryId = m_feeds->data(fIdx, FeedListModel::CategoryIdRole).toLongLong();
            feedRow.title = m_feeds->data(fIdx, FeedListModel::TitleRole).toString();
            feedRow.unreadCount = m_feeds->data(fIdx, FeedListModel::UnreadCountRole).toInt();
            feedRow.iconId = m_feeds->data(fIdx, FeedListModel::IconIdRole).toLongLong();
            feedRow.hasIcon = m_feeds->data(fIdx, FeedListModel::HasIconRole).toBool();
            nextRows.append(std::move(feedRow));
        }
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

void SidebarModel::onCategoryDataChanged(const QModelIndex &topLeft, const QModelIndex &bottomRight, const QList<int> &roles)
{
    if (!m_categories) {
        return;
    }

    QList<int> mappedRoles;
    if (roles.isEmpty() || roles.contains(CategoryListModel::TitleRole)) {
        mappedRoles.append(TitleRole);
    }
    if (roles.isEmpty() || roles.contains(CategoryListModel::UnreadCountRole)) {
        mappedRoles.append(UnreadCountRole);
    }
    if (mappedRoles.isEmpty()) {
        return;
    }

    for (int srcRow = topLeft.row(); srcRow <= bottomRight.row(); ++srcRow) {
        const QModelIndex cIdx = m_categories->index(srcRow, 0);
        const qint64 catId = m_categories->data(cIdx, CategoryListModel::IdRole).toLongLong();
        const QString title = m_categories->data(cIdx, CategoryListModel::TitleRole).toString();
        const int unread = m_categories->data(cIdx, CategoryListModel::UnreadCountRole).toInt();

        for (int i = 0; i < m_rows.size(); ++i) {
            if (m_rows[i].type == CategoryRow && m_rows[i].itemId == catId) {
                m_rows[i].title = title;
                m_rows[i].unreadCount = unread;
                const QModelIndex qidx = index(i, 0);
                emit dataChanged(qidx, qidx, mappedRoles);
                break;
            }
        }
    }
}

void SidebarModel::onFeedDataChanged(const QModelIndex &topLeft, const QModelIndex &bottomRight, const QList<int> &roles)
{
    if (!m_feeds) {
        return;
    }

    if (roles.contains(FeedListModel::CategoryIdRole)) {
        rebuild();
        return;
    }

    QList<int> mappedRoles;
    if (roles.isEmpty() || roles.contains(FeedListModel::TitleRole)) {
        mappedRoles.append(TitleRole);
    }
    if (roles.isEmpty() || roles.contains(FeedListModel::UnreadCountRole)) {
        mappedRoles.append(UnreadCountRole);
    }
    if (roles.isEmpty() || roles.contains(FeedListModel::IconIdRole)) {
        mappedRoles.append(IconIdRole);
    }
    if (roles.isEmpty() || roles.contains(FeedListModel::HasIconRole)) {
        mappedRoles.append(HasIconRole);
    }
    if (mappedRoles.isEmpty()) {
        return;
    }

    for (int srcRow = topLeft.row(); srcRow <= bottomRight.row(); ++srcRow) {
        const QModelIndex fIdx = m_feeds->index(srcRow, 0);
        const qint64 feedId = m_feeds->data(fIdx, FeedListModel::IdRole).toLongLong();
        const QString title = m_feeds->data(fIdx, FeedListModel::TitleRole).toString();
        const int unread = m_feeds->data(fIdx, FeedListModel::UnreadCountRole).toInt();
        const qint64 iconId = m_feeds->data(fIdx, FeedListModel::IconIdRole).toLongLong();
        const bool hasIcon = m_feeds->data(fIdx, FeedListModel::HasIconRole).toBool();

        for (int i = 0; i < m_rows.size(); ++i) {
            if ((m_rows[i].type == NestedFeedRow || m_rows[i].type == FlatFeedRow) && m_rows[i].itemId == feedId) {
                m_rows[i].title = title;
                m_rows[i].unreadCount = unread;
                m_rows[i].iconId = iconId;
                m_rows[i].hasIcon = hasIcon;
                const QModelIndex qidx = index(i, 0);
                emit dataChanged(qidx, qidx, mappedRoles);
            }
        }
    }
}
