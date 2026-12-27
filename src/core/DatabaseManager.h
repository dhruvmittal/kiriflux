// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QSqlDatabase>
#include <QDateTime>
#include <QHash>
#include <QSet>
#include <optional>

struct Feed {
    qint64 id;
    QString title;
    QString siteUrl;
    QString feedUrl;
    qint64 categoryId;
    int unreadCount = 0;
    qint64 iconId = 0;
    bool hasIcon = false;
};

struct Category {
    qint64 id;
    QString title;
    int unreadCount;
};

enum class ArticleStatus {
    Unread = 0,
    Read = 1,
    Removed = 2,
    All = 3
};

struct Article {
    qint64 id = 0;
    qint64 feedId = 0;
    QString title;
    QString author;
    QString content;
    QString url;
    QDateTime publishedAt;
    ArticleStatus status = ArticleStatus::Unread;
    bool starred = false;
    
    // UI fields
    QString feedTitle;
    QString siteUrl;
    qint64 feedIconId = 0;
    bool feedHasIcon = false;
    QString searchSnippet;

    bool operator==(const Article& other) const = default;
};

struct PendingAction {
    qint64 entryId = 0;
    QString field;
    QString desiredValue;
    qint64 revision = 1;

    bool operator==(const PendingAction& other) const = default;
};

class DatabaseManager : public QObject
{
    Q_OBJECT
public:
    static DatabaseManager& instance();
    explicit DatabaseManager(QObject *parent = nullptr);
    ~DatabaseManager() override;

    QString connectionName() const { return m_connectionName; }

    bool init();
    bool initWithPath(const QString &dbPath);
    
    // Feeds
    void saveFeeds(const QList<Feed>& feeds, bool pruneMissing = false);
    QList<Feed> getAllFeeds() const;
    QString getFeedTitle(qint64 feedId) const;
    qint64 getFeedCategoryId(qint64 feedId) const;
    QList<qint64> getFeedIdsMissingIcons() const;
    void saveFeedIcon(qint64 feedId, const QString& iconData);
    QString getFeedIconData(qint64 feedId) const;

    // Categories
    void saveCategories(const QList<Category>& categories, bool pruneMissing = false);
    QList<Category> getAllCategories() const;
    QString getCategoryTitle(qint64 categoryId) const;

    // Articles
    bool saveArticles(const QList<Article>& articles, bool skipNewRead = false);
    QList<Article> getArticles(qint64 feedId = -1, qint64 categoryId = -1, ArticleStatus status = ArticleStatus::Unread, bool filterStarred = false, int limit = -1, int offset = 0, const QString& searchQuery = {}, bool includeContent = true, bool sortAscending = false) const;
    QString getArticleContent(qint64 id) const;
    int countArticles(qint64 feedId = -1, qint64 categoryId = -1, ArticleStatus status = ArticleStatus::Unread, bool filterStarred = false, const QString& searchQuery = {}) const;
    QList<qint64> getUnreadArticleIds(qint64 feedId = -1, qint64 categoryId = -1, bool filterStarred = false, const QDateTime& olderThanUtc = {}, const QString& searchQuery = {}) const;
    QHash<qint64, int> getUnreadCountsByFeed() const;
    QHash<qint64, int> getUnreadCountsByCategory() const;
    bool reconcileUnreadIds(const QSet<qint64>& serverUnreadIds, qint64 feedId = -1);
    bool reconcileStarredIds(const QSet<qint64>& serverStarredIds);
    Q_INVOKABLE void clearAllData();
    std::optional<Article> getArticleById(qint64 id) const;
    
    void markAsRead(qint64 articleId, bool read, bool enqueuePending = true);
    void markArticlesAsRead(const QList<qint64>& articleIds, bool read, bool enqueuePending = true, bool emitSignal = true);
    void toggleStar(qint64 articleId, bool starred, bool enqueuePending = true);
    void updateArticleContent(qint64 articleId, const QString& content);
    void purgeOldReadArticles(int days = 7);
    void vacuum();
    Q_INVOKABLE void optimizeDatabase();

    // Sync state & outbox
    QString getSyncState(const QString& key, const QString& defaultValue = {}) const;
    void setSyncState(const QString& key, const QString& value);
    QList<PendingAction> getPendingActions() const;
    QSet<qint64> getFeedIdsWithPendingActions() const;
    void deletePendingAction(qint64 entryId, const QString& field, qint64 expectedRevision);
    void deletePendingActions(const QList<PendingAction>& actions);
    void clearPendingActions();

signals:
    void unreadCountsChanged();

private:
    QSqlDatabase getDb() const;
    void closeDb();

    QString m_dbPath;
    QString m_connectionName;
};
