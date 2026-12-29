// SPDX-License-Identifier: GPL-3.0-or-later
#include "MinifluxClient.h"
#include "KirifluxLogging.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QLocale>
#include <QMetaObject>
#include <QThreadPool>
#include <QTimeZone>
#include <QTimer>
#include <algorithm>

namespace {

constexpr int kDefaultTimeoutMs = 45000;
constexpr int kIconTimeoutMs = 30000;

qint64 parseHttpDateEpoch(const QByteArray& rawDateHeader)
{
    const QString dateStr = QString::fromLatin1(rawDateHeader).trimmed();
    if (dateStr.isEmpty()) {
        return 0;
    }

    const QDateTime gmtDt = QLocale::c().toDateTime(dateStr, QStringLiteral("ddd, dd MMM yyyy HH:mm:ss 'GMT'"));
    if (gmtDt.isValid()) {
        return QDateTime(gmtDt.date(), gmtDt.time(), QTimeZone::utc()).toSecsSinceEpoch();
    }

    const QDateTime rfcDt = QDateTime::fromString(dateStr, Qt::RFC2822Date);
    if (rfcDt.isValid()) {
        return rfcDt.toSecsSinceEpoch();
    }

    return 0;
}

ApiError makeUnexpectedJsonError(int httpStatus, const QString& message)
{
    ApiError err;
    err.httpStatus = httpStatus;
    err.message = message;
    return err;
}

Article parseArticle(const QJsonObject& obj)
{
    Article a{};
    a.id = obj.value(QLatin1String("id")).toInteger();
    a.feedId = obj.value(QLatin1String("feed_id")).toInteger();
    a.title = obj.value(QLatin1String("title")).toString();
    a.author = obj.value(QLatin1String("author")).toString();
    a.content = obj.value(QLatin1String("content")).toString();
    a.url = obj.value(QLatin1String("url")).toString();
    a.publishedAt = QDateTime::fromString(obj.value(QLatin1String("published_at")).toString(), Qt::ISODate);

    const QString statusStr = obj.value(QLatin1String("status")).toString();
    if (statusStr == QLatin1String("read")) {
        a.status = ArticleStatus::Read;
    } else if (statusStr == QLatin1String("removed")) {
        a.status = ArticleStatus::Removed;
    } else {
        a.status = ArticleStatus::Unread;
    }

    a.starred = obj.value(QLatin1String("starred")).toBool();
    return a;
}

} // namespace

MinifluxClient::MinifluxClient(QObject *parent)
    : QObject(parent)
{
}

std::optional<QNetworkRequest> MinifluxClient::makeRequest(const QString& url, const QString& endpoint, const QString& apiKey, int timeoutMs)
{
    QString base = url.trimmed();
    while (base.endsWith(QLatin1Char('/'))) {
        base.chop(1);
    }

    const QUrl qurl(base + endpoint);
    const bool validScheme = (qurl.scheme() == QLatin1String("http") || qurl.scheme() == QLatin1String("https"));
    if (!qurl.isValid() || !validScheme || qurl.host().isEmpty()) {
        return std::nullopt;
    }

    // SEC-1: Warn about insecure connections but allow them for local/tailscale setups
    if (qurl.scheme() != QLatin1String("https")) {
        static bool warned = false;
        if (!warned) {
            qCWarning(KIRIFLUX_SYNC) << "Sending API key over insecure connection:" << qurl.scheme();
            warned = true;
        }
    }

    QNetworkRequest request(qurl);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Kiriflux/1.0"));
    request.setRawHeader("X-Auth-Token", apiKey.trimmed().toUtf8());
    request.setTransferTimeout(timeoutMs);
    return request;
}

QPointer<QNetworkReply> MinifluxClient::getJson(const QString& url, const QString& endpoint, const QString& apiKey, int timeoutMs, QObject* ctx, JsonCallback cb)
{
    return sendJsonRequest(HttpMethod::Get, url, endpoint, apiKey, {}, timeoutMs, ctx, std::move(cb));
}

QPointer<QNetworkReply> MinifluxClient::putJson(const QString& url, const QString& endpoint, const QString& apiKey, const QByteArray& body, int timeoutMs, QObject* ctx, JsonCallback cb)
{
    return sendJsonRequest(HttpMethod::Put, url, endpoint, apiKey, body, timeoutMs, ctx, std::move(cb));
}

