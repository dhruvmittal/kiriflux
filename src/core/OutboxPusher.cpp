// SPDX-License-Identifier: GPL-3.0-or-later
#include "OutboxPusher.h"
#include "CredentialStore.h"
#include "DatabaseManager.h"
#include "KirifluxLogging.h"
#include "kiriflux.h"
#include <QUrl>
#include <algorithm>
#include <utility>

namespace {

QString normalizeApiUrl(const QString& url)
{
    QString base = url.trimmed();
    while (base.endsWith(QLatin1Char('/'))) {
        base.chop(1);
    }
    const QUrl parsed(base);
    if (parsed.isValid() && !parsed.scheme().isEmpty() && !parsed.host().isEmpty()) {
        QUrl norm = parsed;
        norm.setScheme(parsed.scheme().toLower());
        norm.setHost(parsed.host().toLower());
        QString out = norm.toString(QUrl::StripTrailingSlash);
        while (out.endsWith(QLatin1Char('/'))) {
            out.chop(1);
        }
        return out;
    }
    return base;
}

void trackReply(QList<QPointer<QNetworkReply>>& list, const QPointer<QNetworkReply>& reply)
{
    if (!reply) {
        return;
    }
    list.erase(std::remove_if(list.begin(), list.end(), [](const QPointer<QNetworkReply>& r) {
        return r.isNull() || r->isFinished();
    }), list.end());
    list.append(reply);
}

void abortReplies(QList<QPointer<QNetworkReply>>& list)
{
    const auto replies = std::move(list);
    list.clear();
    for (const QPointer<QNetworkReply>& reply : replies) {
        if (reply && !reply->isFinished()) {
            reply->abort();
        }
    }
}

} // namespace

OutboxPusher::OutboxPusher(MinifluxClient *client, DatabaseManager *db, CredentialStore *credentials, QObject *parent)
    : QObject(parent)
    , m_client(client)
    , m_db(db ? db : &DatabaseManager::instance())
    , m_credentials(credentials)
    , m_pushDebounceTimer(new QTimer(this))
{
    m_pushDebounceTimer->setInterval(m_pushDebounceMs);
    m_pushDebounceTimer->setSingleShot(true);
    connect(m_pushDebounceTimer, &QTimer::timeout, this, [this]() {
        if (m_inFlight) {
            m_dirtyWhileInFlight = true;
            return;
        }
        if (m_standaloneBlocked) {
            return;
        }
        startPush(/*isSyncPhase=*/false);
    });
}

OutboxPusher::~OutboxPusher()
{
    cancelPush();
}

QString OutboxPusher::currentApiKey() const
{
    return m_credentials ? m_credentials->apiKey() : Settings::self()->apiKey();
}

bool OutboxPusher::isInFlight() const
{
    return m_inFlight;
}

bool OutboxPusher::isOwnedBySync() const
{
    return m_ownedBySync;
}

void OutboxPusher::setPushChunkSize(int chunk)
{
    m_pushChunkSize = qMax(1, chunk);
}

void OutboxPusher::setPushDebounceMs(int ms)
{
    m_pushDebounceMs = qMax(0, ms);
    m_pushDebounceTimer->setInterval(m_pushDebounceMs);
}

void OutboxPusher::setStandaloneBlocked(bool blocked)
{
    m_standaloneBlocked = blocked;
}

void OutboxPusher::schedulePush()
{
    if (m_inFlight) {
        m_dirtyWhileInFlight = true;
        return;
    }
    m_pushDebounceTimer->start(m_pushDebounceMs);
}

void OutboxPusher::stopDebounce()
{
    m_pushDebounceTimer->stop();
}

void OutboxPusher::resetInFlightState()
{
    ++m_pushGen;
    m_inFlight = false;
    m_ownedBySync = false;
    m_dirtyWhileInFlight = false;
    m_passHadChanges = false;
    m_statusBatches.clear();
    m_starredQueue.clear();
    m_pushSnapshotRevisions.clear();
}

void OutboxPusher::cancelPush()
{
    m_pushDebounceTimer->stop();
    resetInFlightState();
    abortReplies(m_outboxReplies);
}

void OutboxPusher::cancelSyncOwnedPush()
{
    if (!m_ownedBySync) {
        return;
    }
    resetInFlightState();
    abortReplies(m_outboxReplies);
}

