// SPDX-License-Identifier: GPL-3.0-or-later
#include "DatabaseManager.h"
#include "HtmlDocumentParser.h"
#include "KirifluxLogging.h"

#include <QDateTime>
#include <QRegularExpression>
#include <QSqlError>
#include <QSqlQuery>
#include <algorithm>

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
    const QString rawSnippet = query.value(13).toString();
    if (rawSnippet.contains(QChar(1))) {
        QString escaped = rawSnippet.toHtmlEscaped();
        escaped.replace(QChar(1), QStringLiteral("<b>"));
        escaped.replace(QChar(2), QStringLiteral("</b>"));
        a.searchSnippet = std::move(escaped);
    }
    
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

QList<Article> DatabaseManager::getArticles(qint64 feedId, qint64 categoryId, ArticleStatus filterStatus, bool filterStarred, int limit, int offset, const QString& searchQuery, bool includeContent, bool sortAscending) const
{
    QList<Article> articles;
    QSqlQuery query(getDb());

    const bool hasSearch = !buildFtsQuery(searchQuery).isEmpty();
    const QString snippetSelect = hasSearch
        ? QStringLiteral(", snippet(articles_fts, 2, char(1), char(2), '…', 18) AS search_snippet ")
        : QStringLiteral(", '' AS search_snippet ");
    QString sql = includeContent
        ? QStringLiteral(
              "SELECT a.id, a.feed_id, a.title, a.author, a.content, a.url, a.published_at, a.status, a.starred, "
              "f.title as feed_title, f.site_url, "
              "COALESCE(f.icon_id, 0) as feed_icon_id, "
              "(f.icon_data IS NOT NULL AND f.icon_data != '') as feed_has_icon") + snippetSelect
        : QStringLiteral(
              "SELECT a.id, a.feed_id, a.title, a.author, '' AS content, a.url, a.published_at, a.status, a.starred, "
              "f.title as feed_title, f.site_url, "
              "COALESCE(f.icon_id, 0) as feed_icon_id, "
              "(f.icon_data IS NOT NULL AND f.icon_data != '') as feed_has_icon") + snippetSelect;
    QList<QVariant> binds;
    appendArticleFromAndFilter(sql, binds, feedId, categoryId, filterStatus, filterStarred, searchQuery);
    sql += sortAscending
        ? QStringLiteral("ORDER BY a.published_at ASC, a.id ASC ")
        : QStringLiteral("ORDER BY a.published_at DESC, a.id DESC ");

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
        "(f.icon_data IS NOT NULL AND f.icon_data != '') as feed_has_icon, "
        "'' AS search_snippet "
        "FROM articles a "
        "LEFT JOIN feeds f ON a.feed_id = f.id "
        "WHERE a.id = ?"));
    query.addBindValue(id);
    if (query.exec() && query.next()) {
        return articleFromQuery(query);
    }
    return std::nullopt;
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
