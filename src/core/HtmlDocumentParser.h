// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QColor>
#include <QList>
#include <QString>
#include <QUrl>
#include <optional>

namespace HtmlDocumentParser {

struct YouTubeInfo {
    QString videoId;
    QString thumbUrl;
    QString embedUrl;
    QString openUrl;
};

struct ReaderTheme {
    QColor bgColor = QColor(255, 255, 255);
    QColor textColor = QColor(35, 38, 41);
    QColor highlightColor = QColor(61, 174, 233);
    bool isDarkTheme = false;
    int maxMediaWidth = 720;
    QString playVideoLabel = QStringLiteral("Play Video");
};

struct ReaderBlock {
    enum class Type {
        RichText,
        Image,
        Code,
        Video,
        Table
    };

    Type type = Type::RichText;
    QString html;

    // Image fields
    QString src;
    QString providerUrl;
    QString caption;
    QString linkHref;
    int intrinsicWidth = 0;
    int intrinsicHeight = 0;

    // Code fields
    QString rawCode;
    QString language;

    // Video fields
    QString videoKind;
    QString embedUrl;
    QString openUrl;
    QString thumbUrl;
    QString title;
    QString label;
};

struct GalleryImage {
    QString src;
    QString caption;
};

struct ReaderDocument {
    QList<ReaderBlock> blocks;
    QList<GalleryImage> gallery;
};

QString colorToHex(const QColor &c);
QString blendHex(const QColor &base, const QColor &overlay, double alpha);
QString resolveUrl(const QString &rawOrScheme, const QUrl &baseUrl);
QString toProviderImageUrl(const QString &url, int maxWidth = 0);
std::optional<YouTubeInfo> extractYouTubeInfo(const QString &urlStr);
QString extractYouTubeIdFromThumbUrl(const QString &urlStr);
bool isKnownVideoEmbedUrl(const QString &urlStr);
QString extractHostname(const QString &urlStr);

QString stripHtmlToPlainText(const QString &html);
bool hasMeaningfulHtmlContent(const QString &html);
QList<QUrl> extractImageUrls(const QString &html, const QUrl &baseUrl);
QList<GalleryImage> extractArticleImages(const QString &html, const QUrl &baseUrl);
ReaderDocument parseReaderDocument(const QString &html, const QUrl &baseUrl, const ReaderTheme &theme = {});

} // namespace HtmlDocumentParser
