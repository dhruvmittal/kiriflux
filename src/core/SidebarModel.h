// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QAbstractListModel>
#include <QList>
#include <QSet>
#include <QString>

class CategoryListModel;
class FeedListModel;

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

    explicit SidebarModel(CategoryListModel *categories, FeedListModel *feeds, QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    Q_INVOKABLE void toggleCategoryExpanded(qint64 categoryId);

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
    QList<SidebarRow> buildNestedFeedRows(qint64 categoryId) const;
    void onCategoryDataChanged(const QModelIndex &topLeft, const QModelIndex &bottomRight, const QList<int> &roles);
    void onFeedDataChanged(const QModelIndex &topLeft, const QModelIndex &bottomRight, const QList<int> &roles);

    CategoryListModel *m_categories{nullptr};
    FeedListModel *m_feeds{nullptr};
    QSet<qint64> m_expandedCategoryIds;
    QList<SidebarRow> m_rows;
};
