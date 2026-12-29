// SPDX-License-Identifier: GPL-3.0-or-later
#include "ArticleListModel.h"
#include "SyncEngine.h"
#include "kiriflux.h"
#include <KLocalizedString>
#include <QLocale>
#include <QSet>
#include <algorithm>
#include <optional>

static std::optional<bool> findScopeOverride(const QStringList& scopes, const QString& prefix)
{
    const QString onEntry = prefix + QStringLiteral(":1");
    const QString offEntry = prefix + QStringLiteral(":0");
    for (const QString& entry : scopes) {
        if (entry == onEntry) {
            return true;
        }
        if (entry == offEntry) {
            return false;
        }
    }
    return std::nullopt;
}

static bool resolveContinuousFlowScope(DatabaseManager *db, const QStringList& scopes, qint64 feedId, qint64 categoryId,
                                       QString& outPrefix, bool& outInheritedDefault)
{
    const bool allEffective = findScopeOverride(scopes, QStringLiteral("all")).value_or(false);
    if (feedId != -1) {
        outPrefix = QStringLiteral("f:%1").arg(feedId);
        const qint64 catId = db->getFeedCategoryId(feedId);
        outInheritedDefault = (catId > 0)
            ? findScopeOverride(scopes, QStringLiteral("c:%1").arg(catId)).value_or(allEffective)
            : allEffective;
    } else if (categoryId != -1) {
        outPrefix = QStringLiteral("c:%1").arg(categoryId);
        outInheritedDefault = allEffective;
    } else {
        outPrefix = QStringLiteral("all");
        outInheritedDefault = false;
    }
    return findScopeOverride(scopes, outPrefix).value_or(outInheritedDefault);
}

static void decodeFilterMode(const QString& mode, ArticleStatus& status, bool& starred)
{
    if (mode == QLatin1String("unread")) {
        status = ArticleStatus::Unread;
        starred = false;
    } else if (mode == QLatin1String("starred")) {
        status = ArticleStatus::All;
        starred = true;
    } else {
        status = ArticleStatus::All;
        starred = false;
    }
}

static QString statusToString(ArticleStatus status)
{
    switch (status) {
    case ArticleStatus::Read: return QStringLiteral("read");
    case ArticleStatus::Unread: return QStringLiteral("unread");
    case ArticleStatus::Removed: return QStringLiteral("removed");
    default: return QStringLiteral("unknown");
    }
}

static QVariantMap articleToMap(const Article& article, bool includeContent = true)
{
    QVariantMap res;
    res[QStringLiteral("id")] = qlonglong(article.id);
    res[QStringLiteral("feedId")] = qlonglong(article.feedId);
    res[QStringLiteral("title")] = article.title;
    res[QStringLiteral("author")] = article.author;
    if (includeContent) {
        res[QStringLiteral("content")] = article.content;
    }
    res[QStringLiteral("url")] = article.url;
    res[QStringLiteral("publishedAt")] = article.publishedAt;
    res[QStringLiteral("status")] = statusToString(article.status);
    res[QStringLiteral("starred")] = article.starred;
    res[QStringLiteral("isRead")] = (article.status == ArticleStatus::Read);
    res[QStringLiteral("feedTitle")] = article.feedTitle;
    res[QStringLiteral("feedSiteUrl")] = article.siteUrl;
    res[QStringLiteral("feedIconId")] = qlonglong(article.feedIconId);
    res[QStringLiteral("feedHasIcon")] = article.feedHasIcon;
    return res;
}

QString ArticleListModel::resolveContent(const Article& article) const
{
    if (!article.content.isEmpty()) {
        return article.content;
    }
    if (const QString *cached = m_contentCache.object(article.id)) {
        return *cached;
    }
    const QString content = m_db->getArticleContent(article.id);
    m_contentCache.insert(article.id, new QString(content));
    return content;
}

