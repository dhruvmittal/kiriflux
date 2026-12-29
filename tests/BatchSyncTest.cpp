#include <QtTest>
#include <QTcpServer>
#include <QTcpSocket>
#include <QSignalSpy>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QLocale>
#include <QPointer>
#include <QTimeZone>
#include <QUrlQuery>
#include <functional>
#include <memory>
#include "../src/core/DatabaseManager.h"
#include "../src/core/MinifluxClient.h"
#include "../src/core/SyncEngine.h"
#include "kiriflux.h"

namespace {

constexpr qint64 kFixedServerEpoch = 1797508800; // 2026-12-17T12:00:00Z

QByteArray formatHttpDate(qint64 epoch)
{
    const QDateTime dt = QDateTime::fromSecsSinceEpoch(epoch, QTimeZone::utc());
    return QLocale::c().toString(dt, QStringLiteral("ddd, dd MMM yyyy HH:mm:ss 'GMT'")).toLatin1();
}

struct HttpRequest {
    QByteArray method;
    QByteArray target;
    QString path;
    QUrlQuery query;
    QMap<QByteArray, QByteArray> headers;
    QByteArray body;
};

struct HttpResponse {
    int statusCode = 200;
    QByteArray body;
    QByteArray contentType = "application/json";
    QByteArray dateHeader = formatHttpDate(kFixedServerEpoch);
};

class LocalMinifluxStub : public QObject
{
public:
    using Responder = std::function<void(const HttpResponse&)>;
    using AsyncHandler = std::function<void(const HttpRequest&, Responder)>;
    using SyncHandler = std::function<HttpResponse(const HttpRequest&)>;

    QTcpServer server;
    QList<HttpRequest> requests;
    SyncHandler handler;
    AsyncHandler asyncHandler;

    bool start()
    {
        connect(&server, &QTcpServer::newConnection, this, [this]() {
            while (QTcpSocket *sock = server.nextPendingConnection()) {
                auto buf = std::make_shared<QByteArray>();
                auto handled = std::make_shared<bool>(false);
                QPointer<QTcpSocket> sockPtr(sock);

                connect(sock, &QTcpSocket::readyRead, sock, [this, sockPtr, buf, handled]() {
                    if (!sockPtr || *handled) {
                        return;
                    }
                    buf->append(sockPtr->readAll());
                    const int hdrEnd = buf->indexOf("\r\n\r\n");
                    if (hdrEnd == -1) {
                        return;
                    }

                    const QList<QByteArray> lines = buf->left(hdrEnd).split('\n');
                    if (lines.isEmpty()) {
                        return;
                    }
                    const QList<QByteArray> parts = lines[0].trimmed().split(' ');

                    HttpRequest req;
                    req.method = parts.value(0);
                    req.target = parts.value(1);
                    const QUrl targetUrl = QUrl::fromEncoded("http://stub" + req.target);
                    req.path = targetUrl.path();
                    req.query = QUrlQuery(targetUrl.query());

                    int contentLength = 0;
                    for (int i = 1; i < lines.size(); ++i) {
                        const int colon = lines[i].indexOf(':');
                        if (colon > 0) {
                            const QByteArray key = lines[i].left(colon).trimmed().toLower();
                            const QByteArray val = lines[i].mid(colon + 1).trimmed();
                            req.headers.insert(key, val);
                            if (key == "content-length") {
                                contentLength = val.toInt();
                            }
                        }
                    }

                    if (buf->size() < hdrEnd + 4 + contentLength) {
                        return;
                    }
                    *handled = true;
                    req.body = buf->mid(hdrEnd + 4, contentLength);
                    requests.append(req);

                    auto sendResponse = [sockPtr](const HttpResponse& resp) {
                        if (!sockPtr || sockPtr->state() != QAbstractSocket::ConnectedState) {
                            return;
                        }
                        QByteArray statusText = "OK";
                        if (resp.statusCode == 204) statusText = "No Content";
                        else if (resp.statusCode == 400) statusText = "Bad Request";
                        else if (resp.statusCode == 401) statusText = "Unauthorized";
                        else if (resp.statusCode == 403) statusText = "Forbidden";
                        else if (resp.statusCode == 404) statusText = "Not Found";
                        else if (resp.statusCode >= 500) statusText = "Internal Server Error";

                        QByteArray raw = "HTTP/1.1 " + QByteArray::number(resp.statusCode) + " " + statusText + "\r\n";
                        if (!resp.dateHeader.isEmpty()) {
                            raw += "Date: " + resp.dateHeader + "\r\n";
                        }
                        if (resp.statusCode != 204) {
                            raw += "Content-Type: " + resp.contentType + "\r\n";
                            raw += "Content-Length: " + QByteArray::number(resp.body.size()) + "\r\n";
                        }
                        raw += "Connection: close\r\n\r\n";
                        if (resp.statusCode != 204) {
                            raw += resp.body;
                        }
                        sockPtr->write(raw);
                        sockPtr->flush();
                        sockPtr->disconnectFromHost();
                        sockPtr->deleteLater();
                    };

                    if (asyncHandler) {
                        asyncHandler(req, sendResponse);
                    } else {
                        const HttpResponse resp = handler ? handler(req) : HttpResponse{200, "{}"};
                        sendResponse(resp);
                    }
                });
            }
        });
        return server.listen(QHostAddress::LocalHost, 0);
    }

    QString baseUrl() const
    {
        return QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort());
    }
};

QByteArray makeEntryJson(qint64 id, qint64 feedId, const QString& title, const QString& status, bool starred, const QString& publishedAt = QStringLiteral("2026-04-07T12:00:00Z"), const QString& content = QStringLiteral("<p>Body</p>"), const QString& url = {})
{
    QJsonObject obj;
    obj[QStringLiteral("id")] = qlonglong(id);
    obj[QStringLiteral("feed_id")] = qlonglong(feedId);
    obj[QStringLiteral("title")] = title;
    obj[QStringLiteral("author")] = QStringLiteral("Author");
    obj[QStringLiteral("content")] = content;
    obj[QStringLiteral("url")] = url.isEmpty() ? QStringLiteral("https://example.com/articles/%1").arg(id) : url;
    obj[QStringLiteral("published_at")] = publishedAt;
    obj[QStringLiteral("status")] = status;
    obj[QStringLiteral("starred")] = starred;
    return QJsonDocument(obj).toJson(QJsonDocument::Compact);
}

QByteArray makeEntriesPageJson(const QList<QByteArray>& entryJsons, int total = -1)
{
    QByteArray out = "{\"total\":";
    out += QByteArray::number(total >= 0 ? total : entryJsons.size());
    out += ",\"entries\":[";
    for (int i = 0; i < entryJsons.size(); ++i) {
        if (i > 0) out += ',';
        out += entryJsons.at(i);
    }
    out += "]}";
    return out;
}

Article makeLocalArticle(qint64 id, qint64 feedId, ArticleStatus status = ArticleStatus::Unread, bool starred = false)
{
    Article a;
    a.id = id;
    a.feedId = feedId;
    a.title = QStringLiteral("Article %1").arg(id);
    a.author = QStringLiteral("Author");
    a.content = QStringLiteral("<p>Body</p>");
    a.url = QStringLiteral("https://example.com/%1").arg(id);
    a.publishedAt = QDateTime::fromString(QStringLiteral("2026-04-07T12:00:00Z"), Qt::ISODate);
    a.status = status;
    a.starred = starred;
    return a;
}

void seedBasicFeed(qint64 feedId = 10, qint64 categoryId = 1)
{
    DatabaseManager::instance().saveCategories({{categoryId, QStringLiteral("Tech"), 0}}, false);
    DatabaseManager::instance().saveFeeds({{feedId, QStringLiteral("Feed %1").arg(feedId), QStringLiteral("https://a.example"), QStringLiteral("https://a.example/rss"), categoryId, 0, 0, false}}, false);
}

} // namespace

class BatchSyncTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanupTestCase();

    void testDurableOutboxAndRestartSurvival();
    void testIdempotentBookmarkReadBeforeToggle();
    void testAbaPushVsEditRace();
    void testErrorClassification();
    void testKeysetBootstrap();
    void testKeysetDeltaSyncAndSameSecondTies();
    void testMassReadEscapeHatch();
    void testPostDeltaCountersSelfHeal();
    void testErrorIsolationCancellationAccountSwitchAndCaptivePortal();
    void testIconsFullContentAndLifecycle();
    void testFetchFullContentAutoAndDedup();
    void testForceSyncWaitsForInFlightPush();
    void testClientEdgeCases();
    void testFailedIconBackoffAndNoOpPrefetch();
    void testSaveToIntegration();
};

void BatchSyncTest::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setApplicationName(QStringLiteral("BatchSyncTest"));
    QVERIFY(DatabaseManager::instance().initWithPath(QStringLiteral(":memory:")));
}

void BatchSyncTest::init()
{
    DatabaseManager::instance().clearAllData();
    NetworkManager::instance().clearCache();
    Settings::self()->setApiUrl(QString{});
    Settings::self()->setApiKey(QStringLiteral("test-secret"));
    Settings::self()->setPreFetchImages(false);
    Settings::self()->setUseReaderMode(false);
    Settings::self()->setSyncInterval(30);
}

void BatchSyncTest::cleanupTestCase()
{
    const QString testConfig = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/kirifluxrc");
    QFile::remove(testConfig);
}

