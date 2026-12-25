// SPDX-License-Identifier: GPL-3.0-or-later
#include <QColor>
#include <QUrl>
#include <QtTest>

#include "../src/core/HtmlDocumentParser.h"
#include "../src/core/ReaderBridge.h"

using namespace HtmlDocumentParser;

class HtmlDocumentParserTest : public QObject
{
    Q_OBJECT

private:
    static ReaderTheme makeTheme(bool dark, int maxWidth = 720)
    {
        ReaderTheme t;
        t.isDarkTheme = dark;
        t.maxMediaWidth = maxWidth;
        if (dark) {
            t.bgColor = QColor::fromRgbF(0.11, 0.12, 0.13);
            t.textColor = QColor::fromRgbF(0.94, 0.94, 0.95);
        } else {
            t.bgColor = QColor(255, 255, 255);
            t.textColor = QColor(35, 38, 41);
        }
        t.highlightColor = QColor(61, 174, 233);
        return t;
    }

private slots:
    void testRelativeAndProtocolRelativeUrls()
    {
        QCOMPARE(resolveUrl(QStringLiteral("//cdn.example.com/pic.png"), QUrl(QStringLiteral("https://blog.example.com/a/b"))),
                 QStringLiteral("https://cdn.example.com/pic.png"));
        QCOMPARE(resolveUrl(QStringLiteral("//cdn.example.com/pic.png"), QUrl(QStringLiteral("http://blog.example.com/a/b"))),
                 QStringLiteral("http://cdn.example.com/pic.png"));
        QCOMPARE(resolveUrl(QStringLiteral("/assets/logo.png"), QUrl(QStringLiteral("https://blog.example.com/a/b/page.html"))),
                 QStringLiteral("https://blog.example.com/assets/logo.png"));
        QCOMPARE(resolveUrl(QStringLiteral("img/shot.webp"), QUrl(QStringLiteral("https://blog.example.com/a/b/page.html"))),
                 QStringLiteral("https://blog.example.com/a/b/img/shot.webp"));
        QCOMPARE(resolveUrl(QStringLiteral("data:image/png;base64,AAAA"), QUrl(QStringLiteral("https://blog.example.com/"))),
                 QStringLiteral("data:image/png;base64,AAAA"));
        QCOMPARE(resolveUrl(QStringLiteral("kiriflux-img:https%3A%2F%2Fexample.com%2Fx.jpg"), QUrl()),
                 QStringLiteral("https://example.com/x.jpg"));
    }

    void testPlainTextMeaningfulAndImageUrls()
    {
        QCOMPARE(stripHtmlToPlainText(QStringLiteral("<script>alert(1)</script><style>p{}</style><p>Hello &amp; <b>World</b></p><p>Line&nbsp;2</p>")),
                 QStringLiteral("Hello & World Line 2"));
        QVERIFY(!hasMeaningfulHtmlContent(QStringLiteral("")));
        QVERIFY(!hasMeaningfulHtmlContent(QStringLiteral("<p>&nbsp;</p><p>   </p><script>x</script>")));
        QVERIFY(hasMeaningfulHtmlContent(QStringLiteral("<p>Hello</p>")));
        QVERIFY(hasMeaningfulHtmlContent(QStringLiteral("<img src=\"https://example.com/comic.png\">")));

        const auto urls = extractImageUrls(
            QStringLiteral("<img src=\"/a.png\"><img src=\"//cdn.example.com/b.jpg\"><img src=\"/a.png\"><img src=\"data:image/png;base64,AA==\"><img src=\"javascript:x\">"),
            QUrl(QStringLiteral("https://site.example/post/")));
        QCOMPARE(urls.size(), 2);
        QCOMPARE(urls.at(0), QUrl(QStringLiteral("https://site.example/a.png")));
        QCOMPARE(urls.at(1), QUrl(QStringLiteral("https://cdn.example.com/b.jpg")));
    }