void OutboxPusher::startPush(bool isSyncPhase, quint64 syncGen)
{
    const QString apiUrl = Settings::self()->apiUrl();
    const QString apiKey = currentApiKey();
    if (apiUrl.isEmpty() || apiKey.isEmpty()) {
        if (isSyncPhase) {
            emit pushCompleted(true, syncGen, false);
        }
        return;
    }

    if (!isSyncPhase) {
        const QString savedAccountUrl = m_db->getSyncState(QStringLiteral("account_url"));
        const QString currentNormalizedUrl = normalizeApiUrl(apiUrl);
        if (!savedAccountUrl.isEmpty() && savedAccountUrl != currentNormalizedUrl) {
            qCWarning(KIRIFLUX_SYNC) << "Skipping standalone push because account URL changed.";
            return;
        }
    }

    const QList<PendingAction> actions = m_db->getPendingActions();
    if (actions.isEmpty()) {
        if (isSyncPhase) {
            emit pushCompleted(true, syncGen, false);
        }
        return;
    }

    m_pushDebounceTimer->stop();
    m_inFlight = true;
    m_ownedBySync = isSyncPhase;
    m_dirtyWhileInFlight = false;
    m_passHadChanges = false;
    const quint64 pushGen = ++m_pushGen;

    m_statusBatches.clear();
    m_starredQueue.clear();
    m_pushSnapshotRevisions.clear();

    QList<PendingAction> readActions;
    QList<PendingAction> unreadActions;

    for (const auto& action : actions) {
        m_pushSnapshotRevisions.insert(qMakePair(action.entryId, action.field), action.revision);
        if (action.field == QLatin1String("status")) {
            if (action.desiredValue == QLatin1String("read")) {
                readActions.append(action);
            } else if (action.desiredValue == QLatin1String("unread")) {
                unreadActions.append(action);
            }
        } else if (action.field == QLatin1String("starred")) {
            m_starredQueue.append(action);
        }
    }

    auto chunkAndEnqueue = [this](const QString& status, const QList<PendingAction>& list) {
        for (int i = 0; i < list.size(); i += m_pushChunkSize) {
            const int count = qMin(m_pushChunkSize, static_cast<int>(list.size()) - i);
            StatusBatch batch;
            batch.status = status;
            batch.actions = list.mid(i, count);
            m_statusBatches.append(batch);
        }
    };

    chunkAndEnqueue(QStringLiteral("read"), readActions);
    chunkAndEnqueue(QStringLiteral("unread"), unreadActions);

    processNextStatusChunk(pushGen, isSyncPhase, syncGen);
}

void OutboxPusher::processNextStatusChunk(quint64 pushGen, bool isSyncPhase, quint64 syncGen)
{
    if (pushGen != m_pushGen) {
        return;
    }

    if (m_statusBatches.isEmpty()) {
        processNextStarredAction(pushGen, isSyncPhase, syncGen);
        return;
    }

    const StatusBatch batch = m_statusBatches.takeFirst();
    QList<qint64> entryIds;
    entryIds.reserve(batch.actions.size());
    for (const auto& action : batch.actions) {
        entryIds.append(action.entryId);
    }

    const QString apiUrl = Settings::self()->apiUrl();
    const QString apiKey = currentApiKey();
    const QPointer<QNetworkReply> reply = m_client->updateArticlesStatus(
        apiUrl, apiKey, entryIds, batch.status, this,
        [this, pushGen, isSyncPhase, syncGen, batch](const std::optional<ApiError>& err) {
            if (pushGen != m_pushGen) {
                return;
            }

            if (err) {
                handlePushError(*err, isSyncPhase, syncGen, /*treat404AsTerminal=*/false,
                                [this, pushGen, isSyncPhase, syncGen, batch]() {
                                    m_db->deletePendingActions(batch.actions);
                                    processNextStatusChunk(pushGen, isSyncPhase, syncGen);
                                });
                return;
            }

            m_db->deletePendingActions(batch.actions);
            m_passHadChanges = true;
            for (const auto& action : batch.actions) {
                emit articleStatusUpdated(action.entryId, action.desiredValue);
            }
            processNextStatusChunk(pushGen, isSyncPhase, syncGen);
        });

    trackReply(m_outboxReplies, reply);
}

