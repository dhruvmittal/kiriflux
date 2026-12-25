// SPDX-License-Identifier: GPL-3.0-or-later
#include "DatabaseManager.h"
#include "HtmlDocumentParser.h"

#include <QCoreApplication>
#include <QStandardPaths>
#include <QDir>
#include "kiriflux.h"
#include <QSqlError>
#include <QSqlQuery>
#include <QDebug>
#include <QDateTime>
#include <QRegularExpression>
#include <algorithm>
#include "KirifluxLogging.h"

static const QString kConnectionName = QStringLiteral("kiriflux_main");
static constexpr int kSqlBatchSize = 500;

static QString stripHtmlForFts(const QString& html)
{
    return HtmlDocumentParser::stripHtmlToPlainText(html);
}

static QString buildFtsQuery(const QString& rawQuery)
{
    const QString trimmed = rawQuery.trimmed();
    if (trimmed.isEmpty()) {
        return {};
    }
    static const QRegularExpression splitRe(QStringLiteral("\\s+"));
    const QStringList tokens = trimmed.split(splitRe, Qt::SkipEmptyParts);
    QStringList ftsTerms;
    ftsTerms.reserve(tokens.size());
    for (QString tok : tokens) {
        tok.remove(QLatin1Char('"'));
        if (tok.isEmpty()) {
            continue;
        }
        ftsTerms.append(QLatin1Char('"') + tok + QLatin1String("\"*"));
    }
    return ftsTerms.join(QLatin1Char(' '));
}

static bool deleteIdsInBatches(QSqlDatabase& db, const QString& tableName, const QString& idColumn, const QList<qint64>& ids)
{
    if (ids.isEmpty()) {
        return true;
    }

    for (int offset = 0; offset < ids.size(); offset += kSqlBatchSize) {
        const int count = std::min(kSqlBatchSize, static_cast<int>(ids.size()) - offset);
        QStringList placeholders;
        placeholders.reserve(count);
        for (int i = 0; i < count; ++i) {
            placeholders.append(QStringLiteral("?"));
        }

        QSqlQuery query(db);
        query.prepare(QStringLiteral("DELETE FROM %1 WHERE %2 IN (%3)")
                          .arg(tableName, idColumn, placeholders.join(QStringLiteral(", "))));
        for (int i = 0; i < count; ++i) {
            query.addBindValue(ids.at(offset + i));
        }
        if (!query.exec()) {
            qCWarning(KIRIFLUX_DB) << "Failed batch delete on" << tableName << ":" << query.lastError().text();
            return false;
        }
    }
    return true;
}

static bool pruneMissingIds(QSqlDatabase& db, const QString& tableName, const QSet<qint64>& incomingIds, bool* anyPruned = nullptr)
{
    if (anyPruned) {
        *anyPruned = false;
    }
    if (incomingIds.isEmpty()) {
        QSqlQuery delAll(db);
        if (!delAll.exec(QStringLiteral("DELETE FROM %1").arg(tableName))) {
            qCWarning(KIRIFLUX_DB) << "Failed to prune all rows from" << tableName << ":" << delAll.lastError().text();
            return false;
        }
        if (anyPruned && delAll.numRowsAffected() > 0) {
            *anyPruned = true;
        }
        return true;
    }

    QList<qint64> missingIds;
    QSqlQuery existingQuery(db);
    if (!existingQuery.exec(QStringLiteral("SELECT id FROM %1").arg(tableName))) {
        qCWarning(KIRIFLUX_DB) << "Failed to query existing rows in" << tableName << "for pruning:" << existingQuery.lastError().text();
        return false;
    }
    while (existingQuery.next()) {
        const qint64 existingId = existingQuery.value(0).toLongLong();
        if (!incomingIds.contains(existingId)) {
            missingIds.append(existingId);
        }
    }
    if (!deleteIdsInBatches(db, tableName, QStringLiteral("id"), missingIds)) {
        return false;
    }
    if (anyPruned && !missingIds.isEmpty()) {
        *anyPruned = true;
    }
    return true;
}

static bool upsertArticleFts(QSqlQuery& ftsUpsertQuery, const Article& article)
{
    ftsUpsertQuery.bindValue(0, article.id);
    ftsUpsertQuery.bindValue(1, article.title);
    ftsUpsertQuery.bindValue(2, article.author);
    ftsUpsertQuery.bindValue(3, stripHtmlForFts(article.content));
    if (!ftsUpsertQuery.exec()) {
        qCWarning(KIRIFLUX_DB) << "Failed to upsert articles_fts:" << ftsUpsertQuery.lastError().text();
        return false;
    }
    return true;
}

static QString pendingActionUpsertSql(const QLatin1String& field)
{
    return QStringLiteral(
               "INSERT INTO pending_actions (entry_id, field, desired_value, revision, updated_at) "
               "VALUES (?, '%1', ?, 1, ?) "
               "ON CONFLICT(entry_id, field) DO UPDATE SET "
               "desired_value = excluded.desired_value, "
               "revision = pending_actions.revision + 1, "
               "updated_at = excluded.updated_at")
        .arg(field);
}

