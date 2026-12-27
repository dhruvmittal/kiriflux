#include <QtTest>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QSqlQuery>
#include <QTemporaryDir>
#include "../src/core/DatabaseManager.h"

class DatabaseManagerTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanupTestCase();
    void testInit();
    void testV2ToV3Migration();
    void testV4ToV5Migration();
    void testSyncState();
    void testCategories();
    void testFeeds();
    void testFeedIconsAndMigration();
    void testArticles();
    void testUnreadArticleIds();
    void testArticleMutation();
    void testCategoryTitles();
    void testClearAllData();
    void testPurgeOldReadArticles();
    void testWelcomeArticle();
    void testPendingActionsAndAbaRevisions();
    void testSaveArticlesGuardsAndSkipNewRead();
    void testOrphanSafePruning();
    void testReconciliationAndUnreadCounts();
    void testFts5SearchAndSync();
    void testUnreadArticleIdsOlderThan();
    void testUnreadCountsByCategoryAndOptimize();
    void testIsolatedInstances();

private:
    QTemporaryDir m_tempDir;
    QString m_mainDbPath;
};

void DatabaseManagerTest::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
    QVERIFY(m_tempDir.isValid());
    m_mainDbPath = m_tempDir.filePath(QStringLiteral("kiriflux_test.db"));
    QVERIFY(DatabaseManager::instance().initWithPath(m_mainDbPath));
    DatabaseManager::instance().clearAllData();
}

void DatabaseManagerTest::init()
{
    DatabaseManager::instance().clearAllData();
}

void DatabaseManagerTest::cleanupTestCase()
{
    DatabaseManager::instance().initWithPath(QStringLiteral(":memory:"));
}

void DatabaseManagerTest::testInit()
{
    QVERIFY(DatabaseManager::instance().getAllFeeds().isEmpty());

    QSqlDatabase db = QSqlDatabase::database(DatabaseManager::instance().connectionName());
    QVERIFY(db.connectOptions().contains(QStringLiteral("QSQLITE_BUSY_TIMEOUT=5000")));

    QSqlQuery query(db);
    QVERIFY(query.exec(QStringLiteral("PRAGMA user_version")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toInt(), 5);

    QVERIFY(query.exec(QStringLiteral(
        "SELECT name FROM sqlite_master WHERE type='table' AND name IN ('sync_state', 'pending_actions', 'articles_fts')")));
    int tableCount = 0;
    while (query.next()) {
        ++tableCount;
    }
    QCOMPARE(tableCount, 3);
}

void DatabaseManagerTest::testV2ToV3Migration()
{
    const QString v2Path = m_tempDir.filePath(QStringLiteral("kiriflux_v2_migration_test.db"));
    QFile::remove(v2Path);

    auto restoreMain = qScopeGuard([this]() {
        DatabaseManager::instance().initWithPath(m_mainDbPath);
        DatabaseManager::instance().clearAllData();
    });

    // Seed a standalone Schema v2 database on disk
    {
        QSqlDatabase v2Db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("seed_v2"));
        v2Db.setDatabaseName(v2Path);
        QVERIFY(v2Db.open());
        QSqlQuery q(v2Db);
        QVERIFY(q.exec(QStringLiteral(
            "CREATE TABLE feeds (id INTEGER PRIMARY KEY, title TEXT, site_url TEXT, feed_url TEXT, "
            "category_id INTEGER, icon_id INTEGER DEFAULT 0, icon_data TEXT DEFAULT '')")));
        QVERIFY(q.exec(QStringLiteral("CREATE TABLE categories (id INTEGER PRIMARY KEY, title TEXT)")));
        QVERIFY(q.exec(QStringLiteral(
            "CREATE TABLE articles (id INTEGER PRIMARY KEY, feed_id INTEGER, title TEXT, author TEXT, "
            "content TEXT, url TEXT, published_at TEXT, status TEXT, starred BOOLEAN)")));
        QVERIFY(q.exec(QStringLiteral("INSERT INTO categories (id, title) VALUES (1, 'LegacyCat')")));
        QVERIFY(q.exec(QStringLiteral("INSERT INTO feeds (id, title, category_id) VALUES (10, 'LegacyFeed', 1)")));
        QVERIFY(q.exec(QStringLiteral(
            "INSERT INTO articles (id, feed_id, title, content, status, starred, published_at) "
            "VALUES (500, 10, 'LegacyArticle', '<p>Legacy searchable body</p>', '0', 1, '2026-04-01T10:00:00Z')")));
        QVERIFY(q.exec(QStringLiteral("PRAGMA user_version = 2")));
        v2Db.close();
    }
    QSqlDatabase::removeDatabase(QStringLiteral("seed_v2"));

    QVERIFY(DatabaseManager::instance().initWithPath(v2Path));

    QSqlQuery query(QSqlDatabase::database(DatabaseManager::instance().connectionName()));
    QVERIFY(query.exec(QStringLiteral("PRAGMA user_version")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toInt(), 5);

    // Existing data preserved
    QCOMPARE(DatabaseManager::instance().getCategoryTitle(1), QStringLiteral("LegacyCat"));
    QCOMPARE(DatabaseManager::instance().getFeedTitle(10), QStringLiteral("LegacyFeed"));
    auto art = DatabaseManager::instance().getArticleById(500);
    QVERIFY(art.has_value());
    QCOMPARE(art->title, QStringLiteral("LegacyArticle"));
    QCOMPARE(art->status, ArticleStatus::Unread);
    QVERIFY(art->starred);

    // FTS5 backfill populated from migrated article content
    QCOMPARE(DatabaseManager::instance().countArticles(-1, -1, ArticleStatus::All, false, QStringLiteral("LegacyArticle")), 1);
    QCOMPARE(DatabaseManager::instance().countArticles(-1, -1, ArticleStatus::All, false, QStringLiteral("searchable")), 1);

    // New tables usable immediately
    DatabaseManager::instance().setSyncState(QStringLiteral("sync_cursor"), QStringLiteral("12345"));
    QCOMPARE(DatabaseManager::instance().getSyncState(QStringLiteral("sync_cursor")), QStringLiteral("12345"));
}

void DatabaseManagerTest::testV4ToV5Migration()
{
    const QString v4Path = m_tempDir.filePath(QStringLiteral("kiriflux_v4_migration_test.db"));
    QFile::remove(v4Path);

    auto restoreMain = qScopeGuard([this]() {
        DatabaseManager::instance().initWithPath(m_mainDbPath);
        DatabaseManager::instance().clearAllData();
    });

    {
        QSqlDatabase v4Db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("seed_v4"));
        v4Db.setDatabaseName(v4Path);
        QVERIFY(v4Db.open());
        QSqlQuery q(v4Db);
        QVERIFY(q.exec(QStringLiteral(
            "CREATE TABLE feeds (id INTEGER PRIMARY KEY, title TEXT, site_url TEXT, feed_url TEXT, "
            "category_id INTEGER, icon_id INTEGER DEFAULT 0, icon_data TEXT DEFAULT '')")));
        QVERIFY(q.exec(QStringLiteral("CREATE TABLE categories (id INTEGER PRIMARY KEY, title TEXT)")));
        QVERIFY(q.exec(QStringLiteral(
            "CREATE TABLE articles (id INTEGER PRIMARY KEY, feed_id INTEGER, title TEXT, author TEXT, "
            "content TEXT, url TEXT, published_at TEXT, status TEXT, starred BOOLEAN, "
            "FOREIGN KEY(feed_id) REFERENCES feeds(id))")));
        QVERIFY(q.exec(QStringLiteral(
            "CREATE TABLE sync_state (key TEXT PRIMARY KEY, value TEXT NOT NULL)")));
        QVERIFY(q.exec(QStringLiteral(
            "CREATE TABLE pending_actions (entry_id INTEGER NOT NULL, field TEXT NOT NULL, "
            "desired_value TEXT NOT NULL, revision INTEGER NOT NULL DEFAULT 1, updated_at INTEGER NOT NULL, "
            "PRIMARY KEY (entry_id, field))")));
        QVERIFY(q.exec(QStringLiteral(
            "CREATE VIRTUAL TABLE articles_fts USING fts5(title, author, content, "
            "tokenize='unicode61 remove_diacritics 2')")));
        QVERIFY(q.exec(QStringLiteral("INSERT INTO categories (id, title) VALUES (1, 'CatV4')")));
        QVERIFY(q.exec(QStringLiteral("INSERT INTO feeds (id, title, category_id) VALUES (10, 'FeedV4', 1)")));
        QVERIFY(q.exec(QStringLiteral(
            "INSERT INTO articles (id, feed_id, title, author, content, url, published_at, status, starred) VALUES "
            "(1, 10, 'Zero', 'A', '<p>zero</p>', '', '2026-04-01T10:00:00Z', '0', 0), "
            "(2, 10, 'One', 'A', '<p>one</p>', '', '2026-04-01T11:00:00Z', '1', 0), "
            "(3, 10, 'UnreadWord', 'A', '<p>unread word</p>', '', '2026-04-01T12:00:00Z', 'unread', 0), "
            "(4, 10, 'ReadWord', 'A', '<p>read word</p>', '', '2026-04-01T13:00:00Z', 'read', 1), "
            "(5, 10, 'RemovedWord', 'A', '<p>removed word</p>', '', '2026-04-01T14:00:00Z', 'removed', 0)")));
        QVERIFY(q.exec(QStringLiteral(
            "INSERT INTO articles_fts (rowid, title, author, content) VALUES (4, 'ReadWord', 'A', 'migrated fts token')")));
        QVERIFY(q.exec(QStringLiteral("PRAGMA user_version = 4")));
        v4Db.close();
    }
    QSqlDatabase::removeDatabase(QStringLiteral("seed_v4"));

    QVERIFY(DatabaseManager::instance().initWithPath(v4Path));

    QSqlDatabase db = QSqlDatabase::database(DatabaseManager::instance().connectionName());
    QSqlQuery query(db);
    QVERIFY(query.exec(QStringLiteral("PRAGMA user_version")));
    QVERIFY(query.next());
    QCOMPARE(query.value(0).toInt(), 5);

    QString statusColType;
    QVERIFY(query.exec(QStringLiteral("PRAGMA table_info(articles)")));
    while (query.next()) {
        if (query.value(1).toString() == QLatin1String("status")) {
            statusColType = query.value(2).toString().toUpper();
            break;
        }
    }
    QCOMPARE(statusColType, QStringLiteral("INTEGER"));

    QCOMPARE(DatabaseManager::instance().getArticleById(1)->status, ArticleStatus::Unread);
    QCOMPARE(DatabaseManager::instance().getArticleById(2)->status, ArticleStatus::Read);
    QCOMPARE(DatabaseManager::instance().getArticleById(3)->status, ArticleStatus::Unread);
    QCOMPARE(DatabaseManager::instance().getArticleById(4)->status, ArticleStatus::Read);
    QVERIFY(DatabaseManager::instance().getArticleById(4)->starred);
    QCOMPARE(DatabaseManager::instance().getArticleById(5)->status, ArticleStatus::Removed);

    // FTS5 table preserved
    QCOMPARE(DatabaseManager::instance().countArticles(-1, -1, ArticleStatus::All, false, QStringLiteral("migrated fts")), 1);

    // Composite status index recreated on renamed table
    QVERIFY(query.exec(QStringLiteral(
        "SELECT name FROM sqlite_master WHERE type='index' AND name='idx_articles_status_pub_id'")));
    QVERIFY(query.next());
}