ArticleListModel::ArticleListModel(SyncEngine *syncEngine, DatabaseManager *db, QObject *parent)
    : QAbstractListModel(parent)
    , m_syncEngine(syncEngine)
    , m_db(db ? db : &DatabaseManager::instance())
{
    const QString savedMode = Settings::self()->filterMode();
    if (savedMode == QLatin1String("unread") || savedMode == QLatin1String("starred")) {
        m_filterMode = savedMode;
    } else {
        m_filterMode = QStringLiteral("all");
    }

    const QString savedSort = Settings::self()->sortOrder();
    m_sortOrder = (savedSort == QLatin1String("asc")) ? QStringLiteral("asc") : QStringLiteral("desc");

    m_currentFeedId = Settings::self()->lastFeedId();
    m_currentCategoryId = (m_currentFeedId != -1) ? -1 : Settings::self()->lastCategoryId();

    connect(Settings::self(), &Settings::ContinuousFlowScopesChanged,
            this, &ArticleListModel::continuousFlowChanged);
    connect(Settings::self(), &Settings::AutoFullContentFeedsChanged,
            this, [this]() {
                ++m_autoFullContentRevision;
                emit autoFullContentFeedsChanged();
            });

    if (m_syncEngine) {
        connect(m_syncEngine, &SyncEngine::articlesUpdated, this, &ArticleListModel::refresh);
        connect(m_syncEngine, &SyncEngine::articleContentUpdated, this, &ArticleListModel::onArticleContentUpdated);
        connect(m_syncEngine, &SyncEngine::feedIconUpdated, this, &ArticleListModel::onFeedIconUpdated);
    }

    refresh();
}

bool ArticleListModel::canFetchMore(const QModelIndex &parent) const
{
    if (parent.isValid()) return false;
    if (!Settings::self()->lazyLoadingEnabled()) return false;
    if (m_totalAvailableCount == -1) return false;
    return m_articles.size() < m_totalAvailableCount;
}

void ArticleListModel::fetchMore(const QModelIndex &parent)
{
    if (parent.isValid()) return;
    if (!canFetchMore(parent)) return;

    int batchSize = Settings::self()->lazyLoadingBatchSize();
    int offset = m_articles.size();
    
    ArticleStatus status = ArticleStatus::All;
    bool starred = false;
    decodeFilterMode(m_filterMode, status, starred);

    const bool sortAsc = (m_sortOrder == QLatin1String("asc"));
    QList<Article> moreArticles = m_db->getArticles(
        m_currentFeedId, m_currentCategoryId, status, starred, batchSize, offset, m_searchQuery, /*includeContent=*/false, sortAsc);

    if (moreArticles.isEmpty()) return;

    beginInsertRows(QModelIndex(), m_articles.size(), m_articles.size() + moreArticles.size() - 1);
    m_articles.append(moreArticles);
    endInsertRows();
    
    emit countChanged();
}

void ArticleListModel::setCurrentFeedId(qint64 id)
{
    if (m_currentFeedId == id) return;
    m_currentFeedId = id;
    m_currentCategoryId = -1;
    Settings::self()->setLastFeedId(m_currentFeedId);
    Settings::self()->setLastCategoryId(m_currentCategoryId);
    Settings::self()->save();
    performRefresh(true, true);
    emit currentFeedIdChanged();
    emit currentCategoryIdChanged();
    emit currentNameChanged();
    emit continuousFlowChanged();
}

void ArticleListModel::setCurrentCategoryId(qint64 id)
{
    if (m_currentCategoryId == id) return;
    m_currentCategoryId = id;
    m_currentFeedId = -1;
    Settings::self()->setLastFeedId(m_currentFeedId);
    Settings::self()->setLastCategoryId(m_currentCategoryId);
    Settings::self()->save();
    performRefresh(true, true);
    emit currentCategoryIdChanged();
    emit currentFeedIdChanged();
    emit currentNameChanged();
    emit continuousFlowChanged();
}

void ArticleListModel::markAsRead(int index, bool read)
{
    if (index < 0 || index >= m_articles.count()) return;
    markAsReadById(m_articles.at(index).id, read);
}

void ArticleListModel::markAsReadById(qint64 id, bool read)
{
    markArticlesAsReadByIds({id}, read);
}

void ArticleListModel::markArticlesAsReadByIds(const QList<qint64>& ids, bool read)
{
    if (ids.isEmpty()) return;

    m_db->markArticlesAsRead(ids, read);

    if (m_syncEngine) {
        m_syncEngine->schedulePush();
    }

    QSet<qint64> idSet(ids.begin(), ids.end());
    ArticleStatus targetStatus = read ? ArticleStatus::Read : ArticleStatus::Unread;
    for (int i = 0; i < m_articles.count(); ++i) {
        if (idSet.contains(m_articles.at(i).id)) {
            m_articles[i].status = targetStatus;
            QModelIndex qidx = this->index(i, 0);
            emit dataChanged(qidx, qidx, {StatusRole});
        }
    }
    if (m_hasActiveArticle && idSet.contains(m_activeArticle.id) && m_activeArticle.status != targetStatus) {
        m_activeArticle.status = targetStatus;
        emit activeUnreadChanged();
    }
}

