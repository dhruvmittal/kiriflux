// SPDX-License-Identifier: GPL-3.0-or-later
#include "AppController.h"
#include "ArticleListModel.h"
#include "DatabaseManager.h"
#include "NetworkManager.h"
#include "ReaderBridge.h"
#include "SidebarModel.h"
#include "SyncEngine.h"
#include "kiriflux.h"
#include <KAboutData>
#include <QCoreApplication>
#include <QDebug>
#include <QTimer>

AppController *AppController::s_instance = nullptr;

AppController::AppController(QObject *parent)
    : QObject(parent)
{
}

AppController::~AppController()
{
    if (s_instance == this) {
        s_instance = nullptr;
    }
}

void AppController::setInstance(AppController *instance)
{
    s_instance = instance;
}

AppController *AppController::instance()
{
    return s_instance;
}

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

Settings *AppController::settings() const
{
    return Settings::self();
}

QVariant AppController::aboutData() const
{
    return QVariant::fromValue(KAboutData::applicationData());
}
