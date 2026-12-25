// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QCache>
#include <QColor>
#include <QObject>
#include <QVariantMap>

class ReaderBridge : public QObject
{
    Q_OBJECT
public:
    explicit ReaderBridge(QObject *parent = nullptr);

    Q_INVOKABLE QVariantMap parseArticle(qint64 articleId,
                                         const QString &html,
                                         const QString &baseUrl,
                                         const QColor &bgColor,
                                         const QColor &textColor,
                                         const QColor &highlightColor,
                                         bool isDarkTheme,
                                         int maxMediaWidth = 720,
                                         const QString &playVideoLabel = QString());

    Q_INVOKABLE QVariantMap extractYouTubeInfo(const QString &url) const;
    Q_INVOKABLE QString toProviderImageUrl(const QString &url, int maxWidth = 0) const;
    Q_INVOKABLE QString resolveUrl(const QString &rawOrScheme, const QString &baseUrl) const;
    Q_INVOKABLE void clearCache();

private:
    QCache<QString, QVariantMap> m_cache{48};
};
