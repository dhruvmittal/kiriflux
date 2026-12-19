#include <QtTest>
#include "../src/core/ArticleListModel.h"
#include "../src/core/DatabaseManager.h"
#include "../src/core/SyncEngine.h"
#include "../src/core/kiriflux.h"

class ArticleListModelTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void testInitialState();
    void testFilter();
    void testCurrentFeed();
    void testMarkRead();
    void testToggleStarred();
    void testGetMap();
    void testMarkAllAsRead();
    void testMarkAllAsReadLazyLoading();
    void testMarkArticlesAsReadByIds();
    void testGetByIdEdgeCases();
    void testCategoryFilter();
    void testArticleContentUpdated();
    void testDataRoles();
    void testWiggleRoom();
    void testMarkReadUpToAndIdAt();
    void testRefreshDuplicateSafety();
    void testFeedIconUpdated();
    void testBackgroundRefreshEvaporationGuard();
    void testPrunedCurrentFeedResets();
    void testPrunedCurrentCategoryResets();
    void testSyncEngineInjection();
    void testContinuousFlowInheritanceAndPruning();
    void testContinuousFlowPrunedAndLoadRevert();
    void testSearchQueryAndPaginationAndBulkGuard();
    void testMarkOlderThanAndUndo();
    void testAutoFullContentFeeds();

private:
    void seedData();
};

void ArticleListModelTest::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
    // Initialize DB in memory
    DatabaseManager::instance().initWithPath(QStringLiteral(":memory:"));
}

void ArticleListModelTest::init()
{
    seedData();
}

void ArticleListModelTest::seedData()
{
    DatabaseManager::instance().clearAllData();
    
    Feed f10{10, "F10", "u10", "f10", 1, 0};
    Feed f20{20, "F20", "u20", "f20", 1, 0};
    DatabaseManager::instance().saveFeeds({f10, f20});

    Article a1;
    a1.id = 1; a1.feedId = 10; a1.title = "A1"; a1.status = ArticleStatus::Unread; a1.starred = false;
    Article a2;
    a2.id = 2; a2.feedId = 10; a2.title = "A2"; a2.status = ArticleStatus::Read; a2.starred = true;
    Article a3;
    a3.id = 3; a3.feedId = 20; a3.title = "A3"; a3.status = ArticleStatus::Unread; a3.starred = true;

    DatabaseManager::instance().saveArticles({a1, a2, a3});
}

void ArticleListModelTest::testInitialState()
{
    ArticleListModel model;
    model.setFilterMode("all");
    QCOMPARE(model.rowCount(), 3);
}

void ArticleListModelTest::testFilter()
{
    ArticleListModel model;
    model.setFilterMode("unread");
    QCOMPARE(model.rowCount(), 2); // A1, A3

    model.setFilterMode("starred");
    QCOMPARE(model.rowCount(), 2); // A2, A3

    model.setFilterMode("all");
    QCOMPARE(model.rowCount(), 3);
}

void ArticleListModelTest::testMarkRead()
{
    ArticleListModel model;
    model.setFilterMode("all");
    QSignalSpy spy(&model, &ArticleListModel::dataChanged);
    
    // Find A1 (id 1)
    int a1Idx = -1;
    for (int i=0; i<model.rowCount(); ++i) {
        if (model.data(model.index(i, 0), ArticleListModel::IdRole).toLongLong() == qint64(1)) {
            a1Idx = i;
            break;
        }
    }
    QVERIFY(a1Idx != -1);

    model.markAsRead(a1Idx, true);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(model.data(model.index(a1Idx, 0), ArticleListModel::StatusRole).toString(), QString("read"));
    
    auto dbArticle = DatabaseManager::instance().getArticleById(1);
    QCOMPARE(dbArticle->status, ArticleStatus::Read);
}

void ArticleListModelTest::testToggleStarred()
{
    ArticleListModel model;
    model.setFilterMode("all");
    QSignalSpy spy(&model, &ArticleListModel::dataChanged);
    
    model.toggleStarred(0); // Toggle whoever is first
    QCOMPARE(spy.count(), 1);
}

void ArticleListModelTest::testGetMap()
{
    ArticleListModel model;
    model.setFilterMode("all");
    QVariantMap map = model.get(0);
    QVERIFY(map.contains("id"));
    QVERIFY(map.contains("title"));
}