static bool batchUpdateArticlesIn(QSqlDatabase& db,
                                  const QString& setClause,
                                  const QString& extraWhereClause,
                                  const QList<QVariant>& prefixBinds,
                                  const QList<QVariant>& trailingBinds,
                                  const QList<qint64>& ids,
                                  const char* logContext,
                                  bool& anyChanged)
{
    for (int offset = 0; offset < ids.size(); offset += kSqlBatchSize) {
        const int count = std::min(kSqlBatchSize, static_cast<int>(ids.size()) - offset);
        QStringList placeholders;
        placeholders.reserve(count);
        for (int i = 0; i < count; ++i) {
            placeholders.append(QStringLiteral("?"));
        }

        QSqlQuery updateQuery(db);
        updateQuery.prepare(QStringLiteral("UPDATE articles SET %1 WHERE id IN (%2) %3")
                                .arg(setClause, placeholders.join(QStringLiteral(", ")), extraWhereClause));
        int bindIdx = 0;
        for (const auto& b : prefixBinds) {
            updateQuery.bindValue(bindIdx++, b);
        }
        for (int i = 0; i < count; ++i) {
            updateQuery.bindValue(bindIdx++, ids.at(offset + i));
        }
        for (const auto& b : trailingBinds) {
            updateQuery.bindValue(bindIdx++, b);
        }
        if (!updateQuery.exec()) {
            qCWarning(KIRIFLUX_DB) << logContext << updateQuery.lastError().text();
            return false;
        }
        if (updateQuery.numRowsAffected() > 0) {
            anyChanged = true;
        }
    }
    return true;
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
{
}

DatabaseManager::~DatabaseManager()
{
    closeDb();
}

void DatabaseManager::closeDb()
{
    {
        QSqlDatabase db = QSqlDatabase::database(kConnectionName, false);
        if (db.isValid() && db.isOpen()) {
            db.close();
        }
    }
    if (QSqlDatabase::contains(kConnectionName)) {
        QSqlDatabase::removeDatabase(kConnectionName);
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
    if (QSqlDatabase::contains(kConnectionName)) {
        return QSqlDatabase::database(kConnectionName);
    }
    
    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), kConnectionName);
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
                    insertFts.bindValue(3, stripHtmlForFts(selectArticles.value(3).toString()));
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

void DatabaseManager::saveFeeds(const QList<Feed>& feeds, bool pruneMissing)
{
    QSqlDatabase db = getDb();
    if (!db.transaction()) {
        qCWarning(KIRIFLUX_DB) << "Failed to start transaction for feeds:" << db.lastError().text();
        return;
    }

    QSqlQuery query(db);
    query.prepare(QStringLiteral(
        "INSERT INTO feeds (id, title, site_url, feed_url, category_id, icon_id) "
        "VALUES (?, ?, ?, ?, ?, ?) "
        "ON CONFLICT(id) DO UPDATE SET "
        "title = excluded.title, "
        "site_url = excluded.site_url, "
        "feed_url = excluded.feed_url, "
        "category_id = excluded.category_id, "
        "icon_id = excluded.icon_id, "
        "icon_data = CASE WHEN feeds.icon_id != excluded.icon_id THEN '' ELSE feeds.icon_data END"));

    bool allOk = true;
    for (const auto& feed : feeds) {
        query.bindValue(0, feed.id);
        query.bindValue(1, feed.title);
        query.bindValue(2, feed.siteUrl);
        query.bindValue(3, feed.feedUrl);
        query.bindValue(4, feed.categoryId);
        query.bindValue(5, feed.iconId);
        if (!query.exec()) {
            qCWarning(KIRIFLUX_DB) << "Failed to save feed:" << query.lastError().text();
            allOk = false;
            break;
        }
    }

    if (allOk && pruneMissing) {
        QSet<qint64> incomingIds;
        incomingIds.reserve(feeds.size());
        for (const auto& feed : feeds) {
            incomingIds.insert(feed.id);
        }
        bool feedsPruned = false;
        allOk = pruneMissingIds(db, QStringLiteral("feeds"), incomingIds, &feedsPruned);

        if (allOk && feedsPruned) {
            QSqlQuery orphanPending(db);
            if (!orphanPending.exec(QStringLiteral(
                    "DELETE FROM pending_actions "
                    "WHERE entry_id IN (SELECT id FROM articles WHERE feed_id > 0 AND feed_id NOT IN (SELECT id FROM feeds))"))) {
                qCWarning(KIRIFLUX_DB) << "Failed to delete orphaned pending actions:" << orphanPending.lastError().text();
                allOk = false;
            }
        }
        if (allOk && feedsPruned) {
            QSqlQuery orphanArticles(db);
            if (!orphanArticles.exec(QStringLiteral(
                    "DELETE FROM articles WHERE feed_id > 0 AND feed_id NOT IN (SELECT id FROM feeds)"))) {
                qCWarning(KIRIFLUX_DB) << "Failed to delete orphaned articles:" << orphanArticles.lastError().text();
                allOk = false;
            }
        }
        if (allOk && feedsPruned) {
            QSqlQuery orphanFts(db);
            if (!orphanFts.exec(QStringLiteral(
                    "DELETE FROM articles_fts WHERE rowid NOT IN (SELECT id FROM articles)"))) {
                qCWarning(KIRIFLUX_DB) << "Failed to prune orphaned articles_fts rows:" << orphanFts.lastError().text();
                allOk = false;
            }
        }
    }

    if (allOk) {
        db.commit();
    } else {
        db.rollback();
    }
}

QList<Feed> DatabaseManager::getAllFeeds() const
{
    QList<Feed> feeds;
    QSqlQuery query(getDb());
    query.prepare(QStringLiteral(
        "SELECT f.id AS id, f.title AS title, f.site_url AS site_url, f.feed_url AS feed_url, f.category_id AS category_id, "
        "COALESCE(f.icon_id, 0) AS icon_id, "
        "(f.icon_data IS NOT NULL AND f.icon_data != '') AS has_icon, "
        "COALESCE(u.unread_count, 0) AS unread_count "
        "FROM feeds f "
        "LEFT JOIN ("
        "    SELECT feed_id, COUNT(*) AS unread_count "
        "    FROM articles "
        "    WHERE status = 0 "
        "    GROUP BY feed_id"
        ") u ON f.id = u.feed_id "
        "ORDER BY f.title COLLATE NOCASE"));
    
    if (query.exec()) {
        while (query.next()) {
            feeds.append({
                query.value("id").toLongLong(),
                query.value("title").toString(),
                query.value("site_url").toString(),
                query.value("feed_url").toString(),
                query.value("category_id").toLongLong(),
                query.value("unread_count").toInt(),
                query.value("icon_id").toLongLong(),
                query.value("has_icon").toBool()
            });
        }
    }
    return feeds;
}

QString DatabaseManager::getFeedTitle(qint64 feedId) const
{
    QSqlQuery query(getDb());
    query.prepare(QStringLiteral("SELECT title FROM feeds WHERE id = ?"));
    query.addBindValue(feedId);
    if (query.exec() && query.next()) {
        return query.value(0).toString();
    }
    return {};
}

qint64 DatabaseManager::getFeedCategoryId(qint64 feedId) const
{
    if (feedId <= 0) {
        return -1;
    }
    QSqlQuery query(getDb());
    query.prepare(QStringLiteral("SELECT category_id FROM feeds WHERE id = ?"));
    query.addBindValue(feedId);
    if (query.exec() && query.next()) {
        const qint64 catId = query.value(0).toLongLong();
        return catId > 0 ? catId : -1;
    }
    return -1;
}

QList<qint64> DatabaseManager::getFeedIdsMissingIcons() const
{
    QList<qint64> ids;
    QSqlQuery query(getDb());
    if (query.exec(QStringLiteral("SELECT id FROM feeds WHERE icon_id > 0 AND (icon_data IS NULL OR icon_data = '')"))) {
        while (query.next()) {
            ids.append(query.value(0).toLongLong());
        }
    }
    return ids;
}

void DatabaseManager::saveFeedIcon(qint64 feedId, const QString& iconData)
{
    QSqlQuery query(getDb());
    query.prepare(QStringLiteral("UPDATE feeds SET icon_data = ? WHERE id = ?"));
    query.addBindValue(iconData);
    query.addBindValue(feedId);
    if (!query.exec()) {
        qCWarning(KIRIFLUX_DB) << "Failed to save feed icon:" << feedId << query.lastError().text();
    }
}

QString DatabaseManager::getFeedIconData(qint64 feedId) const
{
    QSqlQuery query(getDb());
    query.prepare(QStringLiteral("SELECT icon_data FROM feeds WHERE id = ?"));
    query.addBindValue(feedId);
    if (query.exec() && query.next()) {
        return query.value(0).toString();
    }
    return {};
}

void DatabaseManager::saveCategories(const QList<Category>& categories, bool pruneMissing)
{
    QSqlDatabase db = getDb();
    if (!db.transaction()) {
        qCWarning(KIRIFLUX_DB) << "Failed to start transaction for categories:" << db.lastError().text();
        return;
    }

    QSqlQuery query(db);
    query.prepare(QStringLiteral(
        "INSERT INTO categories (id, title) "
        "VALUES (?, ?) "
        "ON CONFLICT(id) DO UPDATE SET title = excluded.title"));

    bool allOk = true;
    for (const auto& category : categories) {
        query.bindValue(0, category.id);
        query.bindValue(1, category.title);
        if (!query.exec()) {
            qCWarning(KIRIFLUX_DB) << "Failed to save category:" << query.lastError().text();
            allOk = false;
            break;
        }
    }

    if (allOk && pruneMissing) {
        QSet<qint64> incomingIds;
        incomingIds.reserve(categories.size());
        for (const auto& cat : categories) {
            incomingIds.insert(cat.id);
        }
        allOk = pruneMissingIds(db, QStringLiteral("categories"), incomingIds);
    }

    if (allOk) {
        db.commit();
    } else {
        db.rollback();
    }
}

QList<Category> DatabaseManager::getAllCategories() const
{
    QList<Category> categories;
    QSqlQuery query(getDb());
    query.prepare(QStringLiteral(
        "SELECT c.id AS id, c.title AS title, "
        "COALESCE(SUM(u.unread_count), 0) AS unread_count "
        "FROM categories c "
        "LEFT JOIN feeds f ON c.id = f.category_id "
        "LEFT JOIN ("
        "    SELECT feed_id, COUNT(*) AS unread_count "
        "    FROM articles "
        "    WHERE status = 0 "
        "    GROUP BY feed_id"
        ") u ON f.id = u.feed_id "
        "GROUP BY c.id "
        "ORDER BY c.title COLLATE NOCASE"));
    
    if (query.exec()) {
        while (query.next()) {
            categories.append({
                query.value("id").toLongLong(),
                query.value("title").toString(),
                query.value("unread_count").toInt()
            });
        }
    }
    return categories;
}

QString DatabaseManager::getCategoryTitle(qint64 categoryId) const
{
    QSqlQuery query(getDb());
    query.prepare(QStringLiteral("SELECT title FROM categories WHERE id = ?"));
    query.addBindValue(categoryId);
    if (query.exec() && query.next()) {
        return query.value(0).toString();
    }
    return {};
}

bool DatabaseManager::saveArticles(const QList<Article>& articles, bool skipNewRead)
{
    if (articles.isEmpty()) {
        return false;
    }

    QSqlDatabase db = getDb();
    if (!db.transaction()) {
        qCWarning(KIRIFLUX_DB) << "Failed to start transaction for articles:" << db.lastError().text();
        return false;
    }

    bool anyChanged = false;
    const bool hasRealArticle = std::any_of(articles.cbegin(), articles.cend(), [](const Article& a) {
        return a.feedId > 0;
    });
    if (hasRealArticle) {
        QSqlQuery delWelcome(db);
        if (!delWelcome.exec(QStringLiteral("DELETE FROM articles WHERE feed_id <= 0"))) {
            qCWarning(KIRIFLUX_DB) << "Failed to remove synthetic welcome rows:" << delWelcome.lastError().text();
            db.rollback();
            return false;
        }
        if (delWelcome.numRowsAffected() > 0) {
            anyChanged = true;
            QSqlQuery delWelcomeFts(db);
            delWelcomeFts.exec(QStringLiteral("DELETE FROM articles_fts WHERE rowid <= 0"));
        }
    }

    QSqlQuery ftsUpsertQuery(db);
    ftsUpsertQuery.prepare(QStringLiteral(
        "INSERT OR REPLACE INTO articles_fts (rowid, title, author, content) VALUES (?, ?, ?, ?)"));

    QSqlQuery upsertQuery(db);
    upsertQuery.prepare(QStringLiteral(
        "INSERT INTO articles (id, feed_id, title, author, content, url, published_at, status, starred) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?) "
        "ON CONFLICT(id) DO UPDATE SET "
        "feed_id = excluded.feed_id, "
        "title = excluded.title, "
        "author = excluded.author, "
        "content = excluded.content, "
        "url = excluded.url, "
        "published_at = excluded.published_at, "
        "status = CASE "
        "    WHEN EXISTS (SELECT 1 FROM pending_actions WHERE entry_id = articles.id AND field = 'status') "
        "    THEN articles.status "
        "    ELSE excluded.status "
        "END, "
        "starred = CASE "
        "    WHEN EXISTS (SELECT 1 FROM pending_actions WHERE entry_id = articles.id AND field = 'starred') "
        "    THEN articles.starred "
        "    ELSE excluded.starred "
        "END "
        "WHERE "
        "articles.feed_id IS NOT excluded.feed_id "
        "OR articles.title IS NOT excluded.title "
        "OR articles.author IS NOT excluded.author "
        "OR articles.content IS NOT excluded.content "
        "OR articles.url IS NOT excluded.url "
        "OR articles.published_at IS NOT excluded.published_at "
        "OR (NOT EXISTS (SELECT 1 FROM pending_actions WHERE entry_id = articles.id AND field = 'status') "
        "    AND (articles.status IS NULL OR articles.status != excluded.status)) "
        "OR (NOT EXISTS (SELECT 1 FROM pending_actions WHERE entry_id = articles.id AND field = 'starred') "
        "    AND (articles.starred IS NULL OR CAST(articles.starred AS INTEGER) != CAST(excluded.starred AS INTEGER)))"));

    QSqlQuery updateOnlyQuery(db);
    updateOnlyQuery.prepare(QStringLiteral(
        "UPDATE articles SET "
        "feed_id = ?, "
        "title = ?, "
        "author = ?, "
        "content = ?, "
        "url = ?, "
        "published_at = ?, "
        "status = CASE "
        "    WHEN EXISTS (SELECT 1 FROM pending_actions WHERE entry_id = articles.id AND field = 'status') "
        "    THEN articles.status "
        "    ELSE ? "
        "END, "
        "starred = CASE "
        "    WHEN EXISTS (SELECT 1 FROM pending_actions WHERE entry_id = articles.id AND field = 'starred') "
        "    THEN articles.starred "
        "    ELSE ? "
        "END "
        "WHERE id = ? "
        "AND ("
        "    feed_id IS NOT ? "
        "    OR title IS NOT ? "
        "    OR author IS NOT ? "
        "    OR content IS NOT ? "
        "    OR url IS NOT ? "
        "    OR published_at IS NOT ? "
        "    OR (NOT EXISTS (SELECT 1 FROM pending_actions WHERE entry_id = articles.id AND field = 'status') "
        "        AND (status IS NULL OR status != ?)) "
        "    OR (NOT EXISTS (SELECT 1 FROM pending_actions WHERE entry_id = articles.id AND field = 'starred') "
        "        AND (starred IS NULL OR CAST(starred AS INTEGER) != ?))"
        ")"));

    bool allOk = true;
    for (const auto& article : articles) {
        const QString publishedIso = article.publishedAt.toUTC().toString(Qt::ISODate);
        const int statusInt = static_cast<int>(article.status);
        const int starredInt = article.starred ? 1 : 0;

        const bool useUpdateOnly = skipNewRead
            && (article.status == ArticleStatus::Read || article.status == ArticleStatus::Removed)
            && !article.starred;

        if (useUpdateOnly) {
            updateOnlyQuery.bindValue(0, article.feedId);
            updateOnlyQuery.bindValue(1, article.title);
            updateOnlyQuery.bindValue(2, article.author);
            updateOnlyQuery.bindValue(3, article.content);
            updateOnlyQuery.bindValue(4, article.url);
            updateOnlyQuery.bindValue(5, publishedIso);
            updateOnlyQuery.bindValue(6, statusInt);
            updateOnlyQuery.bindValue(7, starredInt);
            updateOnlyQuery.bindValue(8, article.id);
            updateOnlyQuery.bindValue(9, article.feedId);
            updateOnlyQuery.bindValue(10, article.title);
            updateOnlyQuery.bindValue(11, article.author);
            updateOnlyQuery.bindValue(12, article.content);
            updateOnlyQuery.bindValue(13, article.url);
            updateOnlyQuery.bindValue(14, publishedIso);
            updateOnlyQuery.bindValue(15, statusInt);
            updateOnlyQuery.bindValue(16, starredInt);
            if (!updateOnlyQuery.exec()) {
                qCWarning(KIRIFLUX_DB) << "Failed to update article:" << updateOnlyQuery.lastError().text();
                allOk = false;
                break;
            }
            if (updateOnlyQuery.numRowsAffected() > 0) {
                anyChanged = true;
                if (!upsertArticleFts(ftsUpsertQuery, article)) {
                    allOk = false;
                    break;
                }
            }
        } else {
            upsertQuery.bindValue(0, article.id);
            upsertQuery.bindValue(1, article.feedId);
            upsertQuery.bindValue(2, article.title);
            upsertQuery.bindValue(3, article.author);
            upsertQuery.bindValue(4, article.content);
            upsertQuery.bindValue(5, article.url);
            upsertQuery.bindValue(6, publishedIso);
            upsertQuery.bindValue(7, statusInt);
            upsertQuery.bindValue(8, starredInt);
            if (!upsertQuery.exec()) {
                qCWarning(KIRIFLUX_DB) << "Failed to save article:" << upsertQuery.lastError().text();
                allOk = false;
                break;
            }
            if (upsertQuery.numRowsAffected() > 0) {
                anyChanged = true;
                if (!upsertArticleFts(ftsUpsertQuery, article)) {
                    allOk = false;
                    break;
                }
            }
        }
    }

    if (allOk) {
        if (!db.commit()) {
            qCWarning(KIRIFLUX_DB) << "Failed to commit articles transaction:" << db.lastError().text();
            return false;
        }
        return anyChanged;
    }

    db.rollback();
    return false;
}

static Article articleFromQuery(const QSqlQuery& query)
{
    Article a;
    a.id = query.value(0).toLongLong();
    a.feedId = query.value(1).toLongLong();
    a.title = query.value(2).toString();
    a.author = query.value(3).toString();
    a.content = query.value(4).toString();
    a.url = query.value(5).toString();
    a.publishedAt = QDateTime::fromString(query.value(6).toString(), Qt::ISODate);
    
    a.status = static_cast<ArticleStatus>(query.value(7).toInt());
    
    a.starred = query.value(8).toBool();
    a.feedTitle = query.value(9).toString();
    a.siteUrl = query.value(10).toString();
    a.feedIconId = query.value(11).toLongLong();
    a.feedHasIcon = query.value(12).toBool();
    
    return a;
}

static void appendArticleFilter(QString& sql, QList<QVariant>& binds, qint64 feedId, qint64 categoryId, ArticleStatus status, bool filterStarred)
{
    if (feedId != -1) {
        sql += QStringLiteral("AND a.feed_id = ? ");
        binds.append(feedId);
    } else if (categoryId != -1) {
        sql += QStringLiteral("AND f.category_id = ? ");
        binds.append(categoryId);
    }
    if (status != ArticleStatus::All) {
        sql += QStringLiteral("AND a.status = ? ");
        binds.append(static_cast<int>(status));
    }
    if (filterStarred) {
        sql += QStringLiteral("AND a.starred = 1 ");
    }
}

static void appendArticleFromAndFilter(QString& sql,
                                         QList<QVariant>& binds,
                                         qint64 feedId,
                                         qint64 categoryId,
                                         ArticleStatus status,
                                         bool filterStarred,
                                         const QString& searchQuery)
{
    sql += QStringLiteral("FROM articles a LEFT JOIN feeds f ON a.feed_id = f.id ");
    const QString ftsQuery = buildFtsQuery(searchQuery);
    if (!ftsQuery.isEmpty()) {
        sql += QStringLiteral("INNER JOIN articles_fts ON articles_fts.rowid = a.id WHERE 1=1 AND articles_fts MATCH ? ");
        binds.append(ftsQuery);
    } else {
        sql += QStringLiteral("WHERE 1=1 ");
    }
    appendArticleFilter(sql, binds, feedId, categoryId, status, filterStarred);
}

QList<Article> DatabaseManager::getArticles(qint64 feedId, qint64 categoryId, ArticleStatus filterStatus, bool filterStarred, int limit, int offset, const QString& searchQuery, bool includeContent) const
{
    QList<Article> articles;
    QSqlQuery query(getDb());

    QString sql = includeContent
        ? QStringLiteral(
              "SELECT a.id, a.feed_id, a.title, a.author, a.content, a.url, a.published_at, a.status, a.starred, "
              "f.title as feed_title, f.site_url, "
              "COALESCE(f.icon_id, 0) as feed_icon_id, "
              "(f.icon_data IS NOT NULL AND f.icon_data != '') as feed_has_icon ")
        : QStringLiteral(
              "SELECT a.id, a.feed_id, a.title, a.author, '' AS content, a.url, a.published_at, a.status, a.starred, "
              "f.title as feed_title, f.site_url, "
              "COALESCE(f.icon_id, 0) as feed_icon_id, "
              "(f.icon_data IS NOT NULL AND f.icon_data != '') as feed_has_icon ");
    QList<QVariant> binds;
    appendArticleFromAndFilter(sql, binds, feedId, categoryId, filterStatus, filterStarred, searchQuery);
    sql += QStringLiteral("ORDER BY a.published_at DESC, a.id DESC ");

    if (limit > 0) {
        sql += QStringLiteral("LIMIT ? OFFSET ?");
        binds.append(limit);
        binds.append(offset);
    }

    query.prepare(sql);
    for (const auto& b : binds) {
        query.addBindValue(b);
    }
    if (query.exec()) {
        while (query.next()) {
            articles.append(articleFromQuery(query));
        }
    }
    return articles;
}

QString DatabaseManager::getArticleContent(qint64 id) const
{
    QSqlQuery query(getDb());
    query.prepare(QStringLiteral("SELECT content FROM articles WHERE id = ?"));
    query.addBindValue(id);
    if (query.exec() && query.next()) {
        return query.value(0).toString();
    }
    return {};
}

int DatabaseManager::countArticles(qint64 feedId, qint64 categoryId, ArticleStatus filterStatus, bool filterStarred, const QString& searchQuery) const
{
    QSqlQuery query(getDb());
    QString sql = QStringLiteral("SELECT COUNT(*) ");
    QList<QVariant> binds;
    appendArticleFromAndFilter(sql, binds, feedId, categoryId, filterStatus, filterStarred, searchQuery);

    query.prepare(sql);
    for (const auto& b : binds) {
        query.addBindValue(b);
    }
    if (query.exec() && query.next()) {
        return query.value(0).toInt();
    }
    return 0;
}

QList<qint64> DatabaseManager::getUnreadArticleIds(qint64 feedId, qint64 categoryId, bool filterStarred, const QDateTime& olderThanUtc, const QString& searchQuery) const
{
    QList<qint64> ids;
    QSqlQuery query(getDb());
    QString sql = QStringLiteral("SELECT a.id ");
    QList<QVariant> binds;
    appendArticleFromAndFilter(sql, binds, feedId, categoryId, ArticleStatus::Unread, filterStarred, searchQuery);
    if (olderThanUtc.isValid()) {
        sql += QStringLiteral("AND a.published_at IS NOT NULL AND a.published_at != '' AND a.published_at < ? ");
        binds.append(olderThanUtc.toUTC().toString(Qt::ISODate));
    }

    query.prepare(sql);
    for (const auto& b : binds) {
        query.addBindValue(b);
    }
    if (query.exec()) {
        while (query.next()) {
            ids.append(query.value(0).toLongLong());
        }
    }
    return ids;
}

QHash<qint64, int> DatabaseManager::getUnreadCountsByFeed() const
{
    QHash<qint64, int> counts;
    QSqlQuery query(getDb());
    if (query.exec(QStringLiteral(
            "SELECT a.feed_id, COUNT(*) "
            "FROM articles a "
            "WHERE a.status = 0 AND a.feed_id > 0 "
            "GROUP BY a.feed_id"))) {
        while (query.next()) {
            counts.insert(query.value(0).toLongLong(), query.value(1).toInt());
        }
    }
    return counts;
}

QHash<qint64, int> DatabaseManager::getUnreadCountsByCategory() const
{
    QHash<qint64, int> counts;
    QSqlQuery query(getDb());
    if (query.exec(QStringLiteral(
            "SELECT f.category_id, COUNT(*) "
            "FROM articles a "
            "INNER JOIN feeds f ON a.feed_id = f.id "
            "WHERE a.status = 0 AND f.category_id > 0 "
            "GROUP BY f.category_id"))) {
        while (query.next()) {
            counts.insert(query.value(0).toLongLong(), query.value(1).toInt());
        }
    }
    return counts;
}

bool DatabaseManager::reconcileUnreadIds(const QSet<qint64>& serverUnreadIds, qint64 feedId)
{
    QSqlDatabase db = getDb();
    QSet<qint64> pendingStatusIds;
    {
        QSqlQuery pendingQuery(db);
        if (!pendingQuery.exec(QStringLiteral("SELECT entry_id FROM pending_actions WHERE field = 'status'"))) {
            qCWarning(KIRIFLUX_DB) << "Failed to query pending status actions:" << pendingQuery.lastError().text();
            return false;
        }
        while (pendingQuery.next()) {
            pendingStatusIds.insert(pendingQuery.value(0).toLongLong());
        }
    }

    const QList<qint64> localUnreadIds = getUnreadArticleIds(feedId, -1, false);
    QList<qint64> toMarkRead;
    for (qint64 id : localUnreadIds) {
        if (id > 0 && !serverUnreadIds.contains(id) && !pendingStatusIds.contains(id)) {
            toMarkRead.append(id);
        }
    }

    if (toMarkRead.isEmpty()) {
        return false;
    }

    if (!db.transaction()) {
        return false;
    }

    const int readInt = static_cast<int>(ArticleStatus::Read);
    bool anyChanged = false;
    const bool allOk = batchUpdateArticlesIn(
        db,
        QStringLiteral("status = ?"),
        QStringLiteral("AND status != ?"),
        {readInt},
        {readInt},
        toMarkRead,
        "Failed to batch reconcile unread articles:",
        anyChanged);

    if (allOk) {
        if (!db.commit()) {
            qCWarning(KIRIFLUX_DB) << "Failed to commit reconcileUnreadIds:" << db.lastError().text();
            return false;
        }
        return anyChanged;
    }

    db.rollback();
    return false;
}

bool DatabaseManager::reconcileStarredIds(const QSet<qint64>& serverStarredIds)
{
    QSqlDatabase db = getDb();
    QSet<qint64> pendingStarredIds;
    {
        QSqlQuery pendingQuery(db);
        if (!pendingQuery.exec(QStringLiteral("SELECT entry_id FROM pending_actions WHERE field = 'starred'"))) {
            qCWarning(KIRIFLUX_DB) << "Failed to query pending starred actions:" << pendingQuery.lastError().text();
            return false;
        }
        while (pendingQuery.next()) {
            pendingStarredIds.insert(pendingQuery.value(0).toLongLong());
        }
    }

    QList<qint64> toUnstar;
    {
        QSqlQuery starredQuery(db);
        if (!starredQuery.exec(QStringLiteral("SELECT id FROM articles WHERE starred = 1 AND id > 0"))) {
            qCWarning(KIRIFLUX_DB) << "Failed to query local starred articles:" << starredQuery.lastError().text();
            return false;
        }
        while (starredQuery.next()) {
            const qint64 id = starredQuery.value(0).toLongLong();
            if (!serverStarredIds.contains(id) && !pendingStarredIds.contains(id)) {
                toUnstar.append(id);
            }
        }
    }

    if (toUnstar.isEmpty()) {
        return false;
    }

    if (!db.transaction()) {
        return false;
    }

    bool anyChanged = false;
    const bool allOk = batchUpdateArticlesIn(
        db,
        QStringLiteral("starred = 0"),
        QStringLiteral("AND CAST(starred AS INTEGER) != 0"),
        {},
        {},
        toUnstar,
        "Failed to batch reconcile starred articles:",
        anyChanged);

    if (allOk) {
        if (!db.commit()) {
            qCWarning(KIRIFLUX_DB) << "Failed to commit reconcileStarredIds:" << db.lastError().text();
            return false;
        }
        return anyChanged;
    }

    db.rollback();
    return false;
}

std::optional<Article> DatabaseManager::getArticleById(qint64 id) const
{
    QSqlQuery query(getDb());
    query.prepare(QStringLiteral(
        "SELECT a.id, a.feed_id, a.title, a.author, a.content, a.url, a.published_at, a.status, a.starred, "
        "f.title as feed_title, f.site_url, "
        "COALESCE(f.icon_id, 0) as feed_icon_id, "
        "(f.icon_data IS NOT NULL AND f.icon_data != '') as feed_has_icon "
        "FROM articles a "
        "LEFT JOIN feeds f ON a.feed_id = f.id "
        "WHERE a.id = ?"));
    query.addBindValue(id);
    if (query.exec() && query.next()) {
        return articleFromQuery(query);
    }
    return std::nullopt;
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

void DatabaseManager::markAsRead(qint64 articleId, bool read, bool enqueuePending)
{
    markArticlesAsRead({articleId}, read, enqueuePending, true);
}

void DatabaseManager::markArticlesAsRead(const QList<qint64>& articleIds, bool read, bool enqueuePending, bool emitSignal)
{
    if (articleIds.isEmpty()) return;

    QSqlDatabase db = getDb();
    if (!db.transaction()) return;
    
    QSqlQuery query(db);
    query.prepare(QStringLiteral("UPDATE articles SET status = ? WHERE id = ?"));
    const int statusInt = read ? static_cast<int>(ArticleStatus::Read) : static_cast<int>(ArticleStatus::Unread);

    QSqlQuery pendingQuery(db);
    if (enqueuePending) {
        pendingQuery.prepare(pendingActionUpsertSql(QLatin1String("status")));
    }

    const QString desiredValue = read ? QStringLiteral("read") : QStringLiteral("unread");
    const qint64 nowEpoch = QDateTime::currentSecsSinceEpoch();

    bool allOk = true;
    for (qint64 id : articleIds) {
        query.bindValue(0, statusInt);
        query.bindValue(1, id);
        if (!query.exec()) {
            qCWarning(KIRIFLUX_DB) << "Failed to mark article as read:" << id << query.lastError().text();
            allOk = false;
            break;
        }
        if (enqueuePending && id > 0) {
            pendingQuery.bindValue(0, id);
            pendingQuery.bindValue(1, desiredValue);
            pendingQuery.bindValue(2, nowEpoch);
            if (!pendingQuery.exec()) {
                qCWarning(KIRIFLUX_DB) << "Failed to enqueue pending status action:" << id << pendingQuery.lastError().text();
                allOk = false;
                break;
            }
        }
    }

    if (allOk) {
        if (db.commit()) {
            if (emitSignal) {
                emit unreadCountsChanged();
            }
        } else {
            qCWarning(KIRIFLUX_DB) << "Failed to commit markArticlesAsRead:" << db.lastError().text();
        }
    } else {
        db.rollback();
    }
}

void DatabaseManager::toggleStar(qint64 articleId, bool starred, bool enqueuePending)
{
    QSqlDatabase db = getDb();
    if (!db.transaction()) return;

    QSqlQuery query(db);
    query.prepare(QStringLiteral("UPDATE articles SET starred = ? WHERE id = ?"));
    query.addBindValue(starred ? 1 : 0);
    query.addBindValue(articleId);

    bool allOk = query.exec();
    if (!allOk) {
        qCWarning(KIRIFLUX_DB) << "Failed to toggle star:" << query.lastError().text();
    }

    if (allOk && enqueuePending && articleId > 0) {
        QSqlQuery pendingQuery(db);
        pendingQuery.prepare(pendingActionUpsertSql(QLatin1String("starred")));
        pendingQuery.bindValue(0, articleId);
        pendingQuery.bindValue(1, starred ? QStringLiteral("1") : QStringLiteral("0"));
        pendingQuery.bindValue(2, QDateTime::currentSecsSinceEpoch());
        if (!pendingQuery.exec()) {
            qCWarning(KIRIFLUX_DB) << "Failed to enqueue pending starred action:" << articleId << pendingQuery.lastError().text();
            allOk = false;
        }
    }

    if (allOk) {
        db.commit();
    } else {
        db.rollback();
    }
}

void DatabaseManager::updateArticleContent(qint64 articleId, const QString& content)
{
    QSqlDatabase db = getDb();
    QSqlQuery query(db);
    query.prepare(QStringLiteral("UPDATE articles SET content = ? WHERE id = ?"));
    query.addBindValue(content);
    query.addBindValue(articleId);
    if (!query.exec()) {
        qCWarning(KIRIFLUX_DB) << "Failed to update content:" << query.lastError().text();
        return;
    }

    const QString stripped = stripHtmlForFts(content);
    QSqlQuery ftsUpdate(db);
    ftsUpdate.prepare(QStringLiteral("UPDATE articles_fts SET content = ? WHERE rowid = ?"));
    ftsUpdate.addBindValue(stripped);
    ftsUpdate.addBindValue(articleId);
    if (!ftsUpdate.exec()) {
        qCWarning(KIRIFLUX_DB) << "Failed to update articles_fts content:" << ftsUpdate.lastError().text();
        return;
    }
    if (ftsUpdate.numRowsAffected() == 0) {
        QSqlQuery meta(db);
        meta.prepare(QStringLiteral("SELECT title, author FROM articles WHERE id = ?"));
        meta.addBindValue(articleId);
        if (meta.exec() && meta.next()) {
            QSqlQuery ftsInsert(db);
            ftsInsert.prepare(QStringLiteral(
                "INSERT OR REPLACE INTO articles_fts (rowid, title, author, content) VALUES (?, ?, ?, ?)"));
            ftsInsert.addBindValue(articleId);
            ftsInsert.addBindValue(meta.value(0));
            ftsInsert.addBindValue(meta.value(1));
            ftsInsert.addBindValue(stripped);
            ftsInsert.exec();
        }
    }
}

void DatabaseManager::purgeOldReadArticles(int days)
{
    QDateTime cutoff = QDateTime::currentDateTimeUtc().addDays(-days);
    
    QSqlDatabase db = getDb();
    QSqlQuery query(db);
    query.prepare(QStringLiteral(
        "DELETE FROM articles "
        "WHERE status = ? "
        "AND starred = 0 "
        "AND published_at < ? "
        "AND id NOT IN (SELECT entry_id FROM pending_actions)"));
    query.addBindValue(static_cast<int>(ArticleStatus::Read));
    query.addBindValue(cutoff.toString(Qt::ISODate));
    
    if (!query.exec()) {
        qCWarning(KIRIFLUX_DB) << "Failed to purge old articles:" << query.lastError().text();
    } else {
        int purged = query.numRowsAffected();
        if (purged > 0) {
            QSqlQuery purgeFts(db);
            purgeFts.exec(QStringLiteral("DELETE FROM articles_fts WHERE rowid NOT IN (SELECT id FROM articles)"));
            qCDebug(KIRIFLUX_DB) << "Purged" << purged << "old read articles.";
        }
    }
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

QString DatabaseManager::getSyncState(const QString& key, const QString& defaultValue) const
{
    QSqlQuery query(getDb());
    query.prepare(QStringLiteral("SELECT value FROM sync_state WHERE key = ?"));
    query.addBindValue(key);
    if (query.exec() && query.next()) {
        return query.value(0).toString();
    }
    return defaultValue;
}

void DatabaseManager::setSyncState(const QString& key, const QString& value)
{
    QSqlQuery query(getDb());
    query.prepare(QStringLiteral(
        "INSERT INTO sync_state (key, value) VALUES (?, ?) "
        "ON CONFLICT(key) DO UPDATE SET value = excluded.value"));
    query.addBindValue(key);
    query.addBindValue(value);
    if (!query.exec()) {
        qCWarning(KIRIFLUX_DB) << "Failed to set sync state:" << key << query.lastError().text();
    }
}

QList<PendingAction> DatabaseManager::getPendingActions() const
{
    QList<PendingAction> actions;
    QSqlQuery query(getDb());
    if (query.exec(QStringLiteral(
            "SELECT entry_id, field, desired_value, revision "
            "FROM pending_actions "
            "ORDER BY updated_at ASC, entry_id ASC, field ASC"))) {
        while (query.next()) {
            actions.append({
                query.value(0).toLongLong(),
                query.value(1).toString(),
                query.value(2).toString(),
                query.value(3).toLongLong()
            });
        }
    }
    return actions;
}

QSet<qint64> DatabaseManager::getFeedIdsWithPendingActions() const
{
    QSet<qint64> feedIds;
    QSqlQuery query(getDb());
    if (query.exec(QStringLiteral(
            "SELECT DISTINCT a.feed_id FROM pending_actions p "
            "INNER JOIN articles a ON a.id = p.entry_id "
            "WHERE a.feed_id > 0"))) {
        while (query.next()) {
            feedIds.insert(query.value(0).toLongLong());
        }
    }
    return feedIds;
}

void DatabaseManager::deletePendingAction(qint64 entryId, const QString& field, qint64 expectedRevision)
{
    QSqlQuery query(getDb());
    query.prepare(QStringLiteral(
        "DELETE FROM pending_actions WHERE entry_id = ? AND field = ? AND revision = ?"));
    query.addBindValue(entryId);
    query.addBindValue(field);
    query.addBindValue(expectedRevision);
    if (!query.exec()) {
        qCWarning(KIRIFLUX_DB) << "Failed to delete pending action:" << entryId << field << query.lastError().text();
    }
}

void DatabaseManager::deletePendingActions(const QList<PendingAction>& actions)
{
    if (actions.isEmpty()) return;

    QSqlDatabase db = getDb();
    if (!db.transaction()) {
        qCWarning(KIRIFLUX_DB) << "Failed to start transaction for deletePendingActions:" << db.lastError().text();
        return;
    }

    QSqlQuery query(db);
    query.prepare(QStringLiteral(
        "DELETE FROM pending_actions WHERE entry_id = ? AND field = ? AND revision = ?"));

    bool allOk = true;
    for (const auto& action : actions) {
        query.bindValue(0, action.entryId);
        query.bindValue(1, action.field);
        query.bindValue(2, action.revision);
        if (!query.exec()) {
            qCWarning(KIRIFLUX_DB) << "Failed to delete pending action in batch:" << action.entryId << action.field << query.lastError().text();
            allOk = false;
            break;
        }
    }

    if (allOk) {
        db.commit();
    } else {
        db.rollback();
    }
}

void DatabaseManager::clearPendingActions()
{
    QSqlQuery query(getDb());
    if (!query.exec(QStringLiteral("DELETE FROM pending_actions"))) {
        qCWarning(KIRIFLUX_DB) << "Failed to clear pending actions:" << query.lastError().text();
    }
}
