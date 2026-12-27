// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QVariant>
#include "ArticleListModel.h"
#include "CredentialStore.h"
#include "ReaderBridge.h"
#include "SidebarModel.h"
#include "SyncEngine.h"
#include "kiriflux.h"

class DatabaseManager;

class AppController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(SyncEngine *syncEngine READ syncEngine CONSTANT)
    Q_PROPERTY(ArticleListModel *articleListModel READ articleListModel CONSTANT)
    Q_PROPERTY(SidebarModel *sidebarModel READ sidebarModel CONSTANT)
    Q_PROPERTY(ReaderBridge *readerBridge READ readerBridge CONSTANT)
    Q_PROPERTY(CredentialStore *credentials READ credentials CONSTANT)
    Q_PROPERTY(Settings *settings READ settings CONSTANT)
    Q_PROPERTY(QVariant aboutData READ aboutData CONSTANT)

public:
    explicit AppController(QObject *parent = nullptr);
    ~AppController() override;

    static void setInstance(AppController *instance);
    static AppController *instance();

    bool init(const QString &dbPath = {});

    Q_INVOKABLE void optimizeDatabase();
    Q_INVOKABLE void clearImageCache();

    DatabaseManager *databaseManager() const { return m_db; }
    SyncEngine *syncEngine() const { return m_syncEngine; }
    ArticleListModel *articleListModel() const { return m_articleListModel; }
    SidebarModel *sidebarModel() const { return m_sidebarModel; }
    ReaderBridge *readerBridge() const { return m_readerBridge; }
    CredentialStore *credentials() const { return m_credentials; }
    Settings *settings() const;
    QVariant aboutData() const;

private:
    static AppController *s_instance;

    DatabaseManager *m_db{nullptr};
    CredentialStore *m_credentials{nullptr};
    SyncEngine *m_syncEngine{nullptr};
    ArticleListModel *m_articleListModel{nullptr};
    SidebarModel *m_sidebarModel{nullptr};
    ReaderBridge *m_readerBridge{nullptr};
};