void ArticleListModel::markReadUpTo(int endIndex)
{
    if (!m_searchQuery.trimmed().isEmpty()) return;
    const int limit = qMin(endIndex, static_cast<int>(m_articles.size()));
    if (limit <= 0) return;

    QList<qint64> unreadIds;
    for (int i = 0; i < limit; ++i) {
        if (m_articles.at(i).status == ArticleStatus::Unread) {
            unreadIds.append(m_articles.at(i).id);
        }
    }
    if (!unreadIds.isEmpty()) {
        markArticlesAsReadByIds(unreadIds, true);
    }
}

void ArticleListModel::markViewportSeen(int channel, int firstRow, int lastRow)
{
    if (channel < 0 || channel >= 2 || m_articles.isEmpty()) {
        return;
    }
    const int start = qMax(0, firstRow);
    const int end = qMin(lastRow, static_cast<int>(m_articles.size()) - 1);
    for (int i = start; i <= end; ++i) {
        m_seenIds[channel].insert(m_articles.at(i).id);
    }
}

void ArticleListModel::markSeenReadUpTo(int channel, int endIndex)
{
    if (channel < 0 || channel >= 2 || !m_searchQuery.trimmed().isEmpty()) {
        return;
    }
    const int limit = qMin(endIndex, static_cast<int>(m_articles.size()));
    if (limit <= 0) {
        return;
    }

    QList<qint64> unreadSeenIds;
    for (int i = 0; i < limit; ++i) {
        const Article &a = m_articles.at(i);
        if (a.status == ArticleStatus::Unread && m_seenIds[channel].contains(a.id)) {
            unreadSeenIds.append(a.id);
            m_seenIds[channel].remove(a.id);
        }
    }
    if (!unreadSeenIds.isEmpty()) {
        markArticlesAsReadByIds(unreadSeenIds, true);
    }
}

void ArticleListModel::clearViewportSeen(int channel)
{
    if (channel < 0 || channel >= 2) {
        return;
    }
    m_seenIds[channel].clear();
}

void ArticleListModel::setFilterMode(const QString &mode)
{
    const QString normalized = (mode == QLatin1String("unread") || mode == QLatin1String("starred"))
                                   ? mode
                                   : QStringLiteral("all");
    if (m_filterMode == normalized) return;
    m_filterMode = normalized;
    Settings::self()->setFilterMode(m_filterMode);
    Settings::self()->save();
    performRefresh(true, true);
    emit filterChanged();
}

void ArticleListModel::setSortOrder(const QString &order)
{
    const QString normalized = (order == QLatin1String("asc")) ? QStringLiteral("asc") : QStringLiteral("desc");
    if (m_sortOrder == normalized) return;
    m_sortOrder = normalized;
    Settings::self()->setSortOrder(m_sortOrder);
    Settings::self()->save();
    performRefresh(true, true);
    emit sortOrderChanged();
}

void ArticleListModel::setSearchQuery(const QString &query)
{
    if (m_searchQuery == query) return;
    m_searchQuery = query;
    performRefresh(true, true);
    emit searchQueryChanged();
}

QString ArticleListModel::currentName() const
{
    if (m_currentFeedId != -1) {
        return m_db->getFeedTitle(m_currentFeedId);
    } else if (m_currentCategoryId != -1) {
        return m_db->getCategoryTitle(m_currentCategoryId);
    }
    return i18n("All Articles");
}

bool ArticleListModel::continuousFlow() const
{
    QString prefix;
    bool inheritedDefault = false;
    return resolveContinuousFlowScope(m_db, Settings::self()->continuousFlowScopes(),
                                      m_currentFeedId, m_currentCategoryId,
                                      prefix, inheritedDefault);
}

void ArticleListModel::toggleContinuousFlow()
{
    QStringList scopes = Settings::self()->continuousFlowScopes();
    QString prefix;
    bool inheritedDefault = false;
    const bool current = resolveContinuousFlowScope(m_db, scopes,
                                                    m_currentFeedId, m_currentCategoryId,
                                                    prefix, inheritedDefault);
    const bool next = !current;
    const QString prefixWithColon = prefix + QLatin1Char(':');

    scopes.erase(std::remove_if(scopes.begin(), scopes.end(), [&prefixWithColon](const QString& entry) {
        return entry.startsWith(prefixWithColon);
    }), scopes.end());

    if (next != inheritedDefault) {
        scopes.append(prefixWithColon + (next ? QLatin1Char('1') : QLatin1Char('0')));
    }

    Settings::self()->setContinuousFlowScopes(scopes);
    Settings::self()->save();
}

