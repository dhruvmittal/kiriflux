// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import QtWebEngine

Kirigami.Page {
    id: root
    objectName: "articleViewPage"

    padding: 0
    leftPadding: 0
    rightPadding: 0
    topPadding: 0
    bottomPadding: 0

    // Hint for Kirigami.PageRow (column view)
    Layout.fillWidth: true

    signal activeIndexChanged(int index)

    // Continuous Flow scroll coordination state
    property int pendingScrollIndex: -1
    property bool programmaticScroll: false
    property bool userScrolled: false
    property bool scrolledDown: false
    property real lastFlowContentY: 0
    property int lastSyncedFlowIndex: -1

    // Properties populated via loadArticle() / setActiveArticle()
    property string articleTitle: ""
    property string articleContent: ""
    property string feedTitle: ""
    property string author: ""
    property var publishedAt: null
    property bool isUnread: false
    property string articleUrl: ""
    property var articleId: null

    // Avoid WebEngineView.settings shadowing the root context "settings" object
    readonly property var appSettings: settings

    // Properties for robust color-to-CSS conversion
    readonly property color themedTextColor: Kirigami.Theme.textColor
    readonly property color themedBgColor: Kirigami.Theme.backgroundColor
    readonly property color themedAlternateBgColor: Kirigami.Theme.alternateBackgroundColor
    readonly property color themedHighlightColor: Kirigami.Theme.highlightColor
    readonly property color themedFocusColor: Kirigami.Theme.focusColor
    readonly property bool isDarkTheme: (themedBgColor.r + themedBgColor.g + themedBgColor.b) < 1.5
    readonly property color flowCanvasColor: isDarkTheme ? Qt.darker(themedBgColor, 1.25) : Qt.darker(themedBgColor, 1.05)
    readonly property color flowCardColor: isDarkTheme ? Qt.lighter(themedBgColor, 1.10) : Qt.lighter(themedBgColor, 1.05)
    readonly property color flowHeaderBandColor: isDarkTheme ? Qt.lighter(themedBgColor, 1.22) : Qt.darker(themedBgColor, 1.03)
    readonly property color flowCardBorderColor: Qt.rgba(themedTextColor.r, themedTextColor.g, themedTextColor.b, isDarkTheme ? 0.10 : 0.12)

    function colorToCss(c) {
        return "rgba(" + Math.floor(c.r*255) + "," + Math.floor(c.g*255) + "," + Math.floor(c.b*255) + "," + c.a + ")";
    }

    function fontSizeCss(f, fallback) {
        if (!f) return fallback;
        if (f.pixelSize > 0) return f.pixelSize + "px";
        if (f.pointSize > 0) return f.pointSize + "pt";
        return fallback;
    }

    function fontWithWeight(f, weight) {
        if (!f) return Qt.font({ weight: weight });
        let spec = {
            family: f.family,
            weight: weight,
            italic: f.italic
        };
        if (f.pixelSize > 0) {
            spec.pixelSize = f.pixelSize;
        } else if (f.pointSize > 0) {
            spec.pointSize = f.pointSize;
        }
        return Qt.font(spec);
    }

    function formatMetadata(feedTitle, author, publishedAt) {
        let fTitle = (feedTitle !== undefined) ? feedTitle : root.feedTitle;
        let auth = (author !== undefined) ? author : root.author;
        let pubAt = (publishedAt !== undefined) ? publishedAt : root.publishedAt;
        let dateStr = pubAt ? new Date(pubAt).toLocaleString(Qt.locale(), Locale.ShortFormat) : "";
        let parts = [];
        if (fTitle) parts.push(fTitle);
        if (auth) parts.push(auth);
        if (dateStr) parts.push(dateStr);
        return parts.join(" • ");
    }

    function computeMaxImgWidth(containerWidth) {
        let w = (containerWidth > 0) ? containerWidth : root.width;
        let colWidth = Math.min(760, Math.max(100, w - Kirigami.Units.largeSpacing * 4));
        return Math.max(160, Math.min(colWidth - Kirigami.Units.largeSpacing * 4, 520));
    }

    // Hidden TextEdit for clipboard operations
    TextEdit {
        id: clipboardHelper
        visible: false
    }

    function copyToClipboard(text) {
        clipboardHelper.text = text;
        clipboardHelper.selectAll();
        clipboardHelper.copy();
    }

    function findRowById(id) {
        if (id === null || id === undefined) return -1;
        for (let i = 0; i < articleListModel.count; ++i) {
            if (articleListModel.idAt(i) === id) {
                return i;
            }
        }
        return -1;
    }

    function applyArticleFields(article) {
        if (!article || article.id === undefined) return false;
        root.articleId = article.id;
        root.articleTitle = article.title || "";
        root.articleContent = article.content || "";
        root.feedTitle = article.feedTitle || "";
        root.author = article.author || "";
        root.publishedAt = article.publishedAt || null;
        root.isUnread = (article.status === "unread");
        root.articleUrl = article.url || "";
        return true;
    }

    function loadArticle(article) {
        if (!applyArticleFields(article)) return;
        updateActiveView();
    }

    function setActiveArticle(index) {
        if (index < 0 || index >= articleListModel.count) return;
        let article = articleListModel.get(index);
        if (!applyArticleFields(article)) return;
        if (!articleListModel.continuousFlow) {
            updateActiveView();
        }
    }

    function scrollToArticleIndex(index) {
        if (index < 0) return;
        root.pendingScrollIndex = index;
        root.userScrolled = false;
        root.scrolledDown = false;
        root.lastSyncedFlowIndex = index;
        flowScrollTimer.stop();
        root.programmaticScroll = true;
        programmaticScrollSettleTimer.restart();
        Qt.callLater(root.tryApplyPendingScroll);
    }

    function tryApplyPendingScroll() {
        if (root.pendingScrollIndex < 0) return;
        if (!articleListModel.continuousFlow) return;
        if (continuousFlowLoader.status !== Loader.Ready || !continuousFlowLoader.item) return;
        let flow = continuousFlowLoader.item.listView;
        if (!flow || flow.height <= 0 || flow.count <= root.pendingScrollIndex) return;

        let targetIndex = root.pendingScrollIndex;
        root.pendingScrollIndex = -1;
        root.programmaticScroll = true;
        root.userScrolled = false;
        root.scrolledDown = false;
        root.lastSyncedFlowIndex = targetIndex;
        flowScrollTimer.stop();
        flow.positionViewAtIndex(targetIndex, ListView.Beginning);
        root.lastFlowContentY = flow.contentY;
        programmaticScrollSettleTimer.restart();
    }

    function markUserScrolled() {
        programmaticScrollSettleTimer.stop();
        root.programmaticScroll = false;
        root.pendingScrollIndex = -1;
        root.userScrolled = true;
    }

    function sampleFlowActiveIndex(flow) {
        if (!flow || flow.count === 0) return -1;
        if (flow.contentY <= flow.originY + 8) return 0;
        let maxY = flow.originY + Math.max(0, flow.contentHeight - flow.height);
        if (maxY > flow.originY && flow.contentY >= maxY - 8) return flow.count - 1;
        let probeY = flow.contentY + Math.min(220, flow.height * 0.25);
        let idx = flow.indexAt(flow.width / 2, probeY);
        if (idx < 0) {
            idx = flow.indexAt(flow.width / 2, probeY + 48);
        }
        return idx;
    }

    function syncActiveCardFromFlow() {
        if (!articleListModel.continuousFlow || root.programmaticScroll) return;
        if (continuousFlowLoader.status !== Loader.Ready || !continuousFlowLoader.item) return;
        let flow = continuousFlowLoader.item.listView;
        if (!flow || flow.count === 0) return;

        let idx = root.sampleFlowActiveIndex(flow);
        if (idx >= 0 && idx !== root.lastSyncedFlowIndex) {
            root.lastSyncedFlowIndex = idx;
            root.setActiveArticle(idx);
            root.activeIndexChanged(idx);
        }
    }

    function clearArticle() {
        root.articleId = null;
        root.articleTitle = "";
        root.articleContent = "";
        root.feedTitle = "";
        root.author = "";
        root.publishedAt = null;
        root.isUnread = false;
        root.articleUrl = "";
    }

    function syncUpdates(modelData) {
        root.isUnread = (modelData.status === "unread");
        if (modelData.content !== undefined && modelData.content !== root.articleContent) {
            root.articleContent = modelData.content;
            if (!articleListModel.continuousFlow) {
                updateActiveView();
            }
        }
    }

    function resyncActiveCardMetadata() {
        if (!articleListModel.continuousFlow) return;
        if (articleListModel.count === 0) {
            root.clearArticle();
            return;
        }
        if (root.articleId === null) {
            return;
        }
        let row = root.findRowById(root.articleId);
        if (row >= 0) {
            root.setActiveArticle(row);
            return;
        }
        if (continuousFlowLoader.status === Loader.Ready && continuousFlowLoader.item) {
            let flow = continuousFlowLoader.item.listView;
            if (flow && flow.height > 0) {
                let topIndex = root.sampleFlowActiveIndex(flow);
                if (topIndex >= 0 && topIndex < articleListModel.count) {
                    root.lastSyncedFlowIndex = topIndex;
                    root.setActiveArticle(topIndex);
                    return;
                }
            }
        }
        root.lastSyncedFlowIndex = 0;
        root.setActiveArticle(0);
    }

    function resolveImageUrl(rawOrScheme, baseUrl) {
        let effBaseUrl = (baseUrl !== undefined && baseUrl !== null) ? String(baseUrl) : String(root.articleUrl || "");
        if (!rawOrScheme) return "";
        let rawStr = String(rawOrScheme);
        let raw = rawStr.startsWith("kiriflux-img:")
            ? decodeURIComponent(rawStr.slice("kiriflux-img:".length))
            : rawStr;
        if (!raw) return "";
        if (/^https?:\/\/|^data:/i.test(raw)) {
            return raw;
        }
        if (raw.startsWith("//")) {
            let scheme = (effBaseUrl && effBaseUrl.startsWith("http:")) ? "http:" : "https:";
            return scheme + raw;
        }
        if (!effBaseUrl) {
            return raw;
        }
        try {
            return new URL(raw, effBaseUrl).href;
        } catch (e) {
            if (raw.startsWith("/")) {
                let m = effBaseUrl.match(/^https?:\/\/[^\/]+/i);
                return (m ? m[0] : "") + raw;
            }
            let base = effBaseUrl.replace(/\/[^\/]*$/, "/");
            return base + raw;
        }
    }

    function toProviderImageUrl(url, maxWidth) {
        if (url && /^https?:\/\//i.test(url)) {
            if (maxWidth !== undefined && maxWidth > 0) {
                return "image://kiriflux/img/maxw=" + Math.round(maxWidth) + "/" + encodeURIComponent(url);
            }
            return "image://kiriflux/img/" + encodeURIComponent(url);
        }
        return url;
    }

    function escapeHtml(str) {
        return String(str || "")
            .replace(/&/g, "&amp;")
            .replace(/</g, "&lt;")
            .replace(/>/g, "&gt;")
            .replace(/"/g, "&quot;")
            .replace(/'/g, "&#39;");
    }

    function extractAttr(attributes, name) {
        if (!attributes) return "";
        let re = new RegExp("(?:^|\\s)" + name + "\\s*=\\s*(?:\"([^\"]*)\"|'([^']*)'|([^\\s\"'=<>`]+))", "i");
        let m = attributes.match(re);
        if (!m) return "";
        return (m[1] !== undefined ? m[1] : (m[2] !== undefined ? m[2] : (m[3] || ""))).replace(/&amp;/gi, "&");
    }

    function extractYouTubeInfo(urlStr) {
        if (!urlStr) return null;
        let normalized = String(urlStr);
        if (normalized.startsWith("//")) normalized = "https:" + normalized;
        let m = normalized.match(/(?:youtube\.com\/embed\/|youtube-nocookie\.com\/embed\/|youtube\.com\/shorts\/|youtu\.be\/|youtube\.com\/watch\?(?:[^#]*&)?v=)([A-Za-z0-9_-]{6,})/i);
        if (!m) return null;
        let videoId = m[1];
        let startMatch = normalized.match(/[?&](?:start|t)=(\d+)/i);
        let start = startMatch ? parseInt(startMatch[1], 10) : 0;
        let embedQuery = "?autoplay=1&rel=0" + (start > 0 ? "&start=" + start : "");
        let openQuery = start > 0 ? "&t=" + start : "";
        return {
            videoId: videoId,
            thumbUrl: "https://i.ytimg.com/vi/" + videoId + "/hqdefault.jpg",
            embedUrl: "https://www.youtube-nocookie.com/embed/" + videoId + embedQuery,
            openUrl: "https://www.youtube.com/watch?v=" + videoId + openQuery
        };
    }

    function extractYouTubeIdFromThumbUrl(urlStr) {
        if (!urlStr) return "";
        let u = String(urlStr);
        let m = u.match(/(?:(?:i|img)\.ytimg\.com\/vi(?:_webp)?\/|img\.youtube\.com\/vi\/)([A-Za-z0-9_-]{11})\//i);
        if (m) return m[1];
        let m2 = u.match(/\/youtube\/([A-Za-z0-9_-]{11})\.(?:jpe?g|png|webp)(?:\?|$)/i);
        return m2 ? m2[1] : "";
    }

    function isKnownVideoEmbedUrl(urlStr) {
        if (!urlStr) return false;
        let u = String(urlStr);
        return /(?:youtube\.com\/embed\/|youtube-nocookie\.com\/embed\/|youtu\.be\/|youtube\.com\/watch\?|player\.vimeo\.com\/video\/|\/videos\/embed\/|dailymotion\.com\/embed\/video\/|player\.twitch\.tv|clips\.twitch\.tv\/embed|odysee\.com\/\$\/embed\/|rumble\.com\/embed\/|bitchute\.com\/embed\/)/i.test(u);
    }

    function extractHostname(urlStr) {
        try {
            return new URL(urlStr).hostname.replace(/^www\./i, "");
        } catch (e) {
            let m = String(urlStr || "").match(/^https?:\/\/(?:www\.)?([^\/:?#]+)/i);
            return m ? m[1] : "";
        }
    }

    function buildVideoCardHtml(payload, thumbUrl, labelText, maxWidth) {
        let href = "kiriflux-video:" + encodeURIComponent(JSON.stringify(payload));
        let cardWidth = Math.max(200, Math.min(maxWidth, 520));
        let safeLabel = root.escapeHtml(labelText || i18n("Play Video"));
        if (thumbUrl) {
            let providerThumb = root.toProviderImageUrl(thumbUrl);
            return `<table align="center" width="${cardWidth}" cellpadding="0" cellspacing="0" style="margin-top: 12px; margin-bottom: 12px; border: 1px solid #444; background-color: #181a1c;">`
                + `<tr><td><a href="${href}"><img src="${providerThumb}" width="${cardWidth}"></a></td></tr>`
                + `<tr><td style="padding: 8px 12px; background-color: #232629;"><a href="${href}" style="color: #eff0f1; text-decoration: none; font-weight: bold;">&#9654;&nbsp;&nbsp;${safeLabel}</a></td></tr>`
                + `</table>`;
        }
        return `<table align="center" cellpadding="0" cellspacing="0" style="margin-top: 12px; margin-bottom: 12px; border: 1px solid #444; background-color: #232629;">`
            + `<tr><td style="padding: 12px 18px;"><a href="${href}" style="color: #eff0f1; text-decoration: none; font-weight: bold;">&#9654;&nbsp;&nbsp;${safeLabel}</a></td></tr>`
            + `</table>`;
    }

    function parseVideoLink(link) {
        if (!link || !String(link).startsWith("kiriflux-video:")) return null;
        try {
            let raw = decodeURIComponent(String(link).slice("kiriflux-video:".length));
            let parsed = JSON.parse(raw);
            if (parsed && typeof parsed === "object" && parsed.embedUrl) {
                return parsed;
            }
        } catch (e) {
            return null;
        }
        return null;
    }

    function handleReaderLink(link, baseUrl) {
        let s = String(link || "");
        if (s.startsWith("kiriflux-img:")) {
            imageLightbox.imageSource = root.resolveImageUrl(s, baseUrl);
            imageLightbox.open();
        } else if (s.startsWith("kiriflux-video:")) {
            let info = root.parseVideoLink(s);
            if (info) {
                videoLightbox.videoKind = info.kind || "iframe";
                videoLightbox.embedUrl = info.embedUrl || "";
                videoLightbox.openUrl = info.openUrl || info.embedUrl || "";
                videoLightbox.videoTitle = info.title || "";
                videoLightbox.open();
            }
        } else if (s) {
            let yt = root.extractYouTubeInfo(s);
            if (yt) {
                videoLightbox.videoKind = "iframe";
                videoLightbox.embedUrl = yt.embedUrl;
                videoLightbox.openUrl = yt.openUrl;
                videoLightbox.videoTitle = i18n("YouTube Video");
                videoLightbox.open();
            } else {
                Qt.openUrlExternally(s);
            }
        }
    }

    function formatReaderHtml(html, baseUrl, maxImgWidth) {
        if (!html) return "<p style='color:#888; text-align:center;'>Select an article to read.</p>";
        let effBaseUrl = (baseUrl !== undefined) ? baseUrl : root.articleUrl;
        let effMaxWidth = (maxImgWidth !== undefined && maxImgWidth > 0)
            ? Math.min(maxImgWidth, 520)
            : root.computeMaxImgWidth(root.width);
        let videoCards = [];
        let stashVideoCard = function(cardHtml) {
            let token = `<!--KIRIFLUX_VIDEO_CARD_${videoCards.length}-->`;
            videoCards.push(cardHtml);
            return token;
        };

        // Pass 1 (pre-<img>): Promote linked YouTube thumbnails (<a href="...youtube..."><img ...></a>)
        let result = html.replace(/<a([^>]*)>\s*<img([^>]*)>\s*<\/a>/gi, function(match, aAttrs, imgAttrs) {
            let rawHref = root.extractAttr(aAttrs, "href");
            if (!rawHref) return match;
            let resolvedHref = root.resolveImageUrl(rawHref, effBaseUrl);
            let yt = root.extractYouTubeInfo(resolvedHref);
            if (!yt) return match;
            let rawImgSrc = root.extractAttr(imgAttrs, "src");
            let resolvedImgSrc = rawImgSrc ? root.resolveImageUrl(rawImgSrc, effBaseUrl) : yt.thumbUrl;
            let title = root.extractAttr(aAttrs, "title") || root.extractAttr(imgAttrs, "alt") || "";
            let label = title ? ("Play Video: " + title) : "Play YouTube Video";
            return stashVideoCard(root.buildVideoCardHtml({
                kind: "iframe",
                embedUrl: yt.embedUrl,
                openUrl: yt.openUrl,
                title: title || "YouTube Video"
            }, resolvedImgSrc, label, effMaxWidth));
        });

        // Pass 2 (pre-<img>): Promote standalone YouTube preview images (and optional GDPR consent boilerplate)
        result = result.replace(/<img([^>]*)>(?:\s*<p>\s*<strong>\s*Load this video from YouTube\?\s*<\/strong>\s*<\/p>\s*<p>[^<]*cookies[^<]*<\/p>\s*<p>[\s\S]*?<\/p>)?/gi, function(match, imgAttrs) {
            let rawSrc = root.extractAttr(imgAttrs, "src");
            if (!rawSrc) return match;
            let resolvedSrc = root.resolveImageUrl(rawSrc, effBaseUrl);
            let vidId = root.extractYouTubeIdFromThumbUrl(resolvedSrc);
            if (!vidId) return match;
            let yt = root.extractYouTubeInfo("https://www.youtube.com/watch?v=" + vidId);
            if (!yt) return match;
            let alt = root.extractAttr(imgAttrs, "alt");
            let cleanTitle = (alt && !/^youtube video preview$/i.test(alt.trim())) ? alt.trim() : "";
            let label = cleanTitle ? ("Play Video: " + cleanTitle) : "Play YouTube Video";
            return stashVideoCard(root.buildVideoCardHtml({
                kind: "iframe",
                embedUrl: yt.embedUrl,
                openUrl: yt.openUrl,
                title: cleanTitle || "YouTube Video"
            }, resolvedSrc || yt.thumbUrl, label, effMaxWidth));
        });

        result = result.replace(/<img([^>]*)>/gi, function(match, attributes) {
            let srcMatch = attributes.match(/(?:^|\s)src=["']([^"']+)["']/i);
            let widthMatch = attributes.match(/(?:^|\s)width=["']?(\d+)(?:px)?["']?/i);
            let heightMatch = attributes.match(/(?:^|\s)height=["']?(\d+)(?:px)?["']?/i);
            let origWidth = widthMatch ? parseInt(widthMatch[1], 10) : 0;
            let origHeight = heightMatch ? parseInt(heightMatch[1], 10) : 0;
            let sizeAttrs = "";
            let useMaxWidthRoute = false;
            if (origWidth > 0) {
                let targetWidth = (origWidth < effMaxWidth) ? origWidth : effMaxWidth;
                sizeAttrs = `width="${targetWidth}"`;
                if (origHeight > 0) {
                    let targetHeight = Math.round(origHeight * targetWidth / origWidth);
                    sizeAttrs += ` height="${targetHeight}"`;
                }
            } else {
                useMaxWidthRoute = true;
            }
            let cleanAttrs = attributes.replace(/(^|\s)(?:width|height)=["'][^"']*["']/gi, "$1");
            cleanAttrs = cleanAttrs.replace(/(^|\s)(?:width|height)=\d+(?:px)?(?=\s|$)/gi, "$1");
            let rawSrc = (srcMatch && srcMatch[1]) ? srcMatch[1].replace(/&amp;/gi, "&") : "";
            let resolvedSrc = rawSrc ? root.resolveImageUrl(rawSrc, effBaseUrl) : "";
            if (resolvedSrc) {
                let providerSrc = useMaxWidthRoute
                    ? root.toProviderImageUrl(resolvedSrc, effMaxWidth)
                    : root.toProviderImageUrl(resolvedSrc);
                cleanAttrs = cleanAttrs.replace(/(^|\s)src=["'][^"']*["']/i, `$1src="${providerSrc}"`);
            }
            let imgTag = sizeAttrs ? `<img ${sizeAttrs} ${cleanAttrs}>` : `<img ${cleanAttrs}>`;
            if (resolvedSrc) {
                imgTag = `<a href="kiriflux-img:${encodeURIComponent(resolvedSrc)}">${imgTag}</a>`;
            }
            return (origWidth > 64) ? `<table align="center" style="margin-top: 12px; margin-bottom: 12px;"><tr><td>${imgTag}</td></tr></table>` : imgTag;
        });

        // Pass A: Convert video <iframe> embeds AFTER <img> pass so thumbnails are not wrapped in kiriflux-img:
        result = result.replace(/<iframe([^>]*)>[\s\S]*?<\/iframe>|<iframe([^>]*)\/?>/gi, function(match, attrs1, attrs2) {
            let attrs = attrs1 !== undefined ? attrs1 : (attrs2 || "");
            let rawSrc = root.extractAttr(attrs, "src");
            if (!rawSrc) return match;
            let resolvedSrc = root.resolveImageUrl(rawSrc, effBaseUrl);
            let title = root.extractAttr(attrs, "title");
            let yt = root.extractYouTubeInfo(resolvedSrc);
            if (yt) {
                let label = title ? ("Play Video: " + title) : "Play YouTube Video";
                return root.buildVideoCardHtml({
                    kind: "iframe",
                    embedUrl: yt.embedUrl,
                    openUrl: yt.openUrl,
                    title: title || "YouTube Video"
                }, yt.thumbUrl, label, effMaxWidth);
            }
            if (root.isKnownVideoEmbedUrl(resolvedSrc)) {
                let host = root.extractHostname(resolvedSrc);
                let label = title ? ("Play Video: " + title) : (host ? ("Play Embedded Video (" + host + ")") : "Play Embedded Video");
                return root.buildVideoCardHtml({
                    kind: "iframe",
                    embedUrl: resolvedSrc,
                    openUrl: resolvedSrc,
                    title: title || (host ? host : "Video")
                }, "", label, effMaxWidth);
            }
            return match;
        });

        // Pass B: Convert HTML5 <video> elements
        result = result.replace(/<video([^>]*)>([\s\S]*?)<\/video>/gi, function(match, attrs, body) {
            let rawPoster = root.extractAttr(attrs, "poster");
            let resolvedPoster = rawPoster ? root.resolveImageUrl(rawPoster, effBaseUrl) : "";
            let rawSrc = root.extractAttr(attrs, "src");
            if (!rawSrc && body) {
                let sourceMatch = body.match(/<source([^>]*)>/i);
                if (sourceMatch) {
                    rawSrc = root.extractAttr(sourceMatch[1], "src");
                }
            }
            if (!rawSrc) return match;
            let resolvedVideoSrc = root.resolveImageUrl(rawSrc, effBaseUrl);
            return root.buildVideoCardHtml({
                kind: "html5",
                embedUrl: resolvedVideoSrc,
                openUrl: resolvedVideoSrc,
                title: "Video"
            }, resolvedPoster, "Play Video", effMaxWidth);
        });

        // Restore placeholder-protected video cards promoted before the generic <img> pass
        for (let i = 0; i < videoCards.length; ++i) {
            result = result.replace(`<!--KIRIFLUX_VIDEO_CARD_${i}-->`, function() { return videoCards[i]; });
        }

        return result;
    }

    Timer {
        id: programmaticScrollSettleTimer
        interval: 180
        repeat: false
        onTriggered: {
            if (root.pendingScrollIndex < 0) {
                root.programmaticScroll = false;
            }
        }
    }

    Timer {
        id: flowScrollTimer
        interval: 200
        repeat: false
        onTriggered: {
            if (!articleListModel.continuousFlow) return;
            if (continuousFlowLoader.status !== Loader.Ready || !continuousFlowLoader.item) return;
            if (!root.userScrolled || !root.scrolledDown || root.programmaticScroll) return;
            if (!settings || !settings.markAsReadOnScroll) return;
            let flow = continuousFlowLoader.item.listView;
            if (!flow || flow.count === 0) return;

            let idx = root.sampleFlowActiveIndex(flow);
            if (idx > 0) {
                articleListModel.markReadUpTo(idx);
            }
        }
    }

    Connections {
        target: articleListModel
        function onContinuousFlowChanged() {
            flowScrollTimer.stop();
            programmaticScrollSettleTimer.stop();
            root.userScrolled = false;
            root.scrolledDown = false;
            root.programmaticScroll = false;
            root.pendingScrollIndex = -1;
            root.lastSyncedFlowIndex = -1;

            if (articleListModel.continuousFlow) {
                if (root.articleId !== null) {
                    let idx = root.findRowById(root.articleId);
                    if (idx >= 0) {
                        root.scrollToArticleIndex(idx);
                    } else if (articleListModel.count > 0) {
                        root.setActiveArticle(0);
                        root.scrollToArticleIndex(0);
                    }
                } else if (articleListModel.count > 0) {
                    root.setActiveArticle(0);
                    root.scrollToArticleIndex(0);
                }
            } else {
                if (root.articleId !== null) {
                    Qt.callLater(function() {
                        if (articleListModel.continuousFlow || root.articleId === null) return;
                        let data = articleListModel.getById(root.articleId);
                        if (data && data.id !== undefined) {
                            root.loadArticle(data);
                        }
                    });
                }
            }
        }
        function onModelReset() {
            root.userScrolled = false;
            root.scrolledDown = false;
            root.lastSyncedFlowIndex = -1;
            flowScrollTimer.stop();
            Qt.callLater(root.resyncActiveCardMetadata);
        }
        function onRowsInserted() {
            root.userScrolled = false;
            root.scrolledDown = false;
            root.lastSyncedFlowIndex = -1;
            flowScrollTimer.stop();
            Qt.callLater(root.resyncActiveCardMetadata);
        }
        function onRowsRemoved() {
            root.userScrolled = false;
            root.scrolledDown = false;
            root.lastSyncedFlowIndex = -1;
            flowScrollTimer.stop();
            Qt.callLater(root.resyncActiveCardMetadata);
        }
    }

    QQC2.Popup {
        id: imageLightbox
        parent: QQC2.Overlay.overlay
        anchors.centerIn: parent
        width: parent ? parent.width : root.width
        height: parent ? parent.height : root.height
        modal: true
        focus: true
        padding: Kirigami.Units.largeSpacing * 2
        closePolicy: QQC2.Popup.CloseOnEscape | QQC2.Popup.CloseOnPressOutside
        property string imageSource: ""

        background: Rectangle {
            color: Qt.rgba(0, 0, 0, 0.85)
            MouseArea {
                anchors.fill: parent
                onClicked: imageLightbox.close()
            }
        }

        contentItem: Image {
            source: root.toProviderImageUrl(imageLightbox.imageSource)
            fillMode: Image.PreserveAspectFit
            asynchronous: true

            MouseArea {
                anchors.fill: parent
                onClicked: imageLightbox.close()
            }

            QQC2.BusyIndicator {
                anchors.centerIn: parent
                running: parent.status === Image.Loading
            }
        }
    }

    QQC2.Popup {
        id: videoLightbox
        parent: QQC2.Overlay.overlay
        anchors.centerIn: parent
        width: parent ? parent.width : root.width
        height: parent ? parent.height : root.height
        modal: true
        focus: true
        padding: Kirigami.Units.largeSpacing * 2
        closePolicy: QQC2.Popup.CloseOnEscape | QQC2.Popup.CloseOnPressOutside
        property string videoKind: "iframe"
        property string embedUrl: ""
        property string openUrl: ""
        property string videoTitle: ""

        background: Rectangle {
            color: Qt.rgba(0, 0, 0, 0.85)
            MouseArea {
                anchors.fill: parent
                onClicked: videoLightbox.close()
            }
        }

        contentItem: Item {
            MouseArea {
                anchors.fill: parent
                onClicked: videoLightbox.close()
            }

            Rectangle {
                id: videoFrame
                width: Math.min(parent.width, 1120)
                height: Math.min(parent.height, Math.round(width * 9 / 16) + 44)
                anchors.centerIn: parent
                color: "#111315"
                radius: 8
                clip: true

                MouseArea {
                    anchors.fill: parent
                    onClicked: {}
                }

                ColumnLayout {
                    anchors.fill: parent
                    spacing: 0

                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: 44
                        color: "#1b1e20"

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: Kirigami.Units.largeSpacing
                            anchors.rightMargin: Kirigami.Units.smallSpacing
                            spacing: Kirigami.Units.smallSpacing

                            QQC2.Label {
                                text: videoLightbox.videoTitle || i18n("Video")
                                color: "#eff0f1"
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }

                            QQC2.ToolButton {
                                text: i18n("Open in Browser")
                                icon.name: "internet-services"
                                visible: videoLightbox.openUrl !== ""
                                onClicked: {
                                    Qt.openUrlExternally(videoLightbox.openUrl);
                                    videoLightbox.close();
                                }
                            }

                            QQC2.ToolButton {
                                icon.name: "window-close"
                                QQC2.ToolTip.text: i18n("Close")
                                QQC2.ToolTip.visible: hovered
                                onClicked: videoLightbox.close()
                            }
                        }
                    }

                    Item {
                        Layout.fillWidth: true
                        Layout.fillHeight: true

                        Loader {
                            id: videoWebViewLoader
                            anchors.fill: parent
                            active: videoLightbox.opened && videoLightbox.embedUrl !== ""
                            sourceComponent: Component {
                                WebEngineView {
                                    id: lightboxWebView
                                    backgroundColor: "#000000"
                                    settings.javascriptEnabled: true
                                    settings.pluginsEnabled: false
                                    settings.playbackRequiresUserGesture: false
                                    settings.fullScreenSupportEnabled: true
                                    url: (videoLightbox.videoKind === "iframe") ? videoLightbox.embedUrl : ""

                                    Component.onCompleted: {
                                        if (videoLightbox.videoKind === "html5") {
                                            let src = root.escapeHtml(videoLightbox.embedUrl);
                                            let html = "<!DOCTYPE html><html><head><style>html,body{margin:0;padding:0;width:100%;height:100%;background:#000;overflow:hidden;display:flex;align-items:center;justify-content:center;}video{width:100%;height:100%;background:#000;}</style></head><body>"
                                                + "<video controls autoplay playsinline src=\"" + src + "\"></video>"
                                                + "</body></html>";
                                            loadHtml(html, videoLightbox.openUrl || videoLightbox.embedUrl);
                                        }
                                    }

                                    onFullScreenRequested: (request) => request.accept()

                                    onNavigationRequested: (request) => {
                                        if (request.navigationType === WebEngineNavigationRequest.LinkClickedNavigation) {
                                            Qt.openUrlExternally(request.url);
                                            request.action = WebEngineNavigationRequest.IgnoreRequest;
                                        } else {
                                            request.action = WebEngineNavigationRequest.AcceptRequest;
                                        }
                                    }

                                    QQC2.BusyIndicator {
                                        anchors.centerIn: parent
                                        running: lightboxWebView.loading
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    QQC2.Menu {
        id: contextMenu
        property string linkUrl: ""
        property Item targetText: null
        readonly property bool isImageLink: linkUrl.startsWith("kiriflux-img:")
        readonly property bool isVideoLink: linkUrl.startsWith("kiriflux-video:")
        readonly property string resolvedContextUrl: {
            if (isImageLink) {
                return root.resolveImageUrl(linkUrl, contextMenu.targetText ? contextMenu.targetText.baseUrl : root.articleUrl);
            }
            if (isVideoLink) {
                let info = root.parseVideoLink(linkUrl);
                return info ? (info.openUrl || info.embedUrl || "") : "";
            }
            return linkUrl;
        }

        QQC2.MenuItem {
            text: i18n("Copy")
            icon.name: "edit-copy"
            enabled: contextMenu.targetText && contextMenu.targetText.selectedText.length > 0
            onTriggered: contextMenu.targetText.copy()
        }

        QQC2.MenuItem {
            text: contextMenu.isImageLink ? i18n("Copy Image Address") : (contextMenu.isVideoLink ? i18n("Copy Video Address") : i18n("Copy Link Address"))
            icon.name: "edit-copy-url"
            visible: contextMenu.resolvedContextUrl !== ""
            onTriggered: root.copyToClipboard(contextMenu.resolvedContextUrl)
        }
        
        QQC2.MenuSeparator { visible: contextMenu.resolvedContextUrl !== "" }
        
        QQC2.MenuItem {
            text: contextMenu.isImageLink ? i18n("Open Image in Browser") : (contextMenu.isVideoLink ? i18n("Open Video in Browser") : i18n("Open Link in Browser"))
            icon.name: "internet-services"
            visible: contextMenu.resolvedContextUrl !== ""
            onTriggered: Qt.openUrlExternally(contextMenu.resolvedContextUrl)
        }
    }

    component ReaderText : TextEdit {
        id: readerText
        readOnly: true
        selectByMouse: true
        activeFocusOnTab: false
        cursorVisible: false
        selectionColor: Kirigami.Theme.highlightColor
        selectedTextColor: Kirigami.Theme.highlightedTextColor
        color: root.themedTextColor
        wrapMode: TextEdit.WordWrap
        Layout.fillWidth: true

        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.RightButton
            onClicked: (mouse) => {
                contextMenu.targetText = readerText;
                contextMenu.linkUrl = readerText.linkAt(mouse.x, mouse.y);
                contextMenu.popup();
            }
        }

        HoverHandler {
            cursorShape: (readerText.linkAt(point.position.x, point.position.y) !== "") ? Qt.PointingHandCursor : Qt.IBeamCursor
        }
    }

    component ReaderArticleBlock : RowLayout {
        id: articleBlock
        property string title: ""
        property string metadata: ""
        property string html: ""
        property string articleUrl: ""
        property int maxImgWidth: 520
        property bool showBottomSeparator: false

        Layout.fillWidth: true
        spacing: 0

        Item { Layout.fillWidth: true; Layout.minimumWidth: Kirigami.Units.largeSpacing * 2 }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.maximumWidth: 760
            spacing: Kirigami.Units.largeSpacing

            ReaderText {
                text: articleBlock.title
                font: settings.articleViewTitleFont
            }

            ReaderText {
                text: articleBlock.metadata
                font: settings.articleViewInfoFont
                opacity: 0.7
            }

            Kirigami.Separator { Layout.fillWidth: true }

            ReaderText {
                textFormat: TextEdit.RichText
                baseUrl: articleBlock.articleUrl
                font: settings.articleViewTextFont
                text: root.formatReaderHtml(articleBlock.html, articleBlock.articleUrl, articleBlock.maxImgWidth)
                onLinkActivated: (link) => {
                    root.handleReaderLink(link, articleBlock.articleUrl);
                }
            }

            Kirigami.Separator {
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.largeSpacing * 1.5
                visible: articleBlock.showBottomSeparator
            }
        }

        Item { Layout.fillWidth: true; Layout.minimumWidth: Kirigami.Units.largeSpacing * 2 }
    }

    function updateActiveView() {
        if (articleListModel.continuousFlow) {
            return;
        }
        if (settings && settings.useReaderMode && readerModeLoader.item) {
            readerModeLoader.item.updateContent();
        } else if (settings && !settings.useReaderMode && webViewLoader.item) {
            webViewLoader.item.updateContent();
        }
    }

    Shortcut {
        sequence: "Space"
        enabled: !imageLightbox.opened && !videoLightbox.opened && root.visible
        onActivated: {
            if (articleListModel.continuousFlow && continuousFlowLoader.item) {
                let flow = continuousFlowLoader.item.listView;
                if (!flow) return;
                root.markUserScrolled();
                root.scrolledDown = true;
                let minY = flow.originY;
                let maxY = flow.originY + Math.max(0, flow.contentHeight - flow.height);
                flow.contentY = Math.min(maxY, Math.max(minY, flow.contentY + flow.height * 0.85));
                root.lastFlowContentY = flow.contentY;
                root.syncActiveCardFromFlow();
                flowScrollTimer.restart();
            } else if (settings && settings.useReaderMode && readerModeLoader.item) {
                let flick = readerModeLoader.item.contentItem;
                let maxScroll = Math.max(0, flick.contentHeight - flick.height);
                flick.contentY = Math.min(flick.contentY + flick.height, maxScroll);
            } else if (settings && !settings.useReaderMode && webViewLoader.item) {
                webViewLoader.item.runJavaScript("window.scrollBy(0, window.innerHeight);");
            }
        }
    }

    Shortcut {
        sequence: "Shift+Space"
        enabled: !imageLightbox.opened && !videoLightbox.opened && root.visible
        onActivated: {
            if (articleListModel.continuousFlow && continuousFlowLoader.item) {
                let flow = continuousFlowLoader.item.listView;
                if (!flow) return;
                root.markUserScrolled();
                root.scrolledDown = false;
                flowScrollTimer.stop();
                let minY = flow.originY;
                let maxY = flow.originY + Math.max(0, flow.contentHeight - flow.height);
                flow.contentY = Math.max(minY, Math.min(maxY, flow.contentY - flow.height * 0.85));
                root.lastFlowContentY = flow.contentY;
                root.syncActiveCardFromFlow();
            } else if (settings && settings.useReaderMode && readerModeLoader.item) {
                let flick = readerModeLoader.item.contentItem;
                flick.contentY = Math.max(flick.contentY - flick.height, 0);
            } else if (settings && !settings.useReaderMode && webViewLoader.item) {
                webViewLoader.item.runJavaScript("window.scrollBy(0, -window.innerHeight);");
            }
        }
    }

    Kirigami.Theme.colorSet: Kirigami.Theme.Window
    Kirigami.Theme.inherit: true

    actions: [
        Kirigami.Action {
            text: root.isUnread ? i18n("Mark Read") : i18n("Mark Unread")
            icon.name: root.isUnread ? "mail-mark-read" : "mail-mark-unread"
            shortcut: "m"
            enabled: root.articleId !== null
            onTriggered: {
                if (root.articleId !== null) {
                    articleListModel.markAsReadById(root.articleId, root.isUnread)
                    root.isUnread = !root.isUnread
                }
            }
            displayHint: (settings && settings.showToolbarLabels) ? Kirigami.DisplayHint.NoPreference : Kirigami.DisplayHint.IconOnly
        },
        Kirigami.Action {
            text: i18n("Star")
            icon.name: "favorite"
            shortcut: "s"
            enabled: root.articleId !== null
            onTriggered: {
                if (root.articleId !== null) {
                    articleListModel.toggleStarredById(root.articleId)
                }
            }
            displayHint: (settings && settings.showToolbarLabels) ? Kirigami.DisplayHint.NoPreference : Kirigami.DisplayHint.IconOnly
        },
        Kirigami.Action {
            text: i18n("Full Content")
            icon.name: "download"
            shortcut: "d"
            enabled: root.articleId !== null
            onTriggered: {
                if (root.articleId !== null && syncEngine) {
                    syncEngine.fetchFullContent(root.articleId)
                }
            }
            displayHint: (settings && settings.showToolbarLabels) ? Kirigami.DisplayHint.NoPreference : Kirigami.DisplayHint.IconOnly
        },
        Kirigami.Action {
            text: i18n("Open Browser")
            icon.name: "globe"
            shortcut: "f"
            enabled: root.articleId !== null && root.articleUrl !== ""
            onTriggered: {
                if (root.articleUrl) {
                    Qt.openUrlExternally(root.articleUrl)
                }
            }
            displayHint: (settings && settings.showToolbarLabels) ? Kirigami.DisplayHint.NoPreference : Kirigami.DisplayHint.IconOnly
        }
    ]

    Kirigami.PlaceholderMessage {
        anchors.centerIn: parent
        width: parent.width - Kirigami.Units.largeSpacing * 4
        visible: articleListModel.continuousFlow ? (articleListModel.count === 0) : (root.articleId === null)
        icon.name: "news-subscribe"
        text: articleListModel.continuousFlow ? i18n("No articles") : i18n("Select an article to read")
    }

    // ── Continuous Flow Mode (Native Reader Stream) ────────────────────
    Rectangle {
        anchors.fill: parent
        color: root.flowCanvasColor
        visible: articleListModel.continuousFlow && articleListModel.count > 0
    }

    Loader {
        id: continuousFlowLoader
        anchors.fill: parent
        active: articleListModel.continuousFlow
        visible: articleListModel.continuousFlow && articleListModel.count > 0
        onLoaded: Qt.callLater(root.tryApplyPendingScroll)
        sourceComponent: Component {
            QQC2.ScrollView {
                id: flowScroll
                QQC2.ScrollBar.horizontal.policy: QQC2.ScrollBar.AlwaysOff

                property alias listView: flowListView
                property int debouncedMaxImgWidth: root.computeMaxImgWidth(flowListView.width > 0 ? flowListView.width : root.width)

                ListView {
                    id: flowListView
                    model: articleListModel
                    spacing: 0
                    cacheBuffer: 700
                    boundsBehavior: Flickable.StopAtBounds
                    clip: true

                    Timer {
                        id: imgWidthDebounceTimer
                        interval: 150
                        repeat: false
                        onTriggered: {
                            flowScroll.debouncedMaxImgWidth = root.computeMaxImgWidth(flowListView.width > 0 ? flowListView.width : root.width);
                        }
                    }

                    Connections {
                        target: flowScroll.QQC2.ScrollBar.vertical
                        function onPressedChanged() {
                            if (flowScroll.QQC2.ScrollBar.vertical && flowScroll.QQC2.ScrollBar.vertical.pressed) {
                                root.markUserScrolled();
                            }
                        }
                    }

                    onWidthChanged: imgWidthDebounceTimer.restart()
                    onHeightChanged: Qt.callLater(root.tryApplyPendingScroll)
                    onCountChanged: Qt.callLater(root.tryApplyPendingScroll)

                    onDraggingChanged: {
                        if (dragging) {
                            root.markUserScrolled();
                        }
                    }
                    onFlickingChanged: {
                        if (flicking) {
                            root.markUserScrolled();
                        }
                    }
                    onContentYChanged: {
                        let delta = contentY - root.lastFlowContentY;
                        root.lastFlowContentY = contentY;
                        if (!root.programmaticScroll) {
                            if (dragging || flicking || (flowScroll.QQC2.ScrollBar.vertical && flowScroll.QQC2.ScrollBar.vertical.pressed)) {
                                root.userScrolled = true;
                            }
                            if (root.userScrolled) {
                                if (delta > 0.5) {
                                    root.scrolledDown = true;
                                } else if (delta < -0.5) {
                                    root.scrolledDown = false;
                                    flowScrollTimer.stop();
                                }
                                root.syncActiveCardFromFlow();
                                if (root.scrolledDown) {
                                    flowScrollTimer.restart();
                                }
                            }
                        }
                    }

                    WheelHandler {
                        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                        blocking: false
                        onWheel: (event) => {
                            event.accepted = false;
                            root.markUserScrolled();
                        }
                    }

                    delegate: Item {
                        id: flowDelegate
                        width: ListView.view ? ListView.view.width : 0
                        readonly property bool isActiveCard: root.articleId !== null && model.id === root.articleId
                        readonly property bool isReadCard: model.status === "read"
                        implicitHeight: cardSurface.height + Kirigami.Units.largeSpacing * 1.5 + (index === articleListModel.count - 1 ? Kirigami.Units.largeSpacing * 2 : 0)
                        height: implicitHeight

                        Kirigami.ShadowedRectangle {
                            id: cardSurface
                            width: Math.min(780, Math.max(240, parent.width - Kirigami.Units.largeSpacing * 4))
                            anchors.horizontalCenter: parent.horizontalCenter
                            anchors.top: parent.top
                            anchors.topMargin: Kirigami.Units.largeSpacing * 1.5
                            height: cardColumn.implicitHeight + 2
                            radius: 10
                            color: root.flowCardColor
                            border.width: 1
                            border.color: flowDelegate.isActiveCard ? Kirigami.Theme.highlightColor : root.flowCardBorderColor
                            shadow.size: flowDelegate.isActiveCard ? 14 : 8
                            shadow.yOffset: flowDelegate.isActiveCard ? 3 : 2
                            shadow.color: root.isDarkTheme
                                ? Qt.rgba(0, 0, 0, flowDelegate.isActiveCard ? 0.42 : 0.28)
                                : Qt.rgba(0, 0, 0, flowDelegate.isActiveCard ? 0.14 : 0.08)
                            opacity: (!flowDelegate.isActiveCard && flowDelegate.isReadCard) ? 0.68 : 1.0

                            Behavior on opacity {
                                NumberAnimation { duration: 160 }
                            }

                            TapHandler {
                                onTapped: {
                                    root.setActiveArticle(index);
                                    root.activeIndexChanged(index);
                                }
                            }

                            ColumnLayout {
                                id: cardColumn
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.margins: 1
                                spacing: 0

                                Rectangle {
                                    Layout.fillWidth: true
                                    implicitHeight: headerBandRow.implicitHeight + Kirigami.Units.mediumSpacing * 2
                                    color: root.flowHeaderBandColor
                                    radius: 9

                                    Rectangle {
                                        anchors.left: parent.left
                                        anchors.right: parent.right
                                        anchors.bottom: parent.bottom
                                        height: 9
                                        color: root.flowHeaderBandColor
                                    }

                                    RowLayout {
                                        id: headerBandRow
                                        anchors.left: parent.left
                                        anchors.right: parent.right
                                        anchors.verticalCenter: parent.verticalCenter
                                        anchors.leftMargin: Kirigami.Units.largeSpacing * 2
                                        anchors.rightMargin: Kirigami.Units.largeSpacing * 2
                                        spacing: Kirigami.Units.mediumSpacing

                                        RowLayout {
                                            Layout.fillWidth: true
                                            spacing: Kirigami.Units.smallSpacing

                                            Kirigami.Icon {
                                                source: model.feedHasIcon ? ("image://kiriflux/feed-icon/" + model.feedId + "?v=" + model.feedIconId) : "rss"
                                                fallback: "rss"
                                                isMask: !model.feedHasIcon
                                                implicitWidth: 16
                                                implicitHeight: 16
                                                Layout.alignment: Qt.AlignVCenter
                                            }

                                            QQC2.Label {
                                                text: model.feedTitle || ""
                                                font: root.fontWithWeight(settings ? settings.articleViewInfoFont : null, Font.Medium)
                                                elide: Text.ElideRight
                                                Layout.maximumWidth: 260
                                            }

                                            QQC2.Label {
                                                text: (model.author && model.author !== model.feedTitle) ? ("• " + model.author) : ""
                                                visible: text !== ""
                                                font: settings.articleViewInfoFont
                                                opacity: 0.65
                                                elide: Text.ElideRight
                                                Layout.fillWidth: true
                                            }
                                        }

                                        RowLayout {
                                            spacing: Kirigami.Units.mediumSpacing

                                            QQC2.Label {
                                                text: model.publishedAt ? new Date(model.publishedAt).toLocaleString(Qt.locale(), Locale.ShortFormat) : ""
                                                visible: text !== ""
                                                font: settings.articleViewInfoFont
                                                opacity: 0.7
                                            }

                                            Kirigami.Icon {
                                                source: "favorite"
                                                visible: Boolean(model.starred)
                                                implicitWidth: 14
                                                implicitHeight: 14
                                                color: Kirigami.Theme.neutralTextColor
                                                Layout.alignment: Qt.AlignVCenter
                                            }

                                            Rectangle {
                                                implicitWidth: 7
                                                implicitHeight: 7
                                                radius: 3.5
                                                color: Kirigami.Theme.highlightColor
                                                visible: model.status === "unread"
                                                Layout.alignment: Qt.AlignVCenter
                                            }
                                        }
                                    }
                                }

                                Kirigami.Separator {
                                    Layout.fillWidth: true
                                    opacity: 0.7
                                }

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    Layout.margins: Kirigami.Units.largeSpacing * 2
                                    spacing: Kirigami.Units.largeSpacing

                                    ReaderText {
                                        text: model.title || ""
                                        font: settings.articleViewTitleFont
                                    }

                                    ReaderText {
                                        textFormat: TextEdit.RichText
                                        baseUrl: model.url || ""
                                        font: settings.articleViewTextFont
                                        text: root.formatReaderHtml(model.content || "", model.url || "", flowScroll.debouncedMaxImgWidth)
                                        onLinkActivated: (link) => {
                                            root.handleReaderLink(link, model.url || "");
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // ── Native Reader Mode (Lightweight, No Chromium) ──────────────────
    Loader {
        id: readerModeLoader
        anchors.fill: parent
        active: !articleListModel.continuousFlow && (settings ? settings.useReaderMode : false)
        visible: !articleListModel.continuousFlow && root.articleId !== null
        sourceComponent: Component {
            QQC2.ScrollView {
                id: readerScroll
                QQC2.ScrollBar.horizontal.policy: QQC2.ScrollBar.AlwaysOff
                contentWidth: availableWidth

                property var updateContent: function() {
                    if (readerScroll.contentItem) {
                        readerScroll.contentItem.contentY = 0;
                    }
                }

                ColumnLayout {
                    width: readerScroll.availableWidth
                    spacing: Kirigami.Units.largeSpacing

                    Item { Layout.fillWidth: true; Layout.preferredHeight: Kirigami.Units.largeSpacing }

                    ReaderArticleBlock {
                        title: root.articleTitle
                        metadata: root.formatMetadata(root.feedTitle, root.author, root.publishedAt)
                        html: root.articleContent
                        articleUrl: root.articleUrl
                        maxImgWidth: root.computeMaxImgWidth(readerScroll.width)
                        showBottomSeparator: false
                    }

                    Item { Layout.fillWidth: true; Layout.preferredHeight: Kirigami.Units.largeSpacing * 4 }
                }

                Component.onCompleted: updateContent()
            }
        }
    }

    // ── Chromium WebEngine Mode (Heavy, Complex layout support) ──────────
    Loader {
        id: webViewLoader
        anchors.fill: parent
        active: !articleListModel.continuousFlow && (settings ? !settings.useReaderMode : false)
        visible: !articleListModel.continuousFlow && root.articleId !== null
        sourceComponent: Component {
            WebEngineView {
                id: articleWebView
                backgroundColor: root.themedBgColor
                
                settings.pluginsEnabled: false
                settings.javascriptEnabled: true
                
                property bool webViewReady: false

                onNavigationRequested: function(request) {
                    if (request.navigationType === WebEngineNavigationRequest.LinkClickedNavigation) {
                        Qt.openUrlExternally(request.url);
                        request.action = WebEngineNavigationRequest.IgnoreRequest;
                    } else {
                        request.action = WebEngineNavigationRequest.AcceptRequest;
                    }
                }

                onLoadingChanged: (loadingInfo) => {
                    if (loadingInfo.status === WebEngineView.LoadSucceededStatus) {
                        if (!webViewReady) {
                            webViewReady = true;
                            updateTheme();
                            updateContent();
                        }
                        runJavaScript("window.scrollTo(0, 0);");
                    }
                }

                property var loadTemplate: function() {
                    let html = `
                        <html>
                        <head>
                            <style>
                                :root { 
                                    color-scheme: var(--color-scheme);
                                    --color-scheme: light;
                                    --text-color: #000;
                                    --bg-color: #fff;
                                    --alt-bg-color: #eee;
                                    --highlight-color: #3daee9;
                                    --focus-color: #3daee9;
                                    --body-font-family: serif;
                                    --body-font-size: 16px;
                                    --body-font-weight: normal;
                                    --body-font-style: normal;
                                    --title-font-family: sans-serif;
                                    --title-font-size: 18pt;
                                    --title-font-weight: bold;
                                    --title-font-style: normal;
                                    --meta-font-family: sans-serif;
                                    --meta-font-size: 10pt;
                                    --meta-font-weight: normal;
                                    --meta-font-style: normal;
                                }
                                body {
                                    font-family: var(--body-font-family), serif;
                                    font-size: var(--body-font-size);
                                    font-weight: var(--body-font-weight);
                                    font-style: var(--body-font-style);
                                    padding: 40px; line-height: 1.6;
                                    color: var(--text-color) !important; background-color: var(--bg-color) !important;
                                    margin: 0 auto; max-width: 800px;
                                }
                                .header { margin-bottom: 24px; border-bottom: 1px solid color-mix(in srgb, var(--text-color) 18%, transparent); padding-bottom: 16px; }
                                .title {
                                    font-family: var(--title-font-family), sans-serif;
                                    font-size: var(--title-font-size);
                                    font-weight: var(--title-font-weight);
                                    font-style: var(--title-font-style);
                                    line-height: 1.2; margin-bottom: 15px; color: var(--text-color);
                                }
                                .meta {
                                    font-family: var(--meta-font-family), sans-serif;
                                    font-size: var(--meta-font-size);
                                    font-weight: var(--meta-font-weight);
                                    font-style: var(--meta-font-style);
                                    opacity: 0.7; color: var(--text-color);
                                }
                                img { 
                                    max-width: 100% !important; 
                                    height: auto !important; 
                                    border-radius: 8px; 
                                    margin: 20px 0; 
                                    background-color: var(--alt-bg-color);
                                    transition: opacity 0.3s ease-in;
                                }
                                pre {
                                    background-color: var(--alt-bg-color) !important; padding: 15px; border-radius: 8px;
                                    overflow-x: auto; color: var(--text-color) !important;
                                    font-family: 'Fira Code', 'Cascadia Code', monospace; font-size: 14px;
                                }
                                code { font-family: monospace; background-color: var(--alt-bg-color); padding: 2px 4px; border-radius: 4px; }
                                a { color: var(--text-color) !important; font-weight: bold !important; text-decoration: none !important; border-bottom: 1px solid var(--highlight-color); }
                                a:hover { background-color: var(--highlight-color); color: var(--bg-color) !important; }
                                blockquote {
                                    border-left: 5px solid var(--focus-color); margin: 20px 0; padding: 10px 20px;
                                    background-color: var(--alt-bg-color); font-style: italic; border-radius: 0 8px 8px 0;
                                }
                                ::-webkit-scrollbar { width: 10px; height: 10px; }
                                ::-webkit-scrollbar-track { background: transparent; }
                                ::-webkit-scrollbar-thumb {
                                    background: var(--text-color); opacity: 0.2; border-radius: 5px;
                                    border: 3px solid transparent; background-clip: content-box;
                                }
                                ::-webkit-scrollbar-thumb:hover { background: var(--highlight-color); background-clip: content-box; }
                                p, div, span, h1, h2, h3, h4, h5, h6, li { color: var(--text-color) !important; }
                            </style>
                        </head>
                        <body>
                            <div class="header">
                                <div class="title" id="article-title"></div>
                                <div class="meta" id="article-meta"></div>
                            </div>
                            <div class="content" id="article-content">
                                <div style="display:flex; justify-content:center; align-items:center; height:50vh; color:#888;">Loading...</div>
                            </div>
                        </body>
                        </html>
                    `;
                    loadHtml(html);
                }

                property var updateTheme: function() {
                    let textColor = root.themedTextColor;
                    let bgColor = root.themedBgColor;
                    let alternateBgColor = root.themedAlternateBgColor;
                    let highlightColor = root.themedHighlightColor;
                    let focusColor = root.themedFocusColor;

                    let isDark = (Application.styleHints.colorScheme === Qt.Dark) || 
                                 (Kirigami.Theme.backgroundColor.r + Kirigami.Theme.backgroundColor.g + Kirigami.Theme.backgroundColor.b) < 1.5;

                    if (Math.abs(textColor.r - bgColor.r) < 0.05 && 
                        Math.abs(textColor.g - bgColor.g) < 0.05 && 
                        Math.abs(textColor.b - bgColor.b) < 0.05) {
                        
                        if (isDark) {
                            textColor = "#ffffff"; bgColor = "#2a2e32"; alternateBgColor = "#31363b";
                            highlightColor = "#3daee9"; focusColor = "#3daee9";
                        } else {
                            textColor = "#000000"; bgColor = "#ffffff"; alternateBgColor = "#eff0f1";
                            highlightColor = "#3daee9"; focusColor = "#3daee9";
                        }
                    } else {
                        textColor = root.colorToCss(textColor); bgColor = root.colorToCss(bgColor);
                        alternateBgColor = root.colorToCss(alternateBgColor);
                        highlightColor = root.colorToCss(highlightColor);
                        focusColor = root.colorToCss(focusColor);
                    }

                    if (!webViewReady) return;

                    let colorScheme = isDark ? 'dark' : 'light';
                    let bodyFont = root.appSettings ? root.appSettings.articleViewTextFont : null;
                    let titleFont = root.appSettings ? root.appSettings.articleViewTitleFont : null;
                    let infoFont = root.appSettings ? root.appSettings.articleViewInfoFont : null;

                    runJavaScript(`
                        let s = document.documentElement.style;
                        s.setProperty('--color-scheme', ${JSON.stringify(colorScheme)});
                        s.setProperty('--text-color', ${JSON.stringify(textColor)});
                        s.setProperty('--bg-color', ${JSON.stringify(bgColor)});
                        s.setProperty('--alt-bg-color', ${JSON.stringify(alternateBgColor)});
                        s.setProperty('--highlight-color', ${JSON.stringify(highlightColor)});
                        s.setProperty('--focus-color', ${JSON.stringify(focusColor)});
                        s.setProperty('--body-font-family', ${JSON.stringify(bodyFont ? bodyFont.family : "serif")});
                        s.setProperty('--body-font-size', ${JSON.stringify(root.fontSizeCss(bodyFont, "16px"))});
                        s.setProperty('--body-font-weight', ${JSON.stringify(String(bodyFont ? bodyFont.weight : 400))});
                        s.setProperty('--body-font-style', ${JSON.stringify(bodyFont && bodyFont.italic ? "italic" : "normal")});
                        s.setProperty('--title-font-family', ${JSON.stringify(titleFont ? titleFont.family : "sans-serif")});
                        s.setProperty('--title-font-size', ${JSON.stringify(root.fontSizeCss(titleFont, "18pt"))});
                        s.setProperty('--title-font-weight', ${JSON.stringify(String(titleFont ? titleFont.weight : 700))});
                        s.setProperty('--title-font-style', ${JSON.stringify(titleFont && titleFont.italic ? "italic" : "normal")});
                        s.setProperty('--meta-font-family', ${JSON.stringify(infoFont ? infoFont.family : "sans-serif")});
                        s.setProperty('--meta-font-size', ${JSON.stringify(root.fontSizeCss(infoFont, "10pt"))});
                        s.setProperty('--meta-font-weight', ${JSON.stringify(String(infoFont ? infoFont.weight : 400))});
                        s.setProperty('--meta-font-style', ${JSON.stringify(infoFont && infoFont.italic ? "italic" : "normal")});
                    `);
                }

                Connections {
                    target: Kirigami.Theme
                    function onBackgroundColorChanged() {
                        if (articleWebView.webViewReady) {
                            articleWebView.updateTheme();
                        }
                    }
                }

                Connections {
                    target: Application.styleHints
                    function onColorSchemeChanged() {
                        if (articleWebView.webViewReady) {
                            articleWebView.updateTheme();
                        }
                    }
                }

                readonly property font watchedTitleFont: root.appSettings.articleViewTitleFont
                readonly property font watchedInfoFont: root.appSettings.articleViewInfoFont
                readonly property font watchedTextFont: root.appSettings.articleViewTextFont
                onWatchedTitleFontChanged: if (webViewReady) updateTheme()
                onWatchedInfoFontChanged: if (webViewReady) updateTheme()
                onWatchedTextFontChanged: if (webViewReady) updateTheme()

                property var updateContent: function() {
                    if (!webViewReady) return;

                    if (root.articleContent || root.articleTitle) {
                        let metadata = root.formatMetadata(root.feedTitle, root.author, root.publishedAt);
                        let titleText = root.articleTitle || "";
                        let contentHtml = root.articleContent || "<p>No content available.</p>";

                        runJavaScript(`
                            document.getElementById('article-title').textContent = ${JSON.stringify(titleText)};
                            document.getElementById('article-meta').textContent = ${JSON.stringify(metadata)};
                            document.getElementById('article-content').innerHTML = ${JSON.stringify(contentHtml)};
                            window.scrollTo(0, 0);
                        `);
                    } else {
                        let emptyHtml = "<div style='display:flex; justify-content:center; align-items:center; height:50vh; color:#888;'>Select an article to read.</div>";
                        runJavaScript(`
                            document.getElementById('article-title').textContent = "";
                            document.getElementById('article-meta').textContent = "";
                            document.getElementById('article-content').innerHTML = ${JSON.stringify(emptyHtml)};
                            window.scrollTo(0, 0);
                        `);
                    }
                }
                
                Component.onCompleted: {
                    initialLoadTimer.start();
                }

                Timer {
                    id: initialLoadTimer
                    interval: 50
                    repeat: false
                    onTriggered: {
                        articleWebView.loadTemplate();
                    }
                }
            }
        }
    }
}
