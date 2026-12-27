// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QQmlContext>
#include <QQmlApplicationEngine>

class ArticleListModel;
class SidebarModel;
class ReaderBridge;
class SyncEngine;

class AppController : public QObject
{
    Q_OBJECT
public:
    explicit AppController(QObject *parent = nullptr);
    ~AppController() override;

    bool init();
    void registerContextProperties(QQmlApplicationEngine* engine);

    SyncEngine* syncEngine() const { return m_syncEngine; }
    ArticleListModel* articleListModel() const { return m_articleListModel; }
    SidebarModel* sidebarModel() const { return m_sidebarModel; }
    ReaderBridge* readerBridge() const { return m_readerBridge; }

private:
    SyncEngine *m_syncEngine{nullptr};
    ArticleListModel *m_articleListModel{nullptr};
    SidebarModel *m_sidebarModel{nullptr};
    ReaderBridge *m_readerBridge{nullptr};
};