void DatabaseManagerTest::testSyncState()
{
    DatabaseManager::instance().clearAllData();
    QCOMPARE(DatabaseManager::instance().getSyncState(QStringLiteral("missing"), QStringLiteral("fallback")),
             QStringLiteral("fallback"));

    DatabaseManager::instance().setSyncState(QStringLiteral("sync_cursor"), QStringLiteral("1700000000"));
    QCOMPARE(DatabaseManager::instance().getSyncState(QStringLiteral("sync_cursor")), QStringLiteral("1700000000"));

    DatabaseManager::instance().setSyncState(QStringLiteral("sync_cursor"), QStringLiteral("1700000500"));
    QCOMPARE(DatabaseManager::instance().getSyncState(QStringLiteral("sync_cursor")), QStringLiteral("1700000500"));
}

void DatabaseManagerTest::testCategories()
{
    Category cat1{1, "Tech", 0};
    Category cat2{2, "News", 0};
    DatabaseManager::instance().saveCategories({cat1, cat2});

    auto cats = DatabaseManager::instance().getAllCategories();
    QCOMPARE(cats.size(), 2);
    QCOMPARE(cats[0].title, QString("News"));
    QCOMPARE(cats[1].title, QString("Tech"));
}

void DatabaseManagerTest::testFeeds()
{
    Feed f1{101, "The Verge", "https://theverge.com", "https://theverge.com/rss", 1, 0, 55, false};
    Feed fNoCat{102, "Uncategorized", "https://example.com", "https://example.com/rss", 0, 0, 0, false};
    DatabaseManager::instance().saveFeeds({f1, fNoCat});

    auto feeds = DatabaseManager::instance().getAllFeeds();
    QCOMPARE(feeds.size(), 2);
    auto it = std::find_if(feeds.cbegin(), feeds.cend(), [](const Feed& f) { return f.id == 101; });
    QVERIFY(it != feeds.cend());
    QCOMPARE(it->title, QString("The Verge"));
    QCOMPARE(it->categoryId, qint64(1));
    QCOMPARE(it->iconId, qint64(55));
    QCOMPARE(it->hasIcon, false);

    QCOMPARE(DatabaseManager::instance().getFeedCategoryId(101), qint64(1));
    QCOMPARE(DatabaseManager::instance().getFeedCategoryId(102), qint64(-1));
    QCOMPARE(DatabaseManager::instance().getFeedCategoryId(9999), qint64(-1));
    QCOMPARE(DatabaseManager::instance().getFeedCategoryId(0), qint64(-1));
    QCOMPARE(DatabaseManager::instance().getFeedCategoryId(-5), qint64(-1));

    // Clean up extra feed so subsequent tests still see only feed 101
    DatabaseManager::instance().saveFeeds({f1}, true);
}

