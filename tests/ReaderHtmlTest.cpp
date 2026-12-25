// SPDX-License-Identifier: GPL-3.0-or-later
#include <QFile>
#include <QJSEngine>
#include <QJSValue>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTextStream>
#include <QUrl>
#include <QtTest>

class ReaderHtmlTest : public QObject
{
    Q_OBJECT

private:
    QJSEngine m_engine;

    QJSValue makeColor(double r, double g, double b)
    {
        QJSValue c = m_engine.newObject();
        c.setProperty(QStringLiteral("r"), r);
        c.setProperty(QStringLiteral("g"), g);
        c.setProperty(QStringLiteral("b"), b);
        c.setProperty(QStringLiteral("a"), 1.0);
        return c;
    }

    QJSValue makeOptions(bool darkTheme, int maxMediaWidth = 720,
                         const QString &playVideoLabel = QString(),
                         const QString &emptyPlaceholder = QString())
    {
        QJSValue opts = m_engine.newObject();
        if (darkTheme) {
            opts.setProperty(QStringLiteral("themedBgColor"), makeColor(0.11, 0.12, 0.13));
            opts.setProperty(QStringLiteral("themedTextColor"), makeColor(0.94, 0.94, 0.95));
            opts.setProperty(QStringLiteral("themedHighlightColor"), makeColor(0.24, 0.68, 0.91));
        } else {
            opts.setProperty(QStringLiteral("themedBgColor"), makeColor(1.0, 1.0, 1.0));
            opts.setProperty(QStringLiteral("themedTextColor"), makeColor(0.14, 0.15, 0.16));
            opts.setProperty(QStringLiteral("themedHighlightColor"), makeColor(0.24, 0.68, 0.91));
        }
        opts.setProperty(QStringLiteral("isDarkTheme"), darkTheme);
        opts.setProperty(QStringLiteral("maxMediaWidth"), maxMediaWidth);
        if (!playVideoLabel.isNull()) {
            opts.setProperty(QStringLiteral("playVideoLabel"), playVideoLabel);
        }
        if (!emptyPlaceholder.isNull()) {
            opts.setProperty(QStringLiteral("emptyPlaceholder"), emptyPlaceholder);
        }
        return opts;
    }

    QJSValue callJs(const QString &fnName, const QJSValueList &args = {})
    {
        QJSValue fn = m_engine.globalObject().property(fnName);
        if (!fn.isCallable()) {
            qWarning() << "JS function not callable:" << fnName;
            return QJSValue();
        }
        QJSValue result = fn.call(args);
        if (result.isError()) {
            qWarning() << "JS error in" << fnName << ":" << result.toString()
                       << "line" << result.property(QStringLiteral("lineNumber")).toInt();
        }
        return result;
    }

private slots:
    void initTestCase()
    {
        const QString jsPath = QStringLiteral(KIRIFLUX_SOURCE_DIR "/src/ui/ReaderHtml.js");
        QFile f(jsPath);
        QVERIFY2(f.open(QIODevice::ReadOnly | QIODevice::Text),
                 qPrintable(QStringLiteral("Failed to open %1").arg(jsPath)));

        QString source = QString::fromUtf8(f.readAll());
        QVERIFY2(source.contains(QRegularExpression(QStringLiteral("(?m)^\\.pragma\\s+library\\s*$"))),
                 "ReaderHtml.js must declare .pragma library at top");

        source.replace(QRegularExpression(QStringLiteral("(?m)^\\.pragma\\s+library\\s*$")),
                       QStringLiteral("// .pragma library (stripped for QJSEngine test)"));

        QJSValue evalResult = m_engine.evaluate(source, jsPath);
        QVERIFY2(!evalResult.isError(),
                 qPrintable(QStringLiteral("Failed to evaluate ReaderHtml.js: %1 (line %2)")
                                .arg(evalResult.toString())
                                .arg(evalResult.property(QStringLiteral("lineNumber")).toInt())));

        const QStringList expectedExports = {
            QStringLiteral("colorToHex"),
            QStringLiteral("blendHex"),
            QStringLiteral("resolveImageUrl"),
            QStringLiteral("toProviderImageUrl"),
            QStringLiteral("escapeHtml"),
            QStringLiteral("extractAttr"),
            QStringLiteral("extractYouTubeInfo"),
            QStringLiteral("extractYouTubeIdFromThumbUrl"),
            QStringLiteral("isKnownVideoEmbedUrl"),
            QStringLiteral("extractHostname"),
            QStringLiteral("decodeHtmlEntities"),
            QStringLiteral("cleanReaderHtml"),
            QStringLiteral("extractArticleImages"),
            QStringLiteral("resolveDisplayHoverUrl"),
            QStringLiteral("styleReaderRichElements"),
            QStringLiteral("buildVideoCardHtml"),
            QStringLiteral("parseVideoLink"),
            QStringLiteral("formatReaderHtml"),
        };
        for (const QString &name : expectedExports) {
            QVERIFY2(m_engine.globalObject().property(name).isCallable(),
                     qPrintable(QStringLiteral("Missing exported function: %1").arg(name)));
        }
    }

