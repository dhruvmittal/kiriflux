// SPDX-License-Identifier: GPL-3.0-or-later
#include "AppController.h"
#include "DatabaseManager.h"
#include "SyncEngine.h"
#include "ArticleListModel.h"
#include "SidebarModel.h"
#include "ReaderBridge.h"
#include "NetworkManager.h"
#include "kiriflux.h"
#include <KAboutData>
#include <QCoreApplication>
#include <QDebug>
#include <QTimer>

AppController::AppController(QObject *parent)
    : QObject(parent)
{
}

AppController::~AppController() = default;

bool AppController::init(const QString &dbPath)
{
    if (!m_db) {
        m_db = new DatabaseManager(this);
    }
    const bool dbOk = dbPath.isEmpty() ? m_db->init() : m_db->initWithPath(dbPath);
    if (!dbOk) {
        qWarning() << "Failed to initialize database.";
        return false;
    }

    // Perform weekly database maintenance before instantiating models so pruned rows aren't loaded
    if (Settings::self()->autoPruneEnabled()) {
        const QDateTime lastVacuum = Settings::self()->lastVacuumDate();
        if (!lastVacuum.isValid() || lastVacuum.daysTo(QDateTime::currentDateTime()) >= 7) {
            qDebug() << "Running weekly database optimization...";
            m_db->optimizeDatabase();
        }
    }

    m_syncEngine = new SyncEngine(m_db, this);
    if (auto *app = QCoreApplication::instance()) {
        connect(app, &QCoreApplication::aboutToQuit, m_syncEngine, &SyncEngine::shutdown);
    }

    m_articleListModel = new ArticleListModel(m_syncEngine, m_db, this);
    m_sidebarModel = new SidebarModel(m_syncEngine, m_db, this);
    m_readerBridge = new ReaderBridge(this);

    m_syncEngine->startIntervalSync();
    QTimer::singleShot(2000, m_syncEngine, &SyncEngine::startStartupSync);
    return true;
}

void AppController::optimizeDatabase()
{
    if (m_db) {
        m_db->optimizeDatabase();
    }
}

void AppController::clearImageCache()
{
    NetworkManager::instance().clearCache();
}

void AppController::registerContextProperties(QQmlApplicationEngine* engine)
{
    if (!engine) return;

    QQmlContext* ctx = engine->rootContext();
    ctx->setContextProperty(QStringLiteral("databaseManager"), m_db);
    ctx->setContextProperty(QStringLiteral("syncEngine"), m_syncEngine);
    ctx->setContextProperty(QStringLiteral("networkManager"), &NetworkManager::instance());
    ctx->setContextProperty(QStringLiteral("settings"), Settings::self());
    ctx->setContextProperty(QStringLiteral("appAboutData"), QVariant::fromValue(KAboutData::applicationData()));
    ctx->setContextProperty(QStringLiteral("articleListModel"), m_articleListModel);
    ctx->setContextProperty(QStringLiteral("sidebarModel"), m_sidebarModel);
    ctx->setContextProperty(QStringLiteral("readerBridge"), m_readerBridge);
}
