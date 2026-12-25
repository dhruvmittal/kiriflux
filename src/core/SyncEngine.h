// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QHash>
#include <QList>
#include <QNetworkReply>
#include <QObject>
#include <QPair>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QUrl>
#include "MinifluxClient.h"

class SyncEngine : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool isSyncing READ isSyncing NOTIFY syncStatusChanged)
    Q_PROPERTY(QString lastSyncTimeText READ lastSyncTimeText NOTIFY syncFinished)

public:
    explicit SyncEngine(QObject *parent = nullptr);
    ~SyncEngine() override;

    static QList<QUrl> extractImageUrls(const QString& html, const QUrl& baseUrl);

    bool isSyncing() const;
    QString lastSyncTimeText() const;

    void setPageLimit(int limit);
    void setEscapeHatchThreshold(int threshold);
    void setPushChunkSize(int chunk);
    void setPushDebounceMs(int ms);

public slots:
    void startIntervalSync();
    void startStartupSync();
    Q_INVOKABLE void forceSync();
    Q_INVOKABLE void resetAndResync();
    Q_INVOKABLE void onSettingsSaved(const QString& prevUrl, const QString& prevKey);
    void schedulePush();
    void cancelSync();
    void shutdown();
    Q_INVOKABLE void fetchFullContent(qint64 entryId);
    Q_INVOKABLE void fetchFullContentIfAuto(qint64 entryId, qint64 feedId);

signals:
    void syncStarted();
    void syncFinished(bool success);
    void syncStatusChanged();
    void articlesUpdated(bool isManual);
    void articleContentUpdated(qint64 articleId);
    void articleStatusUpdated(qint64 entryId, const QString& status);
    void articleBookmarkToggled(qint64 entryId);
    void feedIconUpdated(qint64 feedId);
    void syncError(const QString& message);

private:
    struct StatusBatch {
        QString status;
        QList<PendingAction> actions;
    };

    void performSync();
    void cancelPush();

    void startPush(bool isSyncPhase, quint64 syncGen = 0);
    void processNextStatusChunk(quint64 pushGen, bool isSyncPhase, quint64 syncGen);
    void processNextStarredAction(quint64 pushGen, bool isSyncPhase, quint64 syncGen);
    void handlePushError(const ApiError& err, bool isSyncPhase, bool treat404AsTerminal, const std::function<void()>& onTerminal);
    void finishPushPass(bool isSyncPhase, quint64 syncGen);
    bool hasNewerPendingActions() const;

    void fetchCategoriesAndFeeds(quint64 syncGen, const QString& apiUrl, const QString& apiKey, std::function<void(const QList<Category>&, const QList<Feed>&)> onSuccess);
    void startPullPhase(quint64 syncGen);
    void startBootstrap(quint64 syncGen);
    void fetchBootstrapUnreadPage(quint64 syncGen, qint64 afterEntryId);
    void fetchBootstrapStarredPage(quint64 syncGen, qint64 afterEntryId);

    void startDelta(quint64 syncGen, qint64 cursor);
    void fetchDeltaPage(quint64 syncGen, qint64 cursor, qint64 afterEntryId, bool isPageOne);
    void handleDeltaPageResult(quint64 syncGen, qint64 cursor, const EntriesPage& page);

    void startPhase3Verify(quint64 syncGen);
    void repairNextFeed(quint64 syncGen, QList<qint64> feedsToRepair);
    void fetchFeedRepairPage(quint64 syncGen, qint64 feedId, qint64 afterEntryId, QSet<qint64> feedUnreadIds, QList<qint64> remainingFeeds);

    void completeSyncSuccess();
    void finishSyncError(const ApiError& error);
    void emitError(const QString& message);

    void prefetchImages(const QList<Article>& articles);
    void fetchMissingFeedIcons();
    void processIconQueue();

    MinifluxClient *m_client = nullptr;
    QTimer *m_syncTimer = nullptr;
    QTimer *m_pushDebounceTimer = nullptr;
    QTimer *m_errorThrottleTimer = nullptr;

    quint64 m_syncGen = 0;
    quint64 m_pushGen = 0;
    quint64 m_iconGen = 0;
    quint64 m_contentGen = 0;

    QList<QPointer<QNetworkReply>> m_syncReplies;
    QList<QPointer<QNetworkReply>> m_outboxReplies;
    QList<QPointer<QNetworkReply>> m_iconReplies;
    QList<QPointer<QNetworkReply>> m_contentReplies;
    QSet<qint64> m_inFlightContentIds;
    QSet<qint64> m_autoFetchAttemptedIds;

    int m_pageLimit = 200;
    int m_escapeHatchThreshold = 1000;
    int m_pushChunkSize = 500;
    int m_pushDebounceMs = 1000;

    bool m_isSyncing = false;
    bool m_isManualSync = false;
    bool m_isStartupSync = false;
    bool m_hasChanges = false;
    qint64 m_syncStartServerEpoch = 0;

    bool m_pushInFlight = false;
    bool m_pushOwnedBySync = false;
    bool m_syncWaitingForPush = false;
    bool m_pushDirtyWhileInFlight = false;
    QList<StatusBatch> m_statusBatches;
    QList<PendingAction> m_starredQueue;
    QHash<QPair<qint64, QString>, qint64> m_pushSnapshotRevisions;

    QSet<qint64> m_bootstrapUnreadIds;
    QSet<qint64> m_bootstrapStarredIds;
    qint64 m_deltaLastId = 0;

    QList<qint64> m_pendingIconFeedIds;
    QSet<qint64> m_inFlightIconFeedIds;
    QSet<qint64> m_failedIconFeedIds;
    QString m_lastErrorMessage;
};
