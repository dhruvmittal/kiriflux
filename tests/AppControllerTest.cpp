// SPDX-License-Identifier: GPL-3.0-or-later
#include <QtTest>
#include "../src/core/AppController.h"
#include "../src/core/DatabaseManager.h"
#include "../src/core/SyncEngine.h"
#include "kiriflux.h"

class AppControllerTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setApplicationName(QStringLiteral("AppControllerTest"));
    }

    void testInitAndTypedAccessors()
    {
        AppController controller;
        QVERIFY(controller.init(QStringLiteral(":memory:")));

        QVERIFY(controller.databaseManager() != nullptr);
        QVERIFY(controller.syncEngine() != nullptr);
        QVERIFY(controller.articleListModel() != nullptr);
        QVERIFY(controller.sidebarModel() != nullptr);
        QVERIFY(controller.readerBridge() != nullptr);
        QCOMPARE(controller.settings(), Settings::self());
        QVERIFY(controller.aboutData().isValid());

        AppController::setInstance(&controller);
        QCOMPARE(AppController::instance(), &controller);

        controller.optimizeDatabase();
        controller.clearImageCache();
    }

    void testDestructorClearsInstance()
    {
        {
            AppController controller;
            QVERIFY(controller.init(QStringLiteral(":memory:")));
            AppController::setInstance(&controller);
            QCOMPARE(AppController::instance(), &controller);
        }
        QCOMPARE(AppController::instance(), nullptr);
    }
};

QTEST_GUILESS_MAIN(AppControllerTest)
#include "AppControllerTest.moc"