void ArticleListModel::markAllAsRead()
{
    markOlderThanDays(0);
}

void ArticleListModel::markOlderThanDays(int days)
{
    const bool starredOnly = (m_filterMode == QLatin1String("starred"));
    const QDateTime cutoff = (days > 0) ? QDateTime::currentDateTimeUtc().addDays(-days) : QDateTime();
    const QList<qint64> dbUnreadIds = m_db->getUnreadArticleIds(m_currentFeedId, m_currentCategoryId, starredOnly, cutoff, m_searchQuery);

    QSet<qint64> unreadSet(dbUnreadIds.begin(), dbUnreadIds.end());
    for (const auto& a : m_articles) {
        if (a.status != ArticleStatus::Unread) continue;
        if (days > 0) {
            if (!a.publishedAt.isValid() || a.publishedAt.toUTC() >= cutoff) continue;
        }
        unreadSet.insert(a.id);
    }

    if (unreadSet.isEmpty()) return;

    applyBulkMarkRead(QList<qint64>(unreadSet.begin(), unreadSet.end()));
}

void ArticleListModel::markScopeOlderThanDays(qint64 feedId, qint64 categoryId, int days)
{
    const QDateTime cutoff = (days > 0) ? QDateTime::currentDateTimeUtc().addDays(-days) : QDateTime();
    const QList<qint64> dbUnreadIds = m_db->getUnreadArticleIds(feedId, categoryId, false, cutoff);
    if (dbUnreadIds.isEmpty()) return;

    applyBulkMarkRead(dbUnreadIds);
}

void ArticleListModel::markAboveAsRead(int row)
{
    if (row <= 0 || row >= m_articles.size()) return;
    QList<qint64> unreadIds;
    for (int i = 0; i < row; ++i) {
        if (m_articles.at(i).status == ArticleStatus::Unread) {
            unreadIds.append(m_articles.at(i).id);
        }
    }
    if (!unreadIds.isEmpty()) {
        applyBulkMarkRead(unreadIds);
    }
}

void ArticleListModel::markBelowAsRead(int row)
{
    if (row < 0 || row >= m_articles.size() - 1) return;
    QList<qint64> unreadIds;
    for (int i = row + 1; i < m_articles.size(); ++i) {
        if (m_articles.at(i).status == ArticleStatus::Unread) {
            unreadIds.append(m_articles.at(i).id);
        }
    }
    if (!unreadIds.isEmpty()) {
        applyBulkMarkRead(unreadIds);
    }
}

void ArticleListModel::applyBulkMarkRead(const QList<qint64>& unreadIds)
{
    m_db->markArticlesAsRead(unreadIds, true);
    if (m_syncEngine) {
        m_syncEngine->schedulePush();
    }

    const QSet<qint64> idSet(unreadIds.begin(), unreadIds.end());
    for (int i = 0; i < m_articles.count(); ++i) {
        if (idSet.contains(m_articles.at(i).id) && m_articles.at(i).status == ArticleStatus::Unread) {
            m_articles[i].status = ArticleStatus::Read;
            QModelIndex qidx = index(i, 0);
            emit dataChanged(qidx, qidx, {StatusRole});
        }
    }
    if (m_hasActiveArticle && idSet.contains(m_activeArticle.id) && m_activeArticle.status != ArticleStatus::Read) {
        m_activeArticle.status = ArticleStatus::Read;
        emit activeUnreadChanged();
    }

    if (Settings::self()->lazyLoadingEnabled() && m_filterMode == QLatin1String("unread")) {
        m_totalAvailableCount = m_db->countArticles(m_currentFeedId, m_currentCategoryId, ArticleStatus::Unread, false, m_searchQuery);
    }

    QList<qint64> realIds;
    realIds.reserve(unreadIds.size());
    for (qint64 id : unreadIds) {
        if (id > 0) {
            realIds.append(id);
        }
    }
    m_lastBulkMarkedIds = std::move(realIds);
    if (!m_lastBulkMarkedIds.isEmpty()) {
        emit bulkMarkedRead(static_cast<int>(m_lastBulkMarkedIds.size()));
    }
}

void ArticleListModel::undoLastBulkMarkRead()
{
    if (m_lastBulkMarkedIds.isEmpty()) return;
    const QList<qint64> ids = std::move(m_lastBulkMarkedIds);
    m_lastBulkMarkedIds.clear();

    markArticlesAsReadByIds(ids, false);
    refresh(false);
}

