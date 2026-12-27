// SPDX-License-Identifier: GPL-3.0-or-later
#include "DatabaseManager.h"
#include "HtmlDocumentParser.h"
#include "KirifluxLogging.h"
#include "kiriflux.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <atomic>

static QString generateConnectionName()
{
    static std::atomic<quint64> s_nextId{1};
    return QStringLiteral("kiriflux_%1").arg(s_nextId.fetch_add(1, std::memory_order_relaxed));
}

DatabaseManager& DatabaseManager::instance()
{
    static DatabaseManager* inst = nullptr;
    if (!inst) {
        inst = new DatabaseManager(nullptr);
        qAddPostRoutine([]() {
            delete inst;
            inst = nullptr;
        });
    }
    return *inst;
}

DatabaseManager::DatabaseManager(QObject *parent)
    : QObject(parent)
    , m_connectionName(generateConnectionName())
{
}

DatabaseManager::~DatabaseManager()
{
    closeDb();
}

void DatabaseManager::closeDb()
{
    {
        QSqlDatabase db = QSqlDatabase::database(m_connectionName, false);
        if (db.isValid() && db.isOpen()) {
            db.close();
        }
    }
    if (QSqlDatabase::contains(m_connectionName)) {
        QSqlDatabase::removeDatabase(m_connectionName);
    }
}

bool DatabaseManager::init()
{
    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir(dataDir).mkpath(QStringLiteral("."));
    return initWithPath(dataDir + QStringLiteral("/kiriflux.db"));
}

QSqlDatabase DatabaseManager::getDb() const
{
    if (QSqlDatabase::contains(m_connectionName)) {
        return QSqlDatabase::database(m_connectionName);
    }

    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connectionName);
    db.setDatabaseName(m_dbPath);
    db.setConnectOptions(QStringLiteral("QSQLITE_BUSY_TIMEOUT=5000"));

    if (!db.open()) {
        qCWarning(KIRIFLUX_DB) << "Failed to open database:" << db.lastError().text();
        return db;
    }

    if (m_dbPath != QStringLiteral(":memory:")) {
        QSqlQuery pragmaQuery(db);
        if (!pragmaQuery.exec(QStringLiteral("PRAGMA journal_mode=WAL"))) {
            qCWarning(KIRIFLUX_DB) << "Failed to enable WAL mode:" << pragmaQuery.lastError().text();
        }
        if (!pragmaQuery.exec(QStringLiteral("PRAGMA synchronous=NORMAL"))) {
            qCWarning(KIRIFLUX_DB) << "Failed to set synchronous=NORMAL:" << pragmaQuery.lastError().text();
        }
    }
    return db;
}

static QString stripHtmlForMigrationFts(const QString& html)
{
    return HtmlDocumentParser::stripHtmlToPlainText(html);
}

