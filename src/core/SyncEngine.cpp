// SPDX-License-Identifier: GPL-3.0-or-later
#include "SyncEngine.h"
#include "DatabaseManager.h"
#include "KirifluxLogging.h"
#include "NetworkManager.h"
#include "kiriflux.h"
#include <QDateTime>
#include <QLocale>
#include <QNetworkInformation>
#include <QRegularExpression>
#include <QUrlQuery>
#include <algorithm>
#include <memory>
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

bool hasMeaningfulHtmlContent(const QString& html)
{
    if (html.trimmed().isEmpty()) {
        return false;
    }
    static const QRegularExpression mediaRe(
        QStringLiteral("<(?:img|video|iframe)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    if (mediaRe.match(html).hasMatch()) {
        return true;
    }
    static const QRegularExpression scriptStyleRe(
        QStringLiteral("<(script|style)[^>]*>.*?</\\1>"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression tagRe(QStringLiteral("<[^>]*>"));
    static const QRegularExpression nbspRe(
        QStringLiteral("&nbsp;|&#160;|&#xA0;"),
        QRegularExpression::CaseInsensitiveOption);
    QString text = html;
    text.remove(scriptStyleRe);
    text.remove(tagRe);
    text.replace(nbspRe, QStringLiteral(" "));
    return !text.trimmed().isEmpty();
}

} // namespace

SyncEngine::SyncEngine(QObject *parent)
    : QObject(parent)
    , m_client(new MinifluxClient(this))
    , m_syncTimer(new QTimer(this))
    , m_pushDebounceTimer(new QTimer(this))
    , m_errorThrottleTimer(new QTimer(this))
{
    m_pushDebounceTimer->setInterval(m_pushDebounceMs);
    m_pushDebounceTimer->setSingleShot(true);
    connect(m_pushDebounceTimer, &QTimer::timeout, this, [this]() {
        if (m_pushInFlight) {
            m_pushDirtyWhileInFlight = true;
            return;
        }
        if (m_isSyncing) {
            return;
        }
        startPush(/*isSyncPhase=*/false);
    });

    m_errorThrottleTimer->setSingleShot(true);
    m_errorThrottleTimer->setInterval(5000);

    QNetworkInformation::loadDefaultBackend();
    m_syncTimer->setTimerType(Qt::VeryCoarseTimer);
    connect(m_syncTimer, &QTimer::timeout, this, [this]() {
        if (m_isSyncing) {
            return;
        }
        if (auto *ni = QNetworkInformation::instance()) {
            const auto reach = ni->reachability();
            if (reach != QNetworkInformation::Reachability::Online
                && reach != QNetworkInformation::Reachability::Unknown) {
                qCDebug(KIRIFLUX_SYNC) << "Skipping interval sync while offline.";
                return;
            }
        }
        m_isManualSync = false;
        m_isStartupSync = false;
        performSync();
    });

    connect(Settings::self(), &Settings::SyncIntervalChanged, this, [this]() {
        if (m_syncTimer->isActive()) {
            startIntervalSync();
        }
    });
}

SyncEngine::~SyncEngine()
{
    shutdown();
}

bool SyncEngine::isSyncing() const
{
    return m_isSyncing;
}

void SyncEngine::setPageLimit(int limit)
{
    m_pageLimit = qMax(1, limit);
}

void SyncEngine::setEscapeHatchThreshold(int threshold)
{
    m_escapeHatchThreshold = qMax(0, threshold);
}

void SyncEngine::setPushChunkSize(int chunk)
{
    m_pushChunkSize = qMax(1, chunk);
}

void SyncEngine::setPushDebounceMs(int ms)
{
    m_pushDebounceMs = qMax(0, ms);
    m_pushDebounceTimer->setInterval(m_pushDebounceMs);
}

QList<QUrl> SyncEngine::extractImageUrls(const QString& html, const QUrl& baseUrl)
{
    static const QRegularExpression imgRegex(
        QStringLiteral("<img\\b[^>]*?\\ssrc=[\"']([^\"']+)[\"']"),
        QRegularExpression::CaseInsensitiveOption);

    QList<QUrl> urls;
    QSet<QUrl> seen;
    auto it = imgRegex.globalMatch(html);
    while (it.hasNext()) {
        QString raw = it.next().captured(1).trimmed();
        if (raw.isEmpty()) {
            continue;
        }
        raw.replace(QLatin1String("&amp;"), QLatin1String("&"), Qt::CaseInsensitive);

        const QUrl rawUrl(raw);
        const QUrl resolved = baseUrl.isValid() ? baseUrl.resolved(rawUrl) : rawUrl;
        const bool validScheme = (resolved.scheme() == QLatin1String("http") || resolved.scheme() == QLatin1String("https"));
        if (resolved.isValid() && validScheme && !resolved.host().isEmpty() && !seen.contains(resolved)) {
            seen.insert(resolved);
            urls.append(resolved);
        }
    }
    return urls;
}

QString SyncEngine::lastSyncTimeText() const
{
    const QString iso = DatabaseManager::instance().getSyncState(QStringLiteral("last_sync_time"));
    if (iso.isEmpty()) {
        return tr("Never");
    }
    const QDateTime dt = QDateTime::fromString(iso, Qt::ISODate);
    if (!dt.isValid()) {
        return tr("Never");
    }
    return QLocale::system().toString(dt.toLocalTime(), QLocale::ShortFormat);
}

void SyncEngine::startIntervalSync()
{
    m_syncTimer->start(Settings::self()->syncInterval() * 60 * 1000);
}

void SyncEngine::startStartupSync()
{
    if (m_isSyncing) {
        return;
    }
    m_isManualSync = false;
    m_isStartupSync = true;
    performSync();
}

void SyncEngine::forceSync()
{
    if (m_isSyncing) {
        return;
    }
    m_failedIconFeedIds.clear();
    m_isManualSync = true;
    m_isStartupSync = false;
    performSync();
}

void SyncEngine::schedulePush()
{
    if (m_pushInFlight) {
        m_pushDirtyWhileInFlight = true;
        return;
    }
    m_pushDebounceTimer->start(m_pushDebounceMs);
}

void SyncEngine::cancelPush()
{
    m_pushDebounceTimer->stop();
    ++m_pushGen;
    m_pushInFlight = false;
    m_pushOwnedBySync = false;
    m_pushDirtyWhileInFlight = false;
    m_statusBatches.clear();
    m_starredQueue.clear();
    m_pushSnapshotRevisions.clear();
    abortReplies(m_outboxReplies);
}

void SyncEngine::cancelSync()
{
    ++m_syncGen;
    m_syncWaitingForPush = false;
    if (m_pushOwnedBySync) {
        ++m_pushGen;
        m_pushInFlight = false;
        m_pushOwnedBySync = false;
        m_pushDirtyWhileInFlight = false;
        m_statusBatches.clear();
        m_starredQueue.clear();
        m_pushSnapshotRevisions.clear();
    }

    abortReplies(m_syncReplies);

    const bool wasSyncing = m_isSyncing;
    m_isSyncing = false;
    m_isManualSync = false;
    m_isStartupSync = false;
    m_hasChanges = false;
    m_syncStartServerEpoch = 0;
    m_bootstrapUnreadIds.clear();
    m_bootstrapStarredIds.clear();
    m_deltaLastId = 0;

    if (wasSyncing) {
        emit syncStatusChanged();
    }
}

void SyncEngine::shutdown()
{
    m_syncTimer->stop();
    m_pushDebounceTimer->stop();
    m_errorThrottleTimer->stop();

    cancelSync();
    cancelPush();

    ++m_iconGen;
    m_pendingIconFeedIds.clear();
    m_inFlightIconFeedIds.clear();
    abortReplies(m_iconReplies);

    ++m_contentGen;
    m_inFlightContentIds.clear();
    abortReplies(m_contentReplies);
}

void SyncEngine::onSettingsSaved(const QString& prevUrl, const QString& prevKey)
{
    const QString oldUrl = normalizeApiUrl(prevUrl);
    const QString newUrl = normalizeApiUrl(Settings::self()->apiUrl());
    const QString oldKey = prevKey.trimmed();
    const QString newKey = Settings::self()->apiKey().trimmed();

    const bool urlChanged = (oldUrl != newUrl);
    const bool keyChanged = (oldKey != newKey);

    if (!urlChanged && !keyChanged) {
        return;
    }

    cancelSync();
    if (urlChanged) {
        cancelPush();
        DatabaseManager::instance().clearAllData();
    }

    if (!newUrl.isEmpty() && !newKey.isEmpty()) {
        forceSync();
    }
}

void SyncEngine::resetAndResync()
{
    cancelSync();
    cancelPush();
    ++m_contentGen;
    m_inFlightContentIds.clear();
    m_autoFetchAttemptedIds.clear();
    m_failedIconFeedIds.clear();
    abortReplies(m_contentReplies);

    const QString apiUrl = Settings::self()->apiUrl();
    const QString apiKey = Settings::self()->apiKey();
    if (apiUrl.isEmpty() || apiKey.isEmpty()) {
        qCWarning(KIRIFLUX_SYNC) << "Miniflux API URL or Key not set, skipping resetAndResync.";
        return;
    }

    m_isSyncing = true;
    m_isManualSync = true;
    m_isStartupSync = false;
    m_hasChanges = false;
    m_syncStartServerEpoch = 0;
    const quint64 syncGen = ++m_syncGen;

    emit syncStatusChanged();
    emit syncStarted();

    fetchCategoriesAndFeeds(
        syncGen, apiUrl, apiKey,
        [this, syncGen](const QList<Category>& categories, const QList<Feed>& feeds) {
            // Auth succeeded; now safely wipe local cache and bootstrap fresh.
            DatabaseManager::instance().clearAllData();
            DatabaseManager::instance().saveCategories(categories, true);
            DatabaseManager::instance().saveFeeds(feeds, true);
            m_hasChanges = true;
            startBootstrap(syncGen);
        });
}

void SyncEngine::performSync()
{
    if (m_isSyncing) {
        return;
    }

    const QString apiUrl = Settings::self()->apiUrl();
    const QString apiKey = Settings::self()->apiKey();
    if (apiUrl.isEmpty() || apiKey.isEmpty()) {
        qCWarning(KIRIFLUX_SYNC) << "Miniflux API URL or Key not set, skipping sync.";
        m_isManualSync = false;
        m_isStartupSync = false;
        return;
    }

    const QString savedAccountUrl = DatabaseManager::instance().getSyncState(QStringLiteral("account_url"));
    const QString currentNormalizedUrl = normalizeApiUrl(apiUrl);
    if (!savedAccountUrl.isEmpty() && savedAccountUrl != currentNormalizedUrl) {
        qCInfo(KIRIFLUX_SYNC) << "Account URL changed from" << savedAccountUrl << "to" << currentNormalizedUrl << "; resetting local cache.";
        cancelPush();
        DatabaseManager::instance().clearAllData();
    }

    m_pushDebounceTimer->stop();
    m_isSyncing = true;
    m_hasChanges = false;
    m_syncStartServerEpoch = 0;
    const quint64 syncGen = ++m_syncGen;

    emit syncStatusChanged();
    emit syncStarted();

    if (m_pushInFlight) {
        m_syncWaitingForPush = true;
        return;
    }

    if (!DatabaseManager::instance().getPendingActions().isEmpty()) {
        startPush(/*isSyncPhase=*/true, syncGen);
    } else {
        startPullPhase(syncGen);
    }
}

void SyncEngine::startPush(bool isSyncPhase, quint64 syncGen)
{
    const QString apiUrl = Settings::self()->apiUrl();
    const QString apiKey = Settings::self()->apiKey();
    if (apiUrl.isEmpty() || apiKey.isEmpty()) {
        if (isSyncPhase && syncGen == m_syncGen) {
            startPullPhase(syncGen);
        }
        return;
    }

    if (!isSyncPhase) {
        const QString savedAccountUrl = DatabaseManager::instance().getSyncState(QStringLiteral("account_url"));
        const QString currentNormalizedUrl = normalizeApiUrl(apiUrl);
        if (!savedAccountUrl.isEmpty() && savedAccountUrl != currentNormalizedUrl) {
            qCWarning(KIRIFLUX_SYNC) << "Skipping standalone push because account URL changed.";
            return;
        }
    }

    const QList<PendingAction> actions = DatabaseManager::instance().getPendingActions();
    if (actions.isEmpty()) {
        if (isSyncPhase && syncGen == m_syncGen) {
            startPullPhase(syncGen);
        }
        return;
    }

    m_pushDebounceTimer->stop();
    m_pushInFlight = true;
    m_pushOwnedBySync = isSyncPhase;
    m_pushDirtyWhileInFlight = false;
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

void SyncEngine::processNextStatusChunk(quint64 pushGen, bool isSyncPhase, quint64 syncGen)
{
    if (pushGen != m_pushGen || (isSyncPhase && syncGen != m_syncGen)) {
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
    const QString apiKey = Settings::self()->apiKey();
    const QPointer<QNetworkReply> reply = m_client->updateArticlesStatus(
        apiUrl, apiKey, entryIds, batch.status, this,
        [this, pushGen, isSyncPhase, syncGen, batch](const std::optional<ApiError>& err) {
            if (pushGen != m_pushGen || (isSyncPhase && syncGen != m_syncGen)) {
                return;
            }

            if (err) {
                handlePushError(*err, isSyncPhase, /*treat404AsTerminal=*/false, [this, pushGen, isSyncPhase, syncGen, batch]() {
                    DatabaseManager::instance().deletePendingActions(batch.actions);
                    processNextStatusChunk(pushGen, isSyncPhase, syncGen);
                });
                return;
            }

            DatabaseManager::instance().deletePendingActions(batch.actions);
            for (const auto& action : batch.actions) {
                emit articleStatusUpdated(action.entryId, action.desiredValue);
            }
            processNextStatusChunk(pushGen, isSyncPhase, syncGen);
        });

    trackReply(m_outboxReplies, reply);
    if (isSyncPhase) {
        trackReply(m_syncReplies, reply);
    }
}

void SyncEngine::processNextStarredAction(quint64 pushGen, bool isSyncPhase, quint64 syncGen)
{
    if (pushGen != m_pushGen || (isSyncPhase && syncGen != m_syncGen)) {
        return;
    }

    if (m_starredQueue.isEmpty()) {
        finishPushPass(isSyncPhase, syncGen);
        return;
    }

    const PendingAction action = m_starredQueue.takeFirst();
    const QString apiUrl = Settings::self()->apiUrl();
    const QString apiKey = Settings::self()->apiKey();

    const QPointer<QNetworkReply> fetchReply = m_client->fetchEntry(
        apiUrl, apiKey, action.entryId, this,
        [this, pushGen, isSyncPhase, syncGen, action, apiUrl, apiKey](const Article& entry, const std::optional<ApiError>& err) {
            if (pushGen != m_pushGen || (isSyncPhase && syncGen != m_syncGen)) {
                return;
            }

            if (err) {
                handlePushError(*err, isSyncPhase, /*treat404AsTerminal=*/true, [this, pushGen, isSyncPhase, syncGen, action]() {
                    DatabaseManager::instance().deletePendingAction(action.entryId, action.field, action.revision);
                    processNextStarredAction(pushGen, isSyncPhase, syncGen);
                });
                return;
            }

            const bool desiredStarred = (action.desiredValue == QLatin1String("1"));
            if (entry.starred == desiredStarred) {
                DatabaseManager::instance().deletePendingAction(action.entryId, action.field, action.revision);
                processNextStarredAction(pushGen, isSyncPhase, syncGen);
                return;
            }

            const QPointer<QNetworkReply> toggleReply = m_client->toggleArticleBookmark(
                apiUrl, apiKey, action.entryId, this,
                [this, pushGen, isSyncPhase, syncGen, action](const std::optional<ApiError>& toggleErr) {
                    if (pushGen != m_pushGen || (isSyncPhase && syncGen != m_syncGen)) {
                        return;
                    }

                    if (toggleErr) {
                        handlePushError(*toggleErr, isSyncPhase, /*treat404AsTerminal=*/false, [this, pushGen, isSyncPhase, syncGen, action]() {
                            DatabaseManager::instance().deletePendingAction(action.entryId, action.field, action.revision);
                            processNextStarredAction(pushGen, isSyncPhase, syncGen);
                        });
                        return;
                    }

                    DatabaseManager::instance().deletePendingAction(action.entryId, action.field, action.revision);
                    if (!isSyncPhase) {
                        emit articleBookmarkToggled(action.entryId);
                    }
                    processNextStarredAction(pushGen, isSyncPhase, syncGen);
                });

            trackReply(m_outboxReplies, toggleReply);
            if (isSyncPhase) {
                trackReply(m_syncReplies, toggleReply);
            }
        });

    trackReply(m_outboxReplies, fetchReply);
    if (isSyncPhase) {
        trackReply(m_syncReplies, fetchReply);
    }
}

bool SyncEngine::hasNewerPendingActions() const
{
    if (m_pushDirtyWhileInFlight) {
        return true;
    }
    const QList<PendingAction> currentActions = DatabaseManager::instance().getPendingActions();
    for (const auto& action : currentActions) {
        const auto key = qMakePair(action.entryId, action.field);
        if (!m_pushSnapshotRevisions.contains(key) || action.revision > m_pushSnapshotRevisions.value(key)) {
            return true;
        }
    }
    return false;
}

void SyncEngine::finishPushPass(bool isSyncPhase, quint64 syncGen)
{
    const bool newerArrived = hasNewerPendingActions();
    m_pushInFlight = false;
    m_pushOwnedBySync = false;
    m_pushDirtyWhileInFlight = false;

    if (isSyncPhase) {
        if (syncGen != m_syncGen) {
            return;
        }
        if (newerArrived && !DatabaseManager::instance().getPendingActions().isEmpty()) {
            startPush(/*isSyncPhase=*/true, syncGen);
            return;
        }
        startPullPhase(syncGen);
        return;
    }

    if (m_syncWaitingForPush) {
        m_syncWaitingForPush = false;
        if (m_isSyncing) {
            if (newerArrived && !DatabaseManager::instance().getPendingActions().isEmpty()) {
                startPush(/*isSyncPhase=*/true, m_syncGen);
            } else {
                startPullPhase(m_syncGen);
            }
        }
        return;
    }

    if (newerArrived) {
        m_pushDebounceTimer->start(m_pushDebounceMs);
    }
}

void SyncEngine::handlePushError(const ApiError& err, bool isSyncPhase, bool treat404AsTerminal, const std::function<void()>& onTerminal)
{
    if ((treat404AsTerminal && err.httpStatus == 404) || err.isTerminal) {
        onTerminal();
        return;
    }

    m_pushInFlight = false;
    m_pushOwnedBySync = false;
    if (isSyncPhase) {
        finishSyncError(err);
    } else if (err.isAuthError) {
        emitError(err.message);
    }
}

void SyncEngine::fetchCategoriesAndFeeds(quint64 syncGen, const QString& apiUrl, const QString& apiKey, std::function<void(const QList<Category>&, const QList<Feed>&)> onSuccess)
{
    struct FetchState {
        QList<Category> categories;
        QList<Feed> feeds;
        bool catsDone = false;
        bool feedsDone = false;
        bool failed = false;
        std::function<void(const QList<Category>&, const QList<Feed>&)> onSuccess;
    };

    auto state = std::make_shared<FetchState>();
    state->onSuccess = std::move(onSuccess);

    const QPointer<QNetworkReply> catReply = m_client->fetchCategories(
        apiUrl, apiKey, this,
        [this, syncGen, state](const QList<Category>& categories, qint64 serverEpoch, const std::optional<ApiError>& err) {
            if (syncGen != m_syncGen || state->failed) {
                return;
            }
            if (err) {
                state->failed = true;
                finishSyncError(*err);
                return;
            }

            if (m_syncStartServerEpoch == 0) {
                m_syncStartServerEpoch = (serverEpoch > 0) ? serverEpoch : QDateTime::currentSecsSinceEpoch();
            }

            state->categories = categories;
            state->catsDone = true;
            if (state->feedsDone && state->onSuccess) {
                state->onSuccess(state->categories, state->feeds);
            }
        });
    trackReply(m_syncReplies, catReply);

    const QPointer<QNetworkReply> feedsReply = m_client->fetchFeeds(
        apiUrl, apiKey, this,
        [this, syncGen, state](const QList<Feed>& feeds, qint64 serverEpoch, const std::optional<ApiError>& feedErr) {
            if (syncGen != m_syncGen || state->failed) {
                return;
            }
            if (feedErr) {
                state->failed = true;
                finishSyncError(*feedErr);
                return;
            }

            if (m_syncStartServerEpoch == 0 && serverEpoch > 0) {
                m_syncStartServerEpoch = serverEpoch;
            }

            state->feeds = feeds;
            state->feedsDone = true;
            if (state->catsDone && state->onSuccess) {
                state->onSuccess(state->categories, state->feeds);
            }
        });
    trackReply(m_syncReplies, feedsReply);
}

void SyncEngine::startPullPhase(quint64 syncGen)
{
    if (syncGen != m_syncGen) {
        return;
    }

    const QString apiUrl = Settings::self()->apiUrl();
    const QString apiKey = Settings::self()->apiKey();

    fetchCategoriesAndFeeds(
        syncGen, apiUrl, apiKey,
        [this, syncGen](const QList<Category>& categories, const QList<Feed>& feeds) {
            DatabaseManager::instance().saveCategories(categories, /*pruneMissing=*/true);
            DatabaseManager::instance().saveFeeds(feeds, /*pruneMissing=*/true);

            const qint64 cursor = DatabaseManager::instance().getSyncState(QStringLiteral("sync_cursor")).toLongLong();
            if (cursor <= 0) {
                startBootstrap(syncGen);
            } else {
                startDelta(syncGen, cursor);
            }
        });
}

void SyncEngine::startBootstrap(quint64 syncGen)
{
    if (syncGen != m_syncGen) {
        return;
    }
    m_bootstrapUnreadIds.clear();
    m_bootstrapStarredIds.clear();
    fetchBootstrapUnreadPage(syncGen, 0);
}

void SyncEngine::fetchBootstrapUnreadPage(quint64 syncGen, qint64 afterEntryId)
{
    if (syncGen != m_syncGen) {
        return;
    }

    QUrlQuery query;
    query.addQueryItem(QStringLiteral("status"), QStringLiteral("unread"));
    query.addQueryItem(QStringLiteral("order"), QStringLiteral("id"));
    query.addQueryItem(QStringLiteral("direction"), QStringLiteral("asc"));
    query.addQueryItem(QStringLiteral("limit"), QString::number(m_pageLimit));
    if (afterEntryId > 0) {
        query.addQueryItem(QStringLiteral("after_entry_id"), QString::number(afterEntryId));
    }

    const QString apiUrl = Settings::self()->apiUrl();
    const QString apiKey = Settings::self()->apiKey();
    const QPointer<QNetworkReply> reply = m_client->fetchEntriesPage(
        apiUrl, apiKey, QStringLiteral("/v1/entries"), query, this,
        [this, syncGen, afterEntryId](const EntriesPage& page, const std::optional<ApiError>& err) {
            if (syncGen != m_syncGen) {
                return;
            }
            if (err) {
                finishSyncError(*err);
                return;
            }

            for (const auto& article : page.entries) {
                if (article.status == ArticleStatus::Unread) {
                    m_bootstrapUnreadIds.insert(article.id);
                }
            }
            if (!page.entries.isEmpty()) {
                if (DatabaseManager::instance().saveArticles(page.entries, /*skipNewRead=*/false)) {
                    m_hasChanges = true;
                }
            }

            if (page.entries.isEmpty() || page.entries.size() < m_pageLimit || page.maxEntryId <= afterEntryId) {
                fetchBootstrapStarredPage(syncGen, 0);
            } else {
                fetchBootstrapUnreadPage(syncGen, page.maxEntryId);
            }
        });
    trackReply(m_syncReplies, reply);
}

void SyncEngine::fetchBootstrapStarredPage(quint64 syncGen, qint64 afterEntryId)
{
    if (syncGen != m_syncGen) {
        return;
    }

    QUrlQuery query;
    query.addQueryItem(QStringLiteral("starred"), QStringLiteral("1"));
    query.addQueryItem(QStringLiteral("order"), QStringLiteral("id"));
    query.addQueryItem(QStringLiteral("direction"), QStringLiteral("asc"));
    query.addQueryItem(QStringLiteral("limit"), QString::number(m_pageLimit));
    if (afterEntryId > 0) {
        query.addQueryItem(QStringLiteral("after_entry_id"), QString::number(afterEntryId));
    }

    const QString apiUrl = Settings::self()->apiUrl();
    const QString apiKey = Settings::self()->apiKey();
    const QPointer<QNetworkReply> reply = m_client->fetchEntriesPage(
        apiUrl, apiKey, QStringLiteral("/v1/entries"), query, this,
        [this, syncGen, afterEntryId, apiUrl](const EntriesPage& page, const std::optional<ApiError>& err) {
            if (syncGen != m_syncGen) {
                return;
            }
            if (err) {
                finishSyncError(*err);
                return;
            }

            for (const auto& article : page.entries) {
                if (article.starred) {
                    m_bootstrapStarredIds.insert(article.id);
                }
                if (article.status == ArticleStatus::Unread) {
                    m_bootstrapUnreadIds.insert(article.id);
                }
            }
            if (!page.entries.isEmpty()) {
                if (DatabaseManager::instance().saveArticles(page.entries, /*skipNewRead=*/false)) {
                    m_hasChanges = true;
                }
            }

            if (page.entries.isEmpty() || page.entries.size() < m_pageLimit || page.maxEntryId <= afterEntryId) {
                if (DatabaseManager::instance().reconcileUnreadIds(m_bootstrapUnreadIds)) {
                    m_hasChanges = true;
                }
                if (DatabaseManager::instance().reconcileStarredIds(m_bootstrapStarredIds)) {
                    m_hasChanges = true;
                }

                const qint64 nextCursor = qMax<qint64>(1, m_syncStartServerEpoch - 5);
                DatabaseManager::instance().setSyncState(QStringLiteral("sync_cursor"), QString::number(nextCursor));
                DatabaseManager::instance().setSyncState(QStringLiteral("account_url"), normalizeApiUrl(apiUrl));

                completeSyncSuccess();
            } else {
                fetchBootstrapStarredPage(syncGen, page.maxEntryId);
            }
        });
    trackReply(m_syncReplies, reply);
}

void SyncEngine::startDelta(quint64 syncGen, qint64 cursor)
{
    if (syncGen != m_syncGen) {
        return;
    }
    m_deltaLastId = 0;
    fetchDeltaPage(syncGen, cursor, 0, /*isPageOne=*/true);
}

void SyncEngine::fetchDeltaPage(quint64 syncGen, qint64 cursor, qint64 afterEntryId, bool isPageOne)
{
    if (syncGen != m_syncGen) {
        return;
    }

    QUrlQuery query;
    query.addQueryItem(QStringLiteral("changed_after"), QString::number(cursor));
    query.addQueryItem(QStringLiteral("changed_before"), QString::number(m_syncStartServerEpoch + 1));
    query.addQueryItem(QStringLiteral("order"), QStringLiteral("id"));
    query.addQueryItem(QStringLiteral("direction"), QStringLiteral("asc"));
    query.addQueryItem(QStringLiteral("limit"), QString::number(m_pageLimit));
    if (afterEntryId > 0) {
        query.addQueryItem(QStringLiteral("after_entry_id"), QString::number(afterEntryId));
    }

    const QString apiUrl = Settings::self()->apiUrl();
    const QString apiKey = Settings::self()->apiKey();
    const QPointer<QNetworkReply> reply = m_client->fetchEntriesPage(
        apiUrl, apiKey, QStringLiteral("/v1/entries"), query, this,
        [this, syncGen, cursor, isPageOne, apiUrl, apiKey](const EntriesPage& page, const std::optional<ApiError>& err) {
            if (syncGen != m_syncGen) {
                return;
            }
            if (err) {
                finishSyncError(*err);
                return;
            }

            if (isPageOne && page.total > m_escapeHatchThreshold) {
                const QPointer<QNetworkReply> countersReply = m_client->fetchFeedCounters(
                    apiUrl, apiKey, this,
                    [this, syncGen, cursor, page](const QHash<qint64, int>& unreads, qint64 /*serverEpoch*/, const std::optional<ApiError>& cntErr) {
                        if (syncGen != m_syncGen) {
                            return;
                        }
                        if (cntErr) {
                            if (cntErr->httpStatus == 404) {
                                handleDeltaPageResult(syncGen, cursor, page);
                            } else {
                                finishSyncError(*cntErr);
                            }
                            return;
                        }

                        qint64 serverTotalUnread = 0;
                        for (auto it = unreads.cbegin(); it != unreads.cend(); ++it) {
                            serverTotalUnread += it.value();
                        }

                        if (serverTotalUnread < page.total) {
                            qCInfo(KIRIFLUX_SYNC) << "Mass-read escape hatch triggered: delta total" << page.total
                                                  << "> threshold" << m_escapeHatchThreshold
                                                  << "and server unreads" << serverTotalUnread << "; switching to Bootstrap.";
                            startBootstrap(syncGen);
                            return;
                        }

                        handleDeltaPageResult(syncGen, cursor, page);
                    });
                trackReply(m_syncReplies, countersReply);
                return;
            }

            handleDeltaPageResult(syncGen, cursor, page);
        });
    trackReply(m_syncReplies, reply);
}

void SyncEngine::handleDeltaPageResult(quint64 syncGen, qint64 cursor, const EntriesPage& page)
{
    if (syncGen != m_syncGen) {
        return;
    }

    if (!page.entries.isEmpty()) {
        if (DatabaseManager::instance().saveArticles(page.entries, /*skipNewRead=*/true)) {
            m_hasChanges = true;
        }
    }

    if (page.entries.isEmpty() || page.entries.size() < m_pageLimit || page.maxEntryId <= m_deltaLastId) {
        const qint64 nextCursor = qMax<qint64>(1, m_syncStartServerEpoch - 5);
        DatabaseManager::instance().setSyncState(QStringLiteral("sync_cursor"), QString::number(nextCursor));
        DatabaseManager::instance().setSyncState(QStringLiteral("account_url"), normalizeApiUrl(Settings::self()->apiUrl()));
        startPhase3Verify(syncGen);
    } else {
        m_deltaLastId = page.maxEntryId;
        fetchDeltaPage(syncGen, cursor, page.maxEntryId, /*isPageOne=*/false);
    }
}

void SyncEngine::startPhase3Verify(quint64 syncGen)
{
    if (syncGen != m_syncGen) {
        return;
    }

    const QString apiUrl = Settings::self()->apiUrl();
    const QString apiKey = Settings::self()->apiKey();
    const QPointer<QNetworkReply> reply = m_client->fetchFeedCounters(
        apiUrl, apiKey, this,
        [this, syncGen](const QHash<qint64, int>& unreads, qint64 /*serverEpoch*/, const std::optional<ApiError>& err) {
            if (syncGen != m_syncGen) {
                return;
            }
            if (err) {
                if (err->httpStatus == 404) {
                    qCWarning(KIRIFLUX_SYNC) << "/v1/feeds/counters returned 404; skipping Phase 3 verification.";
                    completeSyncSuccess();
                } else {
                    finishSyncError(*err);
                }
                return;
            }

            const QList<Feed> localFeeds = DatabaseManager::instance().getAllFeeds();
            const QHash<qint64, int> localUnreadByFeed = DatabaseManager::instance().getUnreadCountsByFeed();
            const QSet<qint64> pendingFeedIds = DatabaseManager::instance().getFeedIdsWithPendingActions();

            QSet<qint64> allFeedIdSet;
            for (const auto& feed : localFeeds) {
                if (feed.id > 0) {
                    allFeedIdSet.insert(feed.id);
                }
            }
            for (auto it = unreads.cbegin(); it != unreads.cend(); ++it) {
                if (it.key() > 0) {
                    allFeedIdSet.insert(it.key());
                }
            }

            QList<qint64> allFeedIds = allFeedIdSet.values();
            std::sort(allFeedIds.begin(), allFeedIds.end());

            QList<qint64> feedsToRepair;
            for (qint64 feedId : allFeedIds) {
                if (pendingFeedIds.contains(feedId)) {
                    continue;
                }
                const int serverUnread = unreads.value(feedId, 0);
                const int localUnread = localUnreadByFeed.value(feedId, 0);
                if (serverUnread == localUnread) {
                    continue;
                }
                if (serverUnread == 0 && localUnread > 0) {
                    if (DatabaseManager::instance().reconcileUnreadIds({}, feedId)) {
                        m_hasChanges = true;
                    }
                } else if (serverUnread > 0) {
                    feedsToRepair.append(feedId);
                }
            }

            if (feedsToRepair.isEmpty()) {
                completeSyncSuccess();
            } else {
                repairNextFeed(syncGen, feedsToRepair);
            }
        });
    trackReply(m_syncReplies, reply);
}

void SyncEngine::repairNextFeed(quint64 syncGen, QList<qint64> feedsToRepair)
{
    if (syncGen != m_syncGen) {
        return;
    }
    if (feedsToRepair.isEmpty()) {
        completeSyncSuccess();
        return;
    }
    const qint64 feedId = feedsToRepair.takeFirst();
    fetchFeedRepairPage(syncGen, feedId, 0, QSet<qint64>{}, feedsToRepair);
}

void SyncEngine::fetchFeedRepairPage(quint64 syncGen, qint64 feedId, qint64 afterEntryId, QSet<qint64> feedUnreadIds, QList<qint64> remainingFeeds)
{
    if (syncGen != m_syncGen) {
        return;
    }

    QUrlQuery query;
    query.addQueryItem(QStringLiteral("status"), QStringLiteral("unread"));
    query.addQueryItem(QStringLiteral("order"), QStringLiteral("id"));
    query.addQueryItem(QStringLiteral("direction"), QStringLiteral("asc"));
    query.addQueryItem(QStringLiteral("limit"), QString::number(m_pageLimit));
    if (afterEntryId > 0) {
        query.addQueryItem(QStringLiteral("after_entry_id"), QString::number(afterEntryId));
    }

    const QString endpoint = QStringLiteral("/v1/feeds/%1/entries").arg(feedId);
    const QString apiUrl = Settings::self()->apiUrl();
    const QString apiKey = Settings::self()->apiKey();
    const QPointer<QNetworkReply> reply = m_client->fetchEntriesPage(
        apiUrl, apiKey, endpoint, query, this,
        [this, syncGen, feedId, afterEntryId, feedUnreadIds = std::move(feedUnreadIds), remainingFeeds = std::move(remainingFeeds)](const EntriesPage& page, const std::optional<ApiError>& err) mutable {
            if (syncGen != m_syncGen) {
                return;
            }
            if (err) {
                if (err->httpStatus == 404) {
                    repairNextFeed(syncGen, std::move(remainingFeeds));
                    return;
                }
                finishSyncError(*err);
                return;
            }

            for (const auto& article : page.entries) {
                if (article.status == ArticleStatus::Unread) {
                    feedUnreadIds.insert(article.id);
                }
            }
            if (!page.entries.isEmpty()) {
                if (DatabaseManager::instance().saveArticles(page.entries, /*skipNewRead=*/false)) {
                    m_hasChanges = true;
                }
            }

            if (page.entries.isEmpty() || page.entries.size() < m_pageLimit || page.maxEntryId <= afterEntryId) {
                if (DatabaseManager::instance().reconcileUnreadIds(feedUnreadIds, feedId)) {
                    m_hasChanges = true;
                }
                repairNextFeed(syncGen, std::move(remainingFeeds));
            } else {
                fetchFeedRepairPage(syncGen, feedId, page.maxEntryId, std::move(feedUnreadIds), std::move(remainingFeeds));
            }
        });
    trackReply(m_syncReplies, reply);
}

void SyncEngine::completeSyncSuccess()
{
    const bool wasManual = m_isManualSync;
    const bool hadChanges = m_hasChanges;

    DatabaseManager::instance().setSyncState(
        QStringLiteral("last_sync_time"),
        QDateTime::currentDateTimeUtc().toString(Qt::ISODate));

    m_isSyncing = false;
    m_isManualSync = false;
    m_isStartupSync = false;
    m_hasChanges = false;
    m_syncReplies.clear();

    emit syncStatusChanged();
    emit syncFinished(true);
    if (wasManual || hadChanges) {
        emit articlesUpdated(wasManual);
    }

    fetchMissingFeedIcons();
    auto *ni = QNetworkInformation::instance();
    const bool isMetered = (ni && ni->isMetered());
    if (hadChanges && !isMetered && Settings::self()->preFetchImages() && Settings::self()->useReaderMode()) {
        const QList<Article> recentUnread = DatabaseManager::instance().getArticles(
            -1, -1, ArticleStatus::Unread, false, 20, 0);
        prefetchImages(recentUnread);
    }
}

void SyncEngine::finishSyncError(const ApiError& error)
{
    const bool suppressToast = (m_isStartupSync && error.isNetworkError);

    abortReplies(m_syncReplies);
    m_isSyncing = false;
    m_isManualSync = false;
    m_isStartupSync = false;
    m_hasChanges = false;

    emit syncStatusChanged();
    emit syncFinished(false);

    if (!suppressToast) {
        emitError(error.message);
    }
}

void SyncEngine::emitError(const QString& message)
{
    qCWarning(KIRIFLUX_SYNC) << "Sync error:" << message;
    if (m_errorThrottleTimer->isActive() && message == m_lastErrorMessage) {
        return;
    }
    m_lastErrorMessage = message;
    m_errorThrottleTimer->start();
    emit syncError(message);
}

void SyncEngine::prefetchImages(const QList<Article>& articles)
{
    if (articles.isEmpty()) {
        return;
    }

    const int limit = qMin(articles.size(), 20);
    qCDebug(KIRIFLUX_SYNC) << "Starting image prefetch for" << limit << "recent articles";

    int count = 0;
    for (int i = 0; i < limit; ++i) {
        const auto& article = articles.at(i);
        const QList<QUrl> urls = extractImageUrls(article.content, QUrl(article.url));
        for (const QUrl& url : urls) {
            NetworkManager::instance().prefetchUrl(url);
            count++;
        }
    }
    qCDebug(KIRIFLUX_SYNC) << "Queued" << count << "images for prefetch";
}

void SyncEngine::fetchMissingFeedIcons()
{
    const QList<qint64> missingIds = DatabaseManager::instance().getFeedIdsMissingIcons();
    for (qint64 id : missingIds) {
        if (!m_pendingIconFeedIds.contains(id)
            && !m_inFlightIconFeedIds.contains(id)
            && !m_failedIconFeedIds.contains(id)) {
            m_pendingIconFeedIds.append(id);
        }
    }
    processIconQueue();
}

void SyncEngine::processIconQueue()
{
    constexpr int kIconConcurrencyLimit = 4;
    const QString apiUrl = Settings::self()->apiUrl();
    const QString apiKey = Settings::self()->apiKey();
    if (apiUrl.isEmpty() || apiKey.isEmpty()) {
        m_pendingIconFeedIds.clear();
        return;
    }

    const quint64 iconGen = m_iconGen;
    while (m_inFlightIconFeedIds.size() < kIconConcurrencyLimit && !m_pendingIconFeedIds.isEmpty()) {
        const qint64 feedId = m_pendingIconFeedIds.takeFirst();
        m_inFlightIconFeedIds.insert(feedId);

        const QPointer<QNetworkReply> reply = m_client->fetchFeedIcon(
            apiUrl, apiKey, feedId, this,
            [this, iconGen, feedId](const QString& iconData, const std::optional<ApiError>& err) {
                if (iconGen != m_iconGen) {
                    return;
                }
                m_inFlightIconFeedIds.remove(feedId);
                if (!err && !iconData.isEmpty()) {
                    m_failedIconFeedIds.remove(feedId);
                    DatabaseManager::instance().saveFeedIcon(feedId, iconData);
                    emit feedIconUpdated(feedId);
                } else {
                    m_failedIconFeedIds.insert(feedId);
                }
                processIconQueue();
            });
        trackReply(m_iconReplies, reply);
    }
}

void SyncEngine::fetchFullContent(qint64 entryId)
{
    if (entryId <= 0 || m_inFlightContentIds.contains(entryId)) {
        return;
    }
    const QString apiUrl = Settings::self()->apiUrl();
    const QString apiKey = Settings::self()->apiKey();
    if (apiUrl.isEmpty() || apiKey.isEmpty()) {
        return;
    }

    m_inFlightContentIds.insert(entryId);
    const quint64 contentGen = m_contentGen;
    const QPointer<QNetworkReply> reply = m_client->fetchArticleContent(
        apiUrl, apiKey, entryId, this,
        [this, contentGen, entryId](const QString& content, const std::optional<ApiError>& err) {
            if (contentGen != m_contentGen) {
                return;
            }
            m_inFlightContentIds.remove(entryId);
            if (err) {
                qCWarning(KIRIFLUX_SYNC) << "Failed to fetch full content for entry" << entryId << ":" << err->message;
                return;
            }
            if (!hasMeaningfulHtmlContent(content)) {
                qCWarning(KIRIFLUX_SYNC) << "Ignoring empty full content for entry" << entryId;
                return;
            }
            DatabaseManager::instance().updateArticleContent(entryId, content);
            emit articleContentUpdated(entryId);
        });
    trackReply(m_contentReplies, reply);
}

void SyncEngine::fetchFullContentIfAuto(qint64 entryId, qint64 feedId)
{
    if (entryId <= 0 || feedId <= 0) {
        return;
    }
    if (!Settings::self()->autoFullContentFeeds().contains(QString::number(feedId))) {
        return;
    }
    if (m_autoFetchAttemptedIds.contains(entryId) || m_inFlightContentIds.contains(entryId) || m_inFlightContentIds.size() >= 2) {
        return;
    }
    if (m_autoFetchAttemptedIds.size() >= 1000) {
        m_autoFetchAttemptedIds.clear();
    }
    m_autoFetchAttemptedIds.insert(entryId);
    fetchFullContent(entryId);
}
