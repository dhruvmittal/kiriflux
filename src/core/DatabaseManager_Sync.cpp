// SPDX-License-Identifier: GPL-3.0-or-later
#include "DatabaseManager.h"
#include "KirifluxLogging.h"

#include <QSqlError>
#include <QSqlQuery>
#include <algorithm>

static constexpr int kSqlBatchSize = 500;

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