void ArticleListModelTest::testCurrentFeed()
{
    ArticleListModel model;
    model.setFilterMode("all");
    model.setCurrentFeedId(10);
    QCOMPARE(model.rowCount(), 2); // A1, A2

    model.setCurrentFeedId(20);
    QCOMPARE(model.rowCount(), 1); // A3

    model.setCurrentFeedId(-1);
    QCOMPARE(model.rowCount(), 3);
}

void ArticleListModelTest::testMarkAllAsRead()
{
    ArticleListModel model;
    model.setFilterMode("unread");
    QCOMPARE(model.rowCount(), 2);
    
    QSignalSpy spy(&model, &ArticleListModel::dataChanged);
    model.markAllAsRead();
    
    // Both unread articles should be marked read
    QCOMPARE(spy.count(), 2);
    
    // Now they shouldn't show up in unread filter if we refresh (force hard reset to bypass evaporation guard)
    model.refresh(true);
    QCOMPARE(model.rowCount(), 0);
}

void ArticleListModelTest::testMarkAllAsReadLazyLoading()
{
    bool prevLazy = Settings::self()->lazyLoadingEnabled();
    int prevBatch = Settings::self()->lazyLoadingBatchSize();

    // In seedData(), there are 2 unread articles (id 1, id 3)
    // Add 13 more unread articles so we have 15 unread in DB
    QList<Article> extraArticles;
    for (int i = 4; i <= 16; ++i) {
        Article a;
        a.id = i;
        a.feedId = 10;
        a.title = QString("A%1").arg(i);
        a.status = ArticleStatus::Unread;
        a.starred = false;
        extraArticles.append(a);
    }
    DatabaseManager::instance().saveArticles(extraArticles);

    Settings::self()->setLazyLoadingEnabled(true);
    Settings::self()->setLazyLoadingBatchSize(10);

    ArticleListModel model;
    model.setFilterMode("unread");
    // Initial batch loaded in memory is only 10 articles
    QCOMPARE(model.rowCount(), 10);
    QVERIFY(model.canFetchMore(QModelIndex()));

    // Mark all as read should mark all 15 articles in the database
    model.markAllAsRead();

    // Verify all articles in DB are now read
    QList<Article> unreadInDb = DatabaseManager::instance().getArticles(-1, -1, ArticleStatus::Unread);
    QCOMPARE(unreadInDb.size(), 0);

    // Verify in-memory articles were marked read
    for (int i = 0; i < model.rowCount(); ++i) {
        QCOMPARE(model.data(model.index(i, 0), ArticleListModel::StatusRole).toString(), QStringLiteral("read"));
    }

    // Refreshing should show 0 unread
    model.refresh(true);
    QCOMPARE(model.rowCount(), 0);

    // Restore settings
    Settings::self()->setLazyLoadingEnabled(prevLazy);
    Settings::self()->setLazyLoadingBatchSize(prevBatch);
}

void ArticleListModelTest::testMarkArticlesAsReadByIds()
{
    ArticleListModel model;
    model.setFilterMode("all");

    QSignalSpy spy(&model, &ArticleListModel::dataChanged);
    model.markArticlesAsReadByIds({1, 3}, true);

    // Both A1 (id 1) and A3 (id 3) should have had dataChanged emitted
    QCOMPARE(spy.count(), 2);

    auto dbA1 = DatabaseManager::instance().getArticleById(1);
    auto dbA3 = DatabaseManager::instance().getArticleById(3);
    QVERIFY(dbA1.has_value());
    QVERIFY(dbA3.has_value());
    QCOMPARE(dbA1->status, ArticleStatus::Read);
    QCOMPARE(dbA3->status, ArticleStatus::Read);
}

void ArticleListModelTest::testGetByIdEdgeCases()
{
    ArticleListModel model;
    model.setFilterMode("all");
    
    // Existing ID
    QVariantMap map = model.getById(1);
    QVERIFY(!map.isEmpty());
    QCOMPARE(map["title"].toString(), QString("A1"));
    QCOMPARE(map["status"].toString(), QStringLiteral("unread"));
    
    // Non-existent ID
    QVariantMap map2 = model.getById(999);
    QVERIFY(map2.isEmpty());
    
    // Fallback getById (simulate article not in model but in DB)
    model.setCurrentFeedId(20); // Model now only has A3 (ID=3)
    QVariantMap fallbackMap = model.getById(1); // A1 is in DB, not in model
    QCOMPARE(fallbackMap["title"].toString(), QStringLiteral("A1"));
    QCOMPARE(fallbackMap["isRead"].toBool(), false);
    QCOMPARE(fallbackMap["status"].toString(), QStringLiteral("unread"));

    QVariantMap fallbackReadMap = model.getById(2); // A2 is in DB, read
    QCOMPARE(fallbackReadMap["isRead"].toBool(), true);
    QCOMPARE(fallbackReadMap["status"].toString(), QStringLiteral("read"));
}