bool ArticleListModel::isAutoFullContentFeed(qint64 feedId) const
{
    if (feedId <= 0) return false;
    return Settings::self()->autoFullContentFeeds().contains(QString::number(feedId));
}

void ArticleListModel::toggleAutoFullContentFeed(qint64 feedId)
{
    if (feedId <= 0) return;
    const QString key = QString::number(feedId);
    QStringList feeds = Settings::self()->autoFullContentFeeds();
    if (feeds.contains(key)) {
        feeds.removeAll(key);
    } else {
        feeds.append(key);
    }
    Settings::self()->setAutoFullContentFeeds(feeds);
    Settings::self()->save();
}

void ArticleListModel::toggleStarred(int index)
{
    if (index < 0 || index >= m_articles.count()) return;
    toggleStarredById(m_articles.at(index).id);
}

void ArticleListModel::toggleStarredById(qint64 id)
{
    bool currentStarred = false;
    bool foundInModel = false;
    int modelIndex = -1;
    
    for (int i = 0; i < m_articles.count(); ++i) {
        if (m_articles.at(i).id == id) {
            currentStarred = m_articles.at(i).starred;
            modelIndex = i;
            foundInModel = true;
            break;
        }
    }
    
    if (!foundInModel) {
        auto article = m_db->getArticleById(id);
        if (article) {
            currentStarred = article->starred;
        } else {
            return;
        }
    }
    
    bool nextStarred = !currentStarred;
    m_db->toggleStar(id, nextStarred);
    if (m_syncEngine) {
        m_syncEngine->schedulePush();
    }
    
    if (foundInModel) {
        m_articles[modelIndex].starred = nextStarred;
        QModelIndex qidx = index(modelIndex, 0);
        emit dataChanged(qidx, qidx, {StarredRole});
    }
    if (m_hasActiveArticle && m_activeArticle.id == id && m_activeArticle.starred != nextStarred) {
        m_activeArticle.starred = nextStarred;
        emit activeStarredChanged();
    }
}

void ArticleListModel::onArticleContentUpdated(qint64 id)
{
    m_contentCache.remove(id);
    for (int i = 0; i < m_articles.count(); ++i) {
        if (m_articles.at(i).id == id) {
            auto article = m_db->getArticleById(id);
            if (article) {
                const QString fullContent = article->content;
                m_contentCache.insert(id, new QString(fullContent));
                article->content.clear();
                m_articles[i] = *article;
                QModelIndex qidx = index(i, 0);
                emit dataChanged(qidx, qidx);
                if (m_hasActiveArticle && m_activeArticle.id == id && m_activeContentLoaded && m_activeContent != fullContent) {
                    m_activeContent = fullContent;
                    emit activeContentChanged();
                }
            }
            return;
        }
    }
    if (m_hasActiveArticle && m_activeArticle.id == id && m_activeContentLoaded) {
        const QString fullContent = m_db->getArticleContent(id);
        if (m_activeContent != fullContent) {
            m_activeContent = fullContent;
            emit activeContentChanged();
        }
    }
}

void ArticleListModel::onFeedIconUpdated(qint64 feedId)
{
    for (int i = 0; i < m_articles.count(); ++i) {
        if (m_articles[i].feedId == feedId && !m_articles[i].feedHasIcon) {
            m_articles[i].feedHasIcon = true;
            const QModelIndex qidx = index(i, 0);
            emit dataChanged(qidx, qidx, {FeedHasIconRole});
        }
    }
}

void ArticleListModel::refresh(bool forceReset)
{
    performRefresh(forceReset, false);
}