    void testImagesIconsFiguresAndPictures()
    {
        const QUrl base(QStringLiteral("https://www.gamingonlinux.com/2025/01/sample/"));
        const ReaderTheme theme = makeTheme(false, 500);

        const QString html = QStringLiteral(
            "<p>Intro</p>"
            "<p><img src=\"https://www.gamingonlinux.com/uploads/social/mastodon.png?v=1&amp;size=lg\" alt=\"Mastodon\"></p>"
            "<p><img src=\"https://www.gamingonlinux.com/templates/default/images/social/bluesky.png\" width=\"24\" height=\"24\" alt=\"Bluesky\"></p>"
            "<img src=\"/track.gif\" height=\"1\">"
            "<figure><picture><source srcset=\"/pic/hero-2x.webp 2x, /pic/hero.webp 1x\"><img width=\"1200\" height=\"600\" alt=\"Alt\"></picture><figcaption>Nice &mdash; caption &#x1F600;</figcaption></figure>");

        const ReaderDocument doc = parseReaderDocument(html, base, theme);
        QVERIFY(doc.blocks.size() >= 3);

        // First unsized image gets maxw=500 route
        const ReaderBlock *unsizedImg = nullptr;
        const ReaderBlock *figureImg = nullptr;
        for (const auto &b : doc.blocks) {
            if (b.type == ReaderBlock::Type::Image && b.src.contains(QLatin1String("mastodon.png"))) {
                unsizedImg = &b;
            }
            if (b.type == ReaderBlock::Type::Image && b.src.contains(QLatin1String("hero-2x.webp"))) {
                figureImg = &b;
            }
        }
        QVERIFY(unsizedImg != nullptr);
        QVERIFY(unsizedImg->providerUrl.contains(QLatin1String("image://kiriflux/img/maxw=500/")));
        QVERIFY(figureImg != nullptr);
        QCOMPARE(figureImg->intrinsicWidth, 1200);
        QCOMPARE(figureImg->intrinsicHeight, 600);
        QCOMPARE(figureImg->caption, QStringLiteral("Nice — caption 😀"));
        QVERIFY(!figureImg->providerUrl.contains(QLatin1String("img/maxw=")));

        // Gallery skips small icon (24px) and 1px tracker, includes unsized + figure
        QCOMPARE(doc.gallery.size(), 2);
        QCOMPARE(doc.gallery.at(1).caption, QStringLiteral("Nice — caption 😀"));

        // Small icon stays inline in RichText block
        bool foundInlineIcon = false;
        for (const auto &b : doc.blocks) {
            if (b.type == ReaderBlock::Type::RichText && b.html.contains(QLatin1String("bluesky.png")) && b.html.contains(QLatin1String("width=\"24\""))) {
                foundInlineIcon = true;
            }
        }
        QVERIFY(foundInlineIcon);
    }