void BatchSyncTest::testDurableOutboxAndRestartSurvival()
{
    LocalMinifluxStub stub;
    QVERIFY(stub.start());

    bool return500OnPut = false;
    stub.handler = [&](const HttpRequest& req) -> HttpResponse {
        if (req.method == "PUT" && req.path == "/v1/entries") {
            if (return500OnPut) {
                return {500, "Server Error"};
            }
            return {204, {}};
        }
        if (req.path == "/v1/categories") return {200, R"([{"id":1,"title":"Tech"}])"};
        if (req.path == "/v1/feeds") return {200, R"([{"id":10,"title":"Feed A","site_url":"https://a.example","feed_url":"https://a.example/rss","category":{"id":1}}])"};
        if (req.path == "/v1/entries") return {200, makeEntriesPageJson({}, 0)};
        if (req.path == "/v1/feeds/counters") return {200, R"({"unreads":{}})"};
        return {404, "{}"};
    };

    Settings::self()->setApiUrl(stub.baseUrl());
    Settings::self()->setApiKey(QStringLiteral("batch-secret"));

    seedBasicFeed(10);
    DatabaseManager::instance().saveArticles({
        makeLocalArticle(101, 10, ArticleStatus::Unread),
        makeLocalArticle(102, 10, ArticleStatus::Unread),
        makeLocalArticle(103, 10, ArticleStatus::Unread),
        makeLocalArticle(104, 10, ArticleStatus::Unread),
        makeLocalArticle(105, 10, ArticleStatus::Unread),
        makeLocalArticle(106, 10, ArticleStatus::Read),
    });

    DatabaseManager::instance().markArticlesAsRead({101, 102, 103, 104, 105}, true);
    DatabaseManager::instance().markAsRead(106, false);

    {
        SyncEngine engine;
        engine.setPushChunkSize(3);
        engine.setPushDebounceMs(50);

        QSignalSpy spyStatus(&engine, &SyncEngine::articleStatusUpdated);
        engine.schedulePush();

        QVERIFY(QTest::qWaitFor([&]() { return spyStatus.count() == 6; }, 3000));
        QCOMPARE(DatabaseManager::instance().getPendingActions().size(), 0);

        QList<HttpRequest> putReqs;
        for (const auto& r : stub.requests) {
            if (r.method == "PUT" && r.path == "/v1/entries") {
                putReqs.append(r);
            }
        }
        QCOMPARE(putReqs.size(), 3); // 3 read + 2 read + 1 unread
        QCOMPARE(putReqs[0].headers.value("x-auth-token"), QByteArray("batch-secret"));

        const QJsonObject p0 = QJsonDocument::fromJson(putReqs[0].body).object();
        const QJsonObject p1 = QJsonDocument::fromJson(putReqs[1].body).object();
        const QJsonObject p2 = QJsonDocument::fromJson(putReqs[2].body).object();
        QCOMPARE(p0["status"].toString(), QStringLiteral("read"));
        QCOMPARE(p0["entry_ids"].toArray().size(), 3);
        QCOMPARE(p1["status"].toString(), QStringLiteral("read"));
        QCOMPARE(p1["entry_ids"].toArray().size(), 2);
        QCOMPARE(p2["status"].toString(), QStringLiteral("unread"));
        QCOMPARE(p2["entry_ids"].toArray().size(), 1);
    }

    // Restart survival across SyncEngine destruction on HTTP 500
    stub.requests.clear();
    return500OnPut = true;
    DatabaseManager::instance().markAsRead(101, false);
    DatabaseManager::instance().markAsRead(102, true);
    QCOMPARE(DatabaseManager::instance().getPendingActions().size(), 2);

    {
        SyncEngine engine1;
        engine1.setPushChunkSize(3);
        engine1.setPushDebounceMs(50);
        QSignalSpy spyFinished(&engine1, &SyncEngine::syncFinished);
        engine1.forceSync();
        QVERIFY(spyFinished.wait(3000));
        QCOMPARE(spyFinished.at(0).at(0).toBool(), false);
        QCOMPARE(DatabaseManager::instance().getPendingActions().size(), 2);
    }

    // Create new SyncEngine instance, restore 204, verify outbox drains on next sync
    return500OnPut = false;
    stub.requests.clear();
    {
        SyncEngine engine2;
        engine2.setPushChunkSize(3);
        engine2.setPushDebounceMs(50);
        QSignalSpy spyFinished(&engine2, &SyncEngine::syncFinished);
        engine2.forceSync();
        QVERIFY(spyFinished.wait(3000));
        QCOMPARE(spyFinished.at(0).at(0).toBool(), true);
        QCOMPARE(DatabaseManager::instance().getPendingActions().size(), 0);
    }
}

void BatchSyncTest::testIdempotentBookmarkReadBeforeToggle()
{
    LocalMinifluxStub stub;
    QVERIFY(stub.start());

    bool entry501StarredOnServer = false;
    bool fail501Put = false;
    int bookmarkPutCount500 = 0;
    int bookmarkPutCount501 = 0;
    int bookmarkPutCount502 = 0;

    stub.handler = [&](const HttpRequest& req) -> HttpResponse {
        if (req.method == "GET" && req.path == "/v1/entries/500") {
            return {200, makeEntryJson(500, 10, QStringLiteral("E500"), QStringLiteral("unread"), false)};
        }
        if (req.method == "PUT" && req.path == "/v1/entries/500/bookmark") {
            bookmarkPutCount500++;
            return {204, {}};
        }
        if (req.method == "GET" && req.path == "/v1/entries/501") {
            return {200, makeEntryJson(501, 10, QStringLiteral("E501"), QStringLiteral("unread"), entry501StarredOnServer)};
        }
        if (req.method == "PUT" && req.path == "/v1/entries/501/bookmark") {
            bookmarkPutCount501++;
            if (fail501Put) {
                entry501StarredOnServer = true; // Server flipped state right before timeout/500!
                return {500, "Timeout/Error"};
            }
            return {204, {}};
        }
        if (req.method == "GET" && req.path == "/v1/entries/502") {
            return {404, "{}"};
        }
        if (req.method == "PUT" && req.path == "/v1/entries/502/bookmark") {
            bookmarkPutCount502++;
            return {204, {}};
        }
        return {404, "{}"};
    };

    Settings::self()->setApiUrl(stub.baseUrl());
    seedBasicFeed(10);
    DatabaseManager::instance().saveArticles({
        makeLocalArticle(500, 10, ArticleStatus::Unread, false),
        makeLocalArticle(501, 10, ArticleStatus::Unread, false),
        makeLocalArticle(502, 10, ArticleStatus::Unread, false),
    });

    SyncEngine engine;
    engine.setPushDebounceMs(50);

    // Case A: normal star toggle
    QSignalSpy spyBookmark(&engine, &SyncEngine::articleBookmarkToggled);
    DatabaseManager::instance().toggleStar(500, true);
    engine.schedulePush();
    QVERIFY(spyBookmark.wait(3000));
    QCOMPARE(spyBookmark.at(0).at(0).toLongLong(), qint64(500));
    QCOMPARE(bookmarkPutCount500, 1);
    QCOMPARE(DatabaseManager::instance().getPendingActions().size(), 0);

    // Case B: server flipped starred=true before returning 500 -> retry reads GET=true, skips PUT!
    fail501Put = true;
    DatabaseManager::instance().toggleStar(501, true);
    engine.schedulePush();
    QVERIFY(QTest::qWaitFor([&]() { return bookmarkPutCount501 == 1; }, 3000));
    QTest::qWait(80);
    QCOMPARE(DatabaseManager::instance().getPendingActions().size(), 1);

    fail501Put = false;
    engine.schedulePush();
    QVERIFY(QTest::qWaitFor([&]() { return DatabaseManager::instance().getPendingActions().isEmpty(); }, 3000));
    QCOMPARE(bookmarkPutCount501, 1); // No reverse-flip PUT!

    // Case C: GET 404 drops pending row cleanly
    DatabaseManager::instance().toggleStar(502, true);
    engine.schedulePush();
    QVERIFY(QTest::qWaitFor([&]() { return DatabaseManager::instance().getPendingActions().isEmpty(); }, 3000));
    QCOMPARE(bookmarkPutCount502, 0);
}

void BatchSyncTest::testAbaPushVsEditRace()
{
    LocalMinifluxStub stub;
    QVERIFY(stub.start());

    LocalMinifluxStub::Responder heldPutResponder;
    QList<QJsonObject> putPayloads;

    stub.asyncHandler = [&](const HttpRequest& req, LocalMinifluxStub::Responder respond) {
        if (req.method == "PUT" && req.path == "/v1/entries") {
            putPayloads.append(QJsonDocument::fromJson(req.body).object());
            if (putPayloads.size() == 1) {
                heldPutResponder = respond;
                return; // Hold first PUT!
            }
            respond({204, {}});
            return;
        }
        respond({404, "{}"});
    };

    Settings::self()->setApiUrl(stub.baseUrl());
    seedBasicFeed(10);
    DatabaseManager::instance().saveArticles({makeLocalArticle(101, 10, ArticleStatus::Unread)});

    SyncEngine engine;
    engine.setPushDebounceMs(50);

    DatabaseManager::instance().markAsRead(101, true); // rev=1, desired=read
    engine.schedulePush();

    QVERIFY(QTest::qWaitFor([&]() { return static_cast<bool>(heldPutResponder); }, 3000));

    // Mutate same article back to unread while first PUT is in flight
    DatabaseManager::instance().markAsRead(101, false); // rev=2, desired=unread
    engine.schedulePush();

    // Release 204 for first PUT
    heldPutResponder({204, {}});
    heldPutResponder = nullptr;

    QVERIFY(QTest::qWaitFor([&]() {
        return putPayloads.size() == 2 && DatabaseManager::instance().getPendingActions().isEmpty();
    }, 3000));

    QCOMPARE(putPayloads[0]["status"].toString(), QStringLiteral("read"));
    QCOMPARE(putPayloads[1]["status"].toString(), QStringLiteral("unread"));
    QCOMPARE(putPayloads[1]["entry_ids"].toArray().at(0).toInteger(), qint64(101));
}

void BatchSyncTest::testErrorClassification()
{
    LocalMinifluxStub stub;
    QVERIFY(stub.start());

    int putStatusCode = 400;
    stub.handler = [&](const HttpRequest& req) -> HttpResponse {
        if (req.method == "PUT" && req.path == "/v1/entries") {
            return {putStatusCode, "Error"};
        }
        return {404, "{}"};
    };

    Settings::self()->setApiUrl(stub.baseUrl());
    seedBasicFeed(10);
    DatabaseManager::instance().saveArticles({makeLocalArticle(101, 10, ArticleStatus::Unread)});

    SyncEngine engine;
    engine.setPushDebounceMs(50);

    // 400 drops row
    putStatusCode = 400;
    DatabaseManager::instance().markAsRead(101, true);
    engine.schedulePush();
    QVERIFY(QTest::qWaitFor([&]() { return DatabaseManager::instance().getPendingActions().isEmpty(); }, 3000));

    // 404 drops row
    putStatusCode = 404;
    DatabaseManager::instance().markAsRead(101, false);
    engine.schedulePush();
    QVERIFY(QTest::qWaitFor([&]() { return DatabaseManager::instance().getPendingActions().isEmpty(); }, 3000));

    // 401 halts sync, emits syncError, keeps row
    putStatusCode = 401;
    DatabaseManager::instance().markAsRead(101, true);
    {
        QSignalSpy spyError(&engine, &SyncEngine::syncError);
        QSignalSpy spyFinished(&engine, &SyncEngine::syncFinished);
        engine.forceSync();
        QVERIFY(spyFinished.wait(3000));
        QCOMPARE(spyFinished.at(0).at(0).toBool(), false);
        QCOMPARE(spyError.count(), 1);
        QCOMPARE(DatabaseManager::instance().getPendingActions().size(), 1);
    }

    // 500 keeps row for retry and halts sync
    putStatusCode = 500;
    {
        QSignalSpy spyFinished(&engine, &SyncEngine::syncFinished);
        engine.forceSync();
        QVERIFY(spyFinished.wait(3000));
        QCOMPARE(spyFinished.at(0).at(0).toBool(), false);
        QCOMPARE(DatabaseManager::instance().getPendingActions().size(), 1);
    }
}

void BatchSyncTest::testKeysetBootstrap()
{
    LocalMinifluxStub stub;
    QVERIFY(stub.start());

    // Confirm Welcome row (-1) exists initially after clearAllData + re-init or manual insert
    DatabaseManager::instance().saveArticles({makeLocalArticle(-1, -1, ArticleStatus::Unread)});
    QVERIFY(DatabaseManager::instance().getArticleById(-1).has_value());

    // Also seed a stale unread (999) and stale starred (888) to verify reconciliation during bootstrap
    seedBasicFeed(10);
    DatabaseManager::instance().saveArticles({
        makeLocalArticle(999, 10, ArticleStatus::Unread, false),
        makeLocalArticle(888, 10, ArticleStatus::Read, true),
    });

    stub.handler = [&](const HttpRequest& req) -> HttpResponse {
        if (req.path == "/v1/categories") {
            return {200, R"([{"id":1,"title":"Longform"}])"};
        }
        if (req.path == "/v1/feeds") {
            return {200, R"([{"id":10,"title":"Essay Feed","site_url":"https://a.example","feed_url":"https://a.example/rss","category":{"id":1}}])"};
        }
        if (req.path == "/v1/entries" && req.query.queryItemValue("status") == "unread") {
            const QString afterId = req.query.queryItemValue("after_entry_id");
            if (afterId.isEmpty()) {
                return {200, makeEntriesPageJson({
                    makeEntryJson(10, 10, QStringLiteral("Old 1"), QStringLiteral("unread"), false, QStringLiteral("2020-01-01T00:00:00Z")),
                    makeEntryJson(20, 10, QStringLiteral("Old 2"), QStringLiteral("unread"), false, QStringLiteral("2021-01-01T00:00:00Z")),
                    makeEntryJson(30, 10, QStringLiteral("Old 3"), QStringLiteral("unread"), false, QStringLiteral("2022-01-01T00:00:00Z")),
                }, 7)};
            }
            if (afterId == QLatin1String("30")) {
                return {200, makeEntriesPageJson({
                    makeEntryJson(40, 10, QStringLiteral("Old 4"), QStringLiteral("unread"), false, QStringLiteral("2023-01-01T00:00:00Z")),
                    makeEntryJson(50, 10, QStringLiteral("Old 5"), QStringLiteral("unread"), false, QStringLiteral("2024-01-01T00:00:00Z")),
                    makeEntryJson(60, 10, QStringLiteral("Old 6"), QStringLiteral("unread"), false, QStringLiteral("2025-01-01T00:00:00Z")),
                }, 7)};
            }
            if (afterId == QLatin1String("60")) {
                return {200, makeEntriesPageJson({
                    makeEntryJson(70, 10, QStringLiteral("Old 7"), QStringLiteral("unread"), false, QStringLiteral("2026-01-01T00:00:00Z")),
                }, 7)};
            }
        }
        if (req.path == "/v1/entries" && req.query.queryItemValue("starred") == "1") {
            return {200, makeEntriesPageJson({
                makeEntryJson(80, 10, QStringLiteral("Star 1"), QStringLiteral("read"), true, QStringLiteral("2025-06-01T00:00:00Z")),
                makeEntryJson(90, 10, QStringLiteral("Star 2"), QStringLiteral("read"), true, QStringLiteral("2025-07-01T00:00:00Z")),
            }, 2)};
        }
        return {404, "{}"};
    };

    Settings::self()->setApiUrl(stub.baseUrl());
    SyncEngine engine;
    engine.setPageLimit(3);

    QSignalSpy spyFinished(&engine, &SyncEngine::syncFinished);
    QSignalSpy spyUpdated(&engine, &SyncEngine::articlesUpdated);
    engine.forceSync();

    QVERIFY(spyFinished.wait(3000));
    QCOMPARE(spyFinished.at(0).at(0).toBool(), true);
    QCOMPARE(spyUpdated.count(), 1);

    // Check unread pagination queries
    QList<HttpRequest> unreadReqs;
    for (const auto& r : stub.requests) {
        if (r.path == "/v1/entries" && r.query.queryItemValue("status") == "unread") {
            unreadReqs.append(r);
        }
    }
    QCOMPARE(unreadReqs.size(), 3);
    QVERIFY(!unreadReqs[0].query.hasQueryItem("after_entry_id"));
    QCOMPARE(unreadReqs[0].query.queryItemValue("order"), QStringLiteral("id"));
    QCOMPARE(unreadReqs[0].query.queryItemValue("direction"), QStringLiteral("asc"));
    QCOMPARE(unreadReqs[0].query.queryItemValue("limit"), QStringLiteral("3"));
    QCOMPARE(unreadReqs[1].query.queryItemValue("after_entry_id"), QStringLiteral("30"));
    QCOMPARE(unreadReqs[2].query.queryItemValue("after_entry_id"), QStringLiteral("60"));

    // Verify all 9 articles persisted, Welcome removed, stale items reconciled
    for (qint64 id : {10, 20, 30, 40, 50, 60, 70}) {
        auto a = DatabaseManager::instance().getArticleById(id);
        QVERIFY(a.has_value());
        QCOMPARE(a->status, ArticleStatus::Unread);
    }
    for (qint64 id : {80, 90}) {
        auto a = DatabaseManager::instance().getArticleById(id);
        QVERIFY(a.has_value());
        QCOMPARE(a->status, ArticleStatus::Read);
        QVERIFY(a->starred);
    }
    QVERIFY(!DatabaseManager::instance().getArticleById(-1).has_value());
    QCOMPARE(DatabaseManager::instance().getArticleById(999)->status, ArticleStatus::Read);
    QCOMPARE(DatabaseManager::instance().getArticleById(888)->starred, false);

    QCOMPARE(DatabaseManager::instance().getSyncState(QStringLiteral("sync_cursor")).toLongLong(), kFixedServerEpoch - 5);
    QCOMPARE(DatabaseManager::instance().getSyncState(QStringLiteral("account_url")), stub.baseUrl());
}

void BatchSyncTest::testKeysetDeltaSyncAndSameSecondTies()
{
    LocalMinifluxStub stub;
    QVERIFY(stub.start());

    seedBasicFeed(10);
    DatabaseManager::instance().saveArticles({
        makeLocalArticle(10, 10, ArticleStatus::Unread, false),
        makeLocalArticle(20, 10, ArticleStatus::Unread, false),
        makeLocalArticle(30, 10, ArticleStatus::Unread, false),
        makeLocalArticle(40, 10, ArticleStatus::Unread, false),
        makeLocalArticle(50, 10, ArticleStatus::Unread, false),
        makeLocalArticle(60, 10, ArticleStatus::Read, true),
    });
    DatabaseManager::instance().setSyncState(QStringLiteral("sync_cursor"), QStringLiteral("1000"));
    DatabaseManager::instance().setSyncState(QStringLiteral("account_url"), stub.baseUrl());

    bool emptyDeltaMode = false;
    stub.handler = [&](const HttpRequest& req) -> HttpResponse {
        if (req.path == "/v1/categories") return {200, R"([{"id":1,"title":"Tech"}])"};
        if (req.path == "/v1/feeds") return {200, R"([{"id":10,"title":"Feed 10","site_url":"https://a.example","feed_url":"https://a.example/rss","category":{"id":1}}])"};
        if (req.path == "/v1/feeds/counters") return {200, R"({"unreads":{"10":2}})"};
        if (req.path == "/v1/entries" && req.query.hasQueryItem("changed_after")) {
            if (emptyDeltaMode) {
                return {200, makeEntriesPageJson({}, 0)};
            }
            const QString afterId = req.query.queryItemValue("after_entry_id");
            if (afterId.isEmpty()) {
                return {200, makeEntriesPageJson({
                    makeEntryJson(10, 10, QStringLiteral("Article 10"), QStringLiteral("read"), false),
                    makeEntryJson(20, 10, QStringLiteral("Article 20"), QStringLiteral("read"), false),
                    makeEntryJson(30, 10, QStringLiteral("Article 30"), QStringLiteral("read"), false),
                }, 7)};
            }
            if (afterId == QLatin1String("30")) {
                return {200, makeEntriesPageJson({
                    makeEntryJson(40, 10, QStringLiteral("Article 40"), QStringLiteral("removed"), false),
                    makeEntryJson(60, 10, QStringLiteral("Article 60"), QStringLiteral("read"), false),
                    makeEntryJson(70, 10, QStringLiteral("New Unread 70"), QStringLiteral("unread"), false),
                }, 7)};
            }
            if (afterId == QLatin1String("60") || afterId == QLatin1String("70")) {
                return {200, makeEntriesPageJson({
                    makeEntryJson(75, 10, QStringLiteral("Unseen Old Read 75"), QStringLiteral("read"), false),
                }, 7)};
            }
        }
        return {404, "{}"};
    };

    Settings::self()->setApiUrl(stub.baseUrl());
    SyncEngine engine;
    engine.setPageLimit(3);
    engine.setEscapeHatchThreshold(10);

    {
        QSignalSpy spyFinished(&engine, &SyncEngine::syncFinished);
        engine.forceSync();
        QVERIFY(spyFinished.wait(3000));
        QCOMPARE(spyFinished.at(0).at(0).toBool(), true);
    }

    QList<HttpRequest> deltaReqs;
    for (const auto& r : stub.requests) {
        if (r.path == "/v1/entries" && r.query.hasQueryItem("changed_after")) {
            deltaReqs.append(r);
        }
    }
    QCOMPARE(deltaReqs.size(), 3);
    QCOMPARE(deltaReqs[0].query.queryItemValue("changed_after"), QStringLiteral("1000"));
    QCOMPARE(deltaReqs[0].query.queryItemValue("changed_before"), QString::number(kFixedServerEpoch + 1));
    QCOMPARE(deltaReqs[0].query.queryItemValue("order"), QStringLiteral("id"));
    QCOMPARE(deltaReqs[0].query.queryItemValue("direction"), QStringLiteral("asc"));
    QCOMPARE(deltaReqs[1].query.queryItemValue("after_entry_id"), QStringLiteral("30"));
    QCOMPARE(deltaReqs[2].query.queryItemValue("after_entry_id"), QStringLiteral("70"));

    QCOMPARE(DatabaseManager::instance().getArticleById(10)->status, ArticleStatus::Read);
    QCOMPARE(DatabaseManager::instance().getArticleById(20)->status, ArticleStatus::Read);
    QCOMPARE(DatabaseManager::instance().getArticleById(30)->status, ArticleStatus::Read);
    QCOMPARE(DatabaseManager::instance().getArticleById(40)->status, ArticleStatus::Removed);
    QCOMPARE(DatabaseManager::instance().getArticleById(50)->status, ArticleStatus::Unread);
    QCOMPARE(DatabaseManager::instance().getArticleById(60)->starred, false);
    QCOMPARE(DatabaseManager::instance().getArticleById(70)->status, ArticleStatus::Unread);
    QVERIFY(!DatabaseManager::instance().getArticleById(75).has_value());

    // Zero-change non-manual sync must not emit articlesUpdated
    emptyDeltaMode = true;
    stub.requests.clear();
    {
        QSignalSpy spyFinished(&engine, &SyncEngine::syncFinished);
        QSignalSpy spyUpdated(&engine, &SyncEngine::articlesUpdated);
        engine.startStartupSync();
        QVERIFY(spyFinished.wait(3000));
        QCOMPARE(spyFinished.at(0).at(0).toBool(), true);
        QCOMPARE(spyUpdated.count(), 0);
    }
}

void BatchSyncTest::testMassReadEscapeHatch()
{
    LocalMinifluxStub stub;
    QVERIFY(stub.start());

    seedBasicFeed(10);
    QList<Article> initial;
    for (qint64 id = 1; id <= 10; ++id) {
        initial.append(makeLocalArticle(id, 10, ArticleStatus::Unread, false));
    }
    DatabaseManager::instance().saveArticles(initial);
    DatabaseManager::instance().setSyncState(QStringLiteral("sync_cursor"), QStringLiteral("1000"));
    DatabaseManager::instance().setSyncState(QStringLiteral("account_url"), stub.baseUrl());

    stub.handler = [&](const HttpRequest& req) -> HttpResponse {
        if (req.path == "/v1/categories") return {200, R"([{"id":1,"title":"Tech"}])"};
        if (req.path == "/v1/feeds") return {200, R"([{"id":10,"title":"Feed 10","site_url":"https://a.example","feed_url":"https://a.example/rss","category":{"id":1}}])"};
        if (req.path == "/v1/feeds/counters") return {200, R"({"unreads":{"10":2}})"};
        if (req.path == "/v1/entries" && req.query.hasQueryItem("changed_after")) {
            return {200, makeEntriesPageJson({
                makeEntryJson(1, 10, QStringLiteral("Article 1"), QStringLiteral("read"), false),
                makeEntryJson(2, 10, QStringLiteral("Article 2"), QStringLiteral("read"), false),
                makeEntryJson(3, 10, QStringLiteral("Article 3"), QStringLiteral("read"), false),
            }, 10)};
        }
        if (req.path == "/v1/entries" && req.query.queryItemValue("status") == "unread") {
            return {200, makeEntriesPageJson({
                makeEntryJson(9, 10, QStringLiteral("Article 9"), QStringLiteral("unread"), false),
                makeEntryJson(10, 10, QStringLiteral("Article 10"), QStringLiteral("unread"), false),
            }, 2)};
        }
        if (req.path == "/v1/entries" && req.query.queryItemValue("starred") == "1") {
            return {200, makeEntriesPageJson({
                makeEntryJson(20, 10, QStringLiteral("Newly Starred Read"), QStringLiteral("read"), true),
            }, 1)};
        }
        return {404, "{}"};
    };

    Settings::self()->setApiUrl(stub.baseUrl());
    SyncEngine engine;
    engine.setPageLimit(3);
    engine.setEscapeHatchThreshold(6);

    QSignalSpy spyFinished(&engine, &SyncEngine::syncFinished);
    engine.forceSync();
    QVERIFY(spyFinished.wait(3000));
    QCOMPARE(spyFinished.at(0).at(0).toBool(), true);

    // Must have aborted delta after page 1 (only 1 changed_after request)
    int deltaReqCount = 0;
    for (const auto& r : stub.requests) {
        if (r.path == "/v1/entries" && r.query.hasQueryItem("changed_after")) {
            deltaReqCount++;
        }
    }
    QCOMPARE(deltaReqCount, 1);

    // 1..8 reconciled to Read, 9..10 remain Unread, 20 preserved as Starred Read
    for (qint64 id = 1; id <= 8; ++id) {
        QCOMPARE(DatabaseManager::instance().getArticleById(id)->status, ArticleStatus::Read);
    }
    QCOMPARE(DatabaseManager::instance().getArticleById(9)->status, ArticleStatus::Unread);
    QCOMPARE(DatabaseManager::instance().getArticleById(10)->status, ArticleStatus::Unread);
    auto a20 = DatabaseManager::instance().getArticleById(20);
    QVERIFY(a20.has_value());
    QCOMPARE(a20->status, ArticleStatus::Read);
    QVERIFY(a20->starred);
    QCOMPARE(DatabaseManager::instance().getSyncState(QStringLiteral("sync_cursor")).toLongLong(), kFixedServerEpoch - 5);
}

void BatchSyncTest::testPostDeltaCountersSelfHeal()
{
    LocalMinifluxStub stub;
    QVERIFY(stub.start());

    DatabaseManager::instance().saveCategories({{1, QStringLiteral("Tech"), 0}}, false);
    DatabaseManager::instance().saveFeeds({
        {10, QStringLiteral("Feed A"), QStringLiteral("https://a.example"), QStringLiteral("https://a.example/rss"), 1, 0, 0, false},
        {20, QStringLiteral("Feed B"), QStringLiteral("https://b.example"), QStringLiteral("https://b.example/rss"), 1, 0, 0, false},
        {30, QStringLiteral("Feed C"), QStringLiteral("https://c.example"), QStringLiteral("https://c.example/rss"), 1, 0, 0, false},
    }, false);
    DatabaseManager::instance().saveArticles({
        makeLocalArticle(101, 10, ArticleStatus::Unread),
        makeLocalArticle(102, 10, ArticleStatus::Unread),
        makeLocalArticle(201, 20, ArticleStatus::Unread),
        makeLocalArticle(202, 20, ArticleStatus::Unread),
        makeLocalArticle(203, 20, ArticleStatus::Unread),
        makeLocalArticle(301, 30, ArticleStatus::Unread),
        makeLocalArticle(302, 30, ArticleStatus::Unread),
    });
    DatabaseManager::instance().setSyncState(QStringLiteral("sync_cursor"), QStringLiteral("1000"));
    DatabaseManager::instance().setSyncState(QStringLiteral("account_url"), stub.baseUrl());

    bool return404ForCounters = false;
    bool injectPendingFeed30 = true;

    stub.handler = [&](const HttpRequest& req) -> HttpResponse {
        if (req.path == "/v1/categories") return {200, R"([{"id":1,"title":"Tech"}])"};
        if (req.path == "/v1/feeds") {
            return {200, R"([
                {"id":10,"title":"Feed A","site_url":"https://a.example","feed_url":"https://a.example/rss","category":{"id":1}},
                {"id":20,"title":"Feed B","site_url":"https://b.example","feed_url":"https://b.example/rss","category":{"id":1}},
                {"id":30,"title":"Feed C","site_url":"https://c.example","feed_url":"https://c.example/rss","category":{"id":1}}
            ])"};
        }
        if (req.path == "/v1/entries" && req.query.hasQueryItem("changed_after")) {
            if (injectPendingFeed30) {
                injectPendingFeed30 = false;
                // Simulate an in-flight local mutation on Feed 30 before Phase 3 runs
                DatabaseManager::instance().markAsRead(301, true, true);
            }
            return {200, makeEntriesPageJson({}, 0)};
        }
        if (req.path == "/v1/feeds/counters") {
            if (return404ForCounters) {
                return {404, "{}"};
            }
            return {200, R"({"unreads":{"20":1,"30":99}})"};
        }
        if (req.path == "/v1/feeds/20/entries") {
            return {200, makeEntriesPageJson({
                makeEntryJson(203, 20, QStringLiteral("Article 203"), QStringLiteral("unread"), false),
            }, 1)};
        }
        return {404, "{}"};
    };

    Settings::self()->setApiUrl(stub.baseUrl());
    SyncEngine engine;
    engine.setPageLimit(3);

    {
        QSignalSpy spyFinished(&engine, &SyncEngine::syncFinished);
        engine.forceSync();
        QVERIFY(spyFinished.wait(3000));
        QCOMPARE(spyFinished.at(0).at(0).toBool(), true);
    }

    int feed10Calls = 0;
    int feed20Calls = 0;
    int feed30Calls = 0;
    for (const auto& r : stub.requests) {
        if (r.path == "/v1/feeds/10/entries") feed10Calls++;
        if (r.path == "/v1/feeds/20/entries") feed20Calls++;
        if (r.path == "/v1/feeds/30/entries") feed30Calls++;
    }
    QCOMPARE(feed10Calls, 0); // Server omitted Feed 10 -> zero HTTP calls
    QCOMPARE(feed20Calls, 1);
    QCOMPARE(feed30Calls, 0); // Feed 30 had pending action -> skipped

    QCOMPARE(DatabaseManager::instance().getArticleById(101)->status, ArticleStatus::Read);
    QCOMPARE(DatabaseManager::instance().getArticleById(102)->status, ArticleStatus::Read);
    QCOMPARE(DatabaseManager::instance().getArticleById(201)->status, ArticleStatus::Read);
    QCOMPARE(DatabaseManager::instance().getArticleById(202)->status, ArticleStatus::Read);
    QCOMPARE(DatabaseManager::instance().getArticleById(203)->status, ArticleStatus::Unread);
    QCOMPARE(DatabaseManager::instance().getArticleById(302)->status, ArticleStatus::Unread);

    // 404 on /v1/feeds/counters is non-fatal
    DatabaseManager::instance().clearPendingActions();
    return404ForCounters = true;
    {
        QSignalSpy spyFinished(&engine, &SyncEngine::syncFinished);
        engine.forceSync();
        QVERIFY(spyFinished.wait(3000));
        QCOMPARE(spyFinished.at(0).at(0).toBool(), true);
    }
}

void BatchSyncTest::testErrorIsolationCancellationAccountSwitchAndCaptivePortal()
{
    // A: fetchFullContent HTTP 500 during active held sync must not abort sync
    {
        LocalMinifluxStub stub;
        QVERIFY(stub.start());

        LocalMinifluxStub::Responder heldCatResponder;
        stub.asyncHandler = [&](const HttpRequest& req, LocalMinifluxStub::Responder respond) {
            if (req.path == "/v1/categories") {
                heldCatResponder = respond;
                return;
            }
            if (req.path == "/v1/entries/500/fetch-content") {
                respond({500, "Upstream error"});
                return;
            }
            if (req.path == "/v1/feeds") {
                respond({200, R"([{"id":10,"title":"Feed 10","site_url":"https://a.example","feed_url":"https://a.example/rss","category":{"id":1}}])"});
                return;
            }
            if (req.path == "/v1/entries") {
                respond({200, makeEntriesPageJson({}, 0)});
                return;
            }
            respond({404, "{}"});
        };

        Settings::self()->setApiUrl(stub.baseUrl());
        SyncEngine engine;
        QSignalSpy spyFinished(&engine, &SyncEngine::syncFinished);
        QSignalSpy spyError(&engine, &SyncEngine::syncError);

        engine.forceSync();
        QVERIFY(QTest::qWaitFor([&]() { return static_cast<bool>(heldCatResponder); }, 3000));
        QVERIFY(engine.isSyncing());

        engine.fetchFullContent(500);
        QVERIFY(QTest::qWaitFor([&]() {
            for (const auto& r : stub.requests) {
                if (r.path == "/v1/entries/500/fetch-content") return true;
            }
            return false;
        }, 3000));
        QTest::qWait(50);
        QVERIFY(engine.isSyncing());
        QCOMPARE(spyFinished.count(), 0);
        QCOMPARE(spyError.count(), 0);

        heldCatResponder({200, R"([{"id":1,"title":"Tech"}])"});
        QVERIFY(spyFinished.wait(3000));
        QCOMPARE(spyFinished.at(0).at(0).toBool(), true);
        QVERIFY(!engine.isSyncing());
    }

    // B: resetAndResync cancels active sync; 401 keeps local DB; 200 clears DB & skips old outbox
    {
        DatabaseManager::instance().clearAllData();
        seedBasicFeed(10);
        DatabaseManager::instance().saveArticles({makeLocalArticle(101, 10, ArticleStatus::Unread)});
        DatabaseManager::instance().markAsRead(101, true); // creates pending action

        LocalMinifluxStub stub;
        QVERIFY(stub.start());
        int feedsStatus = 401;
        LocalMinifluxStub::Responder heldCat;

        stub.asyncHandler = [&](const HttpRequest& req, LocalMinifluxStub::Responder respond) {
            if (req.path == "/v1/categories") {
                if (!heldCat) {
                    heldCat = respond; // hold first sync
                    return;
                }
                respond({200, R"([{"id":2,"title":"Fresh"}])"});
                return;
            }
            if (req.path == "/v1/feeds") {
                if (feedsStatus == 401) {
                    respond({401, "Unauthorized"});
                } else {
                    respond({200, R"([{"id":20,"title":"Fresh Feed","site_url":"https://f.example","feed_url":"https://f.example/rss","category":{"id":2}}])"});
                }
                return;
            }
            if (req.path == "/v1/entries" && req.method == "GET") {
                if (req.query.queryItemValue("status") == "unread") {
                    respond({200, makeEntriesPageJson({makeEntryJson(201, 20, QStringLiteral("Fresh 201"), QStringLiteral("unread"), false)}, 1)});
                    return;
                }
                respond({200, makeEntriesPageJson({}, 0)});
                return;
            }
            respond({200, "{}"});
        };

        Settings::self()->setApiUrl(stub.baseUrl());
        SyncEngine engine;
        engine.forceSync();
        QVERIFY(QTest::qWaitFor([&]() { return static_cast<bool>(heldCat); }, 3000));

        // 401 during resetAndResync must NOT wipe local DB
        {
            QSignalSpy spyFinished(&engine, &SyncEngine::syncFinished);
            engine.resetAndResync();
            QVERIFY(spyFinished.wait(3000));
            QCOMPARE(spyFinished.at(0).at(0).toBool(), false);
            QVERIFY(DatabaseManager::instance().getArticleById(101).has_value());
            QCOMPARE(DatabaseManager::instance().getAllFeeds().size(), 1);
        }

        // Now auth succeeds -> wipes old DB without pushing old pending actions
        feedsStatus = 200;
        stub.requests.clear();
        {
            QSignalSpy spyFinished(&engine, &SyncEngine::syncFinished);
            engine.resetAndResync();
            QVERIFY(spyFinished.wait(3000));
            QCOMPARE(spyFinished.at(0).at(0).toBool(), true);
        }

        for (const auto& r : stub.requests) {
            QVERIFY(!(r.method == "PUT" && r.path == "/v1/entries"));
        }
        QVERIFY(!DatabaseManager::instance().getArticleById(101).has_value());
        QVERIFY(DatabaseManager::instance().getArticleById(201).has_value());
        QCOMPARE(DatabaseManager::instance().getPendingActions().size(), 0);
    }

    // C: Account switch discards Server A pending actions, clears DB, bootstraps Server B + onSettingsSaved
    {
        DatabaseManager::instance().clearAllData();
        LocalMinifluxStub stubB;
        QVERIFY(stubB.start());
        stubB.handler = [&](const HttpRequest& req) -> HttpResponse {
            if (req.path == "/v1/categories") return {200, R"([{"id":5,"title":"ServerB"}])"};
            if (req.path == "/v1/feeds") return {200, R"([{"id":50,"title":"FeedB","site_url":"https://b.example","feed_url":"https://b.example/rss","category":{"id":5}}])"};
            if (req.path == "/v1/entries" && req.query.queryItemValue("status") == "unread") {
                return {200, makeEntriesPageJson({makeEntryJson(501, 50, QStringLiteral("B 501"), QStringLiteral("unread"), false)}, 1)};
            }
            if (req.path == "/v1/entries" && req.query.queryItemValue("starred") == "1") {
                return {200, makeEntriesPageJson({}, 0)};
            }
            if (req.path == "/v1/entries" && req.query.hasQueryItem("changed_after")) {
                return {200, makeEntriesPageJson({}, 0)};
            }
            if (req.path == "/v1/feeds/counters") return {200, R"({"unreads":{"50":1}})"};
            return {404, "{}"};
        };

        seedBasicFeed(10);
        DatabaseManager::instance().saveArticles({makeLocalArticle(101, 10, ArticleStatus::Unread)});
        DatabaseManager::instance().markAsRead(101, true);
        DatabaseManager::instance().setSyncState(QStringLiteral("account_url"), QStringLiteral("http://127.0.0.1:1"));
        DatabaseManager::instance().setSyncState(QStringLiteral("sync_cursor"), QStringLiteral("1000"));

        Settings::self()->setApiUrl(stubB.baseUrl());
        SyncEngine engine;
        {
            QSignalSpy spyFinished(&engine, &SyncEngine::syncFinished);
            engine.forceSync();
            QVERIFY(spyFinished.wait(3000));
            QCOMPARE(spyFinished.at(0).at(0).toBool(), true);
        }

        for (const auto& r : stubB.requests) {
            QVERIFY(r.method != "PUT");
        }
        QVERIFY(!DatabaseManager::instance().getArticleById(101).has_value());
        QVERIFY(DatabaseManager::instance().getArticleById(501).has_value());
        QCOMPARE(DatabaseManager::instance().getSyncState(QStringLiteral("account_url")), stubB.baseUrl());

        // onSettingsSaved with unchanged credentials does nothing
        stubB.requests.clear();
        engine.onSettingsSaved(stubB.baseUrl() + QLatin1Char('/'), QStringLiteral("test-secret"));
        QTest::qWait(50);
        QVERIFY(!engine.isSyncing());
        QCOMPARE(stubB.requests.size(), 0);

        // onSettingsSaved with key change only triggers sync without clearing DB
        Settings::self()->setApiKey(QStringLiteral("new-secret"));
        QSignalSpy spyFinished(&engine, &SyncEngine::syncFinished);
        engine.onSettingsSaved(stubB.baseUrl(), QStringLiteral("test-secret"));
        QVERIFY(spyFinished.wait(3000));
        QCOMPARE(spyFinished.at(0).at(0).toBool(), true);
        QVERIFY(DatabaseManager::instance().getArticleById(501).has_value());
    }

    // D: Captive-portal HTML 200 on /v1/feeds must not prune local feeds/articles
    {
        DatabaseManager::instance().clearAllData();
        seedBasicFeed(10);
        DatabaseManager::instance().saveArticles({makeLocalArticle(101, 10, ArticleStatus::Unread)});

        LocalMinifluxStub stub;
        QVERIFY(stub.start());
        stub.handler = [](const HttpRequest& req) -> HttpResponse {
            if (req.path == "/v1/categories") return {200, R"([{"id":1,"title":"Tech"}])"};
            if (req.path == "/v1/feeds") return {200, "<html><body>Captive Portal Login</body></html>", "text/html"};
            return {404, "{}"};
        };

        Settings::self()->setApiUrl(stub.baseUrl());
        SyncEngine engine;
        QSignalSpy spyFinished(&engine, &SyncEngine::syncFinished);
        QSignalSpy spyError(&engine, &SyncEngine::syncError);

        engine.forceSync();
        QVERIFY(spyFinished.wait(3000));
        QCOMPARE(spyFinished.at(0).at(0).toBool(), false);
        QCOMPARE(spyError.count(), 1);
        QCOMPARE(DatabaseManager::instance().getAllFeeds().size(), 1);
        QVERIFY(DatabaseManager::instance().getArticleById(101).has_value());
    }

    // E: Startup sync suppresses syncError on network error and emits articlesUpdated(false) on success
    {
        DatabaseManager::instance().clearAllData();
        LocalMinifluxStub stub;
        QVERIFY(stub.start());
        const QString closedUrl = stub.baseUrl();
        stub.server.close(); // Closed port -> ConnectionRefusedError (httpStatus == 0 -> isNetworkError)

        Settings::self()->setApiUrl(closedUrl);
        SyncEngine engine;
        {
            QSignalSpy spyFinished(&engine, &SyncEngine::syncFinished);
            QSignalSpy spyError(&engine, &SyncEngine::syncError);
            engine.startStartupSync();
            QVERIFY(spyFinished.wait(3000));
            QCOMPARE(spyFinished.at(0).at(0).toBool(), false);
            QCOMPARE(spyError.count(), 0);
        }

        LocalMinifluxStub stubOk;
        QVERIFY(stubOk.start());
        stubOk.handler = [](const HttpRequest& req) -> HttpResponse {
            if (req.path == "/v1/categories") return {200, R"([{"id":1,"title":"Tech"}])"};
            if (req.path == "/v1/feeds") return {200, R"([{"id":10,"title":"Feed","site_url":"https://a.example","feed_url":"https://a.example/rss","category":{"id":1}}])"};
            if (req.path == "/v1/entries" && req.query.queryItemValue("status") == "unread") {
                return {200, makeEntriesPageJson({makeEntryJson(1, 10, QStringLiteral("Startup 1"), QStringLiteral("unread"), false)}, 1)};
            }
            return {200, makeEntriesPageJson({}, 0)};
        };

        Settings::self()->setApiUrl(stubOk.baseUrl());
        {
            QSignalSpy spyFinished(&engine, &SyncEngine::syncFinished);
            QSignalSpy spyUpdated(&engine, &SyncEngine::articlesUpdated);
            engine.startStartupSync();
            QVERIFY(spyFinished.wait(3000));
            QCOMPARE(spyFinished.at(0).at(0).toBool(), true);
            QCOMPARE(spyUpdated.count(), 1);
            QCOMPARE(spyUpdated.at(0).at(0).toBool(), false);
        }
    }
}

void BatchSyncTest::testIconsFullContentAndLifecycle()
{
    LocalMinifluxStub stub;
    QVERIFY(stub.start());

    bool heroRequested = false;
    stub.handler = [&stub, &heroRequested](const HttpRequest& req) -> HttpResponse {
        if (req.path == "/v1/categories") return {200, R"([{"id":1,"title":"Tech"}])"};
        if (req.path == "/v1/feeds") {
            return {200, R"([{"id":10,"title":"Feed A","site_url":"https://a.example","feed_url":"https://a.example/rss","category":{"id":1},"icon":{"icon_id":7}}])"};
        }
        if (req.path == "/v1/feeds/10/icon") {
            return {200, R"({"id":7,"data":"image/png;base64,iVBORw0KGgo=","mime_type":"image/png"})"};
        }
        if (req.path == "/hero.png") {
            heroRequested = true;
            return {200, "ok", "image/png"};
        }
        if (req.path == "/v1/entries" && req.query.queryItemValue("status") == "unread") {
            return {200, makeEntriesPageJson({
                makeEntryJson(500, 10, QStringLiteral("Hello"), QStringLiteral("unread"), false,
                              QStringLiteral("2026-04-07T12:00:00Z"),
                              QStringLiteral("<img src=\"/hero.png\">"),
                              stub.baseUrl() + QStringLiteral("/articles/500"))
            }, 1)};
        }
        if (req.path == "/v1/entries" && req.query.queryItemValue("starred") == "1") {
            return {200, makeEntriesPageJson({}, 0)};
        }
        if (req.path == "/v1/entries/500/fetch-content") {
            return {200, R"({"content":"<p>Full Body</p>"})"};
        }
        return {404, "{}"};
    };

    Settings::self()->setApiUrl(stub.baseUrl());
    Settings::self()->setPreFetchImages(true);
    Settings::self()->setUseReaderMode(true);

    SyncEngine engine;
    QCOMPARE(engine.lastSyncTimeText(), QStringLiteral("Never"));

    QSignalSpy spyFinished(&engine, &SyncEngine::syncFinished);
    QSignalSpy spyIcon(&engine, &SyncEngine::feedIconUpdated);
    QSignalSpy spyContent(&engine, &SyncEngine::articleContentUpdated);

    engine.forceSync();
    QVERIFY(spyFinished.wait(3000));
    QCOMPARE(spyFinished.at(0).at(0).toBool(), true);
    QVERIFY(engine.lastSyncTimeText() != QStringLiteral("Never"));

    if (spyIcon.isEmpty()) {
        QVERIFY(spyIcon.wait(2000));
    }
    QCOMPARE(spyIcon.at(0).at(0).toLongLong(), qint64(10));
    QVERIFY(!DatabaseManager::instance().getFeedIconData(10).isEmpty());

    QTRY_VERIFY_WITH_TIMEOUT(heroRequested && NetworkManager::instance().activePrefetchCount() == 0, 5000);

    engine.fetchFullContent(500);
    QVERIFY(spyContent.wait(2000));
    QCOMPARE(DatabaseManager::instance().getArticleById(500)->content, QStringLiteral("<p>Full Body</p>"));

    engine.shutdown();
}

void BatchSyncTest::testFetchFullContentAutoAndDedup()
{
    LocalMinifluxStub stub;
    QVERIFY(stub.start());

    int fetchCount = 0;
    int emptyFetchCount = 0;
    stub.handler = [&fetchCount, &emptyFetchCount](const HttpRequest& req) -> HttpResponse {
        if (req.path == "/v1/entries/501/fetch-content") {
            ++fetchCount;
            return {200, R"({"content":"<p>Auto Full Body</p>"})"};
        }
        if (req.path == "/v1/entries/502/fetch-content") {
            ++fetchCount;
            return {200, R"({"content":"<p>Non-Sticky</p>"})"};
        }
        if (req.path == "/v1/entries/503/fetch-content") {
            ++emptyFetchCount;
            return {200, R"({"content":"<p>&nbsp;</p><p>  </p>"})"};
        }
        if (req.path == "/v1/entries/504/fetch-content") {
            return {200, R"({"content":"<img src=\"https://example.com/comic.png\">"})"};
        }
        return {404, "{}"};
    };

    DatabaseManager::instance().saveFeeds({
        {10, QStringLiteral("Sticky Feed"), {}, {}, 1, 0, 0, false},
        {20, QStringLiteral("Normal Feed"), {}, {}, 1, 0, 0, false}
    });
    Article a1; a1.id = 501; a1.feedId = 10; a1.title = QStringLiteral("A1"); a1.content = QStringLiteral("short"); a1.status = ArticleStatus::Unread;
    Article a2; a2.id = 502; a2.feedId = 20; a2.title = QStringLiteral("A2"); a2.content = QStringLiteral("short"); a2.status = ArticleStatus::Unread;
    Article a3; a3.id = 503; a3.feedId = 20; a3.title = QStringLiteral("A3"); a3.content = QStringLiteral("<p>Keep me</p>"); a3.status = ArticleStatus::Unread;
    Article a4; a4.id = 504; a4.feedId = 20; a4.title = QStringLiteral("A4"); a4.content = QStringLiteral("short"); a4.status = ArticleStatus::Unread;
    DatabaseManager::instance().saveArticles({a1, a2, a3, a4});

    Settings::self()->setApiUrl(stub.baseUrl());
    Settings::self()->setAutoFullContentFeeds({QStringLiteral("10")});
    Settings::self()->save();

    SyncEngine engine;
    QSignalSpy spyContent(&engine, &SyncEngine::articleContentUpdated);

    // Non-sticky feed 20 must NOT trigger auto-fetch
    engine.fetchFullContentIfAuto(502, 20);
    QTest::qWait(80);
    QCOMPARE(fetchCount, 0);

    // Sticky feed 10 triggers auto-fetch once
    engine.fetchFullContentIfAuto(501, 10);
    QVERIFY(spyContent.wait(2000));
    QCOMPARE(fetchCount, 1);
    QCOMPARE(DatabaseManager::instance().getArticleById(501)->content, QStringLiteral("<p>Auto Full Body</p>"));

    // Second auto-fetch call for same entry 501 is deduplicated (session guard)
    engine.fetchFullContentIfAuto(501, 10);
    QTest::qWait(80);
    QCOMPARE(fetchCount, 1);

    // Manual fetchFullContent still forces a fetch
    engine.fetchFullContent(501);
    QVERIFY(spyContent.wait(2000));
    QCOMPARE(fetchCount, 2);

    // Must NOT pass update_content=true to Miniflux server
    for (const auto& r : stub.requests) {
        if (r.path.endsWith("/fetch-content")) {
            QVERIFY2(!r.query.hasQueryItem(QStringLiteral("update_content")),
                     qPrintable(QString::fromLatin1(r.target)));
        }
    }

    // Empty/whitespace-only HTML must NOT overwrite existing content or emit signal
    const int prevContentEmits = spyContent.count();
    engine.fetchFullContent(503);
    QTRY_COMPARE_WITH_TIMEOUT(emptyFetchCount, 1, 2000);
    QTest::qWait(80);
    QCOMPARE(spyContent.count(), prevContentEmits);
    QCOMPARE(DatabaseManager::instance().getArticleById(503)->content, QStringLiteral("<p>Keep me</p>"));

    // Image-only HTML (e.g. comics) IS meaningful and must be saved
    engine.fetchFullContent(504);
    QVERIFY(spyContent.wait(2000));
    QCOMPARE(DatabaseManager::instance().getArticleById(504)->content, QStringLiteral("<img src=\"https://example.com/comic.png\">"));

    Settings::self()->setAutoFullContentFeeds({});
    Settings::self()->save();
    engine.shutdown();
}

void BatchSyncTest::testForceSyncWaitsForInFlightPush()
{
    LocalMinifluxStub stub;
    QVERIFY(stub.start());

    seedBasicFeed(10, 1);
    DatabaseManager::instance().saveArticles({makeLocalArticle(100, 10, ArticleStatus::Unread, false)});
    DatabaseManager::instance().markAsRead(100, true); // enqueue pending status='read'

    LocalMinifluxStub::Responder heldPush;
    bool pullStartedWhilePushHeld = false;
    bool pushReleased = false;

    stub.asyncHandler = [&](const HttpRequest& req, LocalMinifluxStub::Responder respond) {
        if (req.method == "PUT" && req.path == "/v1/entries") {
            heldPush = respond;
            return;
        }
        if (req.method == "GET") {
            if (!pushReleased) {
                pullStartedWhilePushHeld = true;
            }
            if (req.path == "/v1/categories") respond({200, R"([{"id":1,"title":"Tech"}])"});
            else if (req.path == "/v1/feeds") respond({200, R"([{"id":10,"title":"Feed 10","category":{"id":1}}])"});
            else if (req.path == "/v1/entries") respond({200, makeEntriesPageJson({}, 0)});
            else respond({404, "{}"});
            return;
        }
        respond({404, "{}"});
    };

    Settings::self()->setApiUrl(stub.baseUrl());
    SyncEngine engine;
    engine.setPushDebounceMs(1);
    QSignalSpy spyFinished(&engine, &SyncEngine::syncFinished);

    // Start standalone push and hold it in flight
    engine.schedulePush();
    QTRY_VERIFY_WITH_TIMEOUT(bool(heldPush), 2000);

    // Trigger forceSync() while standalone push is still in flight
    engine.forceSync();
    QTest::qWait(50);
    QVERIFY(!pullStartedWhilePushHeld);

    // Release the push -> pull must then run and finish cleanly
    pushReleased = true;
    heldPush({204, {}});

    QVERIFY(spyFinished.wait(3000));
    QCOMPARE(spyFinished.at(0).at(0).toBool(), true);
    QVERIFY(!pullStartedWhilePushHeld);
    QVERIFY(DatabaseManager::instance().getPendingActions().isEmpty());
    engine.shutdown();
}

void BatchSyncTest::testClientEdgeCases()
{
    LocalMinifluxStub stub;
    QVERIFY(stub.start());

    MinifluxClient client;
    QObject ctx;

    // 1. Non-HTTP(S) scheme rejected immediately as terminal error
    bool schemeCbCalled = false;
    std::optional<ApiError> schemeErr;
    client.fetchFeeds(QStringLiteral("ftp://invalid.example"), QStringLiteral("k"), &ctx,
                      [&](const QList<Feed>&, qint64, const std::optional<ApiError>& err) {
        schemeCbCalled = true;
        schemeErr = err;
    });
    QTRY_VERIFY_WITH_TIMEOUT(schemeCbCalled, 2000);
    QVERIFY(schemeErr.has_value());
    QVERIFY(schemeErr->isTerminal);

    // 2. Malformed HTTP 200 JSON shapes handled cleanly; Miniflux "entries": null treated as empty page
    stub.handler = [](const HttpRequest& req) -> HttpResponse {
        if (req.path == "/v1/feeds") return {200, R"({})"};
        if (req.path == "/v1/entries") {
            if (req.query.hasQueryItem(QStringLiteral("bad"))) {
                return {200, R"({"total":0})"};
            }
            return {200, R"({"total":0,"entries":null})"};
        }
        return {404, "{}"};
    };

    bool feedsErr = false;
    bool feedsDone = false;
    client.fetchFeeds(stub.baseUrl(), QStringLiteral("k"), &ctx,
                      [&](const QList<Feed>&, qint64, const std::optional<ApiError>& err) {
        feedsErr = err.has_value();
        feedsDone = true;
    });
    QTRY_VERIFY_WITH_TIMEOUT(feedsDone, 2000);
    QVERIFY(feedsErr);

    bool entriesNullOk = false;
    bool entriesNullDone = false;
    client.fetchEntriesPage(stub.baseUrl(), QStringLiteral("k"), QStringLiteral("/v1/entries"), QUrlQuery{}, &ctx,
                            [&](const EntriesPage& page, const std::optional<ApiError>& err) {
        entriesNullOk = !err.has_value() && page.entries.isEmpty();
        entriesNullDone = true;
    });
    QTRY_VERIFY_WITH_TIMEOUT(entriesNullDone, 2000);
    QVERIFY(entriesNullOk);

    bool entriesErr = false;
    bool entriesDone = false;
    QUrlQuery badQuery;
    badQuery.addQueryItem(QStringLiteral("bad"), QStringLiteral("1"));
    client.fetchEntriesPage(stub.baseUrl(), QStringLiteral("k"), QStringLiteral("/v1/entries"), badQuery, &ctx,
                            [&](const EntriesPage&, const std::optional<ApiError>& err) {
        entriesErr = err.has_value();
        entriesDone = true;
    });
    QTRY_VERIFY_WITH_TIMEOUT(entriesDone, 2000);
    QVERIFY(entriesErr);

    // 3. Destroyed ctx mid-flight suppresses callback and cleans up reply
    LocalMinifluxStub::Responder heldGet;
    stub.asyncHandler = [&](const HttpRequest&, LocalMinifluxStub::Responder respond) {
        heldGet = respond;
    };

    auto ephemeralCtx = std::make_unique<QObject>();
    bool cbAfterDestroy = false;
    QPointer<QNetworkReply> reply = client.fetchFeeds(stub.baseUrl(), QStringLiteral("k"), ephemeralCtx.get(),
                                                      [&](const QList<Feed>&, qint64, const std::optional<ApiError>&) {
        cbAfterDestroy = true;
    });
    QTRY_VERIFY_WITH_TIMEOUT(bool(heldGet), 2000);

    ephemeralCtx.reset();
    heldGet({200, "[]"});
    QTRY_VERIFY_WITH_TIMEOUT(reply.isNull(), 3000);
    QVERIFY(!cbAfterDestroy);

    // 4. Large (>= 16 KB) JSON payload is parsed off the GUI thread and delivered back cleanly
    {
        const QString bigContent = QString(20000, QLatin1Char('x'));
        const QByteArray bigPayload = makeEntriesPageJson({
            makeEntryJson(9001, 10, QStringLiteral("Large Entry"), QStringLiteral("unread"), false,
                          QStringLiteral("2026-04-07T12:00:00Z"), bigContent)
        }, 1);
        QVERIFY(bigPayload.size() >= 16384);

        stub.asyncHandler = {};
        stub.handler = [bigPayload](const HttpRequest& req) -> HttpResponse {
            if (req.path == "/v1/entries") return {200, bigPayload};
            return {404, "{}"};
        };

        bool largeDone = false;
        bool largeOk = false;
        client.fetchEntriesPage(stub.baseUrl(), QStringLiteral("k"), QStringLiteral("/v1/entries"), QUrlQuery{}, &ctx,
                                [&](const EntriesPage& page, const std::optional<ApiError>& err) {
            largeOk = !err.has_value() && page.entries.size() == 1 && page.entries.first().id == 9001;
            largeDone = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(largeDone, 3000);
        QVERIFY(largeOk);
    }
}

void BatchSyncTest::testFailedIconBackoffAndNoOpPrefetch()
{
    LocalMinifluxStub stub;
    QVERIFY(stub.start());

    int iconCalls = 0;
    int heroCalls = 0;
    stub.handler = [&stub, &iconCalls, &heroCalls](const HttpRequest& req) -> HttpResponse {
        if (req.path == "/v1/categories") return {200, R"([{"id":1,"title":"Tech"}])"};
        if (req.path == "/v1/feeds") {
            return {200, R"([{"id":10,"title":"Feed A","site_url":"https://a.example","feed_url":"https://a.example/rss","category":{"id":1},"icon":{"icon_id":9}}])"};
        }
        if (req.path == "/v1/feeds/10/icon") {
            ++iconCalls;
            return {404, "{}"};
        }
        if (req.path == "/hero-noop.png") {
            ++heroCalls;
            return {200, "ok", "image/png", "Cache-Control: no-store\r\n"};
        }
        if (req.path == "/v1/entries" && req.query.hasQueryItem("changed_after")) {
            return {200, makeEntriesPageJson({}, 0)};
        }
        if (req.path == "/v1/feeds/counters") {
            return {200, R"({"unreads":{"10":1}})"};
        }
        return {404, "{}"};
    };

    DatabaseManager::instance().saveCategories({{1, QStringLiteral("Tech"), 0}});
    DatabaseManager::instance().saveFeeds({{10, QStringLiteral("Feed A"), QStringLiteral("https://a.example"), QStringLiteral("https://a.example/rss"), 1, 0, 9, false}});
    Article a1 = makeLocalArticle(700, 10, ArticleStatus::Unread);
    a1.content = QStringLiteral("<img src=\"/hero-noop.png\">");
    a1.url = stub.baseUrl() + QStringLiteral("/articles/700");
    DatabaseManager::instance().saveArticles({a1});
    DatabaseManager::instance().setSyncState(QStringLiteral("sync_cursor"), QStringLiteral("1000"));
    DatabaseManager::instance().setSyncState(QStringLiteral("account_url"), stub.baseUrl());

    Settings::self()->setApiUrl(stub.baseUrl());
    Settings::self()->setPreFetchImages(true);
    Settings::self()->setUseReaderMode(true);

    SyncEngine engine;

    // 1. Background (startup) no-op delta sync: icon fails once, image prefetch NOT triggered (hadChanges == false)
    {
        QSignalSpy spyFinished(&engine, &SyncEngine::syncFinished);
        engine.startStartupSync();
        QVERIFY(spyFinished.wait(3000));
        QCOMPARE(spyFinished.at(0).at(0).toBool(), true);
        QTRY_COMPARE_WITH_TIMEOUT(iconCalls, 1, 2000);
        QTest::qWait(80);
        QCOMPARE(heroCalls, 0);
    }

    // 2. Second background sync must NOT retry failed icon
    {
        QSignalSpy spyFinished(&engine, &SyncEngine::syncFinished);
        engine.startStartupSync();
        QVERIFY(spyFinished.wait(3000));
        QCOMPARE(spyFinished.at(0).at(0).toBool(), true);
        QTest::qWait(80);
        QCOMPARE(iconCalls, 1);
    }

    // 3. Manual forceSync clears failed-icon set and retries
    {
        QSignalSpy spyFinished(&engine, &SyncEngine::syncFinished);
        engine.forceSync();
        QVERIFY(spyFinished.wait(3000));
        QCOMPARE(spyFinished.at(0).at(0).toBool(), true);
        QTRY_COMPARE_WITH_TIMEOUT(iconCalls, 2, 2000);
    }

    engine.shutdown();
}

void BatchSyncTest::testSaveToIntegration()
{
    LocalMinifluxStub stub;
    QVERIFY(stub.start());

    int callCount = 0;
    QByteArray lastMethod;
    QString lastPath;
    int responseStatus = 202;

    stub.handler = [&](const HttpRequest& req) -> HttpResponse {
        ++callCount;
        lastMethod = req.method;
        lastPath = req.path;
        if (responseStatus == 202) {
            return {202, ""};
        }
        return {400, R"({"error_message":"no integration configured"})"};
    };

    Settings::self()->setApiUrl(stub.baseUrl());
    Settings::self()->setApiKey(QStringLiteral("integration-key"));

    SyncEngine engine;
    QSignalSpy spy(&engine, &SyncEngine::articleSavedToIntegration);

    // 1. Success (HTTP 202 empty body)
    engine.saveToIntegration(42);
    QVERIFY(spy.wait(3000));
    QCOMPARE(callCount, 1);
    QCOMPARE(lastMethod, QByteArray("POST"));
    QCOMPARE(lastPath, QStringLiteral("/v1/entries/42/save"));
    QCOMPARE(spy.at(0).at(0).toLongLong(), qint64(42));
    QCOMPARE(spy.at(0).at(1).toBool(), true);
    QVERIFY(spy.at(0).at(2).toString().isEmpty());

    // 2. HTTP 400 -> friendly no-integration error
    spy.clear();
    responseStatus = 400;
    engine.saveToIntegration(43);
    QVERIFY(spy.wait(3000));
    QCOMPARE(callCount, 2);
    QCOMPARE(lastMethod, QByteArray("POST"));
    QCOMPARE(lastPath, QStringLiteral("/v1/entries/43/save"));
    QCOMPARE(spy.at(0).at(0).toLongLong(), qint64(43));
    QCOMPARE(spy.at(0).at(1).toBool(), false);
    QVERIFY(spy.at(0).at(2).toString().contains(QStringLiteral("integration"), Qt::CaseInsensitive));

    engine.shutdown();
}

QTEST_GUILESS_MAIN(BatchSyncTest)
#include "BatchSyncTest.moc"