void ArticleListModelTest::testCategoryFilter()
{
    // Need to insert a category and associate it
    Category c100{100, "Tech", 1};
    DatabaseManager::instance().saveCategories({c100});
    // Associate F10 with Category 100
    Feed f10{10, "F10", "u10", "f10", 100, 1};
    DatabaseManager::instance().saveFeeds({f10});
    
    ArticleListModel model;
    
    QSignalSpy categorySpy(&model, &ArticleListModel::currentCategoryIdChanged);
    QSignalSpy nameSpy(&model, &ArticleListModel::currentNameChanged);
    
    model.setCurrentCategoryId(100);
    QCOMPARE(model.currentCategoryId(), 100);
    QCOMPARE(model.currentFeedId(), -1);
    QCOMPARE(categorySpy.count(), 1);
    QCOMPARE(nameSpy.count(), 1);
    
    // Check currentName fallback
    QCOMPARE(model.currentName(), QStringLiteral("Tech"));
    
    // Should show A1 and A2 which belong to F10 -> C100
    QCOMPARE(model.rowCount(), 2);
}

void ArticleListModelTest::testArticleContentUpdated()
{
    ArticleListModel model;
    QSignalSpy dataSpy(&model, &ArticleListModel::dataChanged);
    
    // Modify DB behind the model's back
    DatabaseManager::instance().markAsRead(1, true); // Change status or content
    
    model.onArticleContentUpdated(1); // Simulate SyncEngine emitting this for A1
    
    QCOMPARE(dataSpy.count(), 1);
}

void ArticleListModelTest::testDataRoles()
{
    ArticleListModel model;
    model.setFilterMode("all");
    
    QModelIndex idx;
    for (int i = 0; i < model.rowCount(); ++i) {
        if (model.data(model.index(i, 0), ArticleListModel::IdRole).toLongLong() == 1) {
            idx = model.index(i, 0);
            break;
        }
    }
    QVERIFY(idx.isValid());
    
    // Test Qt::DisplayRole
    QCOMPARE(model.data(idx, Qt::DisplayRole).toString(), QStringLiteral("A1"));
    
    // Test invalid role
    QVERIFY(!model.data(idx, 9999).isValid());
    
    // Test invalid index
    QVERIFY(!model.data(model.index(999, 0), Qt::DisplayRole).isValid());
}

void ArticleListModelTest::testWiggleRoom()
{
    // Seed 150 articles
    DatabaseManager::instance().clearAllData();
    Feed f1{1, "F1", "u1", "f1", 1, 0};
    DatabaseManager::instance().saveFeeds({f1});

    QList<Article> articles;
    for (int i = 1; i <= 150; ++i) {
        Article a;
        a.id = i;
        a.feedId = 1;
        a.title = QString("Article %1").arg(i);
        a.status = ArticleStatus::Unread;
        a.publishedAt = QDateTime::currentDateTime().addSecs(i); // ascending
        articles.append(a);
    }
    DatabaseManager::instance().saveArticles(articles);

    // Enable lazy loading
    Settings::self()->setLazyLoadingEnabled(true);
    Settings::self()->setLazyLoadingBatchSize(50);

    ArticleListModel model;
    model.setFilterMode("all");
    
    // Verify only 50 loaded
    QCOMPARE(model.rowCount(), 50);
    
    // Verify fetchMore loads next 50
    model.fetchMore(QModelIndex());
    QCOMPARE(model.rowCount(), 100);

    // Programmatically inject 10 new articles
    QList<Article> newArticles;
    for (int i = 151; i <= 160; ++i) {
        Article a;
        a.id = i;
        a.feedId = 1;
        a.title = QString("Article %1").arg(i);
        a.status = ArticleStatus::Unread;
        a.publishedAt = QDateTime::currentDateTime().addSecs(i + 1000); // newer
        newArticles.append(a);
    }
    DatabaseManager::instance().saveArticles(newArticles);

    // Trigger background sync (forceReset = false)
    model.refresh(false);

    // Model should now have 110 items (100 originally loaded + 10 new)
    QCOMPARE(model.rowCount(), 110);
    
    // Clean up
    Settings::self()->setLazyLoadingEnabled(false);
}