QPointer<QNetworkReply> MinifluxClient::postJson(const QString& url, const QString& endpoint, const QString& apiKey, const QByteArray& body, int timeoutMs, QObject* ctx, JsonCallback cb)
{
    return sendJsonRequest(HttpMethod::Post, url, endpoint, apiKey, body, timeoutMs, ctx, std::move(cb));
}

QPointer<QNetworkReply> MinifluxClient::sendJsonRequest(HttpMethod method, const QString& url, const QString& endpoint, const QString& apiKey, const QByteArray& body, int timeoutMs, QObject* ctx, JsonCallback cb)
{
    QObject* target = ctx ? ctx : this;
    auto request = makeRequest(url, endpoint, apiKey, timeoutMs);
    if (!request) {
        ApiError err;
        err.isTerminal = true;
        err.message = tr("Invalid API URL.");
        QTimer::singleShot(0, target, [cb = std::move(cb), err]() {
            if (cb) {
                cb(QJsonDocument{}, 0, 0, err);
            }
        });
        return {};
    }

    QNetworkReply* reply = nullptr;
    if (method == HttpMethod::Put) {
        request->setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        reply = NetworkManager::instance().nam()->put(*request, body);
    } else if (method == HttpMethod::Post) {
        request->setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        reply = NetworkManager::instance().nam()->post(*request, body);
    } else {
        reply = NetworkManager::instance().nam()->get(*request);
    }

    // Always clean up reply even if ctx is destroyed while request is in flight.
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);

    QPointer<QObject> targetGuard(target);
    connect(reply, &QNetworkReply::finished, target, [reply, endpoint, targetGuard, cb = std::move(cb)]() {
        const QVariant statusAttr = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute);
        const int httpStatus = statusAttr.isValid() ? statusAttr.toInt() : 0;
        const qint64 serverEpoch = parseHttpDateEpoch(reply->rawHeader("Date"));

        if (reply->error() != QNetworkReply::NoError) {
            const QByteArray errorBody = reply->readAll();
            if (!errorBody.isEmpty()) {
                qCWarning(KIRIFLUX_SYNC) << "Miniflux API error on" << endpoint
                                         << "HTTP" << httpStatus << ":" << reply->errorString()
                                         << "Body:" << errorBody.left(512);
            } else {
                qCWarning(KIRIFLUX_SYNC) << "Miniflux API error on" << endpoint
                                         << "HTTP" << httpStatus << ":" << reply->errorString();
            }

            ApiError err;
            err.httpStatus = httpStatus;
            err.isNetworkError = (httpStatus == 0);
            err.isAuthError = (httpStatus == 401 || httpStatus == 403);
            err.isTerminal = (httpStatus == 400 || httpStatus == 404 || httpStatus == 410);
            err.message = reply->errorString();
            if (cb) {
                cb(QJsonDocument{}, httpStatus, serverEpoch, err);
            }
            return;
        }

        if (httpStatus == 202 || httpStatus == 204) {
            if (cb) {
                cb(QJsonDocument{}, httpStatus, serverEpoch, std::nullopt);
            }
            return;
        }

        auto deliverParsed = [endpoint, httpStatus, serverEpoch](const QJsonDocument& doc, const QJsonParseError& parseError, const JsonCallback& callback) {
            if (parseError.error != QJsonParseError::NoError) {
                qCWarning(KIRIFLUX_SYNC) << "Invalid JSON on" << endpoint
                                         << "HTTP" << httpStatus << ":" << parseError.errorString();
                ApiError err;
                err.httpStatus = httpStatus;
                err.message = tr("Invalid JSON response: %1").arg(parseError.errorString());
                if (callback) {
                    callback(QJsonDocument{}, httpStatus, serverEpoch, err);
                }
                return;
            }
            if (callback) {
                callback(doc, httpStatus, serverEpoch, std::nullopt);
            }
        };

        const QByteArray rawBody = reply->readAll();
        constexpr qsizetype kAsyncJsonThresholdBytes = 16384;
        if (rawBody.size() >= kAsyncJsonThresholdBytes && targetGuard && !QCoreApplication::closingDown()) {
            QThreadPool::globalInstance()->start([rawBody, targetGuard, deliverParsed, cb]() {
                QJsonParseError parseError;
                const QJsonDocument doc = QJsonDocument::fromJson(rawBody, &parseError);
                if (!targetGuard || QCoreApplication::closingDown()) {
                    return;
                }
                QMetaObject::invokeMethod(targetGuard.data(), [targetGuard, doc, parseError, deliverParsed, cb]() {
                    if (!targetGuard) {
                        return;
                    }
                    deliverParsed(doc, parseError, cb);
                }, Qt::QueuedConnection);
            });
            return;
        }

        QJsonParseError parseError;
        const QJsonDocument doc = QJsonDocument::fromJson(rawBody, &parseError);
        deliverParsed(doc, parseError, cb);
    });

    return QPointer<QNetworkReply>(reply);
}

