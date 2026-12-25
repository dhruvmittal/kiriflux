// SPDX-License-Identifier: GPL-3.0-or-later
#include <QtTest>
#include <QTcpServer>
#include <QTcpSocket>
#include <QSignalSpy>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QPointer>
#include <QTemporaryDir>
#include <QUrlQuery>
#include <functional>
#include <memory>
#include "../src/core/DatabaseManager.h"
#include "../src/core/MinifluxClient.h"
#include "../src/core/OutboxPusher.h"
#include "kiriflux.h"

namespace {

struct HttpRequest {
    QByteArray method;
    QString path;
    QByteArray body;
};

struct HttpResponse {
    int statusCode = 200;
    QByteArray body;
};

class StubServer : public QObject
{
public:
    using Responder = std::function<void(const HttpResponse&)>;
    using AsyncHandler = std::function<void(const HttpRequest&, Responder)>;

    QTcpServer server;
    QList<HttpRequest> requests;
    AsyncHandler handler;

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
                    req.path = QUrl::fromEncoded("http://stub" + parts.value(1)).path();

                    int contentLength = 0;
                    for (int i = 1; i < lines.size(); ++i) {
                        const int colon = lines[i].indexOf(':');
                        if (colon > 0) {
                            const QByteArray key = lines[i].left(colon).trimmed().toLower();
                            const QByteArray val = lines[i].mid(colon + 1).trimmed();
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
                        else if (resp.statusCode == 401) statusText = "Unauthorized";
                        else if (resp.statusCode == 404) statusText = "Not Found";
                        else if (resp.statusCode >= 500) statusText = "Internal Server Error";

                        QByteArray raw = "HTTP/1.1 " + QByteArray::number(resp.statusCode) + " " + statusText + "\r\n";
                        raw += "Content-Type: application/json\r\n";
                        raw += "Content-Length: " + QByteArray::number(resp.body.size()) + "\r\n";
                        raw += "Connection: close\r\n\r\n";
                        raw += resp.body;
                        sockPtr->write(raw);
                        sockPtr->flush();
                        sockPtr->disconnectFromHost();
                    };

                    if (handler) {
                        handler(req, sendResponse);
                    } else {
                        sendResponse({204, {}});
                    }
                });

                connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
            }
        });
        return server.listen(QHostAddress::LocalHost, 0);
    }

    QString baseUrl() const
    {
        return QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort());
    }

    int countRequests(const QByteArray& method, const QString& path) const
    {
        int n = 0;
        for (const auto& req : requests) {
            if (req.method == method && req.path == path) {
                ++n;
            }
        }
        return n;
    }
};

Article makeArticle(qint64 id, qint64 feedId, ArticleStatus status = ArticleStatus::Unread, bool starred = false)
{
    Article a;
    a.id = id;
    a.feedId = feedId;
    a.title = QStringLiteral("Entry %1").arg(id);
    a.content = QStringLiteral("<p>Body %1</p>").arg(id);
    a.status = status;
    a.starred = starred;
    a.publishedAt = QDateTime::currentDateTimeUtc();
    return a;
}

} // namespace

class OutboxPusherTest : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void testDebounceCoalescesSchedules();
    void testChunkedStatusPushAndAbaGuard();
    void testReadBeforeToggleBookmarkIdempotency();
    void testBookmark404IsTerminal();
    void testCancelPushAbortsInFlight();
    void testSyncOwnedCancelAndAuthError();

private:
    std::unique_ptr<QTemporaryDir> m_tempDir;
    std::unique_ptr<StubServer> m_server;
    std::unique_ptr<MinifluxClient> m_client;
    std::unique_ptr<OutboxPusher> m_pusher;
};

void OutboxPusherTest::init()
{
    m_tempDir = std::make_unique<QTemporaryDir>();
    QVERIFY(m_tempDir->isValid());
    QVERIFY(DatabaseManager::instance().initWithPath(m_tempDir->filePath(QStringLiteral("test.db"))));
    DatabaseManager::instance().clearAllData();

    Feed f{};
    f.id = 1;
    f.title = QStringLiteral("Feed 1");
    DatabaseManager::instance().saveFeeds({f}, true);
    DatabaseManager::instance().saveArticles({makeArticle(1, 1), makeArticle(2, 1), makeArticle(3, 1)}, false);

    m_server = std::make_unique<StubServer>();
    QVERIFY(m_server->start());

    Settings::self()->setApiUrl(m_server->baseUrl());
    Settings::self()->setApiKey(QStringLiteral("test-key"));
    DatabaseManager::instance().setSyncState(QStringLiteral("account_url"), m_server->baseUrl());

    m_client = std::make_unique<MinifluxClient>();
    m_pusher = std::make_unique<OutboxPusher>(m_client.get());
    m_pusher->setPushDebounceMs(40);
}