void DatabaseManagerTest::testFeedIconsAndMigration()
{
    Feed f1{101, "The Verge", "https://theverge.com", "https://theverge.com/rss", 1, 0, 55, false};
    DatabaseManager::instance().saveFeeds({f1});

    QList<qint64> missing = DatabaseManager::instance().getFeedIdsMissingIcons();
    QCOMPARE(missing, QList<qint64>{101});

    const QString iconPayload = QStringLiteral("image/png;base64,iVBORw0KGgo=");
    DatabaseManager::instance().saveFeedIcon(101, iconPayload);
    QCOMPARE(DatabaseManager::instance().getFeedIconData(101), iconPayload);
    QVERIFY(DatabaseManager::instance().getFeedIdsMissingIcons().isEmpty());

    auto feeds = DatabaseManager::instance().getAllFeeds();
    QCOMPARE(feeds[0].hasIcon, true);

    // Re-saving feed with same iconId must preserve icon_data
    Feed sameIcon{101, "The Verge Updated", "https://theverge.com", "https://theverge.com/rss", 1, 0, 55, false};
    DatabaseManager::instance().saveFeeds({sameIcon});
    QCOMPARE(DatabaseManager::instance().getFeedIconData(101), iconPayload);

    // Re-saving feed with a new iconId must invalidate old icon_data
    Feed newIcon{101, "The Verge", "https://theverge.com", "https://theverge.com/rss", 1, 0, 99, false};
    DatabaseManager::instance().saveFeeds({newIcon});
    QVERIFY(DatabaseManager::instance().getFeedIconData(101).isEmpty());
    QCOMPARE(DatabaseManager::instance().getFeedIdsMissingIcons(), QList<qint64>{101});
}

void DatabaseManagerTest::testArticles()
{
    DatabaseManager::instance().saveCategories({{1, "Tech", 0}});
    DatabaseManager::instance().saveFeeds({{101, "The Verge", "https://theverge.com", "https://theverge.com/rss", 1, 0, 99, false}});

    Article a1;
    a1.id = 1001;
    a1.feedId = 101;
    a1.title = "Article 1";
    a1.status = ArticleStatus::Unread;
    a1.starred = false;
    a1.publishedAt = QDateTime::fromString("2026-04-07T12:00:00Z", Qt::ISODate);

    DatabaseManager::instance().saveArticles({a1});

    auto articles = DatabaseManager::instance().getArticles(-1, -1, ArticleStatus::Unread);
    QCOMPARE(articles.size(), 1);
    QCOMPARE(articles[0].id, qint64(1001));
    QCOMPARE(articles[0].title, QString("Article 1"));
    QCOMPARE(articles[0].feedIconId, qint64(99));

    auto feedArticles = DatabaseManager::instance().getArticles(101);
    QCOMPARE(feedArticles.size(), 1);

    auto catArticles = DatabaseManager::instance().getArticles(-1, 1);
    QCOMPARE(catArticles.size(), 1);

    QCOMPARE(DatabaseManager::instance().countArticles(-1, -1, ArticleStatus::Unread), 1);
    QCOMPARE(DatabaseManager::instance().countArticles(101, -1, ArticleStatus::Unread), 1);
    QCOMPARE(DatabaseManager::instance().countArticles(-1, 1, ArticleStatus::Unread), 1);

    auto articleOpt = DatabaseManager::instance().getArticleById(1001);
    QVERIFY(articleOpt.has_value());
    QCOMPARE(articleOpt->title, QString("Article 1"));
}

void DatabaseManagerTest::testUnreadArticleIds()
{
    DatabaseManager::instance().saveCategories({{1, "Tech", 0}});
    DatabaseManager::instance().saveFeeds({{101, "The Verge", "https://theverge.com", "https://theverge.com/rss", 1, 0, 99, false}});

    Article a1;
    a1.id = 1001;
    a1.feedId = 101;
    a1.title = "Article 1";
    a1.status = ArticleStatus::Unread;
    a1.starred = false;
    a1.publishedAt = QDateTime::fromString("2026-04-07T12:00:00Z", Qt::ISODate);

    Article a2;
    a2.id = 1002;
    a2.feedId = 101;
    a2.title = "Article 2";
    a2.status = ArticleStatus::Read;
    a2.starred = true;
    a2.publishedAt = QDateTime::fromString("2026-04-07T11:00:00Z", Qt::ISODate);
    DatabaseManager::instance().saveArticles({a1, a2});

    QCOMPARE(DatabaseManager::instance().getUnreadArticleIds(), QList<qint64>{1001});
    QCOMPARE(DatabaseManager::instance().getUnreadArticleIds(101), QList<qint64>{1001});
    QCOMPARE(DatabaseManager::instance().getUnreadArticleIds(-1, 1), QList<qint64>{1001});
    QVERIFY(DatabaseManager::instance().getUnreadArticleIds(-1, -1, true).isEmpty());
}

void DatabaseManagerTest::testArticleMutation()
{
    Article a1;
    a1.id = 1001;
    a1.feedId = 101;
    a1.title = "Article 1";
    a1.status = ArticleStatus::Unread;
    a1.starred = false;
    DatabaseManager::instance().saveArticles({a1});

    DatabaseManager::instance().markAsRead(1001, true);
    auto a = DatabaseManager::instance().getArticleById(1001);
    QCOMPARE(a->status, ArticleStatus::Read);

    DatabaseManager::instance().toggleStar(1001, true);
    a = DatabaseManager::instance().getArticleById(1001);
    QVERIFY(a->starred);

    DatabaseManager::instance().updateArticleContent(1001, "New Content");
    a = DatabaseManager::instance().getArticleById(1001);
    QCOMPARE(a->content, QString("New Content"));
}