QPointer<QNetworkReply> MinifluxClient::fetchCategories(const QString& url, const QString& apiKey, QObject* ctx, CategoriesCallback cb)
{
    return getJson(url, QStringLiteral("/v1/categories"), apiKey, kDefaultTimeoutMs, ctx,
        [cb = std::move(cb)](const QJsonDocument& doc, int httpStatus, qint64 serverEpoch, const std::optional<ApiError>& err) {
            if (err) {
                if (cb) cb({}, serverEpoch, err);
                return;
            }
            if (!doc.isArray()) {
                if (cb) cb({}, serverEpoch, makeUnexpectedJsonError(httpStatus, tr("Expected JSON array for categories.")));
                return;
            }

            const QJsonArray array = doc.array();
            QList<Category> categories;
            categories.reserve(array.size());
            for (const auto& value : array) {
                if (!value.isObject()) {
                    if (cb) cb({}, serverEpoch, makeUnexpectedJsonError(httpStatus, tr("Invalid category item in response.")));
                    return;
                }
                const QJsonObject obj = value.toObject();
                categories.append({
                    obj.value(QLatin1String("id")).toInteger(),
                    obj.value(QLatin1String("title")).toString(),
                    0
                });
            }
            if (cb) cb(categories, serverEpoch, std::nullopt);
        });
}

QPointer<QNetworkReply> MinifluxClient::fetchFeeds(const QString& url, const QString& apiKey, QObject* ctx, FeedsCallback cb)
{
    return getJson(url, QStringLiteral("/v1/feeds"), apiKey, kDefaultTimeoutMs, ctx,
        [cb = std::move(cb)](const QJsonDocument& doc, int httpStatus, qint64 serverEpoch, const std::optional<ApiError>& err) {
            if (err) {
                if (cb) cb({}, serverEpoch, err);
                return;
            }
            if (!doc.isArray()) {
                if (cb) cb({}, serverEpoch, makeUnexpectedJsonError(httpStatus, tr("Expected JSON array for feeds.")));
                return;
            }

            const QJsonArray array = doc.array();
            QList<Feed> feeds;
            feeds.reserve(array.size());
            for (const auto& value : array) {
                if (!value.isObject()) {
                    if (cb) cb({}, serverEpoch, makeUnexpectedJsonError(httpStatus, tr("Invalid feed item in response.")));
                    return;
                }
                const QJsonObject obj = value.toObject();
                feeds.append({
                    obj.value(QLatin1String("id")).toInteger(),
                    obj.value(QLatin1String("title")).toString(),
                    obj.value(QLatin1String("site_url")).toString(),
                    obj.value(QLatin1String("feed_url")).toString(),
                    obj.value(QLatin1String("category")).toObject().value(QLatin1String("id")).toInteger(),
                    0,
                    obj.value(QLatin1String("icon")).toObject().value(QLatin1String("icon_id")).toInteger(),
                    false
                });
            }
            if (cb) cb(feeds, serverEpoch, std::nullopt);
        });
}

