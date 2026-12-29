// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QHash>
#include <QList>
#include <QNetworkReply>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QUrl>
#include <functional>
#include "DatabaseManager.h"
#include "MinifluxClient.h"

class CredentialStore;
class OutboxPusher;

class SyncEngine : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool isSyncing READ isSyncing NOTIFY syncStatusChanged)
    Q_PROPERTY(QString lastSyncTimeText READ lastSyncTimeText NOTIFY syncFinished)

public:
    enum class SyncState {
        Idle,
        WaitingForPush,
        PushingOutbox,
        PullingMetadata,
        Bootstrapping,
        PullingDelta,
        VerifyingCounters
    };

    explicit SyncEngine(DatabaseManager *db = &DatabaseManager::instance(), QObject *parent = nullptr);
    SyncEngine(DatabaseManager *db, CredentialStore *credentials, QObject *parent = nullptr);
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
    Q_INVOKABLE void saveToIntegration(qint64 entryId);

signals:
    void syncStarted();
    void syncFinished(bool success);
    void syncStatusChanged();
    void articlesUpdated(bool isManual);
    void articleContentUpdated(qint64 articleId);
    void articleStatusUpdated(qint64 entryId, const QString& status);
    void articleBookmarkToggled(qint64 entryId);
    void articleSavedToIntegration(qint64 entryId, bool success, const QString& message);
    void feedIconUpdated(qint64 feedId);
    void syncError(const QString& message);

private:
    QString currentApiKey() const;
    void setState(SyncState newState);
    void performSync();
    void cancelPush();

    void handlePushCompleted(bool isSyncPhase, quint64 syncGen, bool hadChanges);
    void handlePushError(const ApiError& error, bool isSyncPhase, quint64 syncGen);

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

    DatabaseManager *m_db = nullptr;
    CredentialStore *m_credentials = nullptr;
    MinifluxClient *m_client = nullptr;
    OutboxPusher *m_outboxPusher = nullptr;
    QTimer *m_syncTimer = nullptr;
    QTimer *m_errorThrottleTimer = nullptr;

    quint64 m_syncGen = 0;
    quint64 m_iconGen = 0;
    quint64 m_contentGen = 0;

    QList<QPointer<QNetworkReply>> m_syncReplies;
    QList<QPointer<QNetworkReply>> m_iconReplies;
    QList<QPointer<QNetworkReply>> m_contentReplies;
    QSet<qint64> m_inFlightContentIds;
    QSet<qint64> m_autoFetchAttemptedIds;
    QSet<qint64> m_inFlightSaveIds;

    int m_pageLimit = 200;
    int m_escapeHatchThreshold = 1000;

    SyncState m_state = SyncState::Idle;
    bool m_isManualSync = false;
    bool m_isStartupSync = false;
    bool m_hasChanges = false;
    qint64 m_syncStartServerEpoch = 0;

    QSet<qint64> m_bootstrapUnreadIds;
    QSet<qint64> m_bootstrapStarredIds;
    qint64 m_deltaLastId = 0;

    QList<qint64> m_pendingIconFeedIds;
    QSet<qint64> m_inFlightIconFeedIds;
    QSet<qint64> m_failedIconFeedIds;
    QString m_lastErrorMessage;
};