bool DatabaseManager::initWithPath(const QString &dbPath)
{
    closeDb();
    m_dbPath = dbPath;
    
    QSqlDatabase db = getDb();
    if (!db.isOpen()) {
        return false;
    }

    qCDebug(KIRIFLUX_DB) << "Database opened successfully at:" << dbPath;

    QSqlQuery query(db);
    if (m_dbPath != QStringLiteral(":memory:")) {
        // Must execute before any tables are created on a brand-new database.
        query.exec(QStringLiteral("PRAGMA auto_vacuum = INCREMENTAL"));
    }

    // Create feeds table
    if (!query.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS feeds ("
            "id INTEGER PRIMARY KEY, "
            "title TEXT, "
            "site_url TEXT, "
            "feed_url TEXT, "
            "category_id INTEGER, "
            "icon_id INTEGER DEFAULT 0, "
            "icon_data TEXT DEFAULT ''"
            ")"))) {
        qCWarning(KIRIFLUX_DB) << "Failed to create feeds table:" << query.lastError().text();
    }

    // Create categories table
    if (!query.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS categories ("
            "id INTEGER PRIMARY KEY, "
            "title TEXT"
            ")"))) {
        qCWarning(KIRIFLUX_DB) << "Failed to create categories table:" << query.lastError().text();
    }

    // Create articles table
    if (!query.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS articles ("
            "id INTEGER PRIMARY KEY, "
            "feed_id INTEGER, "
            "title TEXT, "
            "author TEXT, "
            "content TEXT, "
            "url TEXT, "
            "published_at TEXT, "
            "status INTEGER NOT NULL DEFAULT 0, "
            "starred BOOLEAN, "
            "FOREIGN KEY(feed_id) REFERENCES feeds(id)"
            ")"))) {
        qCWarning(KIRIFLUX_DB) << "Failed to create articles table:" << query.lastError().text();
    }
    
    int schemaVersion = 0;
    if (query.exec(QStringLiteral("PRAGMA user_version")) && query.next()) {
        schemaVersion = query.value(0).toInt();
    }

    if (schemaVersion < 1) {
        // Migration v1: Convert legacy string statuses ('unread', 'read') to integer-based statuses ('0', '1')
        query.exec(QStringLiteral("UPDATE articles SET status = '0' WHERE status = 'unread'"));
        query.exec(QStringLiteral("UPDATE articles SET status = '1' WHERE status = 'read'"));
        query.exec(QStringLiteral("UPDATE articles SET status = '2' WHERE status = 'removed'"));
    }

    if (schemaVersion < 2) {
        // Migration v2: Ensure feeds table has icon_id and icon_data columns
        bool hasIconId = false;
        bool hasIconData = false;
        if (query.exec(QStringLiteral("PRAGMA table_info(feeds)"))) {
            while (query.next()) {
                const QString col = query.value(1).toString();
                if (col == QLatin1String("icon_id")) hasIconId = true;
                else if (col == QLatin1String("icon_data")) hasIconData = true;
            }
        }
        if (!hasIconId && !query.exec(QStringLiteral("ALTER TABLE feeds ADD COLUMN icon_id INTEGER DEFAULT 0"))) {
            qCWarning(KIRIFLUX_DB) << "Failed to add icon_id column to feeds:" << query.lastError().text();
        }
        if (!hasIconData && !query.exec(QStringLiteral("ALTER TABLE feeds ADD COLUMN icon_data TEXT DEFAULT ''"))) {
            qCWarning(KIRIFLUX_DB) << "Failed to add icon_data column to feeds:" << query.lastError().text();
        }
        if (!query.exec(QStringLiteral("PRAGMA user_version = 2"))) {
            qCWarning(KIRIFLUX_DB) << "Failed to set PRAGMA user_version:" << query.lastError().text();
        }
    }

    if (schemaVersion < 3) {
        if (!db.transaction()) {
            qCWarning(KIRIFLUX_DB) << "Failed to start schema v3 migration transaction:" << db.lastError().text();
            return false;
        }
        bool v3Ok = true;
        if (!query.exec(QStringLiteral(
                "CREATE TABLE IF NOT EXISTS sync_state ("
                "key TEXT PRIMARY KEY, "
                "value TEXT NOT NULL"
                ")"))) {
            qCWarning(KIRIFLUX_DB) << "Failed to create sync_state table:" << query.lastError().text();
            v3Ok = false;
        }
        if (v3Ok && !query.exec(QStringLiteral(
                "CREATE TABLE IF NOT EXISTS pending_actions ("
                "entry_id INTEGER NOT NULL, "
                "field TEXT NOT NULL, "
                "desired_value TEXT NOT NULL, "
                "revision INTEGER NOT NULL DEFAULT 1, "
                "updated_at INTEGER NOT NULL, "
                "PRIMARY KEY (entry_id, field)"
                ")"))) {
            qCWarning(KIRIFLUX_DB) << "Failed to create pending_actions table:" << query.lastError().text();
            v3Ok = false;
        }
        if (v3Ok && !query.exec(QStringLiteral("PRAGMA user_version = 3"))) {
            qCWarning(KIRIFLUX_DB) << "Failed to set PRAGMA user_version = 3:" << query.lastError().text();
            v3Ok = false;
        }
        if (v3Ok) {
            if (!db.commit()) {
                qCWarning(KIRIFLUX_DB) << "Failed to commit schema v3 migration:" << db.lastError().text();
                return false;
            }
        } else {
            db.rollback();
            return false;
        }
    }

    if (schemaVersion < 4) {
        if (!db.transaction()) {
            qCWarning(KIRIFLUX_DB) << "Failed to start schema v4 migration transaction:" << db.lastError().text();
            return false;
        }
        bool v4Ok = true;
        if (!query.exec(QStringLiteral(
                "CREATE VIRTUAL TABLE IF NOT EXISTS articles_fts USING fts5("
                "title, author, content, "
                "tokenize='unicode61 remove_diacritics 2'"
                ")"))) {
            qCWarning(KIRIFLUX_DB) << "Failed to create articles_fts virtual table:" << query.lastError().text();
            v4Ok = false;
        }
        if (v4Ok) {
            QSqlQuery selectArticles(db);
            QSqlQuery insertFts(db);
            insertFts.prepare(QStringLiteral(
                "INSERT OR REPLACE INTO articles_fts (rowid, title, author, content) VALUES (?, ?, ?, ?)"));
            if (!selectArticles.exec(QStringLiteral("SELECT id, title, author, content FROM articles"))) {
                qCWarning(KIRIFLUX_DB) << "Failed to backfill articles_fts:" << selectArticles.lastError().text();
                v4Ok = false;
            } else {
                while (selectArticles.next()) {
                    insertFts.bindValue(0, selectArticles.value(0));
                    insertFts.bindValue(1, selectArticles.value(1));
                    insertFts.bindValue(2, selectArticles.value(2));
                    insertFts.bindValue(3, stripHtmlForMigrationFts(selectArticles.value(3).toString()));
                    if (!insertFts.exec()) {
                        qCWarning(KIRIFLUX_DB) << "Failed to insert row into articles_fts:" << insertFts.lastError().text();
                        v4Ok = false;
                        break;
                    }
                }
            }
        }
        if (v4Ok && !query.exec(QStringLiteral("PRAGMA user_version = 4"))) {
            qCWarning(KIRIFLUX_DB) << "Failed to set PRAGMA user_version = 4:" << query.lastError().text();
            v4Ok = false;
        }
        if (v4Ok) {
            if (!db.commit()) {
                qCWarning(KIRIFLUX_DB) << "Failed to commit schema v4 migration:" << db.lastError().text();
                return false;
            }
        } else {
            db.rollback();
            return false;
        }
    }

    if (schemaVersion < 5) {
        if (!db.transaction()) {
            qCWarning(KIRIFLUX_DB) << "Failed to start schema v5 migration transaction:" << db.lastError().text();
            return false;
        }
        bool v5Ok = true;
        bool statusIsInteger = false;
        {
            QSqlQuery infoQuery(db);
            if (!infoQuery.exec(QStringLiteral("PRAGMA table_info(articles)"))) {
                qCWarning(KIRIFLUX_DB) << "Failed to inspect articles table for schema v5 migration:" << infoQuery.lastError().text();
                v5Ok = false;
            } else {
                while (infoQuery.next()) {
                    if (infoQuery.value(1).toString() == QLatin1String("status")) {
                        statusIsInteger = (infoQuery.value(2).toString().trimmed().toUpper() == QLatin1String("INTEGER"));
                        break;
                    }
                }
            }
        }

        if (v5Ok && !statusIsInteger) {
            if (!query.exec(QStringLiteral(
                    "CREATE TABLE articles_v5 ("
                    "id INTEGER PRIMARY KEY, "
                    "feed_id INTEGER, "
                    "title TEXT, "
                    "author TEXT, "
                    "content TEXT, "
                    "url TEXT, "
                    "published_at TEXT, "
                    "status INTEGER NOT NULL DEFAULT 0, "
                    "starred BOOLEAN, "
                    "FOREIGN KEY(feed_id) REFERENCES feeds(id)"
                    ")"))) {
                qCWarning(KIRIFLUX_DB) << "Failed to create articles_v5 table:" << query.lastError().text();
                v5Ok = false;
            }
            if (v5Ok && !query.exec(QStringLiteral(
                    "INSERT INTO articles_v5 (id, feed_id, title, author, content, url, published_at, status, starred) "
                    "SELECT id, feed_id, title, author, content, url, published_at, "
                    "CASE WHEN status IN ('read', '1', 1) THEN 1 "
                    "WHEN status IN ('removed', '2', 2) THEN 2 "
                    "ELSE 0 END, "
                    "starred FROM articles"))) {
                qCWarning(KIRIFLUX_DB) << "Failed to migrate rows into articles_v5:" << query.lastError().text();
                v5Ok = false;
            }
            if (v5Ok && !query.exec(QStringLiteral("DROP TABLE articles"))) {
                qCWarning(KIRIFLUX_DB) << "Failed to drop legacy articles table:" << query.lastError().text();
                v5Ok = false;
            }
            if (v5Ok && !query.exec(QStringLiteral("ALTER TABLE articles_v5 RENAME TO articles"))) {
                qCWarning(KIRIFLUX_DB) << "Failed to rename articles_v5 to articles:" << query.lastError().text();
                v5Ok = false;
            }
        }

        if (v5Ok && !query.exec(QStringLiteral("PRAGMA user_version = 5"))) {
            qCWarning(KIRIFLUX_DB) << "Failed to set PRAGMA user_version = 5:" << query.lastError().text();
            v5Ok = false;
        }
        if (v5Ok) {
            if (!db.commit()) {
                qCWarning(KIRIFLUX_DB) << "Failed to commit schema v5 migration:" << db.lastError().text();
                return false;
            }
        } else {
            db.rollback();
            return false;
        }
    }

    // Add index for faster sorting by time
    if (!query.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_articles_published_at ON articles(published_at DESC)"))) {
        qCWarning(KIRIFLUX_DB) << "Failed to create articles index:" << query.lastError().text();
    }

    // Compound indexes for common filters (Feed/Status)
    if (!query.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_articles_feed_status ON articles(feed_id, status)"))) {
        qCWarning(KIRIFLUX_DB) << "Failed to create feed_status index:" << query.lastError().text();
    }

    // Index for starred articles
    if (!query.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_articles_starred ON articles(starred) WHERE starred = 1"))) {
        qCWarning(KIRIFLUX_DB) << "Failed to create starred index:" << query.lastError().text();
    }

    // Covering/composite indexes for sidebar and list queries
    if (!query.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_feeds_category_id ON feeds(category_id)"))) {
        qCWarning(KIRIFLUX_DB) << "Failed to create feeds category_id index:" << query.lastError().text();
    }
    if (!query.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_articles_status_pub_id ON articles(status, published_at DESC, id DESC)"))) {
        qCWarning(KIRIFLUX_DB) << "Failed to create articles status_pub_id index:" << query.lastError().text();
    }
    if (!query.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_articles_feed_status_pub_id ON articles(feed_id, status, published_at DESC, id DESC)"))) {
        qCWarning(KIRIFLUX_DB) << "Failed to create articles feed_status_pub_id index:" << query.lastError().text();
    }

    // Seed with welcome article if empty
    if (!query.exec(QStringLiteral("SELECT count(*) FROM articles"))) {
        qCWarning(KIRIFLUX_DB) << "Failed to check article count:" << query.lastError().text();
    }
    if (query.next() && query.value(0).toInt() == 0) {
        Article welcome;
        welcome.id = -1;
        welcome.feedId = -1;
        welcome.title = QStringLiteral("Welcome to Kiriflux!");
        welcome.author = QStringLiteral("Kiriflux Team");
        welcome.content = QStringLiteral("<h1>Welcome!</h1><p>Kiriflux is a desktop-first RSS reader for KDE Plasma 6.</p><p>Go to settings to configure your Miniflux API details and start syncing!</p><p><b>Shortcuts:</b><br/><b>J/K</b>: Navigation<br/><b>M</b>: Mark Read<br/><b>R</b>: Sync</p>");
        welcome.status = ArticleStatus::Unread;
        welcome.starred = false;
        welcome.publishedAt = QDateTime::currentDateTimeUtc();
        saveArticles({welcome});
    }

    return true;
}