void ArticleListModelTest::testMarkReadUpToAndIdAt()
{
    DatabaseManager::instance().clearAllData();
    Feed f1{1, "F1", "u1", "f1", 1, 0};
    DatabaseManager::instance().saveFeeds({f1});

    QList<Article> articles;
    const QDateTime base = QDateTime::currentDateTimeUtc();
    for (int i = 1; i <= 4; ++i) {
        Article a;
        a.id = i;
        a.feedId = 1;
        a.title = QString("A%1").arg(i);
        a.status = ArticleStatus::Unread;
        a.publishedAt = base.addSecs(i);
        articles.append(a);
    }
    DatabaseManager::instance().saveArticles(articles);

    ArticleListModel model;
    model.setFilterMode("all");
    QCOMPARE(model.rowCount(), 4);
    QCOMPARE(model.idAt(-1), qint64(-1));
    QCOMPARE(model.idAt(99), qint64(-1));
    QCOMPARE(model.idAt(0), qint64(4));

    model.markReadUpTo(2);
    QCOMPARE(DatabaseManager::instance().getArticleById(4)->status, ArticleStatus::Read);
    QCOMPARE(DatabaseManager::instance().getArticleById(3)->status, ArticleStatus::Read);
    QCOMPARE(DatabaseManager::instance().getArticleById(2)->status, ArticleStatus::Unread);
    QCOMPARE(DatabaseManager::instance().getArticleById(1)->status, ArticleStatus::Unread);
}

void ArticleListModelTest::testRefreshDuplicateSafety()
{
    DatabaseManager::instance().clearAllData();
    Feed f1{1, "F1", "u1", "f1", 1, 0};
    DatabaseManager::instance().saveFeeds({f1});

    const QDateTime base = QDateTime::currentDateTimeUtc();
    Article a1; a1.id = 1; a1.feedId = 1; a1.title = "One"; a1.status = ArticleStatus::Unread; a1.publishedAt = base.addSecs(10);
    Article a2; a2.id = 2; a2.feedId = 1; a2.title = "Two"; a2.status = ArticleStatus::Unread; a2.publishedAt = base.addSecs(20);
    DatabaseManager::instance().saveArticles({a1, a2});

    ArticleListModel model;
    model.setFilterMode("all");
    QCOMPARE(model.rowCount(), 2);

    // Move article 1 ahead of article 2 by updating its publishedAt in DB
    a1.publishedAt = base.addSecs(30);
    DatabaseManager::instance().saveArticles({a1});

    model.refresh(false);
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(model.idAt(0), qint64(1));
    QCOMPARE(model.idAt(1), qint64(2));
}

void ArticleListModelTest::testFeedIconUpdated()
{
    ArticleListModel model;
    model.setFilterMode("all");
    QSignalSpy spy(&model, &ArticleListModel::dataChanged);

    model.onFeedIconUpdated(10);
    QCOMPARE(spy.count(), 2); // A1 and A2 belong to feed 10
    QCOMPARE(model.getById(1)["feedHasIcon"].toBool(), true);
}

void ArticleListModelTest::testBackgroundRefreshEvaporationGuard()
{
    DatabaseManager::instance().clearAllData();
    Feed f10{10, "F10", "u10", "f10", 1, 0};
    DatabaseManager::instance().saveFeeds({f10});

    const QDateTime base = QDateTime::currentDateTimeUtc();
    Article a1; a1.id = 1; a1.feedId = 10; a1.title = "A1"; a1.status = ArticleStatus::Unread; a1.publishedAt = base.addSecs(30);
    Article a2; a2.id = 2; a2.feedId = 10; a2.title = "A2"; a2.status = ArticleStatus::Unread; a2.publishedAt = base.addSecs(20);
    Article a3; a3.id = 3; a3.feedId = 10; a3.title = "A3"; a3.status = ArticleStatus::Unread; a3.publishedAt = base.addSecs(10);
    DatabaseManager::instance().saveArticles({a1, a2, a3});

    ArticleListModel model;
    model.setFilterMode(QStringLiteral("unread"));
    QCOMPARE(model.rowCount(), 3);

    // Mark A1 read locally (protected by Evaporation Guard until forceReset)
    model.markAsReadById(1, true);
    QCOMPARE(model.rowCount(), 3);
    QCOMPARE(model.data(model.index(0, 0), ArticleListModel::StatusRole).toString(), QStringLiteral("read"));

    // Mark A2 read in DB as if synced from server
    DatabaseManager::instance().markAsRead(2, true, false);

    // Background refresh (forceReset = false) removes server-read A2, keeps locally-read A1 and unread A3
    model.refresh(false);
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(model.idAt(0), qint64(1));
    QCOMPARE(model.idAt(1), qint64(3));

    // Manual/hard refresh clears the Evaporation Guard
    model.refresh(true);
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(model.idAt(0), qint64(3));
}