void DatabaseManagerTest::testCategoryTitles()
{
    DatabaseManager::instance().saveCategories({{1, "Tech", 0}});
    DatabaseManager::instance().saveFeeds({{101, "The Verge", "https://theverge.com", "https://theverge.com/rss", 1, 0, 99, false}});
    QCOMPARE(DatabaseManager::instance().getCategoryTitle(1), QString("Tech"));
    QCOMPARE(DatabaseManager::instance().getFeedTitle(101), QString("The Verge"));
}

void DatabaseManagerTest::testClearAllData()
{
    DatabaseManager::instance().saveCategories({{1, "Tech", 0}});
    DatabaseManager::instance().saveFeeds({{101, "The Verge", "https://theverge.com", "https://theverge.com/rss", 1, 0, 0, false}});
    Article a1; a1.id = 1001; a1.feedId = 101; a1.title = "Article 1";
    DatabaseManager::instance().saveArticles({a1});

    DatabaseManager::instance().setSyncState(QStringLiteral("account_url"), QStringLiteral("https://rss.example.com"));
    DatabaseManager::instance().markAsRead(1001, true);
    QVERIFY(!DatabaseManager::instance().getPendingActions().isEmpty());

    DatabaseManager::instance().clearAllData();
    QVERIFY(DatabaseManager::instance().getArticles(-1, -1, ArticleStatus::All).isEmpty());
    QVERIFY(DatabaseManager::instance().getAllFeeds().isEmpty());
    QVERIFY(DatabaseManager::instance().getAllCategories().isEmpty());
    QVERIFY(DatabaseManager::instance().getPendingActions().isEmpty());
    QCOMPARE(DatabaseManager::instance().getSyncState(QStringLiteral("account_url"), QStringLiteral("empty")),
             QStringLiteral("empty"));
}

void DatabaseManagerTest::testPurgeOldReadArticles()
{
    DatabaseManager::instance().clearAllData();
    
    Article oldRead, oldReadPending, oldStarred, newRead, unread;
    oldRead.id = 1; oldRead.feedId = 1; oldRead.title = "Old Read"; oldRead.status = ArticleStatus::Read; oldRead.starred = false;
    oldRead.publishedAt = QDateTime::currentDateTimeUtc().addDays(-10);

    oldReadPending.id = 5; oldReadPending.feedId = 1; oldReadPending.title = "Old Read Pending";
    oldReadPending.status = ArticleStatus::Read; oldReadPending.starred = false;
    oldReadPending.publishedAt = QDateTime::currentDateTimeUtc().addDays(-10);
    
    oldStarred.id = 2; oldStarred.feedId = 1; oldStarred.title = "Old Starred"; oldStarred.status = ArticleStatus::Read; oldStarred.starred = true;
    oldStarred.publishedAt = QDateTime::currentDateTimeUtc().addDays(-10);
    
    newRead.id = 3; newRead.feedId = 1; newRead.title = "New Read"; newRead.status = ArticleStatus::Read; newRead.starred = false;
    newRead.publishedAt = QDateTime::currentDateTimeUtc().addDays(-1);
    
    unread.id = 4; unread.feedId = 1; unread.title = "Unread"; unread.status = ArticleStatus::Unread; unread.starred = false;
    unread.publishedAt = QDateTime::currentDateTimeUtc().addDays(-10);
    
    DatabaseManager::instance().saveArticles({oldRead, oldReadPending, oldStarred, newRead, unread});
    DatabaseManager::instance().markAsRead(5, true);
    
    DatabaseManager::instance().purgeOldReadArticles(7);
    
    auto remaining = DatabaseManager::instance().getArticles(-1, -1, ArticleStatus::All, false);
    QCOMPARE(remaining.size(), 4);
    
    bool oldReadFound = false;
    bool oldReadPendingFound = false;
    for (const auto& a : remaining) {
        if (a.id == 1) oldReadFound = true;
        if (a.id == 5) oldReadPendingFound = true;
    }
    QVERIFY(!oldReadFound);
    QVERIFY(oldReadPendingFound);
}

void DatabaseManagerTest::testWelcomeArticle()
{
    DatabaseManager::instance().clearAllData();
    QVERIFY(DatabaseManager::instance().initWithPath(m_mainDbPath));
    
    auto articles = DatabaseManager::instance().getArticles(-1, -1, ArticleStatus::Unread);
    QCOMPARE(articles.size(), 1);
    QCOMPARE(articles.first().id, qint64(-1));
    QCOMPARE(articles.first().feedId, qint64(-1));
    QCOMPARE(articles.first().title, QStringLiteral("Welcome to Kiriflux!"));

    // Saving a real server article (including id=1!) removes the synthetic welcome row without collision
    Article realEntry1;
    realEntry1.id = 1;
    realEntry1.feedId = 101;
    realEntry1.title = QStringLiteral("Real Miniflux Entry #1");
    realEntry1.status = ArticleStatus::Unread;
    realEntry1.publishedAt = QDateTime::currentDateTimeUtc();
    QVERIFY(DatabaseManager::instance().saveArticles({realEntry1}));

    QVERIFY(!DatabaseManager::instance().getArticleById(-1).has_value());
    auto entry1 = DatabaseManager::instance().getArticleById(1);
    QVERIFY(entry1.has_value());
    QCOMPARE(entry1->title, QStringLiteral("Real Miniflux Entry #1"));
}