    // 1. GamingOnLinux social icons (img/maxw=<N>/ downscale clamp URL encoding)
    void testGamingOnLinuxIconsAndMaxwRoute()
    {
        const QString base = QStringLiteral("https://www.gamingonlinux.com/2025/01/sample/");
        const QJSValue opts = makeOptions(false, 720);

        // Unsized image gets maxw=<N>/ route and URL-encoded target
        const QString unsizedHtml = QStringLiteral(
            "<p><img src=\"https://www.gamingonlinux.com/uploads/social/mastodon.png?v=1&amp;size=lg\" alt=\"Mastodon\"></p>");
        const QString outUnsized = callJs(QStringLiteral("formatReaderHtml"),
                                          {unsizedHtml, base, 500, opts}).toString();
        const QString expectedEncoded = QString::fromUtf8(
            QUrl::toPercentEncoding(QStringLiteral("https://www.gamingonlinux.com/uploads/social/mastodon.png?v=1&size=lg")));
        QVERIFY2(outUnsized.contains(QStringLiteral("image://kiriflux/img/maxw=500/") + expectedEncoded),
                 qPrintable(outUnsized));
        QVERIFY(!outUnsized.contains(QStringLiteral("<table align=\"center\"")));

        // Small explicit width <= 64 keeps its width, skips maxw= route, and is NOT wrapped in centering table
        const QString smallIconHtml = QStringLiteral(
            "<p><img src=\"https://www.gamingonlinux.com/templates/default/images/social/bluesky.png\" width=\"24\" height=\"24\" alt=\"Bluesky\"></p>");
        const QString outSmall = callJs(QStringLiteral("formatReaderHtml"),
                                        {smallIconHtml, base, 500, opts}).toString();
        QVERIFY(outSmall.contains(QStringLiteral("width=\"24\" height=\"24\"")));
        QVERIFY(outSmall.contains(QStringLiteral("image://kiriflux/img/https%3A%2F%2F")));
        QVERIFY(!outSmall.contains(QStringLiteral("img/maxw=")));
        QVERIFY(!outSmall.contains(QStringLiteral("<table align=\"center\"")));

        // Large explicit width > effMaxWidth gets clamped proportionally and wrapped in centered table
        const QString heroHtml = QStringLiteral(
            "<img src=\"https://www.gamingonlinux.com/uploads/articles/hero.jpg\" width=\"1200\" height=\"600\">");
        const QString outHero = callJs(QStringLiteral("formatReaderHtml"),
                                       {heroHtml, base, 500, opts}).toString();
        QVERIFY(outHero.contains(QStringLiteral("width=\"500\" height=\"250\"")));
        QVERIFY(outHero.contains(QStringLiteral("<table align=\"center\" border=\"0\" cellpadding=\"0\" cellspacing=\"0\"")));
        QVERIFY(!outHero.contains(QStringLiteral("img/maxw=")));
    }

