// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QJSEngine>
#include <QQmlEngine>
#include <QtQml/qqmlregistration.h>

#include "core/AppController.h"
#include "core/ArticleListModel.h"
#include "core/ReaderBridge.h"
#include "core/SidebarModel.h"
#include "core/SyncEngine.h"
#include "kiriflux.h"

struct AppForeign
{
    Q_GADGET
    QML_FOREIGN(AppController)
    QML_SINGLETON
    QML_NAMED_ELEMENT(App)

public:
    static AppController *create(QQmlEngine *, QJSEngine *)
    {
        AppController *inst = AppController::instance();
        Q_ASSERT(inst);
        QJSEngine::setObjectOwnership(inst, QJSEngine::CppOwnership);
        return inst;
    }
};

struct SyncEngineForeign
{
    Q_GADGET
    QML_FOREIGN(SyncEngine)
    QML_UNCREATABLE("Managed by App")
    QML_NAMED_ELEMENT(SyncEngine)
};

struct ArticleListModelForeign
{
    Q_GADGET
    QML_FOREIGN(ArticleListModel)
    QML_UNCREATABLE("Managed by App")
    QML_NAMED_ELEMENT(ArticleListModel)
};

struct SidebarModelForeign
{
    Q_GADGET
    QML_FOREIGN(SidebarModel)
    QML_UNCREATABLE("Managed by App")
    QML_NAMED_ELEMENT(SidebarModel)
};

struct ReaderBridgeForeign
{
    Q_GADGET
    QML_FOREIGN(ReaderBridge)
    QML_UNCREATABLE("Managed by App")
    QML_NAMED_ELEMENT(ReaderBridge)
};

struct SettingsForeign
{
    Q_GADGET
    QML_FOREIGN(Settings)
    QML_UNCREATABLE("Managed by App")
    QML_NAMED_ELEMENT(KirifluxSettings)
};