void DatabaseManagerTest::testPendingActionsAndAbaRevisions()
{
    DatabaseManager::instance().clearAllData();

    Article a1;
    a1.id = 1001;
    a1.feedId = 101;
    a1.title = QStringLiteral("Entry 1001");
    a1.status = ArticleStatus::Unread;
    a1.publishedAt = QDateTime::currentDateTimeUtc();

    Article a2;
    a2.id = 1002;
    a2.feedId = 202;
    a2.title = QStringLiteral("Entry 1002");
    a2.status = ArticleStatus::Unread;
    a2.publishedAt = QDateTime::currentDateTimeUtc();

    Article synthetic;
    synthetic.id = -1;
    synthetic.feedId = -1;
    synthetic.title = QStringLiteral("Welcome");
    synthetic.status = ArticleStatus::Unread;

    DatabaseManager::instance().saveArticles({synthetic});
    DatabaseManager::instance().markAsRead(-1, true);
    DatabaseManager::instance().toggleStar(-1, true);
    QVERIFY(DatabaseManager::instance().getPendingActions().isEmpty());

    DatabaseManager::instance().saveArticles({a1, a2});

    // ABA: mark read -> mark unread coalesces into 1 row with revision=2
    QSignalSpy unreadSpy(&DatabaseManager::instance(), &DatabaseManager::unreadCountsChanged);
    DatabaseManager::instance().markAsRead(1001, true);
    DatabaseManager::instance().markAsRead(1001, false);
    QCOMPARE(unreadSpy.count(), 2);

    // Silent mutation with enqueuePending=false, emitSignal=false
    DatabaseManager::instance().markArticlesAsRead({1002}, true, false, false);
    QCOMPARE(unreadSpy.count(), 2);

    // Orthogonal starred field creates a separate row without touching status
    DatabaseManager::instance().toggleStar(1001, true);

    auto actions = DatabaseManager::instance().getPendingActions();
    QCOMPARE(actions.size(), 2);

    PendingAction statusAct, starAct;
    for (const auto& act : actions) {
        if (act.field == QLatin1String("status")) statusAct = act;
        if (act.field == QLatin1String("starred")) starAct = act;
    }
    QCOMPARE(statusAct.entryId, qint64(1001));
    QCOMPARE(statusAct.desiredValue, QStringLiteral("unread"));
    QCOMPARE(statusAct.revision, qint64(2));

    QCOMPARE(starAct.entryId, qint64(1001));
    QCOMPARE(starAct.desiredValue, QStringLiteral("1"));
    QCOMPARE(starAct.revision, qint64(1));

    // Feed-level pending helpers
    QCOMPARE(DatabaseManager::instance().getFeedIdsWithPendingActions(), QSet<qint64>{101});

    // Stale revision 1 must NOT delete revision 2
    DatabaseManager::instance().deletePendingAction(1001, QStringLiteral("status"), 1);
    QCOMPARE(DatabaseManager::instance().getPendingActions().size(), 2);

    // Exact revision 2 deletes status row
    DatabaseManager::instance().deletePendingAction(1001, QStringLiteral("status"), 2);
    QCOMPARE(DatabaseManager::instance().getPendingActions().size(), 1);

    // Batch delete checks exact revision
    DatabaseManager::instance().deletePendingActions({{1001, QStringLiteral("starred"), QStringLiteral("1"), 99}});
    QCOMPARE(DatabaseManager::instance().getPendingActions().size(), 1);
    DatabaseManager::instance().deletePendingActions({{1001, QStringLiteral("starred"), QStringLiteral("1"), 1}});
    QVERIFY(DatabaseManager::instance().getPendingActions().isEmpty());

    DatabaseManager::instance().markAsRead(1001, true);
    QCOMPARE(DatabaseManager::instance().getPendingActions().size(), 1);
    DatabaseManager::instance().clearPendingActions();
    QVERIFY(DatabaseManager::instance().getPendingActions().isEmpty());
}

void DatabaseManagerTest::testSaveArticlesGuardsAndSkipNewRead()
{
    DatabaseManager::instance().clearAllData();

    Article a1;
    a1.id = 1001;
    a1.feedId = 101;
    a1.title = QStringLiteral("Original Title");
    a1.author = QStringLiteral("Author");
    a1.content = QStringLiteral("Body");
    a1.url = QStringLiteral("https://example.com/1001");
    a1.publishedAt = QDateTime::fromString(QStringLiteral("2026-04-07T12:00:00Z"), Qt::ISODate);
    a1.status = ArticleStatus::Unread;
    a1.starred = false;

    QVERIFY(DatabaseManager::instance().saveArticles({a1}));
    // No-op re-save must return false
    QVERIFY(!DatabaseManager::instance().saveArticles({a1}));

    // Local pending status='read' blocks server from reverting status to Unread,
    // while still allowing title and starred updates
    DatabaseManager::instance().markAsRead(1001, true);
    Article serverUpdate = a1;
    serverUpdate.title = QStringLiteral("Updated Title");
    serverUpdate.status = ArticleStatus::Unread;
    serverUpdate.starred = true;

    QVERIFY(DatabaseManager::instance().saveArticles({serverUpdate}));
    auto loaded = DatabaseManager::instance().getArticleById(1001);
    QVERIFY(loaded.has_value());
    QCOMPARE(loaded->title, QStringLiteral("Updated Title"));
    QCOMPARE(loaded->status, ArticleStatus::Read);
    QVERIFY(loaded->starred);

    // Second identical save with pending guard must be a no-op (returns false)
    QVERIFY(!DatabaseManager::instance().saveArticles({serverUpdate}));

    // Pending starred='0' blocks server from reverting starred to true
    DatabaseManager::instance().toggleStar(1001, false);
    QVERIFY(!DatabaseManager::instance().saveArticles({serverUpdate}));
    loaded = DatabaseManager::instance().getArticleById(1001);
    QVERIFY(!loaded->starred);

    // Pending guards MUST also hold under skipNewRead=true (updateOnlyQuery branch)
    Article guardedSkipUpdate = serverUpdate;
    guardedSkipUpdate.title = QStringLiteral("Guarded Skip Title");
    guardedSkipUpdate.status = ArticleStatus::Unread; // blocked by pending status='read'
    guardedSkipUpdate.starred = true;                  // blocked by pending starred='0'
    QVERIFY(DatabaseManager::instance().saveArticles({guardedSkipUpdate}, /*skipNewRead=*/true));
    loaded = DatabaseManager::instance().getArticleById(1001);
    QCOMPARE(loaded->title, QStringLiteral("Guarded Skip Title"));
    QCOMPARE(loaded->status, ArticleStatus::Read);
    QVERIFY(!loaded->starred);

    DatabaseManager::instance().clearPendingActions();
    DatabaseManager::instance().markAsRead(1001, false, /*enqueuePending=*/false);
    DatabaseManager::instance().toggleStar(1001, true, /*enqueuePending=*/false);

    // skipNewRead=true:
    // 1. Existing row updated to Read (and unstarred)
    Article existingRead = serverUpdate;
    existingRead.status = ArticleStatus::Read;
    existingRead.starred = false;
    QVERIFY(DatabaseManager::instance().saveArticles({existingRead}, /*skipNewRead=*/true));
    loaded = DatabaseManager::instance().getArticleById(1001);
    QCOMPARE(loaded->status, ArticleStatus::Read);
    QVERIFY(!loaded->starred);

    // 2. Unseen non-starred Read or Removed article must NOT be inserted
    Article unseenRead = a1;
    unseenRead.id = 2001;
    unseenRead.status = ArticleStatus::Read;
    unseenRead.starred = false;

    Article unseenRemoved = a1;
    unseenRemoved.id = 2002;
    unseenRemoved.status = ArticleStatus::Removed;
    unseenRemoved.starred = false;

    QVERIFY(!DatabaseManager::instance().saveArticles({unseenRead, unseenRemoved}, /*skipNewRead=*/true));
    QVERIFY(!DatabaseManager::instance().getArticleById(2001).has_value());
    QVERIFY(!DatabaseManager::instance().getArticleById(2002).has_value());

    // 3. Unseen Unread or Starred Read article MUST be inserted
    Article unseenUnread = a1;
    unseenUnread.id = 2003;
    unseenUnread.status = ArticleStatus::Unread;
    unseenUnread.starred = false;

    Article unseenStarredRead = a1;
    unseenStarredRead.id = 2004;
    unseenStarredRead.status = ArticleStatus::Read;
    unseenStarredRead.starred = true;

    QVERIFY(DatabaseManager::instance().saveArticles({unseenUnread, unseenStarredRead}, /*skipNewRead=*/true));
    QVERIFY(DatabaseManager::instance().getArticleById(2003).has_value());
    QVERIFY(DatabaseManager::instance().getArticleById(2004).has_value());
}