QPointer<QNetworkReply> MinifluxClient::fetchFeedCounters(const QString& url, const QString& apiKey, QObject* ctx, CountersCallback cb)
{
    return getJson(url, QStringLiteral("/v1/feeds/counters"), apiKey, kDefaultTimeoutMs, ctx,
        [cb = std::move(cb)](const QJsonDocument& doc, int httpStatus, qint64 serverEpoch, const std::optional<ApiError>& err) {
            if (err) {
                if (cb) cb({}, serverEpoch, err);
                return;
            }
            if (!doc.isObject()) {
                if (cb) cb({}, serverEpoch, makeUnexpectedJsonError(httpStatus, tr("Expected JSON object for feed counters.")));
                return;
            }

            const QJsonObject root = doc.object();
            const QJsonValue unreadsVal = root.value(QLatin1String("unreads"));
            if (!unreadsVal.isUndefined() && !unreadsVal.isObject()) {
                if (cb) cb({}, serverEpoch, makeUnexpectedJsonError(httpStatus, tr("Invalid unreads map in feed counters.")));
                return;
            }

            const QJsonObject unreadsObj = unreadsVal.toObject();
            QHash<qint64, int> unreads;
            unreads.reserve(unreadsObj.size());
            for (auto it = unreadsObj.constBegin(); it != unreadsObj.constEnd(); ++it) {
                bool ok = false;
                const qint64 feedId = it.key().toLongLong(&ok);
                if (ok) {
                    unreads.insert(feedId, it.value().toInt());
                }
            }
            if (cb) cb(unreads, serverEpoch, std::nullopt);
        });
}

QPointer<QNetworkReply> MinifluxClient::fetchEntry(const QString& url, const QString& apiKey, qint64 entryId, QObject* ctx, EntryCallback cb)
{
    const QString endpoint = QStringLiteral("/v1/entries/%1").arg(entryId);
    return getJson(url, endpoint, apiKey, kDefaultTimeoutMs, ctx,
        [cb = std::move(cb)](const QJsonDocument& doc, int httpStatus, qint64 /*serverEpoch*/, const std::optional<ApiError>& err) {
            if (err) {
                if (cb) cb(Article{}, err);
                return;
            }
            if (!doc.isObject()) {
                if (cb) cb(Article{}, makeUnexpectedJsonError(httpStatus, tr("Expected JSON object for entry.")));
                return;
            }

            if (cb) cb(parseArticle(doc.object()), std::nullopt);
        });
}

QPointer<QNetworkReply> MinifluxClient::fetchEntriesPage(const QString& url, const QString& apiKey, const QString& endpointPath, const QUrlQuery& query, QObject* ctx, EntriesPageCallback cb)
{
    QString endpoint = endpointPath.trimmed();
    if (!endpoint.startsWith(QLatin1Char('/'))) {
        endpoint.prepend(QLatin1Char('/'));
    }
    if (!query.isEmpty()) {
        endpoint += (endpoint.contains(QLatin1Char('?')) ? QLatin1Char('&') : QLatin1Char('?'))
            + query.toString(QUrl::FullyEncoded);
    }

    return getJson(url, endpoint, apiKey, kDefaultTimeoutMs, ctx,
        [cb = std::move(cb)](const QJsonDocument& doc, int httpStatus, qint64 serverEpoch, const std::optional<ApiError>& err) {
            if (err) {
                if (cb) cb(EntriesPage{}, err);
                return;
            }
            if (!doc.isObject()) {
                if (cb) cb(EntriesPage{}, makeUnexpectedJsonError(httpStatus, tr("Expected JSON object for entries page.")));
                return;
            }

            const QJsonObject root = doc.object();
            const QJsonValue entriesVal = root.value(QLatin1String("entries"));
            if (!root.contains(QLatin1String("entries")) || (!entriesVal.isArray() && !entriesVal.isNull())) {
                if (cb) cb(EntriesPage{}, makeUnexpectedJsonError(httpStatus, tr("Missing or invalid entries array in response.")));
                return;
            }

            EntriesPage page;
            page.total = root.value(QLatin1String("total")).toInt();
            page.serverEpoch = serverEpoch;

            const QJsonArray array = entriesVal.toArray();
            page.entries.reserve(array.size());
            for (const auto& value : array) {
                if (!value.isObject()) {
                    if (cb) cb(EntriesPage{}, makeUnexpectedJsonError(httpStatus, tr("Invalid entry item in response.")));
                    return;
                }
                const Article article = parseArticle(value.toObject());
                page.maxEntryId = std::max(page.maxEntryId, article.id);
                page.entries.append(article);
            }

            if (cb) cb(page, std::nullopt);
        });
}