void ArticleListModelTest::testPrunedCurrentFeedResets()
{
    ArticleListModel model;
    model.setFilterMode(QStringLiteral("all"));
    model.setCurrentFeedId(10);
    QCOMPARE(model.currentFeedId(), qint64(10));
    QCOMPARE(model.currentName(), QStringLiteral("F10"));
    QCOMPARE(model.rowCount(), 2);

    QSignalSpy feedIdSpy(&model, &ArticleListModel::currentFeedIdChanged);
    QSignalSpy nameSpy(&model, &ArticleListModel::currentNameChanged);

    // Prune feed 10, keeping only feed 20
    Feed f20{20, "F20", "u20", "f20", 1, 0};
    DatabaseManager::instance().saveFeeds({f20}, true);

    model.refresh(false);
    QCOMPARE(model.currentFeedId(), qint64(-1));
    QCOMPARE(feedIdSpy.count(), 1);
    QCOMPARE(nameSpy.count(), 1);
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(model.idAt(0), qint64(3));
}

void ArticleListModelTest::testPrunedCurrentCategoryResets()
{
    Category c100{100, "Tech", 0};
    DatabaseManager::instance().saveCategories({c100});
    Feed f10{10, "F10", "u10", "f10", 100, 0};
    DatabaseManager::instance().saveFeeds({f10});

    ArticleListModel model;
    model.setFilterMode(QStringLiteral("all"));
    model.setCurrentCategoryId(100);
    QCOMPARE(model.currentCategoryId(), qint64(100));

    QSignalSpy catIdSpy(&model, &ArticleListModel::currentCategoryIdChanged);
    QSignalSpy nameSpy(&model, &ArticleListModel::currentNameChanged);

    DatabaseManager::instance().saveCategories({}, true);

    model.refresh(false);
    QCOMPARE(model.currentCategoryId(), qint64(-1));
    QCOMPARE(catIdSpy.count(), 1);
    QCOMPARE(nameSpy.count(), 1);
}

void ArticleListModelTest::testSyncEngineInjection()
{
    SyncEngine syncEngine;
    ArticleListModel model(&syncEngine);
    model.setFilterMode(QStringLiteral("all"));
    QCOMPARE(model.rowCount(), 3);

    // Verify mark/star mutations enqueue pending actions in DB and call schedulePush safely
    model.markAsReadById(1, true);
    QCOMPARE(DatabaseManager::instance().getArticleById(1)->status, ArticleStatus::Read);
    model.toggleStarredById(1);
    QCOMPARE(DatabaseManager::instance().getArticleById(1)->starred, true);
    QVERIFY(!DatabaseManager::instance().getPendingActions().isEmpty());

    // Verify SyncEngine signals trigger model updates
    QSignalSpy dataSpy(&model, &ArticleListModel::dataChanged);
    emit syncEngine.feedIconUpdated(10);
    QCOMPARE(dataSpy.count(), 2);

    Article a4;
    a4.id = 4; a4.feedId = 20; a4.title = "A4"; a4.status = ArticleStatus::Unread;
    DatabaseManager::instance().saveArticles({a4});
    emit syncEngine.articlesUpdated(false);
    QCOMPARE(model.rowCount(), 4);
}

