// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QHash>
#include <QList>
#include <QNetworkReply>
#include <QObject>
#include <QPair>
#include <QPointer>
#include <QTimer>
#include <functional>
#include "DatabaseManager.h"
#include "MinifluxClient.h"

class CredentialStore;

class OutboxPusher : public QObject
{
    Q_OBJECT

public:
    explicit OutboxPusher(MinifluxClient *client,
                          DatabaseManager *db = &DatabaseManager::instance(),
                          CredentialStore *credentials = nullptr,
                          QObject *parent = nullptr);
    ~OutboxPusher() override;

    void schedulePush();
    void stopDebounce();
    void startPush(bool isSyncPhase, quint64 syncGen = 0);
    void cancelPush();
    void cancelSyncOwnedPush();

    bool isInFlight() const;
    bool isOwnedBySync() const;

    void setPushChunkSize(int chunk);
    void setPushDebounceMs(int ms);
    void setStandaloneBlocked(bool blocked);

signals:
    void articleStatusUpdated(qint64 entryId, const QString& status);
    void articleBookmarkToggled(qint64 entryId);
    void pushCompleted(bool isSyncPhase, quint64 syncGen, bool hadChanges);
    void pushError(const ApiError& error, bool isSyncPhase, quint64 syncGen);

private:
    struct StatusBatch {
        QString status;
        QList<PendingAction> actions;
    };

    void processNextStatusChunk(quint64 pushGen, bool isSyncPhase, quint64 syncGen);
    void processNextStarredAction(quint64 pushGen, bool isSyncPhase, quint64 syncGen);
    void handlePushError(const ApiError& err,
                         bool isSyncPhase,
                         quint64 syncGen,
                         bool treat404AsTerminal,
                         const std::function<void()>& onTerminal);
    void finishPushPass(bool isSyncPhase, quint64 syncGen);
    bool hasNewerPendingActions() const;
    QString currentApiKey() const;
    void resetInFlightState();

    MinifluxClient *m_client = nullptr;
    DatabaseManager *m_db = nullptr;
    CredentialStore *m_credentials = nullptr;
    QTimer *m_pushDebounceTimer = nullptr;

    quint64 m_pushGen = 0;
    QList<QPointer<QNetworkReply>> m_outboxReplies;

    int m_pushChunkSize = 500;
    int m_pushDebounceMs = 1000;

    bool m_standaloneBlocked = false;
    bool m_inFlight = false;
    bool m_ownedBySync = false;
    bool m_dirtyWhileInFlight = false;
    bool m_passHadChanges = false;

    QList<StatusBatch> m_statusBatches;
    QList<PendingAction> m_starredQueue;
    QHash<QPair<qint64, QString>, qint64> m_pushSnapshotRevisions;
};