void DatabaseManagerTest::testOrphanSafePruning()
{
    DatabaseManager::instance().clearAllData();

    Category c1{1, QStringLiteral("Cat 1"), 0};
    Category c2{2, QStringLiteral("Cat 2"), 0};
    DatabaseManager::instance().saveCategories({c1, c2});
    DatabaseManager::instance().saveCategories({c1}, /*pruneMissing=*/true);
    auto cats = DatabaseManager::instance().getAllCategories();
    QCOMPARE(cats.size(), 1);
    QCOMPARE(cats.first().id, qint64(1));

    // Empty category prune must not fail
    DatabaseManager::instance().saveCategories({}, /*pruneMissing=*/true);
    QVERIFY(DatabaseManager::instance().getAllCategories().isEmpty());

    Feed f1{101, QStringLiteral("Feed 1"), {}, {}, 1, 0, 0, false};
    Feed f2{102, QStringLiteral("Feed 2"), {}, {}, 1, 0, 0, false};
    DatabaseManager::instance().saveFeeds({f1, f2});

    Article a1; a1.id = 1; a1.feedId = 101; a1.title = QStringLiteral("A1");
    Article a2; a2.id = 2; a2.feedId = 102; a2.title = QStringLiteral("A2");
    DatabaseManager::instance().saveArticles({a1, a2});
    DatabaseManager::instance().markAsRead(1, true);
    DatabaseManager::instance().markAsRead(2, true);

    // Prune f2 -> deletes f2, article 2, its FTS5 entry, and pending action for article 2
    DatabaseManager::instance().saveFeeds({f1}, /*pruneMissing=*/true);
    QCOMPARE(DatabaseManager::instance().getAllFeeds().size(), 1);
    QVERIFY(DatabaseManager::instance().getArticleById(1).has_value());
    QVERIFY(!DatabaseManager::instance().getArticleById(2).has_value());
    QCOMPARE(DatabaseManager::instance().countArticles(-1, -1, ArticleStatus::All, false, QStringLiteral("A1")), 1);
    QCOMPARE(DatabaseManager::instance().countArticles(-1, -1, ArticleStatus::All, false, QStringLiteral("A2")), 0);
    const auto remainingActions = DatabaseManager::instance().getPendingActions();
    QCOMPARE(remainingActions.size(), 1);
    QCOMPARE(remainingActions.first().entryId, qint64(1));

    // Large prune (> SQLITE_MAX_VARIABLE_NUMBER = 999)
    QList<Feed> manyFeeds;
    manyFeeds.reserve(1200);
    for (int i = 1; i <= 1200; ++i) {
        manyFeeds.append({1000 + i, QStringLiteral("Feed %1").arg(i), {}, {}, 1, 0, 0, false});
    }
    DatabaseManager::instance().saveFeeds(manyFeeds);
    QCOMPARE(DatabaseManager::instance().getAllFeeds().size(), 1201);

    DatabaseManager::instance().saveFeeds({f1}, /*pruneMissing=*/true);
    QCOMPARE(DatabaseManager::instance().getAllFeeds().size(), 1);

    // Empty feed prune must succeed without NOT IN () SQL error
    DatabaseManager::instance().saveFeeds({}, /*pruneMissing=*/true);
    QVERIFY(DatabaseManager::instance().getAllFeeds().isEmpty());
    QVERIFY(DatabaseManager::instance().getArticles(-1, -1, ArticleStatus::All).isEmpty());
    QVERIFY(DatabaseManager::instance().getPendingActions().isEmpty());
}

void DatabaseManagerTest::testReconciliationAndUnreadCounts()
{
    DatabaseManager::instance().clearAllData();

    Feed f1{101, QStringLiteral("F1"), {}, {}, 1, 0, 0, false};
    Feed f2{102, QStringLiteral("F2"), {}, {}, 1, 0, 0, false};
    DatabaseManager::instance().saveFeeds({f1, f2});

    Article a1; a1.id = 1; a1.feedId = 101; a1.status = ArticleStatus::Unread; a1.starred = true;
    Article a2; a2.id = 2; a2.feedId = 101; a2.status = ArticleStatus::Unread; a2.starred = true;
    Article a3; a3.id = 3; a3.feedId = 102; a3.status = ArticleStatus::Unread; a3.starred = false;
    Article a4; a4.id = 4; a4.feedId = 102; a4.status = ArticleStatus::Unread; a4.starred = true;
    Article a5; a5.id = 5; a5.feedId = 102; a5.status = ArticleStatus::Read; a5.starred = false;
    DatabaseManager::instance().saveArticles({a1, a2, a3, a4, a5});

    // Pending actions protect a2 (status='unread') and a4 (starred='1')
    DatabaseManager::instance().markAsRead(2, false);
    DatabaseManager::instance().toggleStar(4, true);

    const QHash<qint64, int> counts = DatabaseManager::instance().getUnreadCountsByFeed();
    QCOMPARE(counts.value(101), 2);
    QCOMPARE(counts.value(102), 2);

    // Reconcile unread IDs for feed 101 with empty serverUnreadIds:
    // a1 becomes Read, a2 stays Unread (pending 'status'), no unreadCountsChanged signal emitted
    QSignalSpy unreadSpy(&DatabaseManager::instance(), &DatabaseManager::unreadCountsChanged);
    QVERIFY(DatabaseManager::instance().reconcileUnreadIds({}, 101));
    QCOMPARE(unreadSpy.count(), 0);
    QCOMPARE(DatabaseManager::instance().getArticleById(1)->status, ArticleStatus::Read);
    QCOMPARE(DatabaseManager::instance().getArticleById(2)->status, ArticleStatus::Unread);
    QCOMPARE(DatabaseManager::instance().getArticleById(3)->status, ArticleStatus::Unread);

    // Second identical reconcile is a no-op
    QVERIFY(!DatabaseManager::instance().reconcileUnreadIds({}, 101));

    // Global reconcile keeping only {3, 4}: a2 still protected, nothing else to mark read
    QVERIFY(!DatabaseManager::instance().reconcileUnreadIds({2, 3, 4}));
    QVERIFY(DatabaseManager::instance().reconcileUnreadIds({})); // marks a3 and a4 read
    QCOMPARE(DatabaseManager::instance().getArticleById(3)->status, ArticleStatus::Read);
    QCOMPARE(DatabaseManager::instance().getArticleById(4)->status, ArticleStatus::Read);
    QCOMPARE(DatabaseManager::instance().getArticleById(2)->status, ArticleStatus::Unread);

    // Reconcile starred IDs keeping only {1}: a2 unstarred, a4 protected by pending 'starred'
    QVERIFY(DatabaseManager::instance().reconcileStarredIds({1}));
    QVERIFY(DatabaseManager::instance().getArticleById(1)->starred);
    QVERIFY(!DatabaseManager::instance().getArticleById(2)->starred);
    QVERIFY(DatabaseManager::instance().getArticleById(4)->starred);

    // No-op starred reconcile returns false
    QVERIFY(!DatabaseManager::instance().reconcileStarredIds({1}));

    // >1,000 IDs exercise multi-chunk IN (...) batching (exceeds SQLite 999 bind limit)
    QList<Article> bulk;
    bulk.reserve(1100);
    for (int i = 1000; i < 2100; ++i) {
        Article a;
        a.id = i;
        a.feedId = 101;
        a.title = QStringLiteral("Bulk %1").arg(i);
        a.status = ArticleStatus::Unread;
        a.starred = true;
        bulk.append(a);
    }
    QVERIFY(DatabaseManager::instance().saveArticles(bulk));
    QVERIFY(DatabaseManager::instance().reconcileUnreadIds({}));
    QCOMPARE(DatabaseManager::instance().getUnreadArticleIds().size(), 1); // only pending #2
    QVERIFY(DatabaseManager::instance().reconcileStarredIds({1}));
    QCOMPARE(DatabaseManager::instance().getArticleById(2099)->starred, false);
}