    // 2. GUNKI YouTube GDPR facade & linked-thumbnail promotion
    void testGunkiYouTubeGdprAndLinkedThumb()
    {
        const QString base = QStringLiteral("https://example.org/post/");
        const QJSValue opts = makeOptions(true, 720);

        const QString gdprHtml = QStringLiteral(
            "<img src=\"https://i.ytimg.com/vi/dQw4w9WgXcQ/hqdefault.jpg\" alt=\"YouTube video preview\">"
            "<p><strong>Load this video from YouTube?</strong></p>"
            "<p>Loading this content will set cookies from Google.</p>"
            "<p><a href=\"https://www.youtube.com/watch?v=dQw4w9WgXcQ\">Watch on YouTube</a></p>");
        const QString outGdpr = callJs(QStringLiteral("formatReaderHtml"),
                                       {gdprHtml, base, 600, opts}).toString();
        QVERIFY2(outGdpr.contains(QStringLiteral("kiriflux-video:")), qPrintable(outGdpr));
        QVERIFY(!outGdpr.contains(QStringLiteral("kiriflux-img:")));
        QVERIFY(!outGdpr.contains(QStringLiteral("Load this video from YouTube?")));
        QVERIFY(!outGdpr.contains(QStringLiteral("cookies")));
        QVERIFY(outGdpr.contains(QStringLiteral("Play YouTube Video")));

        // Custom /youtube/<id>.webp thumbnail URL form
        const QString thumbId = callJs(
            QStringLiteral("extractYouTubeIdFromThumbUrl"),
            {QStringLiteral("https://cdn.example.net/youtube/AbCdEf12345.webp?w=640")}).toString();
        QCOMPARE(thumbId, QStringLiteral("AbCdEf12345"));

        // Linked thumbnail promotion (<a href="...youtube..."><img ...></a>)
        const QString linkedHtml = QStringLiteral(
            "<a href=\"https://www.youtube.com/watch?v=dQw4w9WgXcQ&amp;t=42\" title=\"Cool &lt;Demo&gt;\">"
            "<img src=\"https://cdn.example.net/thumb.jpg\" alt=\"Fallback\"></a>");
        const QString outLinked = callJs(QStringLiteral("formatReaderHtml"),
                                         {linkedHtml, base, 600, opts}).toString();
        QVERIFY(outLinked.contains(QStringLiteral("kiriflux-video:")));
        QVERIFY(!outLinked.contains(QStringLiteral("kiriflux-img:")));
        QVERIFY2(outLinked.contains(QStringLiteral("Play Video: Cool &amp;lt;Demo&amp;gt;")), qPrintable(outLinked));
        QVERIFY(outLinked.contains(QStringLiteral("start%3D42")));
        QVERIFY(outLinked.contains(QStringLiteral("image://kiriflux/img/https%3A%2F%2Fcdn.example.net%2Fthumb.jpg")));
    }