    void testYouTubeGdprVideoEmbedsAndHtml5()
    {
        const QUrl base(QStringLiteral("https://example.org/post/"));
        const QString html = QStringLiteral(
            "<img src=\"https://i.ytimg.com/vi/dQw4w9WgXcQ/hqdefault.jpg\" alt=\"YouTube video preview\">"
            "<p><strong>Load this video from YouTube?</strong></p>"
            "<p>Loading this content will set cookies from Google.</p>"
            "<p><a href=\"https://www.youtube.com/watch?v=dQw4w9WgXcQ\">Watch on YouTube</a></p>"
            "<a href=\"https://www.youtube.com/watch?v=abc123XYZ00&amp;t=42\" title=\"Cool &lt;Demo&gt;\"><img src=\"https://cdn.example.net/thumb.jpg\"></a>"
            "<iframe src=\"https://player.vimeo.com/video/12345678\"></iframe>"
            "<iframe src=\"https://untrusted.example.com/widget\"></iframe>"
            "<video poster=\"/media/poster.png\"><source src=\"/media/clip.mp4\" type=\"video/mp4\"></video>");

        const ReaderDocument doc = parseReaderDocument(html, base, makeTheme(true));
        int videoCount = 0;
        for (const auto &b : doc.blocks) {
            if (b.type == ReaderBlock::Type::Video) {
                ++videoCount;
            }
            if (b.type == ReaderBlock::Type::RichText) {
                QVERIFY(!b.html.contains(QLatin1String("Load this video from YouTube?")));
                QVERIFY(!b.html.contains(QLatin1String("cookies")));
            }
        }
        // GDPR YT + linked YT + Vimeo + HTML5 video (untrusted iframe dropped)
        QCOMPARE(videoCount, 4);
        QCOMPARE(doc.blocks.at(1).embedUrl, QStringLiteral("https://www.youtube-nocookie.com/embed/abc123XYZ00?autoplay=1&rel=0&start=42"));
        QCOMPARE(doc.blocks.at(1).label, QStringLiteral("Play Video: Cool <Demo>"));
        QCOMPARE(doc.blocks.at(2).label, QStringLiteral("Play Embedded Video (player.vimeo.com)"));
        QCOMPARE(doc.blocks.at(3).videoKind, QStringLiteral("html5"));
        QCOMPARE(doc.blocks.at(3).embedUrl, QStringLiteral("https://example.org/media/clip.mp4"));

        QCOMPARE(extractYouTubeIdFromThumbUrl(QStringLiteral("https://cdn.example.net/youtube/AbCdEf12345.webp?w=640")),
                 QStringLiteral("AbCdEf12345"));
        QVERIFY(isKnownVideoEmbedUrl(QStringLiteral("https://clips.twitch.tv/embed?clip=Fun")));
        QVERIFY(!isKnownVideoEmbedUrl(QStringLiteral("https://example.com/page")));
    }

    void testCoarseProseCoalescingCodeHighlightingAndTable()
    {
        const QString html = QStringLiteral(
            "<p></p><h1>Title</h1><p>First &nbsp;</p><p><br/></p><p>Second with <code>foo()</code></p>"
            "<ul><li>Item 1</li><li>Item 2</li></ul>"
            "<blockquote>Outer<blockquote>Inner</blockquote></blockquote>"
            "<pre><code class=\"language-cpp\">int main() { return 0; } // $1 $&amp; $` $'</code></pre>"
            "<table><tr><th>Name</th></tr><tr><td>Val</td></tr></table>"
            "<p>After table</p>");

        const ReaderDocument doc = parseReaderDocument(html, QUrl(QStringLiteral("https://example.com/")), makeTheme(false));
        QCOMPARE(doc.blocks.size(), 4);
        QCOMPARE(doc.blocks.at(0).type, ReaderBlock::Type::RichText);
        QVERIFY(doc.blocks.at(0).html.contains(QLatin1String("Title")));
        QVERIFY(doc.blocks.at(0).html.contains(QLatin1String("First")));
        QVERIFY(doc.blocks.at(0).html.contains(QLatin1String("Second")));
        QVERIFY(doc.blocks.at(0).html.contains(QLatin1String("Item 1")));
        QVERIFY(doc.blocks.at(0).html.contains(QLatin1String("Inner")));
        QVERIFY(doc.blocks.at(0).html.contains(QLatin1String("<td width=\"4\" bgcolor=\"")));

        QCOMPARE(doc.blocks.at(1).type, ReaderBlock::Type::Code);
        QCOMPARE(doc.blocks.at(1).language, QStringLiteral("cpp"));
        QVERIFY(doc.blocks.at(1).rawCode.contains(QLatin1String("$1 $& $` $'")));
        QVERIFY(doc.blocks.at(1).html.contains(QLatin1String("span style=")));

        QCOMPARE(doc.blocks.at(2).type, ReaderBlock::Type::Table);
        QVERIFY(doc.blocks.at(2).html.contains(QLatin1String("border=\"1\"")));
        QVERIFY(doc.blocks.at(2).html.contains(QLatin1String("<th bgcolor=\"")));

        QCOMPARE(doc.blocks.at(3).type, ReaderBlock::Type::RichText);
        QVERIFY(doc.blocks.at(3).html.contains(QLatin1String("After table")));
    }