void DatabaseManagerTest::testFts5SearchAndSync()
{
    DatabaseManager::instance().clearAllData();

    Feed f1{101, QStringLiteral("Linux Feed"), {}, {}, 1, 0, 0, false};
    DatabaseManager::instance().saveFeeds({f1});

    const QDateTime now = QDateTime::currentDateTimeUtc();
    Article a1;
    a1.id = 1;
    a1.feedId = 101;
    a1.title = QStringLiteral("Wayland Explicit Sync on Radeon");
    a1.author = QStringLiteral("Liam Squires");
    a1.content = QStringLiteral("<div class=\"wrap\"><p>Native <a href=\"https://secreturltoken.example\">compositing</a> with GLIBC_2.43 and C++20.</p></div>");
    a1.url = QStringLiteral("https://onlyinurltoken.example/post");
    a1.publishedAt = now;
    a1.status = ArticleStatus::Unread;

    Article a2;
    a2.id = 2;
    a2.feedId = 101;
    a2.title = QStringLiteral("Old Read Article");
    a2.author = QStringLiteral("Jane Doe");
    a2.content = QStringLiteral("<p>Kernel scheduler benchmarks and frame pacing.</p>");
    a2.url = QStringLiteral("https://example.com/2");
    a2.publishedAt = now.addDays(-30);
    a2.status = ArticleStatus::Read;

    QVERIFY(DatabaseManager::instance().saveArticles({a1, a2}));

    // Title, author, stripped content, and prefix matching
    QCOMPARE(DatabaseManager::instance().countArticles(-1, -1, ArticleStatus::All, false, QStringLiteral("wayl")), 1);
    QCOMPARE(DatabaseManager::instance().getArticles(-1, -1, ArticleStatus::All, false, -1, 0, QStringLiteral("Liam")).first().id, qint64(1));
    QCOMPARE(DatabaseManager::instance().countArticles(-1, -1, ArticleStatus::All, false, QStringLiteral("compositing")), 1);

    // Must NOT match raw HTML tags/attributes or URL-only tokens
    QCOMPARE(DatabaseManager::instance().countArticles(-1, -1, ArticleStatus::All, false, QStringLiteral("href")), 0);
    QCOMPARE(DatabaseManager::instance().countArticles(-1, -1, ArticleStatus::All, false, QStringLiteral("wrap")), 0);
    QCOMPARE(DatabaseManager::instance().countArticles(-1, -1, ArticleStatus::All, false, QStringLiteral("onlyinurltoken")), 0);
    QCOMPARE(DatabaseManager::instance().countArticles(-1, -1, ArticleStatus::All, false, QStringLiteral("secreturltoken")), 0);

    // Safe quoting of punctuation / unmatched quotes
    QCOMPARE(DatabaseManager::instance().countArticles(-1, -1, ArticleStatus::All, false, QStringLiteral("GLIBC_2.43")), 1);
    QCOMPARE(DatabaseManager::instance().countArticles(-1, -1, ArticleStatus::All, false, QStringLiteral("\"wayl")), 1);

    // Updating article content refreshes FTS5 index
    DatabaseManager::instance().updateArticleContent(1, QStringLiteral("<p>Brand new zephyr keyword inside body.</p>"));
    QCOMPARE(DatabaseManager::instance().countArticles(-1, -1, ArticleStatus::All, false, QStringLiteral("compositing")), 0);
    QCOMPARE(DatabaseManager::instance().countArticles(-1, -1, ArticleStatus::All, false, QStringLiteral("zephyr")), 1);

    // Purging old read articles removes them from FTS5 index
    QCOMPARE(DatabaseManager::instance().countArticles(-1, -1, ArticleStatus::All, false, QStringLiteral("scheduler")), 1);
    DatabaseManager::instance().purgeOldReadArticles(7);
    QCOMPARE(DatabaseManager::instance().countArticles(-1, -1, ArticleStatus::All, false, QStringLiteral("scheduler")), 0);

    // Clear all wipes FTS5 cleanly
    DatabaseManager::instance().clearAllData();
    QCOMPARE(DatabaseManager::instance().countArticles(-1, -1, ArticleStatus::All, false, QStringLiteral("zephyr")), 0);
}

