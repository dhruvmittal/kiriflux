// SPDX-License-Identifier: GPL-3.0-or-later
#include <QtTest>
#include <QSignalSpy>
#include "../src/core/DatabaseManager.h"
#include "../src/core/SidebarModel.h"
#include "../src/core/SyncEngine.h"

class SidebarModelTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        DatabaseManager::instance().initWithPath(QStringLiteral(":memory:"));
    }

    void init()
    {
        DatabaseManager::instance().clearAllData();
        DatabaseManager::instance().saveCategories({
            {1, QStringLiteral("Alpha"), 0},
            {2, QStringLiteral("Beta"), 0}
        });
        DatabaseManager::instance().saveFeeds({
            {10, QStringLiteral("Feed A1"), {}, {}, 1, 0, 5, false},
            {11, QStringLiteral("Feed A2"), {}, {}, 1, 0, 6, false},
            {20, QStringLiteral("Feed B1"), {}, {}, 2, 0, 7, false}
        });
        Article a1; a1.id = 1; a1.feedId = 10; a1.status = ArticleStatus::Unread;
        Article a2; a2.id = 2; a2.feedId = 20; a2.status = ArticleStatus::Unread;
        DatabaseManager::instance().saveArticles({a1, a2});
    }

    void testInitialRowsAndExpandCollapse()
    {
        SidebarModel sidebar;

        // AllArticles + "Categories" + 2 categories + "Feeds" + 3 feeds = 8
        QCOMPARE(sidebar.rowCount(), 8);
        QCOMPARE(sidebar.data(sidebar.index(0, 0), SidebarModel::RowTypeRole).toInt(), SidebarModel::AllArticlesRow);
        QCOMPARE(sidebar.data(sidebar.index(1, 0), SidebarModel::RowTypeRole).toInt(), SidebarModel::SectionHeaderRow);
        QCOMPARE(sidebar.data(sidebar.index(2, 0), SidebarModel::RowTypeRole).toInt(), SidebarModel::CategoryRow);
        QCOMPARE(sidebar.data(sidebar.index(2, 0), SidebarModel::ItemIdRole).toLongLong(), qint64(1));
        QCOMPARE(sidebar.data(sidebar.index(2, 0), SidebarModel::ExpandedRole).toBool(), false);
        QCOMPARE(sidebar.data(sidebar.index(4, 0), SidebarModel::RowTypeRole).toInt(), SidebarModel::SectionHeaderRow);
        QCOMPARE(sidebar.data(sidebar.index(5, 0), SidebarModel::RowTypeRole).toInt(), SidebarModel::FlatFeedRow);
        QCOMPARE(sidebar.data(sidebar.index(5, 0), Qt::DisplayRole).toString(), QStringLiteral("Feed A1"));
        QVERIFY(!sidebar.data(QModelIndex(), SidebarModel::TitleRole).isValid());
        QVERIFY(!sidebar.data(sidebar.index(999, 0), SidebarModel::TitleRole).isValid());
        QVERIFY(!sidebar.data(sidebar.index(0, 0), 9999).isValid());
        QCOMPARE(sidebar.rowCount(sidebar.index(0, 0)), 0);

        QSignalSpy insertSpy(&sidebar, &QAbstractItemModel::rowsInserted);
        QSignalSpy removeSpy(&sidebar, &QAbstractItemModel::rowsRemoved);
        QSignalSpy dataSpy(&sidebar, &QAbstractItemModel::dataChanged);

        // Expand Alpha (2 feeds)
        sidebar.toggleCategoryExpanded(1);
        QCOMPARE(sidebar.rowCount(), 10);
        QCOMPARE(insertSpy.count(), 1);
        QCOMPARE(insertSpy.at(0).at(1).toInt(), 3);
        QCOMPARE(insertSpy.at(0).at(2).toInt(), 4);
        QCOMPARE(sidebar.data(sidebar.index(2, 0), SidebarModel::ExpandedRole).toBool(), true);
        QCOMPARE(sidebar.data(sidebar.index(3, 0), SidebarModel::RowTypeRole).toInt(), SidebarModel::NestedFeedRow);
        QCOMPARE(sidebar.data(sidebar.index(3, 0), SidebarModel::ItemIdRole).toLongLong(), qint64(10));
        QCOMPARE(sidebar.data(sidebar.index(4, 0), SidebarModel::ItemIdRole).toLongLong(), qint64(11));
        QCOMPARE(dataSpy.count(), 1);

        // Collapse Alpha
        sidebar.toggleCategoryExpanded(1);
        QCOMPARE(sidebar.rowCount(), 8);
        QCOMPARE(removeSpy.count(), 1);
        QCOMPARE(removeSpy.at(0).at(1).toInt(), 3);
        QCOMPARE(removeSpy.at(0).at(2).toInt(), 4);
        QCOMPARE(sidebar.data(sidebar.index(2, 0), SidebarModel::ExpandedRole).toBool(), false);

        // Unknown category toggle is a no-op
        sidebar.toggleCategoryExpanded(999);
        QCOMPARE(sidebar.rowCount(), 8);
    }

    void testInPlaceUpdatesDebounceAndReset()
    {
        SyncEngine syncEngine;
        SidebarModel sidebar(&syncEngine);

        sidebar.toggleCategoryExpanded(1);
        QCOMPARE(sidebar.rowCount(), 10);

        QSignalSpy resetSpy(&sidebar, &QAbstractItemModel::modelReset);
        QSignalSpy dataSpy(&sidebar, &QAbstractItemModel::dataChanged);

        // Icon update via SyncEngine updates both nested and flat feed rows in-place (no reset)
        emit syncEngine.feedIconUpdated(10);
        QCOMPARE(resetSpy.count(), 0);
        QCOMPARE(dataSpy.count(), 2);
        QCOMPARE(sidebar.data(sidebar.index(3, 0), SidebarModel::HasIconRole).toBool(), true);
        QCOMPARE(sidebar.data(sidebar.index(7, 0), SidebarModel::HasIconRole).toBool(), true);

        // Unread count update is debounced by 50ms and updates category + nested + flat rows in-place
        dataSpy.clear();
        DatabaseManager::instance().markAsRead(1, true);
        QCOMPARE(dataSpy.count(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(dataSpy.count() >= 3, 2000);
        QCOMPARE(resetSpy.count(), 0);
        QCOMPARE(sidebar.data(sidebar.index(2, 0), SidebarModel::UnreadCountRole).toInt(), 0);
        QCOMPARE(sidebar.data(sidebar.index(3, 0), SidebarModel::UnreadCountRole).toInt(), 0);

        // Rename category and feed keeps structure -> in-place dataChanged, no modelReset
        dataSpy.clear();
        DatabaseManager::instance().saveCategories({{1, QStringLiteral("Alpha Renamed"), 0}});
        DatabaseManager::instance().saveFeeds({{10, QStringLiteral("Feed A1 Renamed"), {}, {}, 1, 0, 9, false}});
        emit syncEngine.articlesUpdated(false);
        QCOMPARE(resetSpy.count(), 0);
        QVERIFY(dataSpy.count() >= 3);
        QCOMPARE(sidebar.data(sidebar.index(2, 0), SidebarModel::TitleRole).toString(), QStringLiteral("Alpha Renamed"));
        QCOMPARE(sidebar.data(sidebar.index(3, 0), SidebarModel::TitleRole).toString(), QStringLiteral("Feed A1 Renamed"));
        QCOMPARE(sidebar.data(sidebar.index(3, 0), SidebarModel::IconIdRole).toLongLong(), qint64(9));

        // Category change triggers rebuild while preserving expanded state
        DatabaseManager::instance().saveFeeds({{10, QStringLiteral("Feed A1 Renamed"), {}, {}, 2, 0, 9, false}});
        sidebar.refresh();
        QCOMPARE(resetSpy.count(), 1);
        QCOMPARE(sidebar.data(sidebar.index(2, 0), SidebarModel::ExpandedRole).toBool(), true);
    }

    void testLargeIdCategoryNavigation()
    {
        DatabaseManager::instance().clearAllData();
        DatabaseManager::instance().saveCategories({
            {1, QStringLiteral("A-First"), 0},
            {3000000000LL, QStringLiteral("B-LargeId"), 0}
        });

        SidebarModel sidebar;
        QCOMPARE(sidebar.getNextCategoryId(-1), qint64(1));
        QCOMPARE(sidebar.getNextCategoryId(1), qint64(3000000000LL));
        QCOMPARE(sidebar.getNextCategoryId(3000000000LL), qint64(-1));

        QCOMPARE(sidebar.getPreviousCategoryId(-1), qint64(3000000000LL));
        QCOMPARE(sidebar.getPreviousCategoryId(3000000000LL), qint64(1));
        QCOMPARE(sidebar.getPreviousCategoryId(1), qint64(-1));

        DatabaseManager::instance().clearAllData();
        sidebar.refresh();
        QCOMPARE(sidebar.getNextCategoryId(-1), qint64(-1));
        QCOMPARE(sidebar.getPreviousCategoryId(-1), qint64(-1));
    }
};

QTEST_GUILESS_MAIN(SidebarModelTest)
#include "SidebarModelTest.moc"