void DatabaseManager::clearAllData()
{
    QSqlDatabase db = getDb();
    if (!db.transaction()) return;
    QSqlQuery query(db);
    if (!query.exec(QStringLiteral("DELETE FROM articles"))) qCWarning(KIRIFLUX_DB) << "Clear articles failed:" << query.lastError().text();
    if (!query.exec(QStringLiteral("DELETE FROM articles_fts"))) qCWarning(KIRIFLUX_DB) << "Clear articles_fts failed:" << query.lastError().text();
    if (!query.exec(QStringLiteral("DELETE FROM feeds"))) qCWarning(KIRIFLUX_DB) << "Clear feeds failed:" << query.lastError().text();
    if (!query.exec(QStringLiteral("DELETE FROM categories"))) qCWarning(KIRIFLUX_DB) << "Clear categories failed:" << query.lastError().text();
    if (!query.exec(QStringLiteral("DELETE FROM sync_state"))) qCWarning(KIRIFLUX_DB) << "Clear sync_state failed:" << query.lastError().text();
    if (!query.exec(QStringLiteral("DELETE FROM pending_actions"))) qCWarning(KIRIFLUX_DB) << "Clear pending_actions failed:" << query.lastError().text();
    db.commit();
}

void DatabaseManager::vacuum()
{
    QSqlQuery query(getDb());
    // VACUUM cannot run within a transaction
    if (!query.exec(QStringLiteral("VACUUM"))) {
        qCWarning(KIRIFLUX_DB) << "Failed to vacuum database:" << query.lastError().text();
    } else {
        qCDebug(KIRIFLUX_DB) << "Database vacuum successful.";
    }
}