    void testExternalAdImageRuns()
    {
        const QUrl base(QStringLiteral("https://example.com/2026/12/post/"));

        // Ad carousel run stripped from both blocks and gallery
        const QString adHtml = QStringLiteral(
            "<p>Intro</p>"
            "<p><img src=\"https://example.com/hero.jpg\" width=\"600\" height=\"400\" alt=\"Hero\"></p>"
            "<p><a href=\"https://sponsor1.example.org/deal\"><img src=\"https://i0.wp.com/example.com/ad1.jpg\"></a></p>"
            "<p></p><br/>"
            "<p><a href=\"https://sponsor2.example.net/\"><img src=\"https://i0.wp.com/example.com/ad2.jpg\"></a></p>"
            "<p>&nbsp;</p>"
            "<p><a href=\"https://sponsor3.example.io/shop\"><img src=\"https://i0.wp.com/example.com/ad3.jpg\"></a></p>"
            "<p>Outro</p>");
        const ReaderDocument doc = parseReaderDocument(adHtml, base, makeTheme(false));
        QCOMPARE(doc.gallery.size(), 1);
        QCOMPARE(doc.gallery.first().src, QStringLiteral("https://example.com/hero.jpg"));
        for (const auto &b : doc.blocks) {
            QVERIFY(!b.src.contains(QLatin1String("ad1.jpg")));
            QVERIFY(!b.src.contains(QLatin1String("ad2.jpg")));
            QVERIFY(!b.src.contains(QLatin1String("ad3.jpg")));
        }

        // YouTube roundup preserved (3 video blocks)
        const QString ytRoundup = QStringLiteral(
            "<a href=\"https://www.youtube.com/watch?v=vidOne11111\"><img src=\"https://i.ytimg.com/vi/vidOne11111/hqdefault.jpg\"></a>"
            "<a href=\"https://www.youtube.com/watch?v=vidTwo22222\"><img src=\"https://i.ytimg.com/vi/vidTwo22222/hqdefault.jpg\"></a>"
            "<a href=\"https://www.youtube.com/watch?v=vidThr33333\"><img src=\"https://i.ytimg.com/vi/vidThr33333/hqdefault.jpg\"></a>");
        QCOMPARE(parseReaderDocument(ytRoundup, base).blocks.size(), 3);

        // Lightbox links (href == src), same-host links, and 2-image external runs preserved
        const QString lbHtml = QStringLiteral(
            "<a href=\"http://cdn.other.net/p1.jpg/\"><img src=\"https://cdn.other.net/p1.jpg\"></a>"
            "<a href=\"https://cdn.other.net/p2.jpg\"><img src=\"https://cdn.other.net/p2.jpg\"></a>"
            "<a href=\"https://cdn.other.net/p3.jpg\"><img src=\"https://cdn.other.net/p3.jpg\"></a>");
        QCOMPARE(extractArticleImages(lbHtml, base).size(), 3);

        const QString sameHost = QStringLiteral(
            "<a href=\"https://shop.example.com/1\"><img src=\"https://cdn.example.com/1.jpg\"></a>"
            "<a href=\"https://shop.example.com/2\"><img src=\"https://cdn.example.com/2.jpg\"></a>"
            "<a href=\"https://example.com/3\"><img src=\"https://cdn.example.com/3.jpg\"></a>");
        QCOMPARE(extractArticleImages(sameHost, base).size(), 3);

        const QString shortRun = QStringLiteral(
            "<a href=\"https://ext1.org/a\"><img src=\"https://example.com/s1.jpg\"></a>"
            "<a href=\"https://ext2.org/b\"><img src=\"https://example.com/s2.jpg\"></a>");
        QCOMPARE(extractArticleImages(shortRun, base).size(), 2);

        // All-ad HTML yields empty blocks
        const QString onlyAds = QStringLiteral(
            "<p><a href=\"https://a1.org/\"><img src=\"https://example.com/a1.jpg\"></a></p>"
            "<p><a href=\"https://a2.org/\"><img src=\"https://example.com/a2.jpg\"></a></p>"
            "<p><a href=\"https://a3.org/\"><img src=\"https://example.com/a3.jpg\"></a></p>");
        QVERIFY(parseReaderDocument(onlyAds, base).blocks.isEmpty());
    }

