// SPDX-License-Identifier: GPL-3.0-or-later
#include "CredentialStore.h"
#include "KirifluxLogging.h"
#include "kiriflux.h"

#include <QPointer>
#include <QStandardPaths>
#include <qt6keychain/keychain.h>

namespace {

constexpr auto kServiceName = "org.kde.kiriflux";
constexpr auto kApiKeyEntry = "miniflux_api_key";

bool shouldUseSystemKeychainByDefault()
{
    return !QStandardPaths::isTestModeEnabled()
        && qEnvironmentVariableIsEmpty("KIRIFLUX_DISABLE_KEYCHAIN");
}

} // namespace

CredentialStore::Backend CredentialStore::defaultSystemBackend(QObject *context)
{
    Backend b;
    QPointer<QObject> guard(context);

    b.read = [guard](const QString &service, const QString &key,
                     std::function<void(bool ok, bool notFound, const QString &value)> done) {
        auto *job = new QKeychain::ReadPasswordJob(service, guard);
        job->setKey(key);
        job->setAutoDelete(true);
        QObject::connect(job, &QKeychain::Job::finished, guard, [job, done = std::move(done)]() {
            const auto err = job->error();
            if (err == QKeychain::NoError) {
                done(true, false, job->textData());
            } else if (err == QKeychain::EntryNotFound) {
                done(true, true, {});
            } else {
                qCWarning(KIRIFLUX_SYNC) << "Keychain read failed:" << job->errorString();
                done(false, false, {});
            }
        });
        job->start();
    };

    b.write = [guard](const QString &service, const QString &key, const QString &value,
                      std::function<void(bool ok)> done) {
        auto *job = new QKeychain::WritePasswordJob(service, guard);
        job->setKey(key);
        job->setTextData(value);
        job->setAutoDelete(true);
        QObject::connect(job, &QKeychain::Job::finished, guard, [job, done = std::move(done)]() {
            if (job->error() == QKeychain::NoError) {
                done(true);
            } else {
                qCWarning(KIRIFLUX_SYNC) << "Keychain write failed:" << job->errorString();
                done(false);
            }
        });
        job->start();
    };

    b.remove = [guard](const QString &service, const QString &key,
                       std::function<void(bool ok)> done) {
        auto *job = new QKeychain::DeletePasswordJob(service, guard);
        job->setKey(key);
        job->setAutoDelete(true);
        QObject::connect(job, &QKeychain::Job::finished, guard, [job, done = std::move(done)]() {
            const auto err = job->error();
            if (err == QKeychain::NoError || err == QKeychain::EntryNotFound) {
                done(true);
            } else {
                qCWarning(KIRIFLUX_SYNC) << "Keychain delete failed:" << job->errorString();
                done(false);
            }
        });
        job->start();
    };

    return b;
}

CredentialStore::CredentialStore(QObject *parent)
    : CredentialStore(shouldUseSystemKeychainByDefault(), parent)
{
}

CredentialStore::CredentialStore(bool useSystemKeychain, QObject *parent)
    : QObject(parent)
    , m_useKeychain(useSystemKeychain)
{
    if (m_useKeychain) {
        m_backend = defaultSystemBackend(this);
    }
}

CredentialStore::CredentialStore(Backend backend, QObject *parent)
    : QObject(parent)
    , m_backend(std::move(backend))
    , m_useKeychain(true)
{
}

void CredentialStore::setKeychainAvailable(bool available)
{
    if (m_keychainAvailable == available) {
        return;
    }
    m_keychainAvailable = available;
    emit keychainAvailableChanged();
}

void CredentialStore::setLoaded(bool loaded)
{
    if (m_loaded == loaded) {
        return;
    }
    m_loaded = loaded;
    emit loadedChanged();
}

void CredentialStore::setApiKeyInternal(const QString &key)
{
    if (m_apiKey == key) {
        return;
    }
    m_apiKey = key;
    emit apiKeyChanged();
}

void CredentialStore::load()
{
    const QString legacyKey = Settings::self()->apiKey();
    if (!m_useKeychain || !m_backend.read || !m_backend.write) {
        setApiKeyInternal(legacyKey);
        setKeychainAvailable(false);
        setLoaded(true);
        return;
    }

    const QString service = QString::fromLatin1(kServiceName);
    const QString entry = QString::fromLatin1(kApiKeyEntry);

    if (!legacyKey.isEmpty()) {
        // Expose immediately so startup sync isn't delayed, then migrate out of plaintext KConfig.
        setApiKeyInternal(legacyKey);
        setLoaded(true);
        QPointer<CredentialStore> self(this);
        m_backend.write(service, entry, legacyKey, [self](bool ok) {
            if (!self) {
                return;
            }
            if (ok) {
                Settings::self()->setApiKey(QString());
                Settings::self()->save();
                self->setKeychainAvailable(true);
            } else {
                self->setKeychainAvailable(false);
            }
        });
        return;
    }

    QPointer<CredentialStore> self(this);
    m_backend.read(service, entry, [self](bool ok, bool notFound, const QString &value) {
        if (!self) {
            return;
        }
        if (ok) {
            self->setKeychainAvailable(true);
            self->setApiKeyInternal(notFound ? QString() : value);
        } else {
            self->setKeychainAvailable(false);
        }
        self->setLoaded(true);
    });
}

void CredentialStore::saveApiKey(const QString &key)
{
    setApiKeyInternal(key);

    if (!m_useKeychain || !m_backend.write || !m_backend.remove) {
        Settings::self()->setApiKey(key);
        Settings::self()->save();
        setKeychainAvailable(false);
        return;
    }

    const QString service = QString::fromLatin1(kServiceName);
    const QString entry = QString::fromLatin1(kApiKeyEntry);
    QPointer<CredentialStore> self(this);

    if (key.isEmpty()) {
        Settings::self()->setApiKey(QString());
        Settings::self()->save();
        m_backend.remove(service, entry, [self](bool ok) {
            if (self) {
                self->setKeychainAvailable(ok);
            }
        });
        return;
    }

    m_backend.write(service, entry, key, [self, key](bool ok) {
        if (!self) {
            return;
        }
        if (ok) {
            Settings::self()->setApiKey(QString());
            Settings::self()->save();
            self->setKeychainAvailable(true);
        } else {
            Settings::self()->setApiKey(key);
            Settings::self()->save();
            self->setKeychainAvailable(false);
        }
    });
}
