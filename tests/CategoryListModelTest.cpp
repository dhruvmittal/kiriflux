#include <QtTest>
#include <QSignalSpy>
#include "../src/core/CategoryListModel.h"
#include "../src/core/DatabaseManager.h"
#include "../src/core/SyncEngine.h"

class CategoryListModelTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void testModel();
    void testLargeIdNavigation();
    void testSyncEngineInjection();
    void testDebouncedUnreadCountsUpdate();
    void testInPlaceRefresh();
};

void CategoryListModelTest::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
    DatabaseManager::instance().initWithPath(QStringLiteral(":memory:"));
}

void CategoryListModelTest::init()
{
    DatabaseManager::instance().clearAllData();

    Category c1{1, "A-First", 10};
    Category c2{3000000000LL, "B-LargeId", 0};
    DatabaseManager::instance().saveCategories({c1, c2});
}

void CategoryListModelTest::testModel()
{
    CategoryListModel model;
    QCOMPARE(model.rowCount(), 2);
    
    QModelIndex validIdx = model.index(0, 0);
    QVERIFY(validIdx.isValid());
    
    QCOMPARE(model.data(validIdx, CategoryListModel::IdRole).toLongLong(), qint64(1));
    QCOMPARE(model.data(validIdx, CategoryListModel::TitleRole).toString(), QString("A-First"));
    QCOMPARE(model.data(validIdx, CategoryListModel::UnreadCountRole).toInt(), 0);
    
    QVERIFY(!model.data(QModelIndex(), CategoryListModel::TitleRole).isValid());
    QVERIFY(!model.data(model.index(999, 0), CategoryListModel::TitleRole).isValid());
    QVERIFY(!model.data(validIdx, 9999).isValid());
    QCOMPARE(model.rowCount(validIdx), 0);
}

void CategoryListModelTest::testLargeIdNavigation()
{
    CategoryListModel model;
    QCOMPARE(model.getNextCategoryId(-1), qint64(1));
    QCOMPARE(model.getNextCategoryId(1), qint64(3000000000LL));
    QCOMPARE(model.getNextCategoryId(3000000000LL), qint64(-1));

    QCOMPARE(model.getPreviousCategoryId(-1), qint64(3000000000LL));
    QCOMPARE(model.getPreviousCategoryId(3000000000LL), qint64(1));
    QCOMPARE(model.getPreviousCategoryId(1), qint64(-1));
}

void CategoryListModelTest::testSyncEngineInjection()
{
    SyncEngine syncEngine;
    CategoryListModel model(&syncEngine);
    QCOMPARE(model.rowCount(), 2);

    Category c3{2, "C-New", 0};
    DatabaseManager::instance().saveCategories({c3});
    emit syncEngine.articlesUpdated(false);
    QCOMPARE(model.rowCount(), 3);
}

void CategoryListModelTest::testDebouncedUnreadCountsUpdate()
{
    Feed f1{10, "F1", "u1", "f1", 1, 0, 0, false};
    Feed f2{20, "F2", "u2", "f2", 3000000000LL, 0, 0, false};
    DatabaseManager::instance().saveFeeds({f1, f2});
    Article a1; a1.id = 1; a1.feedId = 10; a1.status = ArticleStatus::Unread;
    Article a2; a2.id = 2; a2.feedId = 10; a2.status = ArticleStatus::Unread;
    Article a3; a3.id = 3; a3.feedId = 20; a3.status = ArticleStatus::Unread;
    DatabaseManager::instance().saveArticles({a1, a2, a3});

    CategoryListModel model;
    QCOMPARE(model.rowCount(), 2);

    QSignalSpy spy(&model, &CategoryListModel::dataChanged);
    DatabaseManager::instance().markAsRead(1, true);
    QCOMPARE(spy.count(), 0); // Debounced by 50ms timer

    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 2000);
    const auto args = spy.takeFirst();
    const QModelIndex topLeft = args.at(0).toModelIndex();
    const QList<int> roles = args.at(2).value<QList<int>>();
    QCOMPARE(model.data(topLeft, CategoryListModel::IdRole).toLongLong(), qint64(1));
    QCOMPARE(roles, QList<int>{CategoryListModel::UnreadCountRole});
    QCOMPARE(model.data(model.index(0, 0), CategoryListModel::UnreadCountRole).toInt(), 1);
    QCOMPARE(model.data(model.index(1, 0), CategoryListModel::UnreadCountRole).toInt(), 1);
}

void CategoryListModelTest::testInPlaceRefresh()
{
    CategoryListModel model;
    QCOMPARE(model.rowCount(), 2);

    QSignalSpy resetSpy(&model, &CategoryListModel::modelReset);
    QSignalSpy dataSpy(&model, &CategoryListModel::dataChanged);

    Category c1Updated{1, "A-Renamed", 0};
    DatabaseManager::instance().saveCategories({c1Updated});
    model.refresh();

    QCOMPARE(resetSpy.count(), 0);
    QCOMPARE(dataSpy.count(), 1);
    QCOMPARE(model.data(model.index(0, 0), CategoryListModel::TitleRole).toString(), QString("A-Renamed"));
}

QTEST_GUILESS_MAIN(CategoryListModelTest)
#include "CategoryListModelTest.moc"