    void testReaderBridgeCachingAndHelpers()
    {
        ReaderBridge bridge;
        const QVariantMap res1 = bridge.parseArticle(
            42, QStringLiteral("<p>Hello</p>"), QStringLiteral("https://example.com/"),
            QColor(255, 255, 255), QColor(0, 0, 0), QColor(61, 174, 233), false, 720, QStringLiteral("Play"));
        const QVariantMap res2 = bridge.parseArticle(
            42, QStringLiteral("<p>Hello</p>"), QStringLiteral("https://example.com/"),
            QColor(255, 255, 255), QColor(0, 0, 0), QColor(61, 174, 233), false, 720, QStringLiteral("Play"));
        QCOMPARE(res1, res2);
        QCOMPARE(res1.value(QStringLiteral("blocks")).toList().size(), 1);
        QVERIFY(!bridge.extractYouTubeInfo(QStringLiteral("https://youtu.be/dQw4w9WgXcQ")).isEmpty());
        QVERIFY(bridge.extractYouTubeInfo(QStringLiteral("https://example.com/")).isEmpty());
        QVERIFY(bridge.toProviderImageUrl(QStringLiteral("https://example.com/a.jpg"), 400).startsWith(QLatin1String("image://kiriflux/img/maxw=400/")));
        QCOMPARE(bridge.resolveUrl(QStringLiteral("/p.jpg"), QStringLiteral("https://example.com/a/b")), QStringLiteral("https://example.com/p.jpg"));
        bridge.clearCache();
    }

    void testInlineImageClampingAndDlGalleryUnwrap()
    {
        const QUrl base(QStringLiteral("https://example.com/post/"));
        const ReaderTheme theme = makeTheme(false, 720);

        const QString listImgHtml = QStringLiteral(
            "<ul><li><a href=\"https://example.com/full.jpg\">"
            "<img width=\"1920\" height=\"1354\" src=\"https://example.com/big.jpg\">"
            "</a></li></ul>");
        const ReaderDocument listDoc = parseReaderDocument(listImgHtml, base, theme);
        QCOMPARE(listDoc.blocks.size(), 1);
        QCOMPARE(listDoc.blocks.at(0).type, ReaderBlock::Type::RichText);
        QVERIFY(listDoc.blocks.at(0).html.contains(QLatin1String("width=\"720\"")));
        QVERIFY(listDoc.blocks.at(0).html.contains(QLatin1String("height=\"508\"")));
        QVERIFY(listDoc.blocks.at(0).html.contains(QLatin1String("image://kiriflux/img/maxw=720/")));

        const QString dlGalleryHtml = QStringLiteral(
            "<dl><dt><a href=\"https://example.com/g.jpg\">"
            "<img src=\"https://example.com/g.jpg\" width=\"1920\" height=\"1354\">"
            "</a></dt></dl>");
        const ReaderDocument dlDoc = parseReaderDocument(dlGalleryHtml, base, theme);
        QCOMPARE(dlDoc.blocks.size(), 1);
        QCOMPARE(dlDoc.blocks.at(0).type, ReaderBlock::Type::Image);
        QCOMPARE(dlDoc.blocks.at(0).intrinsicWidth, 1920);
        QCOMPARE(dlDoc.blocks.at(0).intrinsicHeight, 1354);
    }
};

QTEST_GUILESS_MAIN(HtmlDocumentParserTest)
#include "HtmlDocumentParserTest.moc"
