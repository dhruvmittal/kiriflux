// SPDX-License-Identifier: GPL-3.0-or-later
#include <KLocalizedQmlContext>
#include <KLocalizedString>
#include <QColor>
#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QUrl>
#include <QtTest>
#include <memory>

#include "../src/KirifluxImageProvider.h"
#include "../src/core/ReaderBridge.h"

class QmlReaderTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setApplicationName(QStringLiteral("QmlReaderTest"));
        KLocalizedString::setApplicationDomain("kiriflux");
    }

    void testReaderBlockListLoadsAndRendersAllBlockTypes()
    {
        QQmlEngine engine;
        engine.addImageProvider(QStringLiteral("kiriflux"), new KirifluxImageProvider());
        KLocalization::setupLocalizedContext(&engine);

        ReaderBridge bridge;
        engine.rootContext()->setContextProperty(QStringLiteral("readerBridge"), &bridge);

        // Use offline data: URI for image and local html5 video so tests never touch the network
        const QString html = QStringLiteral(
            "<p>Intro paragraph</p>"
            "<img src=\"data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAEhQGAhKmMIQAAAABJRU5ErkJggg==\" width=\"800\" height=\"400\" alt=\"Hero\">"
            "<pre><code class=\"language-cpp\">int x = 1;</code></pre>"
            "<video src=\"file:///tmp/demo.mp4\"></video>"
            "<table><tr><th>A</th></tr><tr><td>B</td></tr></table>");

        const QVariantMap doc = bridge.parseArticle(
            1, html, QStringLiteral("https://example.com/post/"),
            QColor(255, 255, 255), QColor(30, 30, 30), QColor(61, 174, 233),
            false, 640, QStringLiteral("Play Video"));
        const QVariantList blocks = doc.value(QStringLiteral("blocks")).toList();
        QCOMPARE(blocks.size(), 5);

        const QUrl qmlUrl = QUrl::fromLocalFile(QStringLiteral(KIRIFLUX_SOURCE_DIR "/src/ui/ReaderBlockList.qml"));
        QQmlComponent component(&engine, qmlUrl);
        if (component.isError()) {
            qWarning() << component.errorString();
        }
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));

        QQuickWindow window;
        window.resize(700, 900);

        std::unique_ptr<QObject> obj(component.create());
        QVERIFY(obj != nullptr);
        auto *item = qobject_cast<QQuickItem *>(obj.get());
        QVERIFY(item != nullptr);
        item->setParentItem(window.contentItem());
        item->setWidth(640.0);
        obj->setProperty("blocks", blocks);
        obj->setProperty("articleUrl", QStringLiteral("https://example.com/post/"));

        window.create();
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window, 2000));
        QCoreApplication::processEvents();
        QVERIFY2(QTest::qWaitFor([item]() { return item->implicitHeight() > 0 && item->height() > 0; }, 2000),
                 qPrintable(QStringLiteral("implicitHeight=%1 height=%2 children=%3")
                                .arg(item->implicitHeight()).arg(item->height()).arg(item->childItems().size())));
        QVERIFY(item->childItems().size() >= 5);
    }
};

QTEST_MAIN(QmlReaderTest)
#include "QmlReaderTest.moc"
