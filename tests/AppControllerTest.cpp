#include <QtTest>
#include "../src/core/AppController.h"
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include "../src/core/DatabaseManager.h"
#include "../src/core/SyncEngine.h"
#include "kiriflux.h"

class AppControllerTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase() {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setApplicationName("AppControllerTest");
        DatabaseManager::instance().initWithPath(QStringLiteral(":memory:"));
    }

    void testInit() {
        AppController controller;
        // Verify init succeeds
        QVERIFY(controller.init());
        
        // Verify models and SyncEngine are instantiated
        QVERIFY(controller.syncEngine() != nullptr);
        QVERIFY(controller.feedListModel() != nullptr);
        QVERIFY(controller.articleListModel() != nullptr);
        QVERIFY(controller.categoryListModel() != nullptr);
    }

    void testContextRegistration() {
        AppController controller;
        QVERIFY(controller.init());
        controller.registerContextProperties(nullptr);
        QQmlApplicationEngine engine;
        
        controller.registerContextProperties(&engine);
        
        QQmlContext* ctx = engine.rootContext();
        QVERIFY(ctx != nullptr);
        
        // Check if context properties are correctly set
        QCOMPARE(ctx->contextProperty("syncEngine").value<QObject*>(), controller.syncEngine());
        QVERIFY(ctx->contextProperty("networkManager").value<QObject*>() != nullptr);
        QVERIFY(ctx->contextProperty("settings").value<QObject*>() != nullptr);
        QVERIFY(ctx->contextProperty("appAboutData").isValid());
        QVERIFY(ctx->contextProperty("feedListModel").value<QObject*>() != nullptr);
        QVERIFY(ctx->contextProperty("articleListModel").value<QObject*>() != nullptr);
        QVERIFY(ctx->contextProperty("categoryListModel").value<QObject*>() != nullptr);
    }
};

QTEST_GUILESS_MAIN(AppControllerTest)
#include "AppControllerTest.moc"