void ArticleListModel::performRefresh(bool forceReset, bool isScopeChange)
{
    bool selectionPruned = false;
    if (m_currentFeedId != -1 && m_db->getFeedTitle(m_currentFeedId).isEmpty()) {
        m_currentFeedId = -1;
        selectionPruned = true;
        emit currentFeedIdChanged();
    }
    if (m_currentCategoryId != -1 && m_db->getCategoryTitle(m_currentCategoryId).isEmpty()) {
        m_currentCategoryId = -1;
        selectionPruned = true;
        emit currentCategoryIdChanged();
    }
    if (selectionPruned) {
        Settings::self()->setLastFeedId(m_currentFeedId);
        Settings::self()->setLastCategoryId(m_currentCategoryId);
        Settings::self()->save();
        forceReset = true;
        isScopeChange = true;
        emit currentNameChanged();
        emit continuousFlowChanged();
    }

    ArticleStatus status = ArticleStatus::All;
    bool starred = false;
    decodeFilterMode(m_filterMode, status, starred);

    bool lazy = Settings::self()->lazyLoadingEnabled();
    int batchSize = Settings::self()->lazyLoadingBatchSize();
    int limit = -1;
    
    if (lazy) {
        limit = (forceReset || m_articles.isEmpty()) ? batchSize : (m_articles.size() + batchSize);
        m_totalAvailableCount = m_db->countArticles(m_currentFeedId, m_currentCategoryId, status, starred, m_searchQuery);
    } else {
        m_totalAvailableCount = -1;
    }

    const bool sortAsc = (m_sortOrder == QLatin1String("asc"));
    QList<Article> newArticles = m_db->getArticles(
        m_currentFeedId, m_currentCategoryId, status, starred, limit, 0, m_searchQuery, /*includeContent=*/false, sortAsc);

    if (forceReset || m_articles.isEmpty()) {
        m_lastResetWasScopeChange = isScopeChange;
        beginResetModel();
        m_seenIds[0].clear();
        m_seenIds[1].clear();
        m_contentCache.clear();
        m_articles = newArticles;
        endResetModel();
        syncActiveArticle();
        emit countChanged();
        return;
    }

    QSet<qint64> oldIds;
    oldIds.reserve(m_articles.size());
    for (const auto& a : m_articles) {
        oldIds.insert(a.id);
    }

    const bool guardUnread = (m_filterMode == QLatin1String("unread"));
    auto comesBefore = [sortAsc](const Article& a, const Article& b) {
        if (a.publishedAt != b.publishedAt) {
            return sortAsc ? (a.publishedAt < b.publishedAt) : (a.publishedAt > b.publishedAt);
        }
        return sortAsc ? (a.id < b.id) : (a.id > b.id);
    };
    int oldIdx = 0;
    int newIdx = 0;

    while (oldIdx < m_articles.size() && newIdx < newArticles.size()) {
        if (m_articles[oldIdx].id == newArticles[newIdx].id) {
            if (m_articles[oldIdx] != newArticles[newIdx]) {
                m_contentCache.remove(m_articles[oldIdx].id);
                m_articles[oldIdx] = newArticles[newIdx];
                emit dataChanged(index(oldIdx, 0), index(oldIdx, 0));
            }
            oldIdx++;
            newIdx++;
        } else {
            bool newIsFirst = comesBefore(newArticles[newIdx], m_articles[oldIdx]);

            if (newIsFirst) {
                int startInsertIdx = newIdx;
                while (newIdx < newArticles.size() && comesBefore(newArticles[newIdx], m_articles[oldIdx])) {
                    if (oldIds.contains(newArticles[newIdx].id)) {
                        // Article timestamp/order shifted; reset cleanly instead of creating duplicate IDs
                        m_lastResetWasScopeChange = isScopeChange;
                        beginResetModel();
                        m_seenIds[0].clear();
                        m_seenIds[1].clear();
                        m_contentCache.clear();
                        m_articles = newArticles;
                        endResetModel();
                        syncActiveArticle();
                        emit countChanged();
                        return;
                    }
                    newIdx++;
                }
                int count = newIdx - startInsertIdx;
                beginInsertRows(QModelIndex(), oldIdx, oldIdx + count - 1);
                for (int i = 0; i < count; ++i) {
                    m_articles.insert(oldIdx + i, newArticles[startInsertIdx + i]);
                    oldIds.insert(newArticles[startInsertIdx + i].id);
                }
                endInsertRows();
                oldIdx += count;
            } else {
                if (guardUnread && m_articles[oldIdx].status == ArticleStatus::Read) {
                    oldIdx++; // Evaporation Guard: keep locally read items in the unread list until hard reset
                } else {
                    int startRemoveIdx = oldIdx;
                    while (oldIdx < m_articles.size() && comesBefore(m_articles[oldIdx], newArticles[newIdx])) {
                        if (guardUnread && m_articles[oldIdx].status == ArticleStatus::Read) break;
                        oldIds.remove(m_articles[oldIdx].id);
                        m_contentCache.remove(m_articles[oldIdx].id);
                        oldIdx++;
                    }
                    int count = oldIdx - startRemoveIdx;
                    if (count > 0) {
                        beginRemoveRows(QModelIndex(), startRemoveIdx, startRemoveIdx + count - 1);
                        m_articles.erase(m_articles.begin() + startRemoveIdx, m_articles.begin() + oldIdx);
                        endRemoveRows();
                        oldIdx = startRemoveIdx;
                    }
                }
            }
        }
    }

    if (newIdx < newArticles.size()) {
        for (int k = newIdx; k < newArticles.size(); ++k) {
            if (oldIds.contains(newArticles[k].id)) {
                m_lastResetWasScopeChange = isScopeChange;
                beginResetModel();
                m_seenIds[0].clear();
                m_seenIds[1].clear();
                m_contentCache.clear();
                m_articles = newArticles;
                endResetModel();
                syncActiveArticle();
                emit countChanged();
                return;
            }
        }
        int count = newArticles.size() - newIdx;
        beginInsertRows(QModelIndex(), oldIdx, oldIdx + count - 1);
        while (newIdx < newArticles.size()) {
            m_articles.append(newArticles[newIdx]);
            newIdx++;
        }
        endInsertRows();
    }

    if (oldIdx < m_articles.size()) {
        // Need to respect Evaporation Guard for tail removals too
        while (oldIdx < m_articles.size()) {
            if (guardUnread && m_articles[oldIdx].status == ArticleStatus::Read) {
                oldIdx++;
            } else {
                int startRemoveIdx = oldIdx;
                while (oldIdx < m_articles.size() && !(guardUnread && m_articles[oldIdx].status == ArticleStatus::Read)) {
                    m_contentCache.remove(m_articles[oldIdx].id);
                    oldIdx++;
                }
                int count = oldIdx - startRemoveIdx;
                beginRemoveRows(QModelIndex(), startRemoveIdx, startRemoveIdx + count - 1);
                m_articles.erase(m_articles.begin() + startRemoveIdx, m_articles.begin() + oldIdx);
                endRemoveRows();
                oldIdx = startRemoveIdx;
            }
        }
    }

    syncActiveArticle();
    emit countChanged();
}

