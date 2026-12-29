// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QHash>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QUrlQuery>
#include <functional>
#include <optional>
#include "DatabaseManager.h"
#include "NetworkManager.h"

class QJsonDocument;

struct ApiError {
    int httpStatus = 0;
    bool isNetworkError = false;
    bool isAuthError = false;
    bool isTerminal = false;
    QString message;
};

struct EntriesPage {
    QList<Article> entries;
    int total = 0;
    qint64 serverEpoch = 0;
    qint64 maxEntryId = 0;
};

class MinifluxClient : public QObject
{
    Q_OBJECT
public:
    using CategoriesCallback = std::function<void(const QList<Category>& categories, qint64 serverEpoch, const std::optional<ApiError>& error)>;
    using FeedsCallback = std::function<void(const QList<Feed>& feeds, qint64 serverEpoch, const std::optional<ApiError>& error)>;
    using CountersCallback = std::function<void(const QHash<qint64, int>& unreads, qint64 serverEpoch, const std::optional<ApiError>& error)>;
    using EntryCallback = std::function<void(const Article& entry, const std::optional<ApiError>& error)>;
    using EntriesPageCallback = std::function<void(const EntriesPage& page, const std::optional<ApiError>& error)>;
    using VoidCallback = std::function<void(const std::optional<ApiError>& error)>;
    using StringCallback = std::function<void(const QString& value, const std::optional<ApiError>& error)>;

    explicit MinifluxClient(QObject *parent = nullptr);

    QPointer<QNetworkReply> fetchCategories(const QString& url, const QString& apiKey, QObject* ctx, CategoriesCallback cb);
    QPointer<QNetworkReply> fetchFeeds(const QString& url, const QString& apiKey, QObject* ctx, FeedsCallback cb);
    QPointer<QNetworkReply> fetchFeedCounters(const QString& url, const QString& apiKey, QObject* ctx, CountersCallback cb);
    QPointer<QNetworkReply> fetchEntry(const QString& url, const QString& apiKey, qint64 entryId, QObject* ctx, EntryCallback cb);
    QPointer<QNetworkReply> fetchEntriesPage(const QString& url, const QString& apiKey, const QString& endpointPath, const QUrlQuery& query, QObject* ctx, EntriesPageCallback cb);
    QPointer<QNetworkReply> updateArticlesStatus(const QString& url, const QString& apiKey, const QList<qint64>& entryIds, const QString& status, QObject* ctx, VoidCallback cb);
    QPointer<QNetworkReply> toggleArticleBookmark(const QString& url, const QString& apiKey, qint64 entryId, QObject* ctx, VoidCallback cb);
    QPointer<QNetworkReply> saveArticleToIntegration(const QString& url, const QString& apiKey, qint64 entryId, QObject* ctx, VoidCallback cb);
    QPointer<QNetworkReply> fetchArticleContent(const QString& url, const QString& apiKey, qint64 entryId, QObject* ctx, StringCallback cb);
    QPointer<QNetworkReply> fetchFeedIcon(const QString& url, const QString& apiKey, qint64 feedId, QObject* ctx, StringCallback cb);

private:
    enum class HttpMethod { Get, Put, Post };
    using JsonCallback = std::function<void(const QJsonDocument& doc, int httpStatus, qint64 serverEpoch, const std::optional<ApiError>& error)>;

    std::optional<QNetworkRequest> makeRequest(const QString& url, const QString& endpoint, const QString& apiKey, int timeoutMs = 45000);

    QPointer<QNetworkReply> getJson(const QString& url, const QString& endpoint, const QString& apiKey, int timeoutMs, QObject* ctx, JsonCallback cb);
    QPointer<QNetworkReply> putJson(const QString& url, const QString& endpoint, const QString& apiKey, const QByteArray& body, int timeoutMs, QObject* ctx, JsonCallback cb);
    QPointer<QNetworkReply> postJson(const QString& url, const QString& endpoint, const QString& apiKey, const QByteArray& body, int timeoutMs, QObject* ctx, JsonCallback cb);
    QPointer<QNetworkReply> sendJsonRequest(HttpMethod method, const QString& url, const QString& endpoint, const QString& apiKey, const QByteArray& body, int timeoutMs, QObject* ctx, JsonCallback cb);
};