void OutboxPusher::processNextStarredAction(quint64 pushGen, bool isSyncPhase, quint64 syncGen)
{
    if (pushGen != m_pushGen) {
        return;
    }

    if (m_starredQueue.isEmpty()) {
        finishPushPass(isSyncPhase, syncGen);
        return;
    }

    const PendingAction action = m_starredQueue.takeFirst();
    const QString apiUrl = Settings::self()->apiUrl();
    const QString apiKey = currentApiKey();

    const QPointer<QNetworkReply> fetchReply = m_client->fetchEntry(
        apiUrl, apiKey, action.entryId, this,
        [this, pushGen, isSyncPhase, syncGen, action, apiUrl, apiKey](const Article& entry, const std::optional<ApiError>& err) {
            if (pushGen != m_pushGen) {
                return;
            }

            if (err) {
                handlePushError(*err, isSyncPhase, syncGen, /*treat404AsTerminal=*/true,
                                [this, pushGen, isSyncPhase, syncGen, action]() {
                                    m_db->deletePendingAction(action.entryId, action.field, action.revision);
                                    processNextStarredAction(pushGen, isSyncPhase, syncGen);
                                });
                return;
            }

            const bool desiredStarred = (action.desiredValue == QLatin1String("1"));
            if (entry.starred == desiredStarred) {
                m_db->deletePendingAction(action.entryId, action.field, action.revision);
                processNextStarredAction(pushGen, isSyncPhase, syncGen);
                return;
            }

            const QPointer<QNetworkReply> toggleReply = m_client->toggleArticleBookmark(
                apiUrl, apiKey, action.entryId, this,
                [this, pushGen, isSyncPhase, syncGen, action](const std::optional<ApiError>& toggleErr) {
                    if (pushGen != m_pushGen) {
                        return;
                    }

                    if (toggleErr) {
                        handlePushError(*toggleErr, isSyncPhase, syncGen, /*treat404AsTerminal=*/false,
                                        [this, pushGen, isSyncPhase, syncGen, action]() {
                                            m_db->deletePendingAction(action.entryId, action.field, action.revision);
                                            processNextStarredAction(pushGen, isSyncPhase, syncGen);
                                        });
                        return;
                    }

                    m_db->deletePendingAction(action.entryId, action.field, action.revision);
                    m_passHadChanges = true;
                    if (!isSyncPhase) {
                        emit articleBookmarkToggled(action.entryId);
                    }
                    processNextStarredAction(pushGen, isSyncPhase, syncGen);
                });

            trackReply(m_outboxReplies, toggleReply);
        });

    trackReply(m_outboxReplies, fetchReply);
}

bool OutboxPusher::hasNewerPendingActions() const
{
    if (m_dirtyWhileInFlight) {
        return true;
    }
    const QList<PendingAction> currentActions = m_db->getPendingActions();
    for (const auto& action : currentActions) {
        const auto key = qMakePair(action.entryId, action.field);
        if (!m_pushSnapshotRevisions.contains(key) || action.revision > m_pushSnapshotRevisions.value(key)) {
            return true;
        }
    }
    return false;
}

void OutboxPusher::finishPushPass(bool isSyncPhase, quint64 syncGen)
{
    const bool newerArrived = hasNewerPendingActions();
    const bool hadChanges = m_passHadChanges;
    m_inFlight = false;
    m_ownedBySync = false;
    m_dirtyWhileInFlight = false;
    m_passHadChanges = false;

    if (isSyncPhase) {
        if (newerArrived && !m_db->getPendingActions().isEmpty()) {
            startPush(/*isSyncPhase=*/true, syncGen);
            return;
        }
        emit pushCompleted(true, syncGen, hadChanges);
        return;
    }

    emit pushCompleted(false, syncGen, hadChanges);

    if (!m_inFlight && !m_standaloneBlocked && newerArrived) {
        m_pushDebounceTimer->start(m_pushDebounceMs);
    }
}

void OutboxPusher::handlePushError(const ApiError& err,
                                   bool isSyncPhase,
                                   quint64 syncGen,
                                   bool treat404AsTerminal,
                                   const std::function<void()>& onTerminal)
{
    if ((treat404AsTerminal && err.httpStatus == 404) || err.isTerminal) {
        onTerminal();
        return;
    }

    m_inFlight = false;
    m_ownedBySync = false;
    m_dirtyWhileInFlight = false;
    m_passHadChanges = false;
    emit pushError(err, isSyncPhase, syncGen);
}
