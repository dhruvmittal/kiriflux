// SPDX-License-Identifier: GPL-3.0-or-later
#include <QtTest>
#include <QFile>
#include <QStandardPaths>
#include "../src/core/CredentialStore.h"
#include "../src/core/kiriflux.h"

class CredentialStoreTest : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanupTestCase();
    void testDisabledKeychainFallsBackToConfig();
    void testMigratesLegacyPlaintextAndScrubsConfig();
    void testMigrationFailureKeepsLegacyPlaintext();
    void testReadsFromKeychainWhenConfigEmpty();
    void testSaveWriteAndDelete();
    void testSaveFailureFallsBackToConfig();
};

void CredentialStoreTest::init()
{
    QStandardPaths::setTestModeEnabled(true);
    Settings::self()->setDefaults();
    Settings::self()->save();
}

void CredentialStoreTest::cleanupTestCase()
{
    const QString cfg = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
        + QStringLiteral("/kirifluxrc");
    QFile::remove(cfg);
}

void CredentialStoreTest::testDisabledKeychainFallsBackToConfig()
{
    Settings::self()->setApiKey(QStringLiteral("legacy-key"));
    Settings::self()->save();

    CredentialStore store(false);
    store.load();

    QVERIFY(store.loaded());
    QVERIFY(!store.keychainAvailable());
    QCOMPARE(store.apiKey(), QStringLiteral("legacy-key"));

    store.saveApiKey(QStringLiteral("updated-key"));
    QCOMPARE(store.apiKey(), QStringLiteral("updated-key"));
    QCOMPARE(Settings::self()->apiKey(), QStringLiteral("updated-key"));
}

void CredentialStoreTest::testMigratesLegacyPlaintextAndScrubsConfig()
{
    Settings::self()->setApiKey(QStringLiteral("plain-secret"));
    Settings::self()->save();

    QString storedValue;
    CredentialStore::Backend backend;
    backend.read = [](const QString &, const QString &, auto done) { done(true, true, {}); };
    backend.write = [&](const QString &, const QString &, const QString &val, auto done) {
        storedValue = val;
        done(true);
    };
    backend.remove = [](const QString &, const QString &, auto done) { done(true); };

    CredentialStore store(backend);
    store.load();

    QVERIFY(store.loaded());
    QVERIFY(store.keychainAvailable());
    QCOMPARE(store.apiKey(), QStringLiteral("plain-secret"));
    QCOMPARE(storedValue, QStringLiteral("plain-secret"));
    QVERIFY(Settings::self()->apiKey().isEmpty());
}

void CredentialStoreTest::testMigrationFailureKeepsLegacyPlaintext()
{
    Settings::self()->setApiKey(QStringLiteral("keep-me"));
    Settings::self()->save();

    CredentialStore::Backend backend;
    backend.read = [](const QString &, const QString &, auto done) { done(false, false, {}); };
    backend.write = [](const QString &, const QString &, const QString &, auto done) { done(false); };
    backend.remove = [](const QString &, const QString &, auto done) { done(false); };

    CredentialStore store(backend);
    store.load();

    QVERIFY(store.loaded());
    QVERIFY(!store.keychainAvailable());
    QCOMPARE(store.apiKey(), QStringLiteral("keep-me"));
    QCOMPARE(Settings::self()->apiKey(), QStringLiteral("keep-me"));
}

void CredentialStoreTest::testReadsFromKeychainWhenConfigEmpty()
{
    CredentialStore::Backend backend;
    backend.read = [](const QString &, const QString &, auto done) {
        done(true, false, QStringLiteral("vault-secret"));
    };
    backend.write = [](const QString &, const QString &, const QString &, auto done) { done(true); };
    backend.remove = [](const QString &, const QString &, auto done) { done(true); };

    CredentialStore store(backend);
    store.load();

    QVERIFY(store.loaded());
    QVERIFY(store.keychainAvailable());
    QCOMPARE(store.apiKey(), QStringLiteral("vault-secret"));
    QVERIFY(Settings::self()->apiKey().isEmpty());
}

void CredentialStoreTest::testSaveWriteAndDelete()
{
    QString storedValue;
    bool removed = false;
    CredentialStore::Backend backend;
    backend.read = [](const QString &, const QString &, auto done) { done(true, true, {}); };
    backend.write = [&](const QString &, const QString &, const QString &val, auto done) {
        storedValue = val;
        done(true);
    };
    backend.remove = [&](const QString &, const QString &, auto done) {
        removed = true;
        storedValue.clear();
        done(true);
    };

    CredentialStore store(backend);
    store.load();
    store.saveApiKey(QStringLiteral("new-vault-key"));
    QCOMPARE(store.apiKey(), QStringLiteral("new-vault-key"));
    QCOMPARE(storedValue, QStringLiteral("new-vault-key"));
    QVERIFY(store.keychainAvailable());
    QVERIFY(Settings::self()->apiKey().isEmpty());

    store.saveApiKey(QString());
    QVERIFY(removed);
    QVERIFY(store.apiKey().isEmpty());
    QVERIFY(storedValue.isEmpty());
    QVERIFY(Settings::self()->apiKey().isEmpty());
}

void CredentialStoreTest::testSaveFailureFallsBackToConfig()
{
    CredentialStore::Backend backend;
    backend.read = [](const QString &, const QString &, auto done) { done(true, true, {}); };
    backend.write = [](const QString &, const QString &, const QString &, auto done) { done(false); };
    backend.remove = [](const QString &, const QString &, auto done) { done(false); };

    CredentialStore store(backend);
    store.load();
    store.saveApiKey(QStringLiteral("fallback-key"));

    QCOMPARE(store.apiKey(), QStringLiteral("fallback-key"));
    QVERIFY(!store.keychainAvailable());
    QCOMPARE(Settings::self()->apiKey(), QStringLiteral("fallback-key"));
}

QTEST_GUILESS_MAIN(CredentialStoreTest)
#include "CredentialStoreTest.moc"