void ArticleListModelTest::testContinuousFlowInheritanceAndPruning()
{
    Settings::self()->setContinuousFlowScopes({});
    Settings::self()->save();

    Category c1{1, QStringLiteral("Comics"), 0};
    Category c10{10, QStringLiteral("News"), 0};
    DatabaseManager::instance().saveCategories({c1, c10});

    Feed f10{10, QStringLiteral("XKCD"), {}, {}, 1, 0};
    Feed f20{20, QStringLiteral("SMBC"), {}, {}, 1, 0};
    Feed f30{30, QStringLiteral("Other"), {}, {}, 10, 0};
    Feed f40{40, QStringLiteral("NoCat"), {}, {}, 0, 0};
    DatabaseManager::instance().saveFeeds({f10, f20, f30, f40});

    ArticleListModel model;
    QSignalSpy flowSpy(&model, &ArticleListModel::continuousFlowChanged);

    // 1. Default is false everywhere
    QCOMPARE(model.continuousFlow(), false);
    model.setCurrentCategoryId(1);
    QCOMPARE(model.continuousFlow(), false);
    QCOMPARE(flowSpy.count(), 1);
    model.setCurrentFeedId(10);
    QCOMPARE(model.continuousFlow(), false);
    QCOMPARE(flowSpy.count(), 2);

    // 2. Toggle Category 1 ON -> stored as c:1:1; child feeds inherit ON; Category 10 stays OFF
    model.setCurrentCategoryId(1);
    flowSpy.clear();
    model.toggleContinuousFlow();
    QCOMPARE(model.continuousFlow(), true);
    QCOMPARE(flowSpy.count(), 1);
    QCOMPARE(Settings::self()->continuousFlowScopes(), QStringList{QStringLiteral("c:1:1")});

    model.setCurrentFeedId(10);
    QCOMPARE(model.continuousFlow(), true);
    model.setCurrentFeedId(20);
    QCOMPARE(model.continuousFlow(), true);
    model.setCurrentCategoryId(10);
    QCOMPARE(model.continuousFlow(), false); // no prefix collision between c:1 and c:10
    model.setCurrentFeedId(30);
    QCOMPARE(model.continuousFlow(), false);
    model.setCurrentFeedId(-1);
    QCOMPARE(model.continuousFlow(), false);

    // 3. Feed 10 overrides Category 1 OFF -> adds f:10:0; toggling back ON prunes redundant f:10:0
    model.setCurrentFeedId(10);
    model.toggleContinuousFlow();
    QCOMPARE(model.continuousFlow(), false);
    QCOMPARE(Settings::self()->continuousFlowScopes(),
             (QStringList{QStringLiteral("c:1:1"), QStringLiteral("f:10:0")}));
    // Sibling feed 20 still inherits ON from Category 1
    model.setCurrentFeedId(20);
    QCOMPARE(model.continuousFlow(), true);

    model.setCurrentFeedId(10);
    model.toggleContinuousFlow();
    QCOMPARE(model.continuousFlow(), true);
    QCOMPARE(Settings::self()->continuousFlowScopes(), QStringList{QStringLiteral("c:1:1")});

    // 4. Toggle All ON -> adds all:1; Feed 40 (no category) inherits All; Category 10 overrides OFF -> c:10:0
    model.setCurrentFeedId(-1);
    model.toggleContinuousFlow();
    QCOMPARE(model.continuousFlow(), true);
    QVERIFY(Settings::self()->continuousFlowScopes().contains(QStringLiteral("all:1")));

    model.setCurrentFeedId(40);
    QCOMPARE(model.continuousFlow(), true);

    model.setCurrentCategoryId(10);
    QCOMPARE(model.continuousFlow(), true);
    model.toggleContinuousFlow();
    QCOMPARE(model.continuousFlow(), false);
    QVERIFY(Settings::self()->continuousFlowScopes().contains(QStringLiteral("c:10:0")));
    model.setCurrentFeedId(30);
    QCOMPARE(model.continuousFlow(), false);

    // Toggling Category 10 back ON prunes c:10:0 (matches All=ON)
    model.setCurrentCategoryId(10);
    model.toggleContinuousFlow();
    QCOMPARE(model.continuousFlow(), true);
    QVERIFY(!Settings::self()->continuousFlowScopes().contains(QStringLiteral("c:10:0")));
    QVERIFY(!Settings::self()->continuousFlowScopes().contains(QStringLiteral("c:10:1")));

    // Toggling All back OFF prunes all:1
    model.setCurrentCategoryId(-1);
    model.toggleContinuousFlow();
    QCOMPARE(model.continuousFlow(), false);
    QVERIFY(!Settings::self()->continuousFlowScopes().contains(QStringLiteral("all:1")));
    QVERIFY(!Settings::self()->continuousFlowScopes().contains(QStringLiteral("all:0")));

    // Reset scopes
    Settings::self()->setContinuousFlowScopes({});
    Settings::self()->save();
}

