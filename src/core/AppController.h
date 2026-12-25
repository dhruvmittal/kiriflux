// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QQmlContext>
#include <QQmlApplicationEngine>

class FeedListModel;
class ArticleListModel;
class CategoryListModel;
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
    FeedListModel* feedListModel() const { return m_feedListModel; }
    ArticleListModel* articleListModel() const { return m_articleListModel; }
    CategoryListModel* categoryListModel() const { return m_categoryListModel; }
    SidebarModel* sidebarModel() const { return m_sidebarModel; }
    ReaderBridge* readerBridge() const { return m_readerBridge; }

private:
    SyncEngine *m_syncEngine{nullptr};
    FeedListModel *m_feedListModel{nullptr};
    ArticleListModel *m_articleListModel{nullptr};
    CategoryListModel *m_categoryListModel{nullptr};
    SidebarModel *m_sidebarModel{nullptr};
    ReaderBridge *m_readerBridge{nullptr};
};
