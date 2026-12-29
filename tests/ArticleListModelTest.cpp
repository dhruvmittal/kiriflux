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
    void cleanupTestCase();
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
    void testLazyContentCacheAndMetadata();
    void testActiveArticleStateAndGranularSignals();
    void testSeenBeforePassedAndChannelIsolation();
    void testSessionScopePersistenceAndFallback();
    void testSortOrderAndIncrementalRefresh();
    void testMarkAboveAndBelowAsRead();
    void testRefreshPreservesActiveArticleAndScopeResetFlag();
    void testSearchSnippetsAndTotalCount();
    void testOpenArticlePolicyVsPassiveSelect();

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
    Settings::self()->setDefaults();
    Settings::self()->setLazyLoadingEnabled(false);
    Settings::self()->setLazyLoadingBatchSize(50);
    Settings::self()->setFilterMode(QStringLiteral("all"));
    Settings::self()->setContinuousFlowScopes({});
    Settings::self()->setAutoFullContentFeeds({});
    Settings::self()->save();
    seedData();
}

void ArticleListModelTest::cleanupTestCase()
{
    const QString cfg = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/kirifluxrc");
    QFile::remove(cfg);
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
    const qint64 id = model.idAt(0);
    const bool origStarred = model.data(model.index(0, 0), ArticleListModel::StarredRole).toBool();
    QSignalSpy spy(&model, &ArticleListModel::dataChanged);

    model.toggleStarred(0);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(model.data(model.index(0, 0), ArticleListModel::StarredRole).toBool(), !origStarred);
    QCOMPARE(DatabaseManager::instance().getArticleById(id)->starred, !origStarred);

    model.toggleStarred(0);
    QCOMPARE(spy.count(), 2);
    QCOMPARE(model.data(model.index(0, 0), ArticleListModel::StarredRole).toBool(), origStarred);
    QCOMPARE(DatabaseManager::instance().getArticleById(id)->starred, origStarred);
}

void ArticleListModelTest::testGetMap()
{
    ArticleListModel model;
    model.setFilterMode("all");
    QVariantMap map = model.get(0);
    QVERIFY(!map.isEmpty());
    QCOMPARE(map.value(QStringLiteral("id")).toLongLong(), model.idAt(0));
    QCOMPARE(map.value(QStringLiteral("title")).toString(), model.data(model.index(0, 0), ArticleListModel::TitleRole).toString());
    QVERIFY(model.get(-1).isEmpty());
    QVERIFY(model.get(999).isEmpty());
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
    model.setFilterMode(QStringLiteral("all"));
    int a1Row = -1;
    for (int i = 0; i < model.rowCount(); ++i) {
        if (model.idAt(i) == 1) {
            a1Row = i;
            break;
        }
    }
    QVERIFY(a1Row != -1);

    QSignalSpy dataSpy(&model, &ArticleListModel::dataChanged);
    const QString fullContent = QStringLiteral("<p>Fetched full body content</p>");
    DatabaseManager::instance().updateArticleContent(1, fullContent);
    model.onArticleContentUpdated(1);

    QCOMPARE(dataSpy.count(), 1);
    QCOMPARE(model.data(model.index(a1Row, 0), ArticleListModel::ContentRole).toString(), fullContent);
}

