// SPDX-License-Identifier: GPL-3.0-or-later
#include "AppController.h"
#include "DatabaseManager.h"
#include "SyncEngine.h"
#include "FeedListModel.h"
#include "ArticleListModel.h"
#include "CategoryListModel.h"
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

bool AppController::init()
{
    if (!DatabaseManager::instance().init()) {
        qWarning() << "Failed to initialize database.";
        return false;
    }

    // Perform weekly database maintenance before instantiating models so pruned rows aren't loaded
    if (Settings::self()->autoPruneEnabled()) {
        const QDateTime lastVacuum = Settings::self()->lastVacuumDate();
        if (!lastVacuum.isValid() || lastVacuum.daysTo(QDateTime::currentDateTime()) >= 7) {
            qDebug() << "Running weekly database optimization...";
            DatabaseManager::instance().optimizeDatabase();
        }
    }

    m_syncEngine = new SyncEngine(this);
    if (auto *app = QCoreApplication::instance()) {
        connect(app, &QCoreApplication::aboutToQuit, m_syncEngine, &SyncEngine::shutdown);
    }

    m_feedListModel = new FeedListModel(m_syncEngine, this);
    m_articleListModel = new ArticleListModel(m_syncEngine, this);
    m_categoryListModel = new CategoryListModel(m_syncEngine, this);
    m_sidebarModel = new SidebarModel(m_categoryListModel, m_feedListModel, this);
    m_readerBridge = new ReaderBridge(this);

    m_syncEngine->startIntervalSync();
    QTimer::singleShot(2000, m_syncEngine, &SyncEngine::startStartupSync);
    return true;
}

void AppController::registerContextProperties(QQmlApplicationEngine* engine)
{
    if (!engine) return;

    QQmlContext* ctx = engine->rootContext();
    ctx->setContextProperty(QStringLiteral("databaseManager"), &DatabaseManager::instance());
    ctx->setContextProperty(QStringLiteral("syncEngine"), m_syncEngine);
    ctx->setContextProperty(QStringLiteral("networkManager"), &NetworkManager::instance());
    ctx->setContextProperty(QStringLiteral("settings"), Settings::self());
    ctx->setContextProperty(QStringLiteral("appAboutData"), QVariant::fromValue(KAboutData::applicationData()));
    ctx->setContextProperty(QStringLiteral("feedListModel"), m_feedListModel);
    ctx->setContextProperty(QStringLiteral("articleListModel"), m_articleListModel);
    ctx->setContextProperty(QStringLiteral("categoryListModel"), m_categoryListModel);
    ctx->setContextProperty(QStringLiteral("sidebarModel"), m_sidebarModel);
    ctx->setContextProperty(QStringLiteral("readerBridge"), m_readerBridge);
}
