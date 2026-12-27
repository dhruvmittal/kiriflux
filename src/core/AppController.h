// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QQmlContext>
#include <QQmlApplicationEngine>

class ArticleListModel;
class DatabaseManager;
class SidebarModel;
class ReaderBridge;
class SyncEngine;

class AppController : public QObject
{
    Q_OBJECT
public:
    explicit AppController(QObject *parent = nullptr);
    ~AppController() override;

    bool init(const QString &dbPath = {});
    void registerContextProperties(QQmlApplicationEngine* engine);

    Q_INVOKABLE void optimizeDatabase();
    Q_INVOKABLE void clearImageCache();

    DatabaseManager* databaseManager() const { return m_db; }
    SyncEngine* syncEngine() const { return m_syncEngine; }
    ArticleListModel* articleListModel() const { return m_articleListModel; }
    SidebarModel* sidebarModel() const { return m_sidebarModel; }
    ReaderBridge* readerBridge() const { return m_readerBridge; }

private:
    DatabaseManager *m_db{nullptr};
    SyncEngine *m_syncEngine{nullptr};
    ArticleListModel *m_articleListModel{nullptr};
    SidebarModel *m_sidebarModel{nullptr};
    ReaderBridge *m_readerBridge{nullptr};
};
