// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QAbstractListModel>
#include <QCache>
#include "DatabaseManager.h"

class SyncEngine;

class ArticleListModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(qint64 currentFeedId READ currentFeedId WRITE setCurrentFeedId NOTIFY currentFeedIdChanged)
    Q_PROPERTY(qint64 currentCategoryId READ currentCategoryId WRITE setCurrentCategoryId NOTIFY currentCategoryIdChanged)
    Q_PROPERTY(QString filterMode READ filterMode WRITE setFilterMode NOTIFY filterChanged)
    Q_PROPERTY(QString sortOrder READ sortOrder WRITE setSortOrder NOTIFY sortOrderChanged)
    Q_PROPERTY(QString searchQuery READ searchQuery WRITE setSearchQuery NOTIFY searchQueryChanged)
    Q_PROPERTY(QString currentName READ currentName NOTIFY currentNameChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    Q_PROPERTY(int totalCount READ totalCount NOTIFY countChanged)
    Q_PROPERTY(bool continuousFlow READ continuousFlow NOTIFY continuousFlowChanged)
    Q_PROPERTY(int autoFullContentRevision READ autoFullContentRevision NOTIFY autoFullContentFeedsChanged)
    Q_PROPERTY(bool hasActiveArticle READ hasActiveArticle NOTIFY activeArticleChanged)
    Q_PROPERTY(qint64 activeArticleId READ activeArticleId NOTIFY activeArticleChanged)
    Q_PROPERTY(qint64 activeFeedId READ activeFeedId NOTIFY activeArticleChanged)
    Q_PROPERTY(QString activeTitle READ activeTitle NOTIFY activeArticleChanged)
    Q_PROPERTY(QString activeContent READ activeContent NOTIFY activeContentChanged)
    Q_PROPERTY(QString activeFeedTitle READ activeFeedTitle NOTIFY activeArticleChanged)
    Q_PROPERTY(QString activeAuthor READ activeAuthor NOTIFY activeArticleChanged)
    Q_PROPERTY(QDateTime activePublishedAt READ activePublishedAt NOTIFY activeArticleChanged)
    Q_PROPERTY(QString activeUrl READ activeUrl NOTIFY activeArticleChanged)
    Q_PROPERTY(bool activeIsUnread READ activeIsUnread NOTIFY activeUnreadChanged)
    Q_PROPERTY(bool activeIsStarred READ activeIsStarred NOTIFY activeStarredChanged)

public:
    enum Roles {
        IdRole = Qt::UserRole + 1,
        FeedIdRole,
        TitleRole,
        AuthorRole,
        ContentRole,
        UrlRole,
        PublishedAtRole,
        StatusRole,
        StarredRole,
        FeedTitleRole,
        FeedSiteUrlRole,
        FeedIconIdRole,
        FeedHasIconRole,
        FormattedDateRole,
        SearchSnippetRole
    };
    Q_ENUM(Roles)

    enum ViewportChannel {
        ListViewport = 0,
        FlowViewport = 1
    };
    Q_ENUM(ViewportChannel)

    explicit ArticleListModel(SyncEngine *syncEngine = nullptr,
                              DatabaseManager *db = &DatabaseManager::instance(),
                              QObject *parent = nullptr);

    Q_INVOKABLE int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;
    
    bool canFetchMore(const QModelIndex &parent) const override;
    void fetchMore(const QModelIndex &parent) override;

    qint64 currentFeedId() const { return m_currentFeedId; }
    void setCurrentFeedId(qint64 id);

    qint64 currentCategoryId() const { return m_currentCategoryId; }
    void setCurrentCategoryId(qint64 id);

    QString filterMode() const { return m_filterMode; }
    void setFilterMode(const QString &mode);

    QString sortOrder() const { return m_sortOrder; }
    void setSortOrder(const QString &order);

    QString searchQuery() const { return m_searchQuery; }
    void setSearchQuery(const QString &query);

    QString currentName() const;
    int totalCount() const { return (m_totalAvailableCount >= 0) ? m_totalAvailableCount : m_articles.count(); }
    bool continuousFlow() const;
    int autoFullContentRevision() const { return m_autoFullContentRevision; }

    bool hasActiveArticle() const { return m_hasActiveArticle; }
    qint64 activeArticleId() const { return m_hasActiveArticle ? m_activeArticle.id : -1; }
    qint64 activeFeedId() const { return m_hasActiveArticle ? m_activeArticle.feedId : -1; }
    QString activeTitle() const { return m_hasActiveArticle ? m_activeArticle.title : QString(); }
    QString activeContent() const { return (m_hasActiveArticle && m_activeContentLoaded) ? m_activeContent : QString(); }
    QString activeFeedTitle() const { return m_hasActiveArticle ? m_activeArticle.feedTitle : QString(); }
    QString activeAuthor() const { return m_hasActiveArticle ? m_activeArticle.author : QString(); }
    QDateTime activePublishedAt() const { return m_hasActiveArticle ? m_activeArticle.publishedAt : QDateTime(); }
    QString activeUrl() const { return m_hasActiveArticle ? m_activeArticle.url : QString(); }
    bool activeIsUnread() const { return m_hasActiveArticle && m_activeArticle.status == ArticleStatus::Unread; }
    bool activeIsStarred() const { return m_hasActiveArticle && m_activeArticle.starred; }

public slots:
    void refresh(bool forceReset = false);
    void onArticleContentUpdated(qint64 id);
    void onFeedIconUpdated(qint64 feedId);
    void markAsRead(int index, bool read);
    void markAsReadById(qint64 id, bool read);
    void markArticlesAsReadByIds(const QList<qint64>& ids, bool read = true);
    void markReadUpTo(int endIndex);
    Q_INVOKABLE void markViewportSeen(int channel, int firstRow, int lastRow);
    Q_INVOKABLE void markSeenReadUpTo(int channel, int endIndex);
    Q_INVOKABLE void clearViewportSeen(int channel);
    void markAllAsRead();
    Q_INVOKABLE void markOlderThanDays(int days);
    Q_INVOKABLE void markScopeOlderThanDays(qint64 feedId, qint64 categoryId, int days);
    Q_INVOKABLE void markAboveAsRead(int row);
    Q_INVOKABLE void markBelowAsRead(int row);
    Q_INVOKABLE void undoLastBulkMarkRead();
    void toggleStarred(int index);
    void toggleStarredById(qint64 id);
    Q_INVOKABLE void toggleContinuousFlow();
    Q_INVOKABLE bool isAutoFullContentFeed(qint64 feedId) const;
    Q_INVOKABLE void toggleAutoFullContentFeed(qint64 feedId);
    Q_INVOKABLE void openArticle(int row);
    Q_INVOKABLE void selectArticle(int row, bool loadContent = true);
    Q_INVOKABLE void selectArticleById(qint64 id, bool loadContent = true);
    Q_INVOKABLE void hydrateActiveContent();
    Q_INVOKABLE void clearActiveArticle();
    Q_INVOKABLE QVariantMap get(int row) const;
    Q_INVOKABLE QVariantMap getMetadata(int row) const;
    Q_INVOKABLE QVariantMap getById(qint64 id) const;
    Q_INVOKABLE qint64 idAt(int row) const;
    Q_INVOKABLE int indexOfId(qint64 id) const;
    Q_INVOKABLE bool lastResetWasScopeChange() const { return m_lastResetWasScopeChange; }

signals:
    void currentFeedIdChanged();
    void currentCategoryIdChanged();
    void filterChanged();
    void sortOrderChanged();
    void searchQueryChanged();
    void currentNameChanged();
    void countChanged();
    void continuousFlowChanged();
    void bulkMarkedRead(int count);
    void autoFullContentFeedsChanged();
    void activeArticleChanged();
    void activeContentChanged();
    void activeUnreadChanged();
    void activeStarredChanged();

private:
    void performRefresh(bool forceReset, bool isScopeChange);
    void applyBulkMarkRead(const QList<qint64>& unreadIds);
    QString resolveContent(const Article& article) const;
    void applyActiveArticle(const Article& article, bool loadContent);
    void syncActiveArticle();

    SyncEngine *m_syncEngine{nullptr};
    DatabaseManager *m_db{nullptr};
    QList<Article> m_articles;
    QSet<qint64> m_seenIds[2];
    mutable QCache<qint64, QString> m_contentCache{64};
    bool m_hasActiveArticle = false;
    bool m_activeContentLoaded = false;
    Article m_activeArticle;
    QString m_activeContent;
    qint64 m_currentFeedId = -1; // -1 for "All Articles"
    qint64 m_currentCategoryId = -1;
    QString m_filterMode = QStringLiteral("all"); // "all", "unread", or "starred"
    QString m_sortOrder = QStringLiteral("desc"); // "desc" (newest first) or "asc" (oldest first)
    QString m_searchQuery;
    QList<qint64> m_lastBulkMarkedIds;
    int m_autoFullContentRevision = 0;
    int m_totalAvailableCount = 0;
    bool m_lastResetWasScopeChange = true;
};