void OutboxPusherTest::cleanup()
{
    if (m_pusher) {
        m_pusher->cancelPush();
    }
    m_pusher.reset();
    m_client.reset();
    m_server.reset();
    m_tempDir.reset();
}

void OutboxPusherTest::testDebounceCoalescesSchedules()
{
    m_server->handler = [](const HttpRequest&, StubServer::Responder respond) {
        respond({204, {}});
    };

    DatabaseManager::instance().markAsRead(1, true);
    DatabaseManager::instance().markAsRead(2, true);

    QSignalSpy completedSpy(m_pusher.get(), &OutboxPusher::pushCompleted);
    QSignalSpy statusSpy(m_pusher.get(), &OutboxPusher::articleStatusUpdated);

    m_pusher->schedulePush();
    m_pusher->schedulePush();
    m_pusher->schedulePush();

    QTRY_COMPARE_WITH_TIMEOUT(completedSpy.count(), 1, 2000);
    QCOMPARE(m_server->countRequests("PUT", QStringLiteral("/v1/entries")), 1);
    QCOMPARE(statusSpy.count(), 2);
    QVERIFY(DatabaseManager::instance().getPendingActions().isEmpty());
    QVERIFY(!m_pusher->isInFlight());
}

void OutboxPusherTest::testChunkedStatusPushAndAbaGuard()
{
    m_pusher->setPushChunkSize(2);

    DatabaseManager::instance().markAsRead(1, true);
    DatabaseManager::instance().markAsRead(2, true);
    DatabaseManager::instance().markAsRead(3, true);

    QList<StubServer::Responder> held;
    int putCount = 0;
    m_server->handler = [&](const HttpRequest& req, StubServer::Responder respond) {
        if (req.method == "PUT" && req.path == QLatin1String("/v1/entries")) {
            ++putCount;
            if (putCount == 1) {
                held.append(std::move(respond));
                return;
            }
        }
        respond({204, {}});
    };

    QSignalSpy completedSpy(m_pusher.get(), &OutboxPusher::pushCompleted);
    m_pusher->startPush(/*isSyncPhase=*/false);
    QVERIFY(m_pusher->isInFlight());

    QTRY_COMPARE_WITH_TIMEOUT(held.size(), 1, 2000);

    // Bump entry 1 to revision 2 while chunk 1 (entries 1 & 2) is in flight.
    DatabaseManager::instance().markAsRead(1, false);
    // Also mark dirty via schedulePush while in flight.
    m_pusher->schedulePush();

    // Release chunk 1 -> entry 2 is deleted, entry 1's rev 2 survives.
    held.takeFirst()({204, {}});

    // Wait for first pass (chunks 1 & 2) and debounced second pass (entry 1 unread).
    QTRY_COMPARE_WITH_TIMEOUT(completedSpy.count(), 2, 3000);

    QVERIFY(DatabaseManager::instance().getPendingActions().isEmpty());
    QCOMPARE(m_server->countRequests("PUT", QStringLiteral("/v1/entries")), 3);
    const QJsonObject thirdBody = QJsonDocument::fromJson(m_server->requests.at(2).body).object();
    QCOMPARE(thirdBody.value(QStringLiteral("status")).toString(), QStringLiteral("unread"));
    QCOMPARE(thirdBody.value(QStringLiteral("entry_ids")).toArray().at(0).toInteger(), 1);
}