void DatabaseManager::optimizeDatabase()
{
    // Used by UI to manually trigger an optimization
    purgeOldReadArticles(Settings::self()->pruneAfterDays());
    QSqlDatabase db = getDb();
    if (m_dbPath != QStringLiteral(":memory:")) {
        QSqlQuery avQuery(db);
        int autoVacuumMode = 0;
        if (avQuery.exec(QStringLiteral("PRAGMA auto_vacuum")) && avQuery.next()) {
            autoVacuumMode = avQuery.value(0).toInt();
        }
        if (autoVacuumMode != 2) {
            if (!avQuery.exec(QStringLiteral("PRAGMA auto_vacuum = INCREMENTAL"))) {
                qCWarning(KIRIFLUX_DB) << "Failed to set auto_vacuum=INCREMENTAL:" << avQuery.lastError().text();
            }
            vacuum();
        } else {
            if (!avQuery.exec(QStringLiteral("PRAGMA incremental_vacuum(200)"))) {
                qCWarning(KIRIFLUX_DB) << "Failed to run incremental_vacuum:" << avQuery.lastError().text();
            }
        }
        QSqlQuery optQuery(db);
        if (!optQuery.exec(QStringLiteral("PRAGMA optimize"))) {
            qCWarning(KIRIFLUX_DB) << "Failed to run PRAGMA optimize:" << optQuery.lastError().text();
        }
    } else {
        vacuum();
    }
    Settings::self()->setLastVacuumDate(QDateTime::currentDateTime());
    Settings::self()->save();
}