QPointer<QNetworkReply> MinifluxClient::updateArticlesStatus(const QString& url, const QString& apiKey, const QList<qint64>& entryIds, const QString& status, QObject* ctx, VoidCallback cb)
{
    if (entryIds.isEmpty()) {
        QObject* target = ctx ? ctx : this;
        QTimer::singleShot(0, target, [cb = std::move(cb)]() {
            if (cb) {
                cb(std::nullopt);
            }
        });
        return {};
    }

    QJsonObject json;
    QJsonArray entryIdsArray;
    for (qint64 id : entryIds) {
        entryIdsArray.append(qlonglong(id));
    }
    json.insert(QLatin1String("entry_ids"), entryIdsArray);
    json.insert(QLatin1String("status"), status);

    return putJson(url, QStringLiteral("/v1/entries"), apiKey, QJsonDocument(json).toJson(QJsonDocument::Compact), kDefaultTimeoutMs, ctx,
        [cb = std::move(cb)](const QJsonDocument& /*doc*/, int /*httpStatus*/, qint64 /*serverEpoch*/, const std::optional<ApiError>& err) {
            if (cb) cb(err);
        });
}

QPointer<QNetworkReply> MinifluxClient::toggleArticleBookmark(const QString& url, const QString& apiKey, qint64 entryId, QObject* ctx, VoidCallback cb)
{
    const QString endpoint = QStringLiteral("/v1/entries/%1/bookmark").arg(entryId);
    return putJson(url, endpoint, apiKey, QByteArrayLiteral("{}"), kDefaultTimeoutMs, ctx,
        [cb = std::move(cb)](const QJsonDocument& /*doc*/, int /*httpStatus*/, qint64 /*serverEpoch*/, const std::optional<ApiError>& err) {
            if (cb) cb(err);
        });
}

QPointer<QNetworkReply> MinifluxClient::saveArticleToIntegration(const QString& url, const QString& apiKey, qint64 entryId, QObject* ctx, VoidCallback cb)
{
    const QString endpoint = QStringLiteral("/v1/entries/%1/save").arg(entryId);
    return postJson(url, endpoint, apiKey, QByteArrayLiteral("{}"), kDefaultTimeoutMs, ctx,
        [cb = std::move(cb)](const QJsonDocument& /*doc*/, int /*httpStatus*/, qint64 /*serverEpoch*/, const std::optional<ApiError>& err) {
            if (cb) cb(err);
        });
}

QPointer<QNetworkReply> MinifluxClient::fetchArticleContent(const QString& url, const QString& apiKey, qint64 entryId, QObject* ctx, StringCallback cb)
{
    const QString endpoint = QStringLiteral("/v1/entries/%1/fetch-content").arg(entryId);
    return getJson(url, endpoint, apiKey, kDefaultTimeoutMs, ctx,
        [cb = std::move(cb)](const QJsonDocument& doc, int httpStatus, qint64 /*serverEpoch*/, const std::optional<ApiError>& err) {
            if (err) {
                if (cb) cb(QString{}, err);
                return;
            }
            if (!doc.isObject()) {
                if (cb) cb(QString{}, makeUnexpectedJsonError(httpStatus, tr("Expected JSON object for article content.")));
                return;
            }

            if (cb) cb(doc.object().value(QLatin1String("content")).toString(), std::nullopt);
        });
}

QPointer<QNetworkReply> MinifluxClient::fetchFeedIcon(const QString& url, const QString& apiKey, qint64 feedId, QObject* ctx, StringCallback cb)
{
    const QString endpoint = QStringLiteral("/v1/feeds/%1/icon").arg(feedId);
    return getJson(url, endpoint, apiKey, kIconTimeoutMs, ctx,
        [cb = std::move(cb)](const QJsonDocument& doc, int httpStatus, qint64 /*serverEpoch*/, const std::optional<ApiError>& err) {
            if (err) {
                if (cb) cb(QString{}, err);
                return;
            }
            if (!doc.isObject()) {
                if (cb) cb(QString{}, makeUnexpectedJsonError(httpStatus, tr("Expected JSON object for feed icon.")));
                return;
            }

            const QString data = doc.object().value(QLatin1String("data")).toString();
            if (data.isEmpty()) {
                if (cb) cb(QString{}, makeUnexpectedJsonError(httpStatus, tr("Feed icon data is empty.")));
                return;
            }

            if (cb) cb(data, std::nullopt);
        });
}