void OutboxPusherTest::testReadBeforeToggleBookmarkIdempotency()
{
    m_server->handler = [](const HttpRequest& req, StubServer::Responder respond) {
        if (req.method == "GET" && req.path == QLatin1String("/v1/entries/1")) {
            respond({200, R"({"id":1,"feed_id":1,"title":"Entry 1","starred":true,"status":"unread"})"});
            return;
        }
        if (req.method == "GET" && req.path == QLatin1String("/v1/entries/2")) {
            respond({200, R"({"id":2,"feed_id":1,"title":"Entry 2","starred":false,"status":"unread"})"});
            return;
        }
        respond({204, {}});
    };

    DatabaseManager::instance().toggleStar(1, true); // desired starred = 1, remote already true
    DatabaseManager::instance().toggleStar(2, true); // desired starred = 1, remote false

    QSignalSpy completedSpy(m_pusher.get(), &OutboxPusher::pushCompleted);
    QSignalSpy bookmarkSpy(m_pusher.get(), &OutboxPusher::articleBookmarkToggled);

    m_pusher->startPush(/*isSyncPhase=*/false);
    QTRY_COMPARE_WITH_TIMEOUT(completedSpy.count(), 1, 2000);

    QCOMPARE(m_server->countRequests("GET", QStringLiteral("/v1/entries/1")), 1);
    QCOMPARE(m_server->countRequests("PUT", QStringLiteral("/v1/entries/1/bookmark")), 0);
    QCOMPARE(m_server->countRequests("GET", QStringLiteral("/v1/entries/2")), 1);
    QCOMPARE(m_server->countRequests("PUT", QStringLiteral("/v1/entries/2/bookmark")), 1);
    QCOMPARE(bookmarkSpy.count(), 1);
    QCOMPARE(bookmarkSpy.at(0).at(0).toLongLong(), 2);
    QVERIFY(DatabaseManager::instance().getPendingActions().isEmpty());
}

void OutboxPusherTest::testBookmark404IsTerminal()
{
    m_server->handler = [](const HttpRequest&, StubServer::Responder respond) {
        respond({404, R"({"error_message":"not found"})"});
    };

    DatabaseManager::instance().toggleStar(1, true);

    QSignalSpy completedSpy(m_pusher.get(), &OutboxPusher::pushCompleted);
    QSignalSpy errorSpy(m_pusher.get(), &OutboxPusher::pushError);

    m_pusher->startPush(/*isSyncPhase=*/false);
    QTRY_COMPARE_WITH_TIMEOUT(completedSpy.count(), 1, 2000);

    QCOMPARE(errorSpy.count(), 0);
    QVERIFY(DatabaseManager::instance().getPendingActions().isEmpty());
}

void OutboxPusherTest::testCancelPushAbortsInFlight()
{
    QList<StubServer::Responder> held;
    m_server->handler = [&](const HttpRequest&, StubServer::Responder respond) {
        held.append(std::move(respond));
    };

    DatabaseManager::instance().markAsRead(1, true);

    QSignalSpy completedSpy(m_pusher.get(), &OutboxPusher::pushCompleted);
    QSignalSpy errorSpy(m_pusher.get(), &OutboxPusher::pushError);

    m_pusher->startPush(/*isSyncPhase=*/false);
    QVERIFY(m_pusher->isInFlight());
    QTRY_COMPARE_WITH_TIMEOUT(held.size(), 1, 2000);

    m_pusher->cancelPush();
    QVERIFY(!m_pusher->isInFlight());
    QVERIFY(!m_pusher->isOwnedBySync());

    held.takeFirst()({204, {}});
    QTest::qWait(100);

    QCOMPARE(completedSpy.count(), 0);
    QCOMPARE(errorSpy.count(), 0);
    QCOMPARE(DatabaseManager::instance().getPendingActions().size(), 1);
}

void OutboxPusherTest::testSyncOwnedCancelAndAuthError()
{
    QList<StubServer::Responder> held;
    m_server->handler = [&](const HttpRequest&, StubServer::Responder respond) {
        held.append(std::move(respond));
    };

    DatabaseManager::instance().markAsRead(1, true);

    m_pusher->startPush(/*isSyncPhase=*/true, 7);
    QVERIFY(m_pusher->isInFlight());
    QVERIFY(m_pusher->isOwnedBySync());
    QTRY_COMPARE_WITH_TIMEOUT(held.size(), 1, 2000);

    m_pusher->cancelSyncOwnedPush();
    QVERIFY(!m_pusher->isInFlight());
    QVERIFY(!m_pusher->isOwnedBySync());
    held.clear();

    m_server->handler = [](const HttpRequest&, StubServer::Responder respond) {
        respond({401, R"({"error_message":"Unauthorized"})"});
    };
    QSignalSpy errorSpy(m_pusher.get(), &OutboxPusher::pushError);
    m_pusher->startPush(/*isSyncPhase=*/true, 8);
    QTRY_COMPARE_WITH_TIMEOUT(errorSpy.count(), 1, 2000);
    QCOMPARE(errorSpy.at(0).at(1).toBool(), true);
    QCOMPARE(errorSpy.at(0).at(2).toULongLong(), 8ULL);
    QVERIFY(!m_pusher->isInFlight());
}

QTEST_MAIN(OutboxPusherTest)
#include "OutboxPusherTest.moc"