void DatabaseManagerTest::testUnreadArticleIdsOlderThan()
{
    DatabaseManager::instance().clearAllData();

    Feed f1{101, QStringLiteral("F1"), {}, {}, 1, 0, 0, false};
    DatabaseManager::instance().saveFeeds({f1});

    const QDateTime now = QDateTime::currentDateTimeUtc();
    Article aFresh; aFresh.id = 1; aFresh.feedId = 101; aFresh.title = QStringLiteral("Fresh"); aFresh.status = ArticleStatus::Unread; aFresh.publishedAt = now.addSecs(-3600);
    Article a3d; a3d.id = 2; a3d.feedId = 101; a3d.title = QStringLiteral("3 days"); a3d.status = ArticleStatus::Unread; a3d.publishedAt = now.addDays(-3);
    Article a15d; a15d.id = 3; a15d.feedId = 101; a15d.title = QStringLiteral("15 days"); a15d.status = ArticleStatus::Unread; a15d.publishedAt = now.addDays(-15);
    Article a45d; a45d.id = 4; a45d.feedId = 101; a45d.title = QStringLiteral("45 days"); a45d.status = ArticleStatus::Unread; a45d.publishedAt = now.addDays(-45);
    Article aDateless; aDateless.id = 5; aDateless.feedId = 101; aDateless.title = QStringLiteral("No date"); aDateless.status = ArticleStatus::Unread; aDateless.publishedAt = QDateTime();
    Article aReadOld; aReadOld.id = 6; aReadOld.feedId = 101; aReadOld.title = QStringLiteral("Already read"); aReadOld.status = ArticleStatus::Read; aReadOld.publishedAt = now.addDays(-100);
    DatabaseManager::instance().saveArticles({aFresh, a3d, a15d, a45d, aDateless, aReadOld});

    // All unread (no cutoff): 1, 2, 3, 4, 5
    QCOMPARE(DatabaseManager::instance().getUnreadArticleIds(101).size(), 5);

    // Older than 1 day: 2, 3, 4 (dateless #5 must NOT be included!)
    auto old1 = DatabaseManager::instance().getUnreadArticleIds(101, -1, false, now.addDays(-1));
    QSet<qint64> set1(old1.begin(), old1.end());
    QCOMPARE(set1, (QSet<qint64>{2, 3, 4}));

    // Older than 7 days: 3, 4
    auto old7 = DatabaseManager::instance().getUnreadArticleIds(101, -1, false, now.addDays(-7));
    QSet<qint64> set7(old7.begin(), old7.end());
    QCOMPARE(set7, (QSet<qint64>{3, 4}));

    // Older than 30 days: 4 only
    auto old30 = DatabaseManager::instance().getUnreadArticleIds(101, -1, false, now.addDays(-30));
    QSet<qint64> set30(old30.begin(), old30.end());
    QCOMPARE(set30, (QSet<qint64>{4}));
}

void DatabaseManagerTest::testUnreadCountsByCategoryAndOptimize()
{
    DatabaseManager::instance().clearAllData();

    DatabaseManager::instance().saveCategories({
        {1, QStringLiteral("Tech"), 0},
        {2, QStringLiteral("Science"), 0}
    });
    DatabaseManager::instance().saveFeeds({
        {101, QStringLiteral("F1"), {}, {}, 1, 0, 0, false},
        {102, QStringLiteral("F2"), {}, {}, 1, 0, 0, false},
        {201, QStringLiteral("F3"), {}, {}, 2, 0, 0, false},
        {301, QStringLiteral("NoCat"), {}, {}, 0, 0, 0, false}
    });

    const QDateTime now = QDateTime::currentDateTimeUtc();
    Article a1; a1.id = 1; a1.feedId = 101; a1.title = QStringLiteral("T1"); a1.status = ArticleStatus::Unread; a1.publishedAt = now;
    Article a2; a2.id = 2; a2.feedId = 102; a2.title = QStringLiteral("T2"); a2.status = ArticleStatus::Unread; a2.publishedAt = now;
    Article a3; a3.id = 3; a3.feedId = 102; a3.title = QStringLiteral("T3"); a3.status = ArticleStatus::Read; a3.publishedAt = now;
    Article a4; a4.id = 4; a4.feedId = 201; a4.title = QStringLiteral("S1"); a4.status = ArticleStatus::Unread; a4.publishedAt = now;
    Article a5; a5.id = 5; a5.feedId = 301; a5.title = QStringLiteral("N1"); a5.status = ArticleStatus::Unread; a5.publishedAt = now;
    DatabaseManager::instance().saveArticles({a1, a2, a3, a4, a5});

    const QHash<qint64, int> catCounts = DatabaseManager::instance().getUnreadCountsByCategory();
    QCOMPARE(catCounts.value(1), 2);
    QCOMPARE(catCounts.value(2), 1);
    QVERIFY(!catCounts.contains(0));

    // Re-saving identical feeds with pruneMissing=true skips orphan cleanup and preserves FTS entries
    DatabaseManager::instance().saveFeeds({
        {101, QStringLiteral("F1"), {}, {}, 1, 0, 0, false},
        {102, QStringLiteral("F2"), {}, {}, 1, 0, 0, false},
        {201, QStringLiteral("F3"), {}, {}, 2, 0, 0, false},
        {301, QStringLiteral("NoCat"), {}, {}, 0, 0, 0, false}
    }, /*pruneMissing=*/true);
    QCOMPARE(DatabaseManager::instance().countArticles(-1, -1, ArticleStatus::All, false, QStringLiteral("T1")), 1);

    // Verify auto_vacuum = INCREMENTAL on disk DB and optimizeDatabase() runs both paths cleanly
    DatabaseManager::instance().optimizeDatabase();
    QSqlQuery avQuery(QSqlDatabase::database(DatabaseManager::instance().connectionName()));
    QVERIFY(avQuery.exec(QStringLiteral("PRAGMA auto_vacuum")));
    QVERIFY(avQuery.next());
    QCOMPARE(avQuery.value(0).toInt(), 2);

    DatabaseManager::instance().optimizeDatabase();
    QCOMPARE(DatabaseManager::instance().countArticles(-1, -1, ArticleStatus::All), 5);
}

void DatabaseManagerTest::testIsolatedInstances()
{
    DatabaseManager dbA;
    DatabaseManager dbB;
    QVERIFY(dbA.connectionName() != dbB.connectionName());
    QVERIFY(dbA.initWithPath(QStringLiteral(":memory:")));
    QVERIFY(dbB.initWithPath(QStringLiteral(":memory:")));
    dbA.clearAllData();
    dbB.clearAllData();

    dbA.saveCategories({{1, QStringLiteral("OnlyInA"), 0}});
    dbB.saveCategories({{2, QStringLiteral("OnlyInB"), 0}});

    QCOMPARE(dbA.getAllCategories().size(), 1);
    QCOMPARE(dbA.getCategoryTitle(1), QStringLiteral("OnlyInA"));
    QVERIFY(dbA.getCategoryTitle(2).isEmpty());

    QCOMPARE(dbB.getAllCategories().size(), 1);
    QCOMPARE(dbB.getCategoryTitle(2), QStringLiteral("OnlyInB"));
    QVERIFY(dbB.getCategoryTitle(1).isEmpty());
}

QTEST_GUILESS_MAIN(DatabaseManagerTest)
#include "DatabaseManagerTest.moc"