void ArticleListModel::applyActiveArticle(const Article& article, bool loadContent)
{
    const bool idChanged = !m_hasActiveArticle || (m_activeArticle.id != article.id);
    const bool wasUnread = activeIsUnread();
    const bool wasStarred = activeIsStarred();
    const bool metaChanged = idChanged
        || m_activeArticle.feedId != article.feedId
        || m_activeArticle.title != article.title
        || m_activeArticle.feedTitle != article.feedTitle
        || m_activeArticle.author != article.author
        || m_activeArticle.publishedAt != article.publishedAt
        || m_activeArticle.url != article.url;

    m_hasActiveArticle = true;
    m_activeArticle = article;
    m_activeArticle.content.clear();

    bool contentChanged = false;
    if (loadContent) {
        const QString nextContent = resolveContent(article);
        if (!m_activeContentLoaded || m_activeContent != nextContent || idChanged) {
            m_activeContent = nextContent;
            contentChanged = true;
        }
        m_activeContentLoaded = true;
    } else if (idChanged) {
        if (!m_activeContent.isEmpty() || m_activeContentLoaded) {
            m_activeContent.clear();
            contentChanged = true;
        }
        m_activeContentLoaded = false;
    }

    if (metaChanged) {
        emit activeArticleChanged();
    }
    if (contentChanged) {
        emit activeContentChanged();
    }
    if (idChanged || wasUnread != activeIsUnread()) {
        emit activeUnreadChanged();
    }
    if (idChanged || wasStarred != activeIsStarred()) {
        emit activeStarredChanged();
    }
}

void ArticleListModel::syncActiveArticle()
{
    if (!m_hasActiveArticle) {
        return;
    }
    for (const Article& a : m_articles) {
        if (a.id == m_activeArticle.id) {
            applyActiveArticle(a, m_activeContentLoaded);
            return;
        }
    }
    const auto dbArticle = m_db->getArticleById(m_activeArticle.id);
    if (dbArticle) {
        if (m_activeContentLoaded) {
            m_contentCache.insert(dbArticle->id, new QString(dbArticle->content));
        }
        applyActiveArticle(*dbArticle, m_activeContentLoaded);
    }
}

void ArticleListModel::openArticle(int row)
{
    if (row < 0 || row >= m_articles.count()) {
        return;
    }
    const bool flow = continuousFlow();
    selectArticle(row, !flow);
    if (Settings::self()->markAsReadOnOpen() && activeIsUnread()) {
        markAsRead(row, true);
    }
    if (!flow && m_syncEngine) {
        m_syncEngine->fetchFullContentIfAuto(activeArticleId(), activeFeedId());
    }
}

void ArticleListModel::selectArticle(int row, bool loadContent)
{
    if (row < 0 || row >= m_articles.count()) {
        return;
    }
    applyActiveArticle(m_articles.at(row), loadContent);
}