    // 3. Standard YouTube / Vimeo / PeerTube / Twitch iframe + HTML5 video + bare YouTube watch/shorts links
    void testVideoEmbedsHtml5AndBareLinks()
    {
        const QString base = QStringLiteral("https://blog.example.com/posts/1/");
        const QJSValue opts = makeOptions(false, 720);

        const QString embedsHtml = QStringLiteral(
            "<iframe src=\"https://www.youtube-nocookie.com/embed/abc123XYZ00?start=15\" title=\"YT Talk\"></iframe>"
            "<iframe src=\"https://player.vimeo.com/video/12345678\"></iframe>"
            "<iframe src=\"https://peertube.example.org/videos/embed/99887766\" title=\"PT Clip\"></iframe>"
            "<iframe src=\"https://player.twitch.tv/?channel=kde\"></iframe>"
            "<iframe src=\"https://untrusted.example.com/widget\"></iframe>"
            "<video poster=\"/media/poster.png\"><source src=\"/media/clip.mp4\" type=\"video/mp4\"></video>");
        const QString out = callJs(QStringLiteral("formatReaderHtml"),
                                   {embedsHtml, base, 640, opts}).toString();

        QVERIFY(out.contains(QStringLiteral("Play Video: YT Talk")));
        QVERIFY(out.contains(QStringLiteral("Play Embedded Video (player.vimeo.com)")));
        QVERIFY(out.contains(QStringLiteral("Play Video: PT Clip")));
        QVERIFY(out.contains(QStringLiteral("Play Embedded Video (player.twitch.tv)")));
        // Unknown iframe left untouched
        QVERIFY(out.contains(QStringLiteral("<iframe src=\"https://untrusted.example.com/widget\"></iframe>")));
        // HTML5 <video> with relative poster and <source>
        QVERIFY(out.contains(QStringLiteral("Play Video")));
        QVERIFY(out.contains(QStringLiteral("image://kiriflux/img/https%3A%2F%2Fblog.example.com%2Fmedia%2Fposter.png")));
        QVERIFY(out.contains(QStringLiteral("https%3A%2F%2Fblog.example.com%2Fmedia%2Fclip.mp4")));

        // Bare YouTube watch & shorts links
        const QJSValue watchInfo = callJs(QStringLiteral("extractYouTubeInfo"),
                                          {QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ&t=90")});
        QVERIFY(watchInfo.isObject());
        QCOMPARE(watchInfo.property(QStringLiteral("videoId")).toString(), QStringLiteral("dQw4w9WgXcQ"));
        QCOMPARE(watchInfo.property(QStringLiteral("embedUrl")).toString(),
                 QStringLiteral("https://www.youtube-nocookie.com/embed/dQw4w9WgXcQ?autoplay=1&rel=0&start=90"));
        QCOMPARE(watchInfo.property(QStringLiteral("openUrl")).toString(),
                 QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ&t=90"));

        const QJSValue shortsInfo = callJs(QStringLiteral("extractYouTubeInfo"),
                                           {QStringLiteral("//youtube.com/shorts/ZyXwVu98765")});
        QVERIFY(shortsInfo.isObject());
        QCOMPARE(shortsInfo.property(QStringLiteral("videoId")).toString(), QStringLiteral("ZyXwVu98765"));

        // isKnownVideoEmbedUrl checks
        QVERIFY(callJs(QStringLiteral("isKnownVideoEmbedUrl"),
                       {QStringLiteral("https://player.vimeo.com/video/42")}).toBool());
        QVERIFY(callJs(QStringLiteral("isKnownVideoEmbedUrl"),
                       {QStringLiteral("https://video.example.org/videos/embed/abcd")}).toBool());
        QVERIFY(callJs(QStringLiteral("isKnownVideoEmbedUrl"),
                       {QStringLiteral("https://clips.twitch.tv/embed?clip=Fun")}).toBool());
        QVERIFY(!callJs(QStringLiteral("isKnownVideoEmbedUrl"),
                        {QStringLiteral("https://example.com/page")}).toBool());

        // parseVideoLink & resolveDisplayHoverUrl round-trip
        const QString encoded = QString::fromUtf8(QUrl::toPercentEncoding(
            QStringLiteral("{\"kind\":\"html5\",\"embedUrl\":\"https://cdn.example.com/v.mp4\",\"openUrl\":\"https://example.com/v\"}")));
        const QString hoverUrl = callJs(QStringLiteral("resolveDisplayHoverUrl"),
                                        {QStringLiteral("kiriflux-video:") + encoded, base}).toString();
        QCOMPARE(hoverUrl, QStringLiteral("https://example.com/v"));
        QVERIFY(callJs(QStringLiteral("parseVideoLink"),
                       {QStringLiteral("kiriflux-video:not-json")}).isNull());
    }

    // 4. Relative & protocol-relative URLs
    void testRelativeAndProtocolRelativeUrls()
    {
        QCOMPARE(callJs(QStringLiteral("resolveImageUrl"),
                        {QStringLiteral("//cdn.example.com/pic.png"), QStringLiteral("https://blog.example.com/a/b")}).toString(),
                 QStringLiteral("https://cdn.example.com/pic.png"));
        QCOMPARE(callJs(QStringLiteral("resolveImageUrl"),
                        {QStringLiteral("//cdn.example.com/pic.png"), QStringLiteral("http://blog.example.com/a/b")}).toString(),
                 QStringLiteral("http://cdn.example.com/pic.png"));
        QCOMPARE(callJs(QStringLiteral("resolveImageUrl"),
                        {QStringLiteral("/assets/logo.png"), QStringLiteral("https://blog.example.com/a/b/page.html")}).toString(),
                 QStringLiteral("https://blog.example.com/assets/logo.png"));
        QCOMPARE(callJs(QStringLiteral("resolveImageUrl"),
                        {QStringLiteral("img/shot.webp"), QStringLiteral("https://blog.example.com/a/b/page.html")}).toString(),
                 QStringLiteral("https://blog.example.com/a/b/img/shot.webp"));
        QCOMPARE(callJs(QStringLiteral("resolveImageUrl"),
                        {QStringLiteral("data:image/png;base64,AAAA"), QStringLiteral("https://blog.example.com/")}).toString(),
                 QStringLiteral("data:image/png;base64,AAAA"));
        QCOMPARE(callJs(QStringLiteral("resolveImageUrl"),
                        {QStringLiteral("kiriflux-img:https%3A%2F%2Fexample.com%2Fx.jpg"), QStringLiteral("")}).toString(),
                 QStringLiteral("https://example.com/x.jpg"));
    }

    // 5. Image gallery extraction + HTML-entity caption decoding (incl. supplementary-plane Unicode &#x1F600;)
    void testExtractArticleImagesAndEntities()
    {
        const QString html = QStringLiteral(
            "<img src=\"/photos/one.jpg\" title=\"Hello &mdash; World &amp; &#x1F600; &#33;\">"
            "<img src=\"/photos/one.jpg\" alt=\"Duplicate\">"
            "<img src=\"https://i.ytimg.com/vi/dQw4w9WgXcQ/hqdefault.jpg\" alt=\"YT Skip\">"
            "<img src=\"/icons/tiny.png\" width=\"32\" height=\"32\" alt=\"Icon Skip\">"
            "<img src=\"/track.gif\" height=\"1\" alt=\"Pixel Skip\">"
            "<img src=\"//media.example.org/two.png\" alt=\"Dash &ndash; Ellipsis &hellip; &apos;ok&apos;\">");
        const QJSValue gallery = callJs(QStringLiteral("extractArticleImages"),
                                        {html, QStringLiteral("https://site.example.org/post/")});
        QVERIFY(gallery.isArray());
        QCOMPARE(gallery.property(QStringLiteral("length")).toInt(), 2);

        const QJSValue item0 = gallery.property(0);
        QCOMPARE(item0.property(QStringLiteral("src")).toString(),
                 QStringLiteral("https://site.example.org/photos/one.jpg"));
        QCOMPARE(item0.property(QStringLiteral("caption")).toString(),
                 QStringLiteral("Hello — World & 😀 !"));

        const QJSValue item1 = gallery.property(1);
        QCOMPARE(item1.property(QStringLiteral("src")).toString(),
                 QStringLiteral("https://media.example.org/two.png"));
        QCOMPARE(item1.property(QStringLiteral("caption")).toString(),
                 QStringLiteral("Dash – Ellipsis … 'ok'"));
    }

    // 6. RichText <table>/<pre>/<blockquote> styling (incl. literal $1/$& inside <pre> and theme switching)
    void testStyleReaderRichElementsAndThemeSwitching()
    {
        const QString html = QStringLiteral(
            "<table><tr><th>Name</th></tr><tr><td>Val</td></tr></table>"
            "<table border=\"2\"><tr><td>Keep</td></tr></table>"
            "<pre>sed 's/(a)/$1-$&amp;/' &amp;&amp; $&amp;</pre>"
            "<pre><code>echo $1 $&amp; $` $'</code></pre>"
            "<p>Use <code>foo()</code> or <code style=\"color:red\">bar()</code></p>"
            "<blockquote>Outer<blockquote>Inner</blockquote></blockquote>");

        const QString lightOut = callJs(QStringLiteral("styleReaderRichElements"),
                                        {html, makeOptions(false)}).toString();
        const QString darkOut = callJs(QStringLiteral("styleReaderRichElements"),
                                       {html, makeOptions(true)}).toString();

        // Tables styled unless border= already present
        QVERIFY(lightOut.contains(QStringLiteral("border=\"1\" bordercolor=\"")));
        QVERIFY(lightOut.contains(QStringLiteral("<table border=\"2\">")));
        QVERIFY(lightOut.contains(QStringLiteral("<th bgcolor=\"")));

        // Literal $1 / $& / $` / $' inside <pre> must survive intact without regex backreference expansion
        QVERIFY2(lightOut.contains(QStringLiteral("sed 's/(a)/$1-$&amp;/'")), qPrintable(lightOut));
        QVERIFY2(lightOut.contains(QStringLiteral("echo $1 $&amp; $` $'")), qPrintable(lightOut));
        // <code> inside <pre> must NOT be overwritten by inline <code> styling pass
        QVERIFY(lightOut.contains(QStringLiteral("<code>echo $1")));
        // Inline <code> outside <pre> styled; explicit style= preserved
        QVERIFY(lightOut.contains(QStringLiteral("<code style=\"font-family: monospace; background-color:")));
        QVERIFY(lightOut.contains(QStringLiteral("<code style=\"color:red\">bar()</code>")));

        // Nested blockquotes converted to tables
        QVERIFY(!lightOut.contains(QStringLiteral("<blockquote")));
        QVERIFY(lightOut.contains(QStringLiteral("<td width=\"4\" bgcolor=\"")));

        // Theme color switching produces distinct shaded backgrounds
        QVERIFY(lightOut != darkOut);
        QVERIFY2(lightOut.contains(QStringLiteral("#f2f2f2")), qPrintable(lightOut));
        QVERIFY2(darkOut.contains(QStringLiteral("#2f3134")), qPrintable(darkOut));
    }

    // 7. Narrow-pane cardWidth clamping and border="0" cellpadding="0" cellspacing="0" on centered image tables
    void testNarrowPaneClampingAndOptions()
    {
        const QJSValue payload = m_engine.evaluate(
            QStringLiteral("({ kind: 'iframe', embedUrl: 'https://www.youtube-nocookie.com/embed/abc123XYZ00', openUrl: 'https://www.youtube.com/watch?v=abc123XYZ00', title: 'Test' })"));
        const QJSValue opts = makeOptions(false, 720, QStringLiteral("Custom Play"), QStringLiteral("<p>Empty!</p>"));

        // Very narrow pane clamps cardWidth up to minimum 80
        const QString tinyCard = callJs(QStringLiteral("buildVideoCardHtml"),
                                        {payload, QStringLiteral("https://i.ytimg.com/vi/abc123XYZ00/hqdefault.jpg"),
                                         QStringLiteral(""), 50, opts}).toString();
        QVERIFY2(tinyCard.contains(QStringLiteral("width=\"80\"")), qPrintable(tinyCard));
        QVERIFY(tinyCard.contains(QStringLiteral("Custom Play")));

        // Mid pane computes maxWidth - 2
        const QString midCard = callJs(QStringLiteral("buildVideoCardHtml"),
                                       {payload, QStringLiteral("https://i.ytimg.com/vi/abc123XYZ00/hqdefault.jpg"),
                                        QStringLiteral("Watch"), 320, opts}).toString();
        QVERIFY2(midCard.contains(QStringLiteral("width=\"318\"")), qPrintable(midCard));

        // Wide pane clamps to maxMediaWidth (720)
        const QString wideCard = callJs(QStringLiteral("buildVideoCardHtml"),
                                        {payload, QStringLiteral("https://i.ytimg.com/vi/abc123XYZ00/hqdefault.jpg"),
                                         QStringLiteral("Watch"), 900, opts}).toString();
        QVERIFY2(wideCard.contains(QStringLiteral("width=\"720\"")), qPrintable(wideCard));

        // Custom emptyPlaceholder option
        QCOMPARE(callJs(QStringLiteral("formatReaderHtml"),
                        {QStringLiteral(""), QStringLiteral(""), 600, opts}).toString(),
                 QStringLiteral("<p>Empty!</p>"));

        // Centered image table explicitly includes border="0" cellpadding="0" cellspacing="0"
        const QString imgOut = callJs(QStringLiteral("formatReaderHtml"),
                                      {QStringLiteral("<img src=\"https://example.com/big.jpg\" width=\"400\" height=\"200\">"),
                                       QStringLiteral("https://example.com/"), 600, opts}).toString();
        QVERIFY2(imgOut.contains(QStringLiteral("<table align=\"center\" border=\"0\" cellpadding=\"0\" cellspacing=\"0\" style=\"margin-top: 12px; margin-bottom: 12px;\">")),
                 qPrintable(imgOut));
    }

    // 8. Empty spacer paragraphs are collapsed without touching real content
    void testEmptySpacerParagraphsCollapsed()
    {
        const QJSValue opts = makeOptions(false, 720);
        const QString input = QStringLiteral(
            "<p></p><p>First</p><p>   </p><p>&nbsp;</p><p>&#160;</p><p>&#xA0;</p><p><br/></p><p>Second</p>");
        const QString out = callJs(QStringLiteral("formatReaderHtml"),
                                   {input, QStringLiteral("https://example.com/"), 600, opts}).toString();
        QCOMPARE(out, QStringLiteral("<p>First</p><p>Second</p>"));
    }

    // 9. cleanReaderHtml drops >=3 consecutive external ad/social-icon linked images while keeping legitimate media
    void testCleanReaderHtmlExternalImageRuns()
    {
        const QString base = QStringLiteral("https://example.com/2026/12/post/");
        const QJSValue opts = makeOptions(false, 720, QString(), QStringLiteral("<p>Empty!</p>"));

        // 1) Ad carousel run (>=3 external <a><img></a> separated by <p></p> / <br>) stripped in both formatReaderHtml and extractArticleImages
        const QString adCarouselHtml = QStringLiteral(
            "<p>Intro paragraph</p>"
            "<p><img src=\"https://example.com/hero.jpg\" width=\"600\" height=\"400\" alt=\"Hero\"></p>"
            "<p><a href=\"https://sponsor1.example.org/deal\"><img src=\"https://i0.wp.com/example.com/ad1.jpg\" alt=\"Ad 1\"></a></p>"
            "<p></p><br/>"
            "<p><a href=\"https://sponsor2.example.net/\"><img src=\"https://i0.wp.com/example.com/ad2.jpg\" alt=\"Ad 2\"></a></p>"
            "<p>&nbsp;</p>"
            "<p><a href=\"https://sponsor3.example.io/shop\"><img src=\"https://i0.wp.com/example.com/ad3.jpg\" alt=\"Ad 3\"></a></p>"
            "<p>Outro paragraph</p>");
        const QString formattedAds = callJs(QStringLiteral("formatReaderHtml"), {adCarouselHtml, base, 600, opts}).toString();
        QVERIFY(formattedAds.contains(QStringLiteral("Intro paragraph")));
        QVERIFY(formattedAds.contains(QStringLiteral("Outro paragraph")));
        QVERIFY(formattedAds.contains(QStringLiteral("hero.jpg")));
        QVERIFY(!formattedAds.contains(QStringLiteral("ad1.jpg")));
        QVERIFY(!formattedAds.contains(QStringLiteral("ad2.jpg")));
        QVERIFY(!formattedAds.contains(QStringLiteral("ad3.jpg")));

        const QJSValue gallery = callJs(QStringLiteral("extractArticleImages"), {adCarouselHtml, base});
        QCOMPARE(gallery.property(QStringLiteral("length")).toInt(), 1);
        QCOMPARE(gallery.property(0).property(QStringLiteral("src")).toString(),
                 QStringLiteral("https://example.com/hero.jpg"));

        // 2) Social-share icon run (5 external SVG links) stripped
        const QString socialHtml = QStringLiteral(
            "<p>Body</p>"
            "<a href=\"https://bsky.app/intent/compose?text=hi\"><img src=\"https://example.com/icons/bsky.svg\"></a> "
            "<a href=\"https://mastodon.social/share?text=hi\"><img src=\"https://example.com/icons/mastodon.svg\"></a> "
            "<a href=\"https://reddit.com/submit?url=hi\"><img src=\"https://example.com/icons/reddit.svg\"></a> "
            "<a href=\"https://facebook.com/sharer.php?u=hi\"><img src=\"https://example.com/icons/fb.svg\"></a> "
            "<a href=\"https://t.me/share/url?url=hi\"><img src=\"https://example.com/icons/tg.svg\"></a>");
        const QString formattedSocial = callJs(QStringLiteral("formatReaderHtml"), {socialHtml, base, 600, opts}).toString();
        QVERIFY(formattedSocial.contains(QStringLiteral("Body")));
        QVERIFY(!formattedSocial.contains(QStringLiteral("bsky.svg")));
        QVERIFY(!formattedSocial.contains(QStringLiteral("tg.svg")));

        // 3) YouTube thumbnail roundup (3 consecutive links) preserved and promoted to 3 video cards
        const QString ytRoundup = QStringLiteral(
            "<a href=\"https://www.youtube.com/watch?v=vidOne11111\"><img src=\"https://i.ytimg.com/vi/vidOne11111/hqdefault.jpg\"></a>"
            "<a href=\"https://www.youtube.com/watch?v=vidTwo22222\"><img src=\"https://i.ytimg.com/vi/vidTwo22222/hqdefault.jpg\"></a>"
            "<a href=\"https://www.youtube.com/watch?v=vidThr33333\"><img src=\"https://i.ytimg.com/vi/vidThr33333/hqdefault.jpg\"></a>");
        const QString formattedYt = callJs(QStringLiteral("formatReaderHtml"), {ytRoundup, base, 600, opts}).toString();
        // Each video card emits 2 kiriflux-video: links (thumbnail + label)
        QCOMPARE(formattedYt.count(QStringLiteral("kiriflux-video:")), 6);
        QVERIFY(formattedYt.contains(QStringLiteral("vidOne11111")));
        QVERIFY(formattedYt.contains(QStringLiteral("vidTwo22222")));
        QVERIFY(formattedYt.contains(QStringLiteral("vidThr33333")));

        // 4) Lightbox image links (href == src, normalized across http/https & trailing slash) preserved
        const QString lightboxHtml = QStringLiteral(
            "<a href=\"http://cdn.other.net/p1.jpg/\"><img src=\"https://cdn.other.net/p1.jpg\"></a>"
            "<a href=\"https://cdn.other.net/p2.jpg\"><img src=\"https://cdn.other.net/p2.jpg\"></a>"
            "<a href=\"https://cdn.other.net/p3.jpg\"><img src=\"https://cdn.other.net/p3.jpg\"></a>");
        const QString formattedLb = callJs(QStringLiteral("formatReaderHtml"), {lightboxHtml, base, 600, opts}).toString();
        QVERIFY(formattedLb.contains(QStringLiteral("p1.jpg")));
        QVERIFY(formattedLb.contains(QStringLiteral("p2.jpg")));
        QVERIFY(formattedLb.contains(QStringLiteral("p3.jpg")));
        QCOMPARE(callJs(QStringLiteral("extractArticleImages"), {lightboxHtml, base})
                     .property(QStringLiteral("length")).toInt(), 3);

        // 5) Same-host / subdomain links preserved
        const QString sameHostHtml = QStringLiteral(
            "<a href=\"https://shop.example.com/item1\"><img src=\"https://cdn.example.com/i1.jpg\"></a>"
            "<a href=\"https://shop.example.com/item2\"><img src=\"https://cdn.example.com/i2.jpg\"></a>"
            "<a href=\"https://example.com/item3\"><img src=\"https://cdn.example.com/i3.jpg\"></a>");
        const QString formattedSame = callJs(QStringLiteral("formatReaderHtml"), {sameHostHtml, base, 600, opts}).toString();
        QVERIFY(formattedSame.contains(QStringLiteral("i1.jpg")));
        QVERIFY(formattedSame.contains(QStringLiteral("i2.jpg")));
        QVERIFY(formattedSame.contains(QStringLiteral("i3.jpg")));

        // 6) Short external run (2 images) preserved
        const QString shortRunHtml = QStringLiteral(
            "<a href=\"https://ext1.org/a\"><img src=\"https://example.com/s1.jpg\"></a>"
            "<a href=\"https://ext2.org/b\"><img src=\"https://example.com/s2.jpg\"></a>");
        const QString formattedShort = callJs(QStringLiteral("formatReaderHtml"), {shortRunHtml, base, 600, opts}).toString();
        QVERIFY(formattedShort.contains(QStringLiteral("s1.jpg")));
        QVERIFY(formattedShort.contains(QStringLiteral("s2.jpg")));

        // All-ad HTML falls back to emptyPlaceholder
        const QString onlyAdsHtml = QStringLiteral(
            "<p><a href=\"https://a1.org/\"><img src=\"https://example.com/a1.jpg\"></a></p>"
            "<p><a href=\"https://a2.org/\"><img src=\"https://example.com/a2.jpg\"></a></p>"
            "<p><a href=\"https://a3.org/\"><img src=\"https://example.com/a3.jpg\"></a></p>");
        QCOMPARE(callJs(QStringLiteral("formatReaderHtml"), {onlyAdsHtml, base, 600, opts}).toString(),
                 QStringLiteral("<p>Empty!</p>"));
    }
};

QTEST_GUILESS_MAIN(ReaderHtmlTest)
#include "ReaderHtmlTest.moc"
