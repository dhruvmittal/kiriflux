// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Kirigami.Page {
    id: root
    objectName: "articleViewPage"

    padding: 0
    leftPadding: 0
    rightPadding: 0
    topPadding: 0
    bottomPadding: 0

    Layout.fillWidth: true

    signal activeIndexChanged(int index)

    // Properties bound directly to C++-owned active article state in ArticleListModel
    readonly property string articleTitle: articleListModel.hasActiveArticle ? articleListModel.activeTitle : ""
    readonly property string articleContent: articleListModel.hasActiveArticle ? articleListModel.activeContent : ""
    readonly property string feedTitle: articleListModel.hasActiveArticle ? articleListModel.activeFeedTitle : ""
    readonly property string author: articleListModel.hasActiveArticle ? articleListModel.activeAuthor : ""
    readonly property var publishedAt: articleListModel.hasActiveArticle ? articleListModel.activePublishedAt : null
    readonly property bool isUnread: articleListModel.hasActiveArticle ? articleListModel.activeIsUnread : false
    readonly property bool isStarred: articleListModel.hasActiveArticle ? articleListModel.activeIsStarred : false
    readonly property string articleUrl: articleListModel.hasActiveArticle ? articleListModel.activeUrl : ""
    readonly property var articleId: articleListModel.hasActiveArticle ? articleListModel.activeArticleId : null
    readonly property var articleFeedId: articleListModel.hasActiveArticle ? articleListModel.activeFeedId : null
    property string hoveredLinkUrl: ""

    readonly property int maxReaderWidth: 760
    readonly property int maxMediaWidth: 720
    readonly property int maxFlowCardWidth: 780
    readonly property bool lightboxOpen: imageLightbox.opened || videoLightbox.opened

    // Avoid WebEngineView.settings shadowing the root context "settings" object
    readonly property var appSettings: settings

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

    function toProviderImageUrl(url, maxWidth) {
        return readerBridge.toProviderImageUrl(url, maxWidth !== undefined ? maxWidth : 0);
    }

    function parseVideoLink(link) {
        if (!link || !String(link).startsWith("kiriflux-video:")) return null;
        try {
            let raw = decodeURIComponent(String(link).slice("kiriflux-video:".length));
            let parsed = JSON.parse(raw);
            return (parsed && typeof parsed === "object" && parsed.embedUrl) ? parsed : null;
        } catch (e) {
            return null;
        }
    }

    function resolveDisplayHoverUrl(link, baseUrl) {
        if (!link) return "";
        let s = String(link);
        if (s.startsWith("kiriflux-img:")) {
            return readerBridge.resolveUrl(s, baseUrl || "");
        }
        if (s.startsWith("kiriflux-video:")) {
            let info = root.parseVideoLink(s);
            return info ? (info.openUrl || info.embedUrl || "") : "";
        }
        return s;
    }

    function parseReaderDoc(articleId, html, baseUrl, maxImgWidth) {
        let effBaseUrl = (baseUrl !== undefined) ? baseUrl : root.articleUrl;
        let effMaxWidth = (maxImgWidth !== undefined && maxImgWidth > 0)
            ? Math.min(maxImgWidth, root.maxMediaWidth)
            : root.maxMediaWidth;
        let effId = (articleId !== undefined && articleId !== null) ? articleId : 0;
        return readerBridge.parseArticle(
            effId,
            html || "",
            effBaseUrl || "",
            root.themedBgColor,
            root.themedTextColor,
            root.themedHighlightColor,
            root.isDarkTheme,
            effMaxWidth,
            i18n("Play Video"));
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

    TextEdit {
        id: clipboardHelper
        visible: false
    }

    function copyToClipboard(text) {
        clipboardHelper.text = text;
        clipboardHelper.selectAll();
        clipboardHelper.copy();
    }

    function openContextMenu(targetText, selectedText, linkUrl, baseUrl, sourceItem, x, y) {
        contextMenu.targetText = targetText;
        contextMenu.selectedText = selectedText || "";
        contextMenu.linkUrl = linkUrl || "";
        contextMenu.fallbackBaseUrl = baseUrl || "";
        if (sourceItem) {
            contextMenu.popup(sourceItem, x, y);
        } else {
            contextMenu.popup();
        }
    }

    function openImageGallery(gallery, clickedSrc) {
        let list = gallery || [];
        let startIdx = -1;
        for (let i = 0; i < list.length; ++i) {
            if (list[i].src === clickedSrc) {
                startIdx = i;
                break;
            }
        }
        if (startIdx >= 0) {
            imageLightbox.openGallery(list, startIdx);
        } else if (clickedSrc) {
            imageLightbox.openSingle(clickedSrc, "");
        }
    }

    function openVideoBlock(info) {
        if (!info) return;
        root.hoveredLinkUrl = "";
        videoLightbox.open(
            info.embedUrl || "",
            info.openUrl || info.embedUrl || "",
            info.title || "",
            info.videoKind || info.kind || "iframe");
    }

    function handleReaderLink(link, baseUrl, gallery) {
        let s = String(link || "");
        let effBaseUrl = (baseUrl !== undefined && baseUrl !== null) ? String(baseUrl) : String(root.articleUrl || "");
        if (s.startsWith("kiriflux-img:")) {
            root.hoveredLinkUrl = "";
            let clickedSrc = readerBridge.resolveUrl(s, effBaseUrl);
            root.openImageGallery(gallery || [], clickedSrc);
        } else if (s.startsWith("kiriflux-video:")) {
            let info = root.parseVideoLink(s);
            if (info) {
                root.openVideoBlock(info);
            }
        } else if (s) {
            let yt = readerBridge.extractYouTubeInfo(s);
            if (yt && yt.embedUrl) {
                root.hoveredLinkUrl = "";
                videoLightbox.open(yt.embedUrl, yt.openUrl, i18n("YouTube Video"), "iframe");
            } else {
                Qt.openUrlExternally(s);
            }
        }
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

    function setActiveArticle(index) {
        if (index < 0 || index >= articleListModel.count) return;
        articleListModel.selectArticle(index, !articleListModel.continuousFlow);
    }

    function scrollToArticleIndex(index) {
        if (continuousFlowLoader.item) {
            continuousFlowLoader.item.scrollToArticleIndex(index);
        }
    }

    function clearArticle() {
        root.hoveredLinkUrl = "";
        articleListModel.clearActiveArticle();
    }

    function resyncActiveCardMetadata() {
        if (!articleListModel.continuousFlow) return;
        if (articleListModel.count === 0) {
            root.clearArticle();
            return;
        }
        if (root.articleId === null) return;
        let row = root.findRowById(root.articleId);
        if (row >= 0) {
            root.setActiveArticle(row);
            return;
        }
        if (continuousFlowLoader.status === Loader.Ready && continuousFlowLoader.item) {
            let topIndex = continuousFlowLoader.item.sampleActiveIndex();
            if (topIndex >= 0 && topIndex < articleListModel.count) {
                continuousFlowLoader.item.lastSyncedFlowIndex = topIndex;
                root.setActiveArticle(topIndex);
                return;
            }
        }
        if (continuousFlowLoader.item) {
            continuousFlowLoader.item.lastSyncedFlowIndex = 0;
        }
        root.setActiveArticle(0);
    }

    function updateActiveView() {
        if (articleListModel.continuousFlow) return;
        if (settings && settings.useReaderMode && readerModeLoader.item) {
            readerModeLoader.item.resetScroll();
        } else if (settings && !settings.useReaderMode) {
            webArticleView.updateContent();
        }
    }

    Connections {
        target: articleListModel
        function onActiveArticleChanged() {
            root.hoveredLinkUrl = "";
            if (articleListModel.hasActiveArticle && !articleListModel.continuousFlow) {
                root.updateActiveView();
            }
        }
        function onActiveContentChanged() {
            if (articleListModel.hasActiveArticle && !articleListModel.continuousFlow) {
                root.updateActiveView();
            }
        }
        function onContinuousFlowChanged() {
            if (continuousFlowLoader.item) {
                continuousFlowLoader.item.resetScrollState();
            }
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
            } else if (root.articleId !== null) {
                Qt.callLater(function() {
                    if (articleListModel.continuousFlow || root.articleId === null) return;
                    articleListModel.hydrateActiveContent();
                });
            }
        }
        function onModelReset() {
            if (continuousFlowLoader.item) {
                continuousFlowLoader.item.resetUserScrollTracking();
            }
            Qt.callLater(root.resyncActiveCardMetadata);
        }
        function onRowsInserted(parent, first, last) {
            if (first === 0 && root.articleId === null && continuousFlowLoader.item) {
                continuousFlowLoader.item.resetUserScrollTracking();
            }
            Qt.callLater(root.resyncActiveCardMetadata);
        }
        function onRowsRemoved() {
            if (continuousFlowLoader.item) {
                continuousFlowLoader.item.resetUserScrollTracking();
            }
            Qt.callLater(root.resyncActiveCardMetadata);
        }
    }

    ImageLightbox {
        id: imageLightbox
        imageUrlTransform: root.toProviderImageUrl
    }

    VideoLightbox {
        id: videoLightbox
    }

    QQC2.Menu {
        id: contextMenu
        property string linkUrl: ""
        property Item targetText: null
        property string selectedText: ""
        property string fallbackBaseUrl: ""
        readonly property bool isImageLink: linkUrl.startsWith("kiriflux-img:")
        readonly property bool isVideoLink: linkUrl.startsWith("kiriflux-video:")
        readonly property string resolvedContextUrl: {
            if (isImageLink) {
                let base = contextMenu.targetText ? contextMenu.targetText.baseUrl : contextMenu.fallbackBaseUrl;
                return readerBridge.resolveUrl(linkUrl, base || root.articleUrl);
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
            enabled: contextMenu.targetText ? (contextMenu.targetText.selectedText.length > 0) : (contextMenu.selectedText.length > 0)
            onTriggered: {
                if (contextMenu.targetText) {
                    contextMenu.targetText.copy();
                } else {
                    root.copyToClipboard(contextMenu.selectedText);
                }
            }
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

    Shortcut {
        sequence: "Space"
        enabled: (applicationWindow() ? applicationWindow().singleKeyShortcutsEnabled : true) && !root.lightboxOpen && root.visible
        onActivated: {
            if (articleListModel.continuousFlow && continuousFlowLoader.item) {
                continuousFlowLoader.item.scrollByPage(1);
            } else if (settings && settings.useReaderMode && readerModeLoader.item) {
                readerModeLoader.item.scrollByPage(1);
            } else if (settings && !settings.useReaderMode) {
                webArticleView.scrollByPage(1);
            }
        }
    }
    Shortcut {
        sequence: "Shift+Space"
        enabled: (applicationWindow() ? applicationWindow().singleKeyShortcutsEnabled : true) && !root.lightboxOpen && root.visible
        onActivated: {
            if (articleListModel.continuousFlow && continuousFlowLoader.item) {
                continuousFlowLoader.item.scrollByPage(-1);
            } else if (settings && settings.useReaderMode && readerModeLoader.item) {
                readerModeLoader.item.scrollByPage(-1);
            } else if (settings && !settings.useReaderMode) {
                webArticleView.scrollByPage(-1);
            }
        }
    }
    Shortcut {
        sequence: "M"
        enabled: (applicationWindow() ? applicationWindow().singleKeyShortcutsEnabled : true) && root.visible && root.articleId !== null
        onActivated: markReadAction.trigger()
    }
    Shortcut {
        sequence: "S"
        enabled: (applicationWindow() ? applicationWindow().singleKeyShortcutsEnabled : true) && root.visible && root.articleId !== null
        onActivated: starAction.trigger()
    }
    Shortcut {
        sequence: "D"
        enabled: (applicationWindow() ? applicationWindow().singleKeyShortcutsEnabled : true) && root.visible && root.articleId !== null
        onActivated: fullContentAction.trigger()
    }
    Shortcut {
        sequence: "F"
        enabled: (applicationWindow() ? applicationWindow().singleKeyShortcutsEnabled : true) && root.visible && root.articleId !== null && root.articleUrl !== ""
        onActivated: openBrowserAction.trigger()
    }

    Kirigami.Theme.colorSet: Kirigami.Theme.Window
    Kirigami.Theme.inherit: true

    actions: [
        Kirigami.Action {
            id: markReadAction
            text: root.isUnread ? i18n("Mark Read") : i18n("Mark Unread")
            icon.name: root.isUnread ? "mail-mark-read" : "mail-mark-unread"
            enabled: root.articleId !== null
            onTriggered: {
                if (root.articleId !== null) {
                    articleListModel.markAsReadById(root.articleId, root.isUnread);
                }
            }
            displayHint: (settings && settings.showToolbarLabels) ? Kirigami.DisplayHint.NoPreference : Kirigami.DisplayHint.IconOnly
        },
        Kirigami.Action {
            id: starAction
            text: root.isStarred ? i18n("Unstar") : i18n("Star")
            icon.name: root.isStarred ? "rating" : "favorite"
            checkable: true
            checked: root.isStarred
            enabled: root.articleId !== null
            onTriggered: {
                if (root.articleId !== null) {
                    articleListModel.toggleStarredById(root.articleId);
                }
            }
            displayHint: (settings && settings.showToolbarLabels) ? Kirigami.DisplayHint.NoPreference : Kirigami.DisplayHint.IconOnly
        },
        Kirigami.Action {
            id: fullContentAction
            text: i18n("Full Content")
            icon.name: "download"
            enabled: root.articleId !== null
            onTriggered: {
                if (root.articleId !== null && syncEngine) {
                    syncEngine.fetchFullContent(root.articleId);
                }
            }
            displayHint: (settings && settings.showToolbarLabels) ? Kirigami.DisplayHint.NoPreference : Kirigami.DisplayHint.IconOnly
        },
        Kirigami.Action {
            id: openBrowserAction
            text: i18n("Open Browser")
            icon.name: "globe"
            enabled: root.articleId !== null && root.articleUrl !== ""
            onTriggered: {
                if (root.articleUrl) {
                    Qt.openUrlExternally(root.articleUrl);
                }
            }
            displayHint: (settings && settings.showToolbarLabels) ? Kirigami.DisplayHint.NoPreference : Kirigami.DisplayHint.IconOnly
        },
        Kirigami.Action {
            text: i18n("Always Fetch Full Content for This Feed")
            icon.name: "download"
            checkable: true
            enabled: root.articleFeedId !== null && root.articleFeedId > 0
            checked: (articleListModel.autoFullContentRevision >= 0) && root.articleFeedId !== null && root.articleFeedId > 0 && articleListModel.isAutoFullContentFeed(root.articleFeedId)
            onTriggered: {
                if (root.articleFeedId !== null && root.articleFeedId > 0) {
                    articleListModel.toggleAutoFullContentFeed(root.articleFeedId);
                }
            }
            displayHint: Kirigami.DisplayHint.AlwaysHide
        }
    ]

    Kirigami.PlaceholderMessage {
        anchors.centerIn: parent
        width: parent.width - Kirigami.Units.largeSpacing * 4
        visible: articleListModel.continuousFlow ? (articleListModel.count === 0) : (root.articleId === null)
        icon.name: "news-subscribe"
        text: articleListModel.continuousFlow ? i18n("No articles") : i18n("Select an article to read")
    }

    Loader {
        id: continuousFlowLoader
        anchors.fill: parent
        active: articleListModel.continuousFlow
        visible: articleListModel.continuousFlow && articleListModel.count > 0
        sourceComponent: Component {
            ContinuousFlowView {
                activeArticleId: root.articleId
                maxFlowCardWidth: root.maxFlowCardWidth
                maxMediaWidth: root.maxMediaWidth
                themedTextColor: root.themedTextColor
                themedBgColor: root.themedBgColor
                flowCanvasColor: root.flowCanvasColor
                flowCardColor: root.flowCardColor
                flowHeaderBandColor: root.flowHeaderBandColor
                flowCardBorderColor: root.flowCardBorderColor
                parseDocFunc: root.parseReaderDoc
                onActiveIndexChanged: (idx) => {
                    root.setActiveArticle(idx);
                    root.activeIndexChanged(idx);
                }
                onCardSelected: (idx) => {
                    root.setActiveArticle(idx);
                    root.activeIndexChanged(idx);
                }
                onLinkActivated: (link, baseUrl, gallery) => root.handleReaderLink(link, baseUrl, gallery)
                onLinkHoverChanged: (url, baseUrl) => { root.hoveredLinkUrl = root.resolveDisplayHoverUrl(url, baseUrl); }
                onImageClicked: (src, gallery) => {
                    root.hoveredLinkUrl = "";
                    root.openImageGallery(gallery, src);
                }
                onVideoClicked: (videoInfo) => root.openVideoBlock(videoInfo)
                onCopyRequested: (text) => root.copyToClipboard(text)
                onContextMenuRequested: (targetText, selectedText, linkUrl, baseUrl, sourceItem, x, y) => {
                    root.openContextMenu(targetText, selectedText, linkUrl, baseUrl, sourceItem, x, y);
                }
            }
        }
    }

    Loader {
        id: readerModeLoader
        anchors.fill: parent
        active: !articleListModel.continuousFlow && (settings ? settings.useReaderMode : false)
        visible: !articleListModel.continuousFlow && root.articleId !== null
        sourceComponent: Component {
            NativeReaderView {
                articleId: root.articleId
                articleTitle: root.articleTitle
                articleMetadata: root.formatMetadata(root.feedTitle, root.author, root.publishedAt)
                articleContent: root.articleContent
                articleUrl: root.articleUrl
                maxReaderWidth: root.maxReaderWidth
                maxMediaWidth: root.maxMediaWidth
                themedTextColor: root.themedTextColor
                themedBgColor: root.themedBgColor
                themedHighlightColor: root.themedHighlightColor
                isDarkTheme: root.isDarkTheme
                parseDocFunc: root.parseReaderDoc
                onLinkActivated: (link, baseUrl, gallery) => root.handleReaderLink(link, baseUrl, gallery)
                onLinkHoverChanged: (url, baseUrl) => { root.hoveredLinkUrl = root.resolveDisplayHoverUrl(url, baseUrl); }
                onImageClicked: (src, gallery) => {
                    root.hoveredLinkUrl = "";
                    root.openImageGallery(gallery, src);
                }
                onVideoClicked: (videoInfo) => root.openVideoBlock(videoInfo)
                onCopyRequested: (text) => root.copyToClipboard(text)
                onContextMenuRequested: (targetText, selectedText, linkUrl, baseUrl, sourceItem, x, y) => {
                    root.openContextMenu(targetText, selectedText, linkUrl, baseUrl, sourceItem, x, y);
                }
            }
        }
    }

    WebArticleView {
        id: webArticleView
        anchors.fill: parent
        appSettings: root.appSettings
        active: !articleListModel.continuousFlow && root.articleId !== null && (root.appSettings ? !root.appSettings.useReaderMode : false)
        visible: !articleListModel.continuousFlow && root.articleId !== null
        articleTitle: root.articleTitle
        articleContent: root.articleContent
        feedTitle: root.feedTitle
        author: root.author
        publishedAt: root.publishedAt
        articleMetadata: root.formatMetadata(root.feedTitle, root.author, root.publishedAt)
        articleUrl: root.articleUrl
        themedTextColor: root.themedTextColor
        themedBgColor: root.themedBgColor
        themedAlternateBgColor: root.themedAlternateBgColor
        themedHighlightColor: root.themedHighlightColor
        themedFocusColor: root.themedFocusColor
        onLinkHovered: (url) => { root.hoveredLinkUrl = url; }
    }

    Rectangle {
        id: linkHoverPill
        z: 20
        enabled: false
        visible: root.hoveredLinkUrl !== "" && !root.lightboxOpen
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        anchors.margins: Kirigami.Units.largeSpacing
        width: Math.min(root.width - Kirigami.Units.largeSpacing * 4, Math.min(560, linkHoverLabel.implicitWidth + Kirigami.Units.largeSpacing * 2))
        height: linkHoverLabel.implicitHeight + Kirigami.Units.smallSpacing * 2
        radius: 5
        color: root.isDarkTheme ? Qt.rgba(0.11, 0.12, 0.13, 0.94) : Qt.rgba(0.98, 0.98, 0.99, 0.96)
        border.width: 1
        border.color: root.flowCardBorderColor

        QQC2.Label {
            id: linkHoverLabel
            anchors.fill: parent
            anchors.leftMargin: Kirigami.Units.largeSpacing
            anchors.rightMargin: Kirigami.Units.largeSpacing
            verticalAlignment: Text.AlignVCenter
            text: root.hoveredLinkUrl
            elide: Text.ElideMiddle
            font: settings ? settings.articleViewInfoFont : undefined
            color: root.themedTextColor
        }
    }
}