void ArticleListModel::selectArticleById(qint64 id, bool loadContent)
{
    for (const Article& a : m_articles) {
        if (a.id == id) {
            applyActiveArticle(a, loadContent);
            return;
        }
    }
    const auto dbArticle = m_db->getArticleById(id);
    if (dbArticle) {
        if (loadContent) {
            m_contentCache.insert(dbArticle->id, new QString(dbArticle->content));
        }
        applyActiveArticle(*dbArticle, loadContent);
    }
}

void ArticleListModel::hydrateActiveContent()
{
    if (!m_hasActiveArticle) {
        return;
    }
    const QString nextContent = resolveContent(m_activeArticle);
    const bool changed = !m_activeContentLoaded || m_activeContent != nextContent;
    m_activeContent = nextContent;
    m_activeContentLoaded = true;
    if (changed) {
        emit activeContentChanged();
    }
}

void ArticleListModel::clearActiveArticle()
{
    if (!m_hasActiveArticle) {
        return;
    }
    m_hasActiveArticle = false;
    m_activeContentLoaded = false;
    m_activeArticle = {};
    m_activeContent.clear();
    emit activeArticleChanged();
    emit activeContentChanged();
    emit activeUnreadChanged();
    emit activeStarredChanged();
}

int ArticleListModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid()) return 0;
    return m_articles.count();
}

QVariant ArticleListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_articles.count()) return {};

    const auto &article = m_articles.at(index.row());
    switch (role) {
    case IdRole: return qlonglong(article.id);
    case FeedIdRole: return qlonglong(article.feedId);
    case TitleRole: return article.title;
    case AuthorRole: return article.author;
    case ContentRole: return resolveContent(article);
    case UrlRole: return article.url;
    case PublishedAtRole: return article.publishedAt;
    case StatusRole: return statusToString(article.status);
    case StarredRole: return article.starred;
    case FeedTitleRole: return article.feedTitle;
    case FeedSiteUrlRole: return article.siteUrl;
    case FeedIconIdRole: return qlonglong(article.feedIconId);
    case FeedHasIconRole: return article.feedHasIcon;
    case FormattedDateRole:
        return article.publishedAt.isValid()
            ? QLocale::system().toString(article.publishedAt.toLocalTime(), QStringLiteral("MMM d, hh:mm"))
            : QString();
    case SearchSnippetRole: return article.searchSnippet;
    case Qt::DisplayRole: return article.title;
    }
    return {};
}

QHash<int, QByteArray> ArticleListModel::roleNames() const
{
    static const QHash<int, QByteArray> roles = {
        {IdRole, "id"},
        {FeedIdRole, "feedId"},
        {TitleRole, "title"},
        {AuthorRole, "author"},
        {ContentRole, "content"},
        {UrlRole, "url"},
        {PublishedAtRole, "publishedAt"},
        {StatusRole, "status"},
        {StarredRole, "starred"},
        {FeedTitleRole, "feedTitle"},
        {FeedSiteUrlRole, "feedSiteUrl"},
        {FeedIconIdRole, "feedIconId"},
        {FeedHasIconRole, "feedHasIcon"},
        {FormattedDateRole, "formattedDate"},
        {SearchSnippetRole, "searchSnippet"}
    };
    return roles;
}

QVariantMap ArticleListModel::get(int row) const
{
    if (row < 0 || row >= m_articles.count()) return {};
    const auto &article = m_articles.at(row);
    QVariantMap res = articleToMap(article, false);
    res[QStringLiteral("content")] = resolveContent(article);
    return res;
}

QVariantMap ArticleListModel::getMetadata(int row) const
{
    if (row < 0 || row >= m_articles.count()) return {};
    return articleToMap(m_articles.at(row), false);
}

QVariantMap ArticleListModel::getById(qint64 id) const
{
    for (int i = 0; i < m_articles.count(); ++i) {
        if (m_articles.at(i).id == id) {
            const auto &article = m_articles.at(i);
            QVariantMap res = articleToMap(article, false);
            res[QStringLiteral("content")] = resolveContent(article);
            return res;
        }
    }
    
    auto article = m_db->getArticleById(id);
    if (article) {
        return articleToMap(*article);
    }
    return {};
}

qint64 ArticleListModel::idAt(int row) const
{
    if (row < 0 || row >= m_articles.count()) return -1;
    return m_articles.at(row).id;
}

int ArticleListModel::indexOfId(qint64 id) const
{
    for (int i = 0; i < m_articles.count(); ++i) {
        if (m_articles.at(i).id == id) {
            return i;
        }
    }
    return -1;
}
