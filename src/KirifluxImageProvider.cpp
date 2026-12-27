// SPDX-License-Identifier: GPL-3.0-or-later
#include "KirifluxImageProvider.h"
#include "core/DatabaseManager.h"
#include "core/NetworkManager.h"
#include <QBuffer>
#include <QCache>
#include <QCoreApplication>
#include <QImageReader>
#include <QMetaObject>
#include <QMutex>
#include <QMutexLocker>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QThreadPool>
#include <QUrl>

namespace {

QMutex& feedIconCacheMutex()
{
    static QMutex mutex;
    return mutex;
}

QCache<QString, QImage>& feedIconCache()
{
    static QCache<QString, QImage> cache(256);
    return cache;
}

QImage decodeAndScaleImage(const QByteArray& payload, int maxWidth, const QSize& requestedSize)
{
    QBuffer buf;
    buf.setData(payload);
    if (!buf.open(QIODevice::ReadOnly)) {
        return {};
    }

    QImageReader reader(&buf);
    reader.setAutoTransform(true);

    QSize origSize = reader.size();
    if (origSize.isValid() && (reader.transformation() & QImageIOHandler::TransformationRotate90)) {
        origSize.transpose();
    }

    QSize targetSize = origSize;
    if (origSize.isValid() && !origSize.isEmpty()) {
        if (maxWidth > 0 && targetSize.width() > maxWidth) {
            const int h = qMax(1, qRound(static_cast<double>(targetSize.height()) * maxWidth / targetSize.width()));
            targetSize = QSize(maxWidth, h);
        }
        if (requestedSize.isValid() && !requestedSize.isEmpty()) {
            targetSize.scale(requestedSize, Qt::KeepAspectRatio);
        }
        if (targetSize.isValid() && !targetSize.isEmpty() && targetSize != origSize) {
            reader.setScaledSize(targetSize);
        }
    }

    QImage img = reader.read();
    if (img.isNull()) {
        return {};
    }

    if (origSize.isValid() && targetSize.isValid() && !targetSize.isEmpty() && targetSize != origSize) {
        if (img.size() != targetSize) {
            img = img.scaled(targetSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        }
    } else if (!origSize.isValid()) {
        if (maxWidth > 0 && img.width() > maxWidth) {
            img = img.scaledToWidth(maxWidth, Qt::SmoothTransformation);
        }
        if (requestedSize.isValid() && !requestedSize.isEmpty()) {
            img = img.scaled(requestedSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        }
    }

    return img;
}

} // namespace

struct KirifluxImageResponse::State
{
    QMutex mutex;
    QImage image;
    QString errorString;
    bool cancelled = false;
    bool completed = false;
    KirifluxImageResponse *response = nullptr; // guarded by mutex; cleared in ~KirifluxImageResponse()
    QPointer<QNetworkReply> reply;             // ONLY touched on the main thread
    QPointer<DatabaseManager> db;              // ONLY touched on the main thread
    QPointer<NetworkManager> networkManager;   // ONLY touched on the main thread
};

KirifluxImageResponse::KirifluxImageResponse(const QString& id,
                                             const QSize& requestedSize,
                                             QPointer<DatabaseManager> db,
                                             QPointer<NetworkManager> networkManager)
    : m_state(std::make_shared<State>())
{
    m_state->response = this;
    m_state->db = std::move(db);
    m_state->networkManager = std::move(networkManager);

    QObject *app = QCoreApplication::instance();
    if (app && !QCoreApplication::closingDown()) {
        QMetaObject::invokeMethod(app, [state = m_state, id, requestedSize]() {
            startOnMainThread(state, id, requestedSize);
        }, Qt::QueuedConnection);
    } else {
        completeState(m_state, {}, QStringLiteral("Application shutting down"));
    }
}

KirifluxImageResponse::~KirifluxImageResponse()
{
    {
        QMutexLocker lock(&m_state->mutex);
        m_state->cancelled = true;
        m_state->response = nullptr;
    }

    // Never touch m_state->reply directly from the worker thread; always dispatch abort to main thread.
    QObject *app = QCoreApplication::instance();
    if (app && !QCoreApplication::closingDown()) {
        QMetaObject::invokeMethod(app, [state = m_state]() {
            if (state->reply) {
                state->reply->abort();
            }
        }, Qt::QueuedConnection);
    }
}

QQuickTextureFactory *KirifluxImageResponse::textureFactory() const
{
    QMutexLocker lock(&m_state->mutex);
    return m_state->image.isNull() ? nullptr : QQuickTextureFactory::textureFactoryForImage(m_state->image);
}

QString KirifluxImageResponse::errorString() const
{
    QMutexLocker lock(&m_state->mutex);
    return m_state->errorString;
}

void KirifluxImageResponse::cancel()
{
    {
        QMutexLocker lock(&m_state->mutex);
        if (m_state->cancelled) {
            return;
        }
        m_state->cancelled = true;
    }

    QObject *app = QCoreApplication::instance();
    if (app && !QCoreApplication::closingDown()) {
        QMetaObject::invokeMethod(app, [state = m_state]() {
            if (state->reply) {
                state->reply->abort();
            }
            completeState(state, {}, QString());
        }, Qt::QueuedConnection);
    } else {
        completeState(m_state, {}, QString());
    }
}

void KirifluxImageResponse::emitFinished()
{
    emit finished();
}

void KirifluxImageResponse::completeState(const std::shared_ptr<State>& state, QImage image, const QString& errorString)
{
    QMutexLocker lock(&state->mutex);
    if (state->completed) {
        return;
    }
    state->completed = true;
    if (!state->cancelled) {
        state->image = std::move(image);
        state->errorString = errorString;
    }
    if (state->response) {
        QMetaObject::invokeMethod(state->response, &KirifluxImageResponse::emitFinished, Qt::QueuedConnection);
    }
}

void KirifluxImageResponse::startOnMainThread(const std::shared_ptr<State>& state, const QString& id, const QSize& requestedSize)
{
    if (QCoreApplication::closingDown()) {
        completeState(state, {}, QStringLiteral("Application shutting down"));
        return;
    }

    {
        QMutexLocker lock(&state->mutex);
        if (state->cancelled || state->completed) {
            lock.unlock();
            completeState(state, {}, QString());
            return;
        }
    }

    if (id.startsWith(QLatin1String("feed-icon/"))) {
        QString rest = id.mid(10);
        QString version;
        const int qIdx = rest.indexOf(QLatin1Char('?'));
        if (qIdx != -1) {
            version = rest.mid(qIdx + 1);
            rest = rest.left(qIdx);
        }

        bool ok = false;
        const qint64 feedId = rest.toLongLong(&ok);
        if (!ok || feedId <= 0) {
            completeState(state, {}, QStringLiteral("Invalid feed icon ID"));
            return;
        }

        const QString cacheKey = QStringLiteral("%1:%2").arg(feedId).arg(version);
        {
            QMutexLocker lock(&feedIconCacheMutex());
            if (const QImage *cached = feedIconCache().object(cacheKey)) {
                QImage img = *cached;
                lock.unlock();
                if (requestedSize.isValid() && !requestedSize.isEmpty() && img.size() != requestedSize) {
                    img = img.scaled(requestedSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                }
                completeState(state, std::move(img), QString());
                return;
            }
        }

        DatabaseManager *db = state->db ? state->db.data() : &DatabaseManager::instance();
        const QString data = db->getFeedIconData(feedId);
        if (data.isEmpty()) {
            completeState(state, {}, QStringLiteral("No icon cached for feed"));
            return;
        }

        QThreadPool::globalInstance()->start([state, data, cacheKey, requestedSize]() {
            if (QCoreApplication::closingDown()) {
                return;
            }
            {
                QMutexLocker lock(&state->mutex);
                if (state->cancelled || state->completed) {
                    return;
                }
            }

            const int comma = data.indexOf(QLatin1Char(','));
            const QByteArray encoded = (comma != -1) ? data.mid(comma + 1).toLatin1() : data.toLatin1();
            QImage img = QImage::fromData(QByteArray::fromBase64(encoded));
            if (img.isNull()) {
                if (!QCoreApplication::closingDown()) {
                    completeState(state, {}, QStringLiteral("Failed to decode feed icon"));
                }
                return;
            }

            {
                QMutexLocker lock(&feedIconCacheMutex());
                feedIconCache().insert(cacheKey, new QImage(img));
            }

            if (requestedSize.isValid() && !requestedSize.isEmpty() && img.size() != requestedSize) {
                img = img.scaled(requestedSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            }
            if (QCoreApplication::closingDown()) {
                return;
            }
            completeState(state, std::move(img), QString());
        });
        return;
    }

    if (id.startsWith(QLatin1String("img/"))) {
        QString raw = id.mid(4);
        int maxWidth = 0;
        if (raw.startsWith(QLatin1String("maxw="))) {
            const int slashIdx = raw.indexOf(QLatin1Char('/'));
            if (slashIdx > 5) {
                bool ok = false;
                const int parsed = raw.mid(5, slashIdx - 5).toInt(&ok);
                if (ok && parsed > 0) {
                    maxWidth = parsed;
                }
                raw = raw.mid(slashIdx + 1);
            }
        }
        const bool alreadyDecoded = raw.startsWith(QLatin1String("http://"), Qt::CaseInsensitive)
                                 || raw.startsWith(QLatin1String("https://"), Qt::CaseInsensitive);
        const QUrl url(alreadyDecoded ? raw : QUrl::fromPercentEncoding(raw.toUtf8()));
        const bool validScheme = (url.scheme() == QLatin1String("http") || url.scheme() == QLatin1String("https"));
        if (!url.isValid() || !validScheme || url.host().isEmpty()) {
            completeState(state, {}, QStringLiteral("Invalid image URL"));
            return;
        }

        QNetworkRequest request(url);
        request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Kiriflux/1.0"));
        request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::PreferCache);
        request.setTransferTimeout(60000);

        NetworkManager *nm = state->networkManager ? state->networkManager.data() : &NetworkManager::instance();
        QNetworkReply *reply = nm->nam()->get(request);
        state->reply = reply;

        // Connect with reply as context so readAll()/deleteLater() execute strictly on the main thread.
        QObject::connect(reply, &QNetworkReply::finished, reply, [state, reply, requestedSize, maxWidth]() {
            state->reply = nullptr;
            const auto error = reply->error();
            const QString errorStr = reply->errorString();
            const QByteArray payload = (error == QNetworkReply::NoError) ? reply->readAll() : QByteArray();
            reply->deleteLater();

            {
                QMutexLocker lock(&state->mutex);
                if (state->cancelled || state->completed) {
                    lock.unlock();
                    completeState(state, {}, QString());
                    return;
                }
            }

            if (error != QNetworkReply::NoError) {
                completeState(state, {}, errorStr);
                return;
            }

            if (QCoreApplication::closingDown()) {
                return;
            }

            QThreadPool::globalInstance()->start([state, payload, requestedSize, maxWidth]() {
                if (QCoreApplication::closingDown()) {
                    return;
                }
                {
                    QMutexLocker lock(&state->mutex);
                    if (state->cancelled || state->completed) {
                        return;
                    }
                }

                QImage img = decodeAndScaleImage(payload, maxWidth, requestedSize);
                if (img.isNull()) {
                    if (!QCoreApplication::closingDown()) {
                        completeState(state, {}, QStringLiteral("Invalid image data"));
                    }
                    return;
                }

                if (QCoreApplication::closingDown()) {
                    return;
                }
                completeState(state, std::move(img), QString());
            });
        });
        return;
    }

    completeState(state, {}, QStringLiteral("Unknown image provider route"));
}

KirifluxImageProvider::KirifluxImageProvider(DatabaseManager *db, NetworkManager *networkManager)
    : m_db(db ? db : &DatabaseManager::instance())
    , m_networkManager(networkManager ? networkManager : &NetworkManager::instance())
{
}

QQuickImageResponse *KirifluxImageProvider::requestImageResponse(const QString &id, const QSize &requestedSize)
{
    return new KirifluxImageResponse(id, requestedSize, m_db, m_networkManager);
}
