// SPDX-License-Identifier: GPL-3.0-or-later
#include "ReaderBridge.h"
#include "HtmlDocumentParser.h"
#include <QUrl>
#include <QVariantList>
#include <QHash>

ReaderBridge::ReaderBridge(QObject *parent)
    : QObject(parent)
{
}

QVariantMap ReaderBridge::parseArticle(qint64 articleId,
                                       const QString &html,
                                       const QString &baseUrl,
                                       const QColor &bgColor,
                                       const QColor &textColor,
                                       const QColor &highlightColor,
                                       bool isDarkTheme,
                                       int maxMediaWidth,
                                       const QString &playVideoLabel)
{
    const int effMaxWidth = (maxMediaWidth > 0) ? maxMediaWidth : 720;
    const QString effPlayLabel = playVideoLabel.isEmpty() ? QStringLiteral("Play Video") : playVideoLabel;
    const QString key = QStringLiteral("%1|%2|%3|%4|%5|%6|%7|%8")
                            .arg(articleId)
                            .arg(qHash(html))
                            .arg(bgColor.rgba(), 0, 16)
                            .arg(textColor.rgba(), 0, 16)
                            .arg(highlightColor.rgba(), 0, 16)
                            .arg(isDarkTheme ? 1 : 0)
                            .arg(effMaxWidth)
                            .arg(effPlayLabel);

    if (const QVariantMap *cached = m_cache.object(key)) {
        return *cached;
    }

    HtmlDocumentParser::ReaderTheme theme;
    theme.bgColor = bgColor;
    theme.textColor = textColor;
    theme.highlightColor = highlightColor;
    theme.isDarkTheme = isDarkTheme;
    theme.maxMediaWidth = effMaxWidth;
    theme.playVideoLabel = effPlayLabel;

    const HtmlDocumentParser::ReaderDocument doc = HtmlDocumentParser::parseReaderDocument(html, QUrl(baseUrl), theme);

    QVariantList blockList;
    blockList.reserve(doc.blocks.size());
    for (const auto &b : doc.blocks) {
        QVariantMap map;
        switch (b.type) {
        case HtmlDocumentParser::ReaderBlock::Type::RichText:
            map.insert(QStringLiteral("type"), QStringLiteral("richtext"));
            map.insert(QStringLiteral("html"), b.html);
            break;
        case HtmlDocumentParser::ReaderBlock::Type::Image:
            map.insert(QStringLiteral("type"), QStringLiteral("image"));
            map.insert(QStringLiteral("src"), b.src);
            map.insert(QStringLiteral("providerUrl"), b.providerUrl);
            map.insert(QStringLiteral("caption"), b.caption);
            map.insert(QStringLiteral("linkHref"), b.linkHref);
            map.insert(QStringLiteral("intrinsicWidth"), b.intrinsicWidth);
            map.insert(QStringLiteral("intrinsicHeight"), b.intrinsicHeight);
            break;
        case HtmlDocumentParser::ReaderBlock::Type::Code:
            map.insert(QStringLiteral("type"), QStringLiteral("code"));
            map.insert(QStringLiteral("html"), b.html);
            map.insert(QStringLiteral("rawCode"), b.rawCode);
            map.insert(QStringLiteral("language"), b.language);
            break;
        case HtmlDocumentParser::ReaderBlock::Type::Video:
            map.insert(QStringLiteral("type"), QStringLiteral("video"));
            map.insert(QStringLiteral("videoKind"), b.videoKind);
            map.insert(QStringLiteral("embedUrl"), b.embedUrl);
            map.insert(QStringLiteral("openUrl"), b.openUrl);
            map.insert(QStringLiteral("thumbUrl"), b.thumbUrl);
            map.insert(QStringLiteral("title"), b.title);
            map.insert(QStringLiteral("label"), b.label);
            break;
        case HtmlDocumentParser::ReaderBlock::Type::Table:
            map.insert(QStringLiteral("type"), QStringLiteral("table"));
            map.insert(QStringLiteral("html"), b.html);
            break;
        }
        blockList.append(std::move(map));
    }

    QVariantList galleryList;
    galleryList.reserve(doc.gallery.size());
    for (const auto &g : doc.gallery) {
        QVariantMap map;
        map.insert(QStringLiteral("src"), g.src);
        map.insert(QStringLiteral("caption"), g.caption);
        galleryList.append(std::move(map));
    }

    auto *result = new QVariantMap();
    result->insert(QStringLiteral("blocks"), blockList);
    result->insert(QStringLiteral("gallery"), galleryList);
    const QVariantMap copy = *result;
    m_cache.insert(key, result);
    return copy;
}

QVariantMap ReaderBridge::extractYouTubeInfo(const QString &url) const
{
    const auto info = HtmlDocumentParser::extractYouTubeInfo(url);
    if (!info) {
        return {};
    }
    return {
        {QStringLiteral("videoId"), info->videoId},
        {QStringLiteral("thumbUrl"), info->thumbUrl},
        {QStringLiteral("embedUrl"), info->embedUrl},
        {QStringLiteral("openUrl"), info->openUrl}
    };
}

QString ReaderBridge::toProviderImageUrl(const QString &url, int maxWidth) const
{
    return HtmlDocumentParser::toProviderImageUrl(url, maxWidth);
}

QString ReaderBridge::resolveUrl(const QString &rawOrScheme, const QString &baseUrl) const
{
    return HtmlDocumentParser::resolveUrl(rawOrScheme, QUrl(baseUrl));
}

void ReaderBridge::clearCache()
{
    m_cache.clear();
}