void ArticleListModelTest::testContinuousFlowPrunedAndLoadRevert()
{
    Settings::self()->setContinuousFlowScopes({QStringLiteral("f:10:1"), QStringLiteral("c:100:1")});
    Settings::self()->save();

    Category c100{100, QStringLiteral("Tech"), 0};
    DatabaseManager::instance().saveCategories({c100});
    Feed f10{10, QStringLiteral("F10"), {}, {}, 100, 0};
    Feed f20{20, QStringLiteral("F20"), {}, {}, 100, 0};
    DatabaseManager::instance().saveFeeds({f10, f20});

    ArticleListModel model;
    model.setCurrentFeedId(10);
    QCOMPARE(model.continuousFlow(), true);

    // Pruning current feed emits continuousFlowChanged and falls back to All (false)
    QSignalSpy flowSpy(&model, &ArticleListModel::continuousFlowChanged);
    DatabaseManager::instance().saveFeeds({f20}, true);
    model.refresh(false);
    QCOMPARE(model.currentFeedId(), qint64(-1));
    QCOMPARE(model.continuousFlow(), false);
    QCOMPARE(flowSpy.count(), 1);

    // Pruning current category emits continuousFlowChanged and falls back to All (false)
    model.setCurrentCategoryId(100);
    QCOMPARE(model.continuousFlow(), true);
    flowSpy.clear();
    DatabaseManager::instance().saveCategories({}, true);
    model.refresh(false);
    QCOMPARE(model.currentCategoryId(), qint64(-1));
    QCOMPARE(model.continuousFlow(), false);
    QCOMPARE(flowSpy.count(), 1);

    // Settings::load() revert fires continuousFlowChanged
    model.setCurrentFeedId(-1);
    QCOMPARE(model.continuousFlow(), false);
    Settings::self()->setContinuousFlowScopes({QStringLiteral("all:1")});
    QCOMPARE(model.continuousFlow(), true);
    flowSpy.clear();
    QVERIFY(QMetaObject::invokeMethod(Settings::self(), "load"));
    QCOMPARE(model.continuousFlow(), false);
    QCOMPARE(flowSpy.count(), 1);

    // Reset scopes
    Settings::self()->setContinuousFlowScopes({});
    Settings::self()->save();
}

void ArticleListModelTest::testSearchQueryAndPaginationAndBulkGuard()
{
    DatabaseManager::instance().clearAllData();
    Feed f1{1, QStringLiteral("Tech"), {}, {}, 1, 0};
    DatabaseManager::instance().saveFeeds({f1});

    QList<Article> batch;
    const QDateTime base = QDateTime::currentDateTimeUtc();
    for (int i = 1; i <= 15; ++i) {
        Article a;
        a.id = i;
        a.feedId = 1;
        a.title = (i <= 12) ? QStringLiteral("Kiriflux Release %1").arg(i) : QStringLiteral("Other Post %1").arg(i);
        a.author = QStringLiteral("Tester");
        a.content = QStringLiteral("<p>Searchable body text %1</p>").arg(i);
        a.status = ArticleStatus::Unread;
        a.publishedAt = base.addSecs(i);
        batch.append(a);
    }
    DatabaseManager::instance().saveArticles(batch);

    Settings::self()->setLazyLoadingEnabled(true);
    Settings::self()->setLazyLoadingBatchSize(10);

    ArticleListModel model;
    model.setFilterMode(QStringLiteral("all"));
    QCOMPARE(model.rowCount(), 10);

    QSignalSpy searchSpy(&model, &ArticleListModel::searchQueryChanged);
    model.setSearchQuery(QStringLiteral("kirifl"));
    QCOMPARE(searchSpy.count(), 1);
    QCOMPARE(model.rowCount(), 10); // first lazy page of 12 matching

    // fetchMore must keep searchQuery active (should stop at 12, not 15)
    while (model.canFetchMore(QModelIndex())) {
        model.fetchMore(QModelIndex());
    }
    QCOMPARE(model.rowCount(), 12);

    // markReadUpTo must be a no-op while searchQuery is active
    model.markReadUpTo(5);
    QCOMPARE(DatabaseManager::instance().getUnreadArticleIds().size(), 15);

    // markAllAsRead while searching marks ONLY the 12 matching articles (leaving 3 non-matching unread)
    QSignalSpy bulkSpy(&model, &ArticleListModel::bulkMarkedRead);
    model.markAllAsRead();
    QCOMPARE(bulkSpy.count(), 1);
    QCOMPARE(bulkSpy.at(0).at(0).toInt(), 12);
    QCOMPARE(DatabaseManager::instance().getUnreadArticleIds().size(), 3);

    // Undo restores the 12 matching articles back to unread
    model.undoLastBulkMarkRead();
    QCOMPARE(DatabaseManager::instance().getUnreadArticleIds().size(), 15);

    // Clearing search restores all 15 and re-enables scroll-to-read + full-scope markAllAsRead
    model.setSearchQuery(QString());
    QCOMPARE(searchSpy.count(), 2);
    model.markReadUpTo(2);
    QCOMPARE(DatabaseManager::instance().getUnreadArticleIds().size(), 13);
    model.markAllAsRead();
    QCOMPARE(DatabaseManager::instance().getUnreadArticleIds().size(), 0);

    Settings::self()->setLazyLoadingEnabled(false);
}

