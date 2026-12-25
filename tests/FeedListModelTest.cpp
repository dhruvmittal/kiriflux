#include <QtTest>
#include <QSignalSpy>
#include "../src/core/FeedListModel.h"
#include "../src/core/DatabaseManager.h"
#include "../src/core/SyncEngine.h"

class FeedListModelTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void testModel();
    void testIconRoleAndUpdate();
    void testSyncEngineInjection();
    void testDebouncedUnreadCountsUpdate();
    void testInPlaceRefresh();
};

void FeedListModelTest::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
    DatabaseManager::instance().initWithPath(QStringLiteral(":memory:"));
}

void FeedListModelTest::init()
{
    DatabaseManager::instance().clearAllData();

    Feed f1{1, "F1", "u1", "f1", 10, 0, 77, false};
    DatabaseManager::instance().saveFeeds({f1});

    Article a1; a1.id = 1; a1.feedId = 1; a1.status = ArticleStatus::Unread;
    Article a2; a2.id = 2; a2.feedId = 1; a2.status = ArticleStatus::Unread;
    DatabaseManager::instance().saveArticles({a1, a2});
}

void FeedListModelTest::testModel()
{
    FeedListModel model;
    QCOMPARE(model.rowCount(), 1);
    
    QModelIndex validIdx = model.index(0, 0);
    QVERIFY(validIdx.isValid());
    
    QCOMPARE(model.data(validIdx, FeedListModel::IdRole).toLongLong(), 1);
    QCOMPARE(model.data(validIdx, FeedListModel::TitleRole).toString(), QString("F1"));
    QCOMPARE(model.data(validIdx, FeedListModel::SiteUrlRole).toString(), QString("u1"));
    QCOMPARE(model.data(validIdx, FeedListModel::FeedUrlRole).toString(), QString("f1"));
    QCOMPARE(model.data(validIdx, FeedListModel::CategoryIdRole).toLongLong(), 10);
    QCOMPARE(model.data(validIdx, FeedListModel::UnreadCountRole).toInt(), 2);
    QCOMPARE(model.data(validIdx, FeedListModel::IconIdRole).toLongLong(), 77);
    QCOMPARE(model.data(validIdx, FeedListModel::HasIconRole).toBool(), false);
    QCOMPARE(model.data(validIdx, Qt::DisplayRole).toString(), QString("F1"));
    
    QVERIFY(!model.data(QModelIndex(), FeedListModel::TitleRole).isValid());
    QVERIFY(!model.data(model.index(999, 0), FeedListModel::TitleRole).isValid());
    QVERIFY(!model.data(validIdx, 9999).isValid());
    QCOMPARE(model.rowCount(validIdx), 0);
}

void FeedListModelTest::testIconRoleAndUpdate()
{
    FeedListModel model;
    const QModelIndex idx = model.index(0, 0);
    QCOMPARE(model.data(idx, FeedListModel::HasIconRole).toBool(), false);

    QSignalSpy spy(&model, &FeedListModel::dataChanged);
    model.onFeedIconUpdated(1);

    QCOMPARE(spy.count(), 1);
    QCOMPARE(model.data(idx, FeedListModel::HasIconRole).toBool(), true);
}

void FeedListModelTest::testSyncEngineInjection()
{
    SyncEngine syncEngine;
    FeedListModel model(&syncEngine);
    QCOMPARE(model.rowCount(), 1);

    QSignalSpy iconSpy(&model, &FeedListModel::dataChanged);
    emit syncEngine.feedIconUpdated(1);
    QCOMPARE(iconSpy.count(), 1);
    QCOMPARE(model.data(model.index(0, 0), FeedListModel::HasIconRole).toBool(), true);

    Feed f2{2, "F2", "u2", "f2", 10, 0, 0, false};
    DatabaseManager::instance().saveFeeds({f2});
    emit syncEngine.articlesUpdated(false);
    QCOMPARE(model.rowCount(), 2);
}

void FeedListModelTest::testDebouncedUnreadCountsUpdate()
{
    Feed f2{2, "F2", "u2", "f2", 10, 0, 0, false};
    DatabaseManager::instance().saveFeeds({f2});
    Article a3; a3.id = 3; a3.feedId = 2; a3.status = ArticleStatus::Unread;
    DatabaseManager::instance().saveArticles({a3});

    FeedListModel model;
    QCOMPARE(model.rowCount(), 2);

    QSignalSpy spy(&model, &FeedListModel::dataChanged);
    DatabaseManager::instance().markAsRead(1, true);
    QCOMPARE(spy.count(), 0); // Debounced by 50ms timer

    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 2000);
    const auto args = spy.takeFirst();
    const QModelIndex topLeft = args.at(0).toModelIndex();
    const QList<int> roles = args.at(2).value<QList<int>>();
    QCOMPARE(model.data(topLeft, FeedListModel::IdRole).toLongLong(), qint64(1));
    QCOMPARE(roles, QList<int>{FeedListModel::UnreadCountRole});
    QCOMPARE(model.data(model.index(0, 0), FeedListModel::UnreadCountRole).toInt(), 1);
    QCOMPARE(model.data(model.index(1, 0), FeedListModel::UnreadCountRole).toInt(), 1);
}

void FeedListModelTest::testInPlaceRefresh()
{
    FeedListModel model;
    QCOMPARE(model.rowCount(), 1);

    QSignalSpy resetSpy(&model, &FeedListModel::modelReset);
    QSignalSpy dataSpy(&model, &FeedListModel::dataChanged);

    Feed f1Updated{1, "F1 Renamed", "u1", "f1", 10, 0, 77, false};
    DatabaseManager::instance().saveFeeds({f1Updated});
    model.refresh();

    QCOMPARE(resetSpy.count(), 0);
    QCOMPARE(dataSpy.count(), 1);
    QCOMPARE(model.data(model.index(0, 0), FeedListModel::TitleRole).toString(), QString("F1 Renamed"));
}

QTEST_GUILESS_MAIN(FeedListModelTest)
#include "FeedListModelTest.moc"
