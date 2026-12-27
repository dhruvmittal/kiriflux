// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QString>
#include <functional>

class CredentialStore : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString apiKey READ apiKey NOTIFY apiKeyChanged)
    Q_PROPERTY(bool keychainAvailable READ keychainAvailable NOTIFY keychainAvailableChanged)
    Q_PROPERTY(bool loaded READ loaded NOTIFY loadedChanged)

public:
    struct Backend {
        std::function<void(const QString &service, const QString &key,
                           std::function<void(bool ok, bool notFound, const QString &value)> done)> read;
        std::function<void(const QString &service, const QString &key, const QString &value,
                           std::function<void(bool ok)> done)> write;
        std::function<void(const QString &service, const QString &key,
                           std::function<void(bool ok)> done)> remove;
    };

    explicit CredentialStore(QObject *parent = nullptr);
    CredentialStore(bool useSystemKeychain, QObject *parent = nullptr);
    CredentialStore(Backend backend, QObject *parent = nullptr);

    QString apiKey() const { return m_apiKey; }
    bool keychainAvailable() const { return m_keychainAvailable; }
    bool loaded() const { return m_loaded; }

    void load();
    Q_INVOKABLE void saveApiKey(const QString &key);

signals:
    void apiKeyChanged();
    void keychainAvailableChanged();
    void loadedChanged();

private:
    void setKeychainAvailable(bool available);
    void setLoaded(bool loaded);
    void setApiKeyInternal(const QString &key);

    static Backend defaultSystemBackend(QObject *context);

    Backend m_backend;
    bool m_useKeychain = false;
    QString m_apiKey;
    bool m_keychainAvailable = false;
    bool m_loaded = false;
};