void ArticleListModelTest::testMarkOlderThanAndUndo()
{
    DatabaseManager::instance().clearAllData();
    Feed f1{1, QStringLiteral("Feed 1"), {}, {}, 10, 0};
    Feed f2{2, QStringLiteral("Feed 2"), {}, {}, 10, 0};
    DatabaseManager::instance().saveFeeds({f1, f2});

    const QDateTime now = QDateTime::currentDateTimeUtc();
    Article a1; a1.id = 1; a1.feedId = 1; a1.title = QStringLiteral("F1 New"); a1.status = ArticleStatus::Unread; a1.publishedAt = now.addSecs(-60);
    Article a2; a2.id = 2; a2.feedId = 1; a2.title = QStringLiteral("F1 10d"); a2.status = ArticleStatus::Unread; a2.publishedAt = now.addDays(-10);
    Article a3; a3.id = 3; a3.feedId = 2; a3.title = QStringLiteral("F2 10d"); a3.status = ArticleStatus::Unread; a3.publishedAt = now.addDays(-10);
    DatabaseManager::instance().saveArticles({a1, a2, a3});

    ArticleListModel model;
    model.setFilterMode(QStringLiteral("unread"));
    model.setCurrentFeedId(1);
    QCOMPARE(model.rowCount(), 2);

    QSignalSpy bulkSpy(&model, &ArticleListModel::bulkMarkedRead);

    // Mark feed 1 older than 7 days -> marks only #2
    model.markOlderThanDays(7);
    QCOMPARE(bulkSpy.count(), 1);
    QCOMPARE(bulkSpy.at(0).at(0).toInt(), 1);
    QCOMPARE(DatabaseManager::instance().getArticleById(1)->status, ArticleStatus::Unread);
    QCOMPARE(DatabaseManager::instance().getArticleById(2)->status, ArticleStatus::Read);
    QCOMPARE(DatabaseManager::instance().getArticleById(3)->status, ArticleStatus::Unread);

    // Switch away, hard reset, then Undo -> restores #2 to Unread with pending_actions='unread'
    model.setCurrentFeedId(2);
    model.undoLastBulkMarkRead();
    QCOMPARE(DatabaseManager::instance().getArticleById(2)->status, ArticleStatus::Unread);
    model.setCurrentFeedId(1);
    QCOMPARE(model.rowCount(), 2);

    // Double-undo is a no-op
    model.undoLastBulkMarkRead();
    QCOMPARE(DatabaseManager::instance().getArticleById(2)->status, ArticleStatus::Unread);

    // Scoped markOlderThan on a non-active feed (feed 2 while viewing feed 1)
    bulkSpy.clear();
    model.markScopeOlderThanDays(2, -1, 7);
    QCOMPARE(bulkSpy.count(), 1);
    QCOMPARE(bulkSpy.at(0).at(0).toInt(), 1);
    QCOMPARE(DatabaseManager::instance().getArticleById(3)->status, ArticleStatus::Read);
    QCOMPARE(DatabaseManager::instance().getArticleById(1)->status, ArticleStatus::Unread);
}

void ArticleListModelTest::testAutoFullContentFeeds()
{
    Settings::self()->setAutoFullContentFeeds({});
    Settings::self()->save();

    ArticleListModel model;
    QSignalSpy spy(&model, &ArticleListModel::autoFullContentFeedsChanged);

    QVERIFY(!model.isAutoFullContentFeed(42));
    QVERIFY(!model.isAutoFullContentFeed(-1));

    model.toggleAutoFullContentFeed(42);
    QVERIFY(model.isAutoFullContentFeed(42));
    QVERIFY(!model.isAutoFullContentFeed(420));
    QCOMPARE(spy.count(), 1);

    model.toggleAutoFullContentFeed(42);
    QVERIFY(!model.isAutoFullContentFeed(42));
    QCOMPARE(spy.count(), 2);

    Settings::self()->setAutoFullContentFeeds({});
    Settings::self()->save();
}

QTEST_GUILESS_MAIN(ArticleListModelTest)
#include "ArticleListModelTest.moc"