void ArticleListModelTest::testDataRoles()
{
    Feed f10{10, QStringLiteral("F10"), QStringLiteral("u10"), QStringLiteral("f10"), 1, 0, 77, false};
    DatabaseManager::instance().saveFeeds({f10});
    DatabaseManager::instance().saveFeedIcon(10, QStringLiteral("image/png;base64,AA=="));

    const QDateTime pub = QDateTime::fromString(QStringLiteral("2026-04-07T12:00:00Z"), Qt::ISODate);
    Article a1;
    a1.id = 1; a1.feedId = 10; a1.title = QStringLiteral("A1");
    a1.author = QStringLiteral("Alice");
    a1.content = QStringLiteral("<p>Hello</p>");
    a1.url = QStringLiteral("https://example.com/a1");
    a1.publishedAt = pub;
    a1.status = ArticleStatus::Unread;
    a1.starred = true;
    DatabaseManager::instance().saveArticles({a1});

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

    QCOMPARE(model.data(idx, ArticleListModel::IdRole).toLongLong(), qint64(1));
    QCOMPARE(model.data(idx, ArticleListModel::FeedIdRole).toLongLong(), qint64(10));
    QCOMPARE(model.data(idx, ArticleListModel::TitleRole).toString(), QStringLiteral("A1"));
    QCOMPARE(model.data(idx, ArticleListModel::AuthorRole).toString(), QStringLiteral("Alice"));
    QCOMPARE(model.data(idx, ArticleListModel::ContentRole).toString(), QStringLiteral("<p>Hello</p>"));
    QCOMPARE(model.data(idx, ArticleListModel::UrlRole).toString(), QStringLiteral("https://example.com/a1"));
    QCOMPARE(model.data(idx, ArticleListModel::PublishedAtRole).toDateTime(), pub);
    QCOMPARE(model.data(idx, ArticleListModel::StatusRole).toString(), QStringLiteral("unread"));
    QCOMPARE(model.data(idx, ArticleListModel::StarredRole).toBool(), true);
    QCOMPARE(model.data(idx, ArticleListModel::FeedTitleRole).toString(), QStringLiteral("F10"));
    QCOMPARE(model.data(idx, ArticleListModel::FeedSiteUrlRole).toString(), QStringLiteral("u10"));
    QCOMPARE(model.data(idx, ArticleListModel::FeedIconIdRole).toLongLong(), qint64(77));
    QCOMPARE(model.data(idx, ArticleListModel::FeedHasIconRole).toBool(), true);
    QCOMPARE(model.data(idx, Qt::DisplayRole).toString(), QStringLiteral("A1"));

    // Invalid role and invalid index
    QVERIFY(!model.data(idx, 9999).isValid());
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

    // Tail Evaporation Guard: locally-read oldest item survives refresh(false) while server-read tail item is removed
    Article a4; a4.id = 4; a4.feedId = 10; a4.title = "A4"; a4.status = ArticleStatus::Unread; a4.publishedAt = base.addSecs(5);
    Article a5; a5.id = 5; a5.feedId = 10; a5.title = "A5"; a5.status = ArticleStatus::Unread; a5.publishedAt = base.addSecs(1);
    DatabaseManager::instance().saveArticles({a4, a5});
    model.refresh(true);
    QCOMPARE(model.rowCount(), 3); // A3, A4, A5

    model.markAsReadById(5, true);                  // locally read tail item
    DatabaseManager::instance().markAsRead(4, true, false); // server-read tail item
    model.refresh(false);
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(model.idAt(0), qint64(3));
    QCOMPARE(model.idAt(1), qint64(5));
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

    // Active-scope markScopeOlderThanDays under lazy loading with injected SyncEngine
    QList<Article> extra;
    for (int i = 10; i <= 22; ++i) {
        Article a;
        a.id = i;
        a.feedId = 1;
        a.title = QStringLiteral("Old F1 %1").arg(i);
        a.status = ArticleStatus::Unread;
        a.publishedAt = now.addDays(-10).addSecs(-i);
        extra.append(a);
    }
    DatabaseManager::instance().saveArticles(extra);
    Settings::self()->setLazyLoadingEnabled(true);
    Settings::self()->setLazyLoadingBatchSize(10);

    SyncEngine syncEngine;
    ArticleListModel lazyModel(&syncEngine);
    lazyModel.setFilterMode(QStringLiteral("unread"));
    lazyModel.setCurrentFeedId(1);
    QCOMPARE(lazyModel.rowCount(), 10);
    QVERIFY(lazyModel.canFetchMore(QModelIndex()));

    QSignalSpy lazyBulkSpy(&lazyModel, &ArticleListModel::bulkMarkedRead);
    lazyModel.markScopeOlderThanDays(1, -1, 7);
    QCOMPARE(lazyBulkSpy.count(), 1);
    QCOMPARE(lazyBulkSpy.at(0).at(0).toInt(), 14); // #2 + 13 extra old articles
    QCOMPARE(DatabaseManager::instance().getUnreadArticleIds(1), QList<qint64>{1});
    // In-memory loaded rows that were older than 7d must reflect StatusRole == "read"
    QCOMPARE(lazyModel.data(lazyModel.index(0, 0), ArticleListModel::StatusRole).toString(), QStringLiteral("unread"));
    for (int i = 1; i < lazyModel.rowCount(); ++i) {
        QCOMPARE(lazyModel.data(lazyModel.index(i, 0), ArticleListModel::StatusRole).toString(), QStringLiteral("read"));
    }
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

void ArticleListModelTest::testLazyContentCacheAndMetadata()
{
    DatabaseManager::instance().clearAllData();
    Feed f1{1, QStringLiteral("F1"), {}, {}, 1, 0};
    DatabaseManager::instance().saveFeeds({f1});

    const QDateTime pub = QDateTime::fromString(QStringLiteral("2026-04-07T15:30:00Z"), Qt::ISODate);
    Article a1;
    a1.id = 1;
    a1.feedId = 1;
    a1.title = QStringLiteral("Lazy Article");
    a1.content = QStringLiteral("<p>Initial lazy body</p>");
    a1.publishedAt = pub;
    a1.status = ArticleStatus::Unread;
    DatabaseManager::instance().saveArticles({a1});

    ArticleListModel model;
    QCOMPARE(model.rowCount(), 1);

    // FormattedDateRole populated in C++
    const QString formattedDate = model.data(model.index(0, 0), ArticleListModel::FormattedDateRole).toString();
    QVERIFY(!formattedDate.isEmpty());

    // getMetadata omits content
    const QVariantMap meta = model.getMetadata(0);
    QVERIFY(!meta.isEmpty());
    QVERIFY(!meta.contains(QStringLiteral("content")));
    QCOMPARE(meta.value(QStringLiteral("title")).toString(), QStringLiteral("Lazy Article"));
    QVERIFY(model.getMetadata(-1).isEmpty());
    QVERIFY(model.getMetadata(99).isEmpty());

    // ContentRole and get() lazily fetch and cache HTML
    QCOMPARE(model.data(model.index(0, 0), ArticleListModel::ContentRole).toString(), QStringLiteral("<p>Initial lazy body</p>"));
    QCOMPARE(model.get(0).value(QStringLiteral("content")).toString(), QStringLiteral("<p>Initial lazy body</p>"));

    // Updating DB directly returns cached content until invalidated by onArticleContentUpdated
    DatabaseManager::instance().updateArticleContent(1, QStringLiteral("<p>Updated lazy body</p>"));
    QCOMPARE(model.data(model.index(0, 0), ArticleListModel::ContentRole).toString(), QStringLiteral("<p>Initial lazy body</p>"));
    model.onArticleContentUpdated(1);
    QCOMPARE(model.data(model.index(0, 0), ArticleListModel::ContentRole).toString(), QStringLiteral("<p>Updated lazy body</p>"));
}

void ArticleListModelTest::testActiveArticleStateAndGranularSignals()
{
    seedData();
    DatabaseManager::instance().updateArticleContent(1, QStringLiteral("<p>Initial body 1</p>"));
    DatabaseManager::instance().updateArticleContent(2, QStringLiteral("<p>Initial body 2</p>"));
    DatabaseManager::instance().updateArticleContent(3, QStringLiteral("<p>Initial body 3</p>"));
    ArticleListModel model;
    QVERIFY(!model.hasActiveArticle());
    QCOMPARE(model.activeArticleId(), qint64(-1));

    QSignalSpy articleSpy(&model, &ArticleListModel::activeArticleChanged);
    QSignalSpy contentSpy(&model, &ArticleListModel::activeContentChanged);
    QSignalSpy unreadSpy(&model, &ArticleListModel::activeUnreadChanged);
    QSignalSpy starredSpy(&model, &ArticleListModel::activeStarredChanged);

    // Lazy selection (Continuous Flow): metadata populated, content stays empty
    model.selectArticle(0, false);
    QVERIFY(model.hasActiveArticle());
    const qint64 firstId = model.activeArticleId();
    QVERIFY(firstId > 0);
    QVERIFY(model.activeContent().isEmpty());
    QCOMPARE(articleSpy.count(), 1);
    QCOMPARE(contentSpy.count(), 0);
    QCOMPARE(unreadSpy.count(), 1);
    QCOMPARE(starredSpy.count(), 1);

    // Hydrate content on leaving Continuous Flow
    articleSpy.clear();
    unreadSpy.clear();
    starredSpy.clear();
    model.hydrateActiveContent();
    QVERIFY(!model.activeContent().isEmpty());
    QCOMPARE(articleSpy.count(), 0);
    QCOMPARE(contentSpy.count(), 1);
    QCOMPARE(unreadSpy.count(), 0);
    QCOMPARE(starredSpy.count(), 0);

    // Marking read emits ONLY activeUnreadChanged (no article/content reload)
    contentSpy.clear();
    const bool wasUnread = model.activeIsUnread();
    model.markAsReadById(firstId, wasUnread);
    QCOMPARE(model.activeIsUnread(), !wasUnread);
    QCOMPARE(articleSpy.count(), 0);
    QCOMPARE(contentSpy.count(), 0);
    QCOMPARE(unreadSpy.count(), 1);
    QCOMPARE(starredSpy.count(), 0);

    // Toggling star emits ONLY activeStarredChanged (no article/content reload)
    unreadSpy.clear();
    const bool wasStarred = model.activeIsStarred();
    model.toggleStarredById(firstId);
    QCOMPARE(model.activeIsStarred(), !wasStarred);
    QCOMPARE(articleSpy.count(), 0);
    QCOMPARE(contentSpy.count(), 0);
    QCOMPARE(unreadSpy.count(), 0);
    QCOMPARE(starredSpy.count(), 1);

    // Content update emits activeContentChanged
    starredSpy.clear();
    DatabaseManager::instance().updateArticleContent(firstId, QStringLiteral("<p>Full fetched body</p>"));
    model.onArticleContentUpdated(firstId);
    QCOMPARE(model.activeContent(), QStringLiteral("<p>Full fetched body</p>"));
    QCOMPARE(contentSpy.count(), 1);
    QCOMPARE(articleSpy.count(), 0);

    // Clear active article resets all fields
    model.clearActiveArticle();
    QVERIFY(!model.hasActiveArticle());
    QCOMPARE(model.activeArticleId(), qint64(-1));
    QVERIFY(model.activeContent().isEmpty());
    QVERIFY(!model.activeIsUnread());
    QVERIFY(!model.activeIsStarred());
}

void ArticleListModelTest::testSeenBeforePassedAndChannelIsolation()
{
    DatabaseManager::instance().clearAllData();
    Feed f{10, QStringLiteral("F10"), QStringLiteral("u10"), QStringLiteral("f10"), 1, 0};
    DatabaseManager::instance().saveFeeds({f});

    const QDateTime base = QDateTime::fromString(QStringLiteral("2026-12-01T12:00:00Z"), Qt::ISODate);
    auto makeArt = [&](qint64 id, int minuteOffset, ArticleStatus status = ArticleStatus::Unread) {
        Article a;
        a.id = id;
        a.feedId = 10;
        a.title = QStringLiteral("A%1").arg(id);
        a.status = status;
        a.publishedAt = base.addSecs(minuteOffset * 60);
        return a;
    };

    DatabaseManager::instance().saveArticles({makeArt(1, 1), makeArt(2, 2), makeArt(3, 3), makeArt(4, 4)});
    ArticleListModel model;
    QCOMPARE(model.rowCount(), 4); // ordered newest first: [4, 3, 2, 1]

    // 1. Mid-list jump: only row 2 (id=2) seen -> scrolling past it leaves rows 0..1 (ids 4,3) unread
    model.markViewportSeen(ArticleListModel::FlowViewport, 2, 2);
    model.markSeenReadUpTo(ArticleListModel::FlowViewport, 3);
    QCOMPARE(DatabaseManager::instance().getArticleById(4)->status, ArticleStatus::Unread);
    QCOMPARE(DatabaseManager::instance().getArticleById(3)->status, ArticleStatus::Unread);
    QCOMPARE(DatabaseManager::instance().getArticleById(2)->status, ArticleStatus::Read);
    QCOMPARE(DatabaseManager::instance().getArticleById(1)->status, ArticleStatus::Unread);

    // 2. Background prepend of newer unseen article (id=5) at index 0
    DatabaseManager::instance().saveArticles({makeArt(5, 5)});
    model.refresh(false); // incremental insert: [5, 4, 3, 2, 1]
    QCOMPARE(model.rowCount(), 5);
    model.markViewportSeen(ArticleListModel::FlowViewport, 2, 2); // id=3
    model.markSeenReadUpTo(ArticleListModel::FlowViewport, 4);
    QCOMPARE(DatabaseManager::instance().getArticleById(5)->status, ArticleStatus::Unread);
    QCOMPARE(DatabaseManager::instance().getArticleById(4)->status, ArticleStatus::Unread);
    QCOMPARE(DatabaseManager::instance().getArticleById(3)->status, ArticleStatus::Read);

    // 3. Channel isolation: seeing id=4 in ListViewport does NOT let FlowViewport mark it read
    model.markViewportSeen(ArticleListModel::ListViewport, 1, 1); // id=4
    model.markSeenReadUpTo(ArticleListModel::FlowViewport, 4);
    QCOMPARE(DatabaseManager::instance().getArticleById(4)->status, ArticleStatus::Unread);

    // 4. searchQuery guard: markSeenReadUpTo is a no-op while searching
    model.setSearchQuery(QStringLiteral("A4"));
    model.markViewportSeen(ArticleListModel::ListViewport, 0, 0);
    model.markSeenReadUpTo(ArticleListModel::ListViewport, 1);
    QCOMPARE(DatabaseManager::instance().getArticleById(4)->status, ArticleStatus::Unread);
    model.setSearchQuery(QString());

    // 5. Hard reset clears both viewport channels
    model.markViewportSeen(ArticleListModel::ListViewport, 0, 1);
    model.markViewportSeen(ArticleListModel::FlowViewport, 0, 1);
    model.refresh(true);
    model.markSeenReadUpTo(ArticleListModel::ListViewport, 5);
    model.markSeenReadUpTo(ArticleListModel::FlowViewport, 5);
    QCOMPARE(DatabaseManager::instance().getArticleById(5)->status, ArticleStatus::Unread);
    QCOMPARE(DatabaseManager::instance().getArticleById(4)->status, ArticleStatus::Unread);

    // 6. Already-read idempotency: marking an already-read seen row emits no dataChanged
    QSignalSpy dataSpy(&model, &QAbstractItemModel::dataChanged);
    model.markViewportSeen(ArticleListModel::ListViewport, 2, 3); // ids 3, 2 (both Read)
    model.markSeenReadUpTo(ArticleListModel::ListViewport, 4);
    QCOMPARE(dataSpy.count(), 0);

    // clearViewportSeen works cleanly
    model.markViewportSeen(ArticleListModel::FlowViewport, 0, 0); // id=5
    model.clearViewportSeen(ArticleListModel::FlowViewport);
    model.markSeenReadUpTo(ArticleListModel::FlowViewport, 5);
    QCOMPARE(DatabaseManager::instance().getArticleById(5)->status, ArticleStatus::Unread);
}

void ArticleListModelTest::testSessionScopePersistenceAndFallback()
{
    DatabaseManager::instance().clearAllData();
    DatabaseManager::instance().saveCategories({Category{1, QStringLiteral("Cat1"), 0}, Category{2, QStringLiteral("Cat2"), 0}});
    DatabaseManager::instance().saveFeeds({Feed{10, QStringLiteral("F10"), QStringLiteral("u10"), QStringLiteral("f10"), 1, 0}});
    Article a1;
    a1.id = 1; a1.feedId = 10; a1.title = QStringLiteral("A1"); a1.status = ArticleStatus::Unread;
    DatabaseManager::instance().saveArticles({a1});

    {
        ArticleListModel model;
        model.setCurrentFeedId(10);
        QCOMPARE(Settings::self()->lastFeedId(), qint64(10));
        QCOMPARE(Settings::self()->lastCategoryId(), qint64(-1));
    }
    {
        ArticleListModel restored;
        QCOMPARE(restored.currentFeedId(), qint64(10));
        QCOMPARE(restored.currentCategoryId(), qint64(-1));
        QCOMPARE(restored.rowCount(), 1);
    }

    // Category persistence
    {
        ArticleListModel model;
        model.setCurrentCategoryId(2);
        QCOMPARE(Settings::self()->lastFeedId(), qint64(-1));
        QCOMPARE(Settings::self()->lastCategoryId(), qint64(2));
    }
    {
        ArticleListModel restored;
        QCOMPARE(restored.currentCategoryId(), qint64(2));
        QCOMPARE(restored.currentFeedId(), qint64(-1));
    }

    // Deleted saved feed falls back to All Articles (-1) and persists the reset
    Settings::self()->setLastFeedId(999);
    Settings::self()->setLastCategoryId(-1);
    Settings::self()->save();
    {
        ArticleListModel restored;
        QCOMPARE(restored.currentFeedId(), qint64(-1));
        QCOMPARE(restored.currentCategoryId(), qint64(-1));
        QCOMPARE(Settings::self()->lastFeedId(), qint64(-1));
    }

    // Deleted saved category falls back to All Articles (-1)
    Settings::self()->setLastFeedId(-1);
    Settings::self()->setLastCategoryId(888);
    Settings::self()->save();
    {
        ArticleListModel restored;
        QCOMPARE(restored.currentCategoryId(), qint64(-1));
        QCOMPARE(Settings::self()->lastCategoryId(), qint64(-1));
    }
}

void ArticleListModelTest::testSortOrderAndIncrementalRefresh()
{
    DatabaseManager::instance().clearAllData();
    DatabaseManager::instance().saveFeeds({Feed{10, QStringLiteral("F10"), QStringLiteral("u10"), QStringLiteral("f10"), 1, 0}});

    const QDateTime base = QDateTime::fromString(QStringLiteral("2026-12-01T12:00:00Z"), Qt::ISODate);
    auto makeArt = [&](qint64 id, int minuteOffset) {
        Article a;
        a.id = id;
        a.feedId = 10;
        a.title = QStringLiteral("A%1").arg(id);
        a.status = ArticleStatus::Unread;
        a.publishedAt = base.addSecs(minuteOffset * 60);
        return a;
    };

    DatabaseManager::instance().saveArticles({makeArt(1, 1), makeArt(3, 3), makeArt(4, 4)});

    // Default desc (newest first): [4, 3, 1]
    ArticleListModel model;
    QCOMPARE(model.sortOrder(), QStringLiteral("desc"));
    QCOMPARE(model.idAt(0), qint64(4));
    QCOMPARE(model.idAt(1), qint64(3));
    QCOMPARE(model.idAt(2), qint64(1));

    // Switch to asc (oldest first): [1, 3, 4], persisted in KConfig
    QSignalSpy sortSpy(&model, &ArticleListModel::sortOrderChanged);
    model.setSortOrder(QStringLiteral("asc"));
    QCOMPARE(model.sortOrder(), QStringLiteral("asc"));
    QCOMPARE(Settings::self()->sortOrder(), QStringLiteral("asc"));
    QCOMPARE(sortSpy.count(), 1);
    QCOMPARE(model.idAt(0), qint64(1));
    QCOMPARE(model.idAt(1), qint64(3));
    QCOMPARE(model.idAt(2), qint64(4));

    // Incremental insert in asc order: insert id=2 (between 1 and 3) without full reset
    QSignalSpy resetSpy(&model, &QAbstractItemModel::modelReset);
    QSignalSpy insertSpy(&model, &QAbstractItemModel::rowsInserted);
    DatabaseManager::instance().saveArticles({makeArt(2, 2)});
    model.refresh(false);
    QCOMPARE(resetSpy.count(), 0);
    QCOMPARE(insertSpy.count(), 1);
    QCOMPARE(model.rowCount(), 4);
    QCOMPARE(model.idAt(0), qint64(1));
    QCOMPARE(model.idAt(1), qint64(2));
    QCOMPARE(model.idAt(2), qint64(3));
    QCOMPARE(model.idAt(3), qint64(4));

    // Restored instance inherits asc order and lazy fetchMore preserves it
    QList<Article> extra;
    for (int i = 5; i <= 12; ++i) {
        extra.append(makeArt(i, i));
    }
    DatabaseManager::instance().saveArticles(extra);
    Settings::self()->setLazyLoadingEnabled(true);
    Settings::self()->setLazyLoadingBatchSize(10);
    Settings::self()->save();
    ArticleListModel lazyModel;
    QCOMPARE(lazyModel.sortOrder(), QStringLiteral("asc"));
    QCOMPARE(lazyModel.rowCount(), 10);
    QCOMPARE(lazyModel.idAt(0), qint64(1));
    QCOMPARE(lazyModel.idAt(9), qint64(10));
    QVERIFY(lazyModel.canFetchMore(QModelIndex()));
    lazyModel.fetchMore(QModelIndex());
    QCOMPARE(lazyModel.rowCount(), 12);
    QCOMPARE(lazyModel.idAt(10), qint64(11));
    QCOMPARE(lazyModel.idAt(11), qint64(12));
}

void ArticleListModelTest::testMarkAboveAndBelowAsRead()
{
    DatabaseManager::instance().clearAllData();
    DatabaseManager::instance().saveFeeds({Feed{10, QStringLiteral("F10"), QStringLiteral("u10"), QStringLiteral("f10"), 1, 0}});

    const QDateTime base = QDateTime::fromString(QStringLiteral("2026-12-01T12:00:00Z"), Qt::ISODate);
    auto makeArt = [&](qint64 id, int minuteOffset) {
        Article a;
        a.id = id;
        a.feedId = 10;
        a.title = QStringLiteral("A%1").arg(id);
        a.status = ArticleStatus::Unread;
        a.publishedAt = base.addSecs(minuteOffset * 60);
        return a;
    };

    DatabaseManager::instance().saveArticles({makeArt(1, 1), makeArt(2, 2), makeArt(3, 3), makeArt(4, 4)});

    // Descending order: [4, 3, 2, 1]
    ArticleListModel model;
    QSignalSpy bulkSpy(&model, &ArticleListModel::bulkMarkedRead);

    // Boundary no-ops
    model.markAboveAsRead(0);
    model.markBelowAsRead(3);
    QCOMPARE(bulkSpy.count(), 0);

    // Mark above row 2 (ids 4, 3)
    model.selectArticle(0, false); // id=4 is active
    QSignalSpy activeUnreadSpy(&model, &ArticleListModel::activeUnreadChanged);
    model.markAboveAsRead(2);
    QCOMPARE(bulkSpy.count(), 1);
    QCOMPARE(bulkSpy.first().first().toInt(), 2);
    QCOMPARE(DatabaseManager::instance().getArticleById(4)->status, ArticleStatus::Read);
    QCOMPARE(DatabaseManager::instance().getArticleById(3)->status, ArticleStatus::Read);
    QCOMPARE(DatabaseManager::instance().getArticleById(2)->status, ArticleStatus::Unread);
    QCOMPARE(DatabaseManager::instance().getArticleById(1)->status, ArticleStatus::Unread);
    QVERIFY(!model.activeIsUnread());
    QCOMPARE(activeUnreadSpy.count(), 1);

    // Undo restores ids 4 and 3
    model.undoLastBulkMarkRead();
    QCOMPARE(DatabaseManager::instance().getArticleById(4)->status, ArticleStatus::Unread);
    QCOMPARE(DatabaseManager::instance().getArticleById(3)->status, ArticleStatus::Unread);

    // Ascending order: [1, 2, 3, 4] -> mark below row 1 marks ids 3 and 4
    model.setSortOrder(QStringLiteral("asc"));
    bulkSpy.clear();
    model.markBelowAsRead(1);
    QCOMPARE(bulkSpy.count(), 1);
    QCOMPARE(bulkSpy.first().first().toInt(), 2);
    QCOMPARE(DatabaseManager::instance().getArticleById(1)->status, ArticleStatus::Unread);
    QCOMPARE(DatabaseManager::instance().getArticleById(2)->status, ArticleStatus::Unread);
    QCOMPARE(DatabaseManager::instance().getArticleById(3)->status, ArticleStatus::Read);
    QCOMPARE(DatabaseManager::instance().getArticleById(4)->status, ArticleStatus::Read);
}

void ArticleListModelTest::testRefreshPreservesActiveArticleAndScopeResetFlag()
{
    DatabaseManager::instance().clearAllData();
    DatabaseManager::instance().saveCategories({Category{1, QStringLiteral("Cat1"), 0}});
    DatabaseManager::instance().saveFeeds({Feed{10, QStringLiteral("F10"), QStringLiteral("u10"), QStringLiteral("f10"), 1, 0}});

    const QDateTime base = QDateTime::fromString(QStringLiteral("2026-12-01T12:00:00Z"), Qt::ISODate);
    auto makeArt = [&](qint64 id, int minuteOffset) {
        Article a;
        a.id = id;
        a.feedId = 10;
        a.title = QStringLiteral("A%1").arg(id);
        a.status = ArticleStatus::Unread;
        a.publishedAt = base.addSecs(minuteOffset * 60);
        return a;
    };

    DatabaseManager::instance().saveArticles({makeArt(1, 1), makeArt(2, 2), makeArt(3, 3)});
    ArticleListModel model; // desc: [3, 2, 1]
    QCOMPARE(model.indexOfId(3), 0);
    QCOMPARE(model.indexOfId(2), 1);
    QCOMPARE(model.indexOfId(1), 2);
    QCOMPARE(model.indexOfId(999), -1);

    model.selectArticle(1, false); // active id = 2
    QCOMPARE(model.activeArticleId(), qint64(2));

    // Scope/filter/sort/search changes set lastResetWasScopeChange() == true
    model.setFilterMode(QStringLiteral("unread"));
    QVERIFY(model.lastResetWasScopeChange());
    model.setSortOrder(QStringLiteral("asc"));
    QVERIFY(model.lastResetWasScopeChange());
    model.setSortOrder(QStringLiteral("desc"));
    QVERIFY(model.lastResetWasScopeChange());
    model.setSearchQuery(QStringLiteral("A2"));
    QVERIFY(model.lastResetWasScopeChange());
    model.setSearchQuery(QString());
    QVERIFY(model.lastResetWasScopeChange());
    model.setCurrentFeedId(10);
    QVERIFY(model.lastResetWasScopeChange());
    model.setCurrentCategoryId(1);
    QVERIFY(model.lastResetWasScopeChange());

    // Manual sync refresh(true) preserves activeArticleId and reports non-scope reset
    model.refresh(true);
    QVERIFY(!model.lastResetWasScopeChange());
    QCOMPARE(model.activeArticleId(), qint64(2));
    QCOMPARE(model.indexOfId(model.activeArticleId()), 1);

    // Background prepend refresh(false) inserts incrementally without modelReset or false read mark
    QSignalSpy resetSpy(&model, &QAbstractItemModel::modelReset);
    QSignalSpy insertSpy(&model, &QAbstractItemModel::rowsInserted);
    DatabaseManager::instance().saveArticles({makeArt(4, 4)});
    model.refresh(false); // desc: [4, 3, 2, 1]
    QCOMPARE(resetSpy.count(), 0);
    QCOMPARE(insertSpy.count(), 1);
    QCOMPARE(model.activeArticleId(), qint64(2));
    QCOMPARE(model.indexOfId(model.activeArticleId()), 2);
    model.markSeenReadUpTo(ArticleListModel::ListViewport, 3);
    QCOMPARE(DatabaseManager::instance().getArticleById(4)->status, ArticleStatus::Unread);
}

void ArticleListModelTest::testSearchSnippetsAndTotalCount()
{
    DatabaseManager::instance().clearAllData();
    DatabaseManager::instance().saveFeeds({Feed{10, QStringLiteral("F10"), QStringLiteral("u10"), QStringLiteral("f10"), 1, 0}});

    const QDateTime base = QDateTime::fromString(QStringLiteral("2026-12-01T12:00:00Z"), Qt::ISODate);
    QList<Article> seed;
    // Title-only match (id=1): body doesn't mention "quantum"
    {
        Article a;
        a.id = 1; a.feedId = 10; a.title = QStringLiteral("Quantum Overview");
        a.content = QStringLiteral("<p>Plain unrelated paragraph.</p>");
        a.publishedAt = base.addSecs(120);
        seed.append(a);
    }
    // Body match with HTML special chars (id=2)
    {
        Article a;
        a.id = 2; a.feedId = 10; a.title = QStringLiteral("Deep Dive");
        a.content = QStringLiteral("<p>Checking &lt;tag&gt; and quantum indexing speed.</p>");
        a.publishedAt = base.addSecs(60);
        seed.append(a);
    }
    // Add 10 more body matches to test totalCount under lazy loading (batch size 10)
    for (int i = 3; i <= 12; ++i) {
        Article a;
        a.id = i; a.feedId = 10; a.title = QStringLiteral("Note %1").arg(i);
        a.content = QStringLiteral("<p>More quantum details in note %1.</p>").arg(i);
        a.publishedAt = base.addSecs(-i * 60);
        seed.append(a);
    }
    DatabaseManager::instance().saveArticles(seed);

    Settings::self()->setLazyLoadingEnabled(true);
    Settings::self()->setLazyLoadingBatchSize(10);
    Settings::self()->save();

    ArticleListModel model;
    // Empty query: no snippets
    QVERIFY(model.data(model.index(0, 0), ArticleListModel::SearchSnippetRole).toString().isEmpty());
    QCOMPARE(model.rowCount(), 10);
    QCOMPARE(model.totalCount(), 12);

    // Search "quantum": all 12 match; totalCount == 12 while rowCount == 10
    model.setSearchQuery(QStringLiteral("quantum"));
    QCOMPARE(model.rowCount(), 10);
    QCOMPARE(model.totalCount(), 12);

    // Row 0 is id=1 (title-only match) -> empty snippet
    QCOMPARE(model.idAt(0), qint64(1));
    QVERIFY(model.data(model.index(0, 0), ArticleListModel::SearchSnippetRole).toString().isEmpty());

    // Row 1 is id=2 (body match) -> HTML-escaped snippet with <b>...</b>
    QCOMPARE(model.idAt(1), qint64(2));
    const QString snippet = model.data(model.index(1, 0), ArticleListModel::SearchSnippetRole).toString();
    QVERIFY(snippet.contains(QStringLiteral("<b>quantum</b>"), Qt::CaseInsensitive));
    QVERIFY(!snippet.contains(QStringLiteral("<tag>")));
    QVERIFY(snippet.contains(QStringLiteral("&lt;tag&gt;")));
}

void ArticleListModelTest::testOpenArticlePolicyVsPassiveSelect()
{
    DatabaseManager::instance().clearAllData();
    DatabaseManager::instance().saveFeeds({Feed{10, QStringLiteral("F10"), QStringLiteral("u10"), QStringLiteral("f10"), 1, 0}});

    const QDateTime base = QDateTime::fromString(QStringLiteral("2026-12-01T12:00:00Z"), Qt::ISODate);
    Article a1;
    a1.id = 1; a1.feedId = 10; a1.title = QStringLiteral("A1");
    a1.content = QStringLiteral("<p>Body 1</p>");
    a1.status = ArticleStatus::Unread;
    a1.publishedAt = base.addSecs(60);
    Article a2;
    a2.id = 2; a2.feedId = 10; a2.title = QStringLiteral("A2");
    a2.content = QStringLiteral("<p>Body 2</p>");
    a2.status = ArticleStatus::Unread;
    a2.publishedAt = base.addSecs(120);
    DatabaseManager::instance().saveArticles({a1, a2});

    ArticleListModel model; // desc: [2, 1]

    // 1. Out-of-bounds is a safe no-op
    model.openArticle(-1);
    model.openArticle(99);
    QVERIFY(!model.hasActiveArticle());

    // 2. Passive selectArticle() never marks read even when markAsReadOnOpen is true
    Settings::self()->setMarkAsReadOnOpen(true);
    Settings::self()->save();
    model.selectArticle(0, true); // id=2
    QCOMPARE(model.activeArticleId(), qint64(2));
    QVERIFY(model.activeIsUnread());
    QCOMPARE(DatabaseManager::instance().getArticleById(2)->status, ArticleStatus::Unread);

    // 3. Explicit openArticle() leaves unread when markAsReadOnOpen is false
    Settings::self()->setMarkAsReadOnOpen(false);
    Settings::self()->save();
    model.openArticle(0); // id=2
    QCOMPARE(model.activeArticleId(), qint64(2));
    QCOMPARE(model.activeContent(), QStringLiteral("<p>Body 2</p>"));
    QVERIFY(model.activeIsUnread());
    QCOMPARE(DatabaseManager::instance().getArticleById(2)->status, ArticleStatus::Unread);

    // 4. Explicit openArticle() marks read when markAsReadOnOpen is true
    Settings::self()->setMarkAsReadOnOpen(true);
    Settings::self()->save();
    model.openArticle(0); // id=2
    QVERIFY(!model.activeIsUnread());
    QCOMPARE(DatabaseManager::instance().getArticleById(2)->status, ArticleStatus::Read);

    // 5. In Continuous Flow mode, openArticle() skips hydrating activeContent while still honoring markAsReadOnOpen
    Settings::self()->setContinuousFlowScopes({QStringLiteral("all:1")});
    Settings::self()->save();
    model.openArticle(1); // id=1
    QCOMPARE(model.activeArticleId(), qint64(1));
    QVERIFY(model.activeContent().isEmpty());
    QVERIFY(!model.activeIsUnread());
    QCOMPARE(DatabaseManager::instance().getArticleById(1)->status, ArticleStatus::Read);
}

QTEST_GUILESS_MAIN(ArticleListModelTest)
#include "ArticleListModelTest.moc"
