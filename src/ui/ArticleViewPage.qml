// SPDX-License-Identifier: GPL-3.0-or-later
import org.kde.kiriflux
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
    readonly property string articleTitle: App.articleListModel.hasActiveArticle ? App.articleListModel.activeTitle : ""
    readonly property string articleContent: App.articleListModel.hasActiveArticle ? App.articleListModel.activeContent : ""
    readonly property string feedTitle: App.articleListModel.hasActiveArticle ? App.articleListModel.activeFeedTitle : ""
    readonly property string author: App.articleListModel.hasActiveArticle ? App.articleListModel.activeAuthor : ""
    readonly property var publishedAt: App.articleListModel.hasActiveArticle ? App.articleListModel.activePublishedAt : null
    readonly property bool isUnread: App.articleListModel.hasActiveArticle ? App.articleListModel.activeIsUnread : false
    readonly property bool isStarred: App.articleListModel.hasActiveArticle ? App.articleListModel.activeIsStarred : false
    readonly property string articleUrl: App.articleListModel.hasActiveArticle ? App.articleListModel.activeUrl : ""
    readonly property var articleId: App.articleListModel.hasActiveArticle ? App.articleListModel.activeArticleId : null
    readonly property var articleFeedId: App.articleListModel.hasActiveArticle ? App.articleListModel.activeFeedId : null
    property string hoveredLinkUrl: ""
    property bool savingToIntegration: false
    property bool findBarOpen: false
    property string findQuery: ""
    property bool findCaseSensitive: false
    property int findCurrent: 0
    property int findTotal: 0

    function openFindBar() {
        if (App.articleListModel.continuousFlow || root.articleId === null) return;
        root.findBarOpen = true;
        Qt.callLater(function() {
            findInput.forceActiveFocus();
            findInput.selectAll();
        });
    }

    function closeFindBar() {
        root.findBarOpen = false;
        root.findQuery = "";
        root.findCurrent = 0;
        root.findTotal = 0;
        findInput.text = "";
        if (readerModeLoader.item) {
            readerModeLoader.item.clearFind();
        }
        webArticleView.clearFind();
        root.forceActiveFocus();
    }

    function updateFind() {
        if (App.articleListModel.continuousFlow || root.articleId === null) {
            root.findCurrent = 0;
            root.findTotal = 0;
            return;
        }
        if (App.settings && App.settings.useReaderMode && readerModeLoader.item) {
            let res = readerModeLoader.item.runFind(root.findQuery, root.findCaseSensitive);
            root.findCurrent = res.current;
            root.findTotal = res.total;
        } else if (App.settings && !App.settings.useReaderMode) {
            webArticleView.runFind(root.findQuery, root.findCaseSensitive, false);
        }
    }

    function stepFind(delta) {
        if (root.findQuery === "") return;
        if (App.settings && App.settings.useReaderMode && readerModeLoader.item) {
            let res = readerModeLoader.item.stepFind(delta);
            root.findCurrent = res.current;
            root.findTotal = res.total;
        } else if (App.settings && !App.settings.useReaderMode) {
            webArticleView.runFind(root.findQuery, root.findCaseSensitive, delta < 0);
        }
    }

    onArticleIdChanged: {
        root.savingToIntegration = false;
        if (root.findBarOpen) {
            root.closeFindBar();
        }
    }

    Connections {
        target: App.syncEngine
        function onArticleSavedToIntegration(entryId, success, message) {
            if (entryId === root.articleId) {
                root.savingToIntegration = false;
            }
        }
    }

    readonly property int maxReaderWidth: 760
    readonly property int maxMediaWidth: 720
    readonly property int maxFlowCardWidth: 780
    readonly property bool lightboxOpen: imageLightbox.opened || videoLightbox.opened

    // Avoid WebEngineView.settings shadowing the root context "settings" object
    readonly property var appSettings: App.settings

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
        return App.readerBridge.toProviderImageUrl(url, maxWidth !== undefined ? maxWidth : 0);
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
            return App.readerBridge.resolveUrl(s, baseUrl || "");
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
        return App.readerBridge.parseArticle(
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
            let clickedSrc = App.readerBridge.resolveUrl(s, effBaseUrl);
            root.openImageGallery(gallery || [], clickedSrc);
        } else if (s.startsWith("kiriflux-video:")) {
            let info = root.parseVideoLink(s);
            if (info) {
                root.openVideoBlock(info);
            }
        } else if (s) {
            let yt = App.readerBridge.extractYouTubeInfo(s);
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
        for (let i = 0; i < App.articleListModel.count; ++i) {
            if (App.articleListModel.idAt(i) === id) {
                return i;
            }
        }
        return -1;
    }

    function setActiveArticle(index) {
        if (index < 0 || index >= App.articleListModel.count) return;
        App.articleListModel.selectArticle(index, !App.articleListModel.continuousFlow);
    }

    function scrollToArticleIndex(index) {
        if (continuousFlowLoader.item) {
            continuousFlowLoader.item.scrollToArticleIndex(index);
        }
    }

    function clearArticle() {
        root.hoveredLinkUrl = "";
        App.articleListModel.clearActiveArticle();
    }

    function resyncActiveCardMetadata() {
        if (!App.articleListModel.continuousFlow) return;
        if (App.articleListModel.count === 0) {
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
            if (topIndex >= 0 && topIndex < App.articleListModel.count) {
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
        if (App.articleListModel.continuousFlow) return;
        if (App.settings && App.settings.useReaderMode && readerModeLoader.item) {
            readerModeLoader.item.resetScroll();
        } else if (App.settings && !App.settings.useReaderMode) {
            webArticleView.updateContent();
        }
    }

    Connections {
        target: App.articleListModel
        function onActiveArticleChanged() {
            root.hoveredLinkUrl = "";
            if (App.articleListModel.hasActiveArticle && !App.articleListModel.continuousFlow) {
                root.updateActiveView();
            }
        }
        function onActiveContentChanged() {
            if (App.articleListModel.hasActiveArticle && !App.articleListModel.continuousFlow) {
                root.updateActiveView();
            }
        }
        function onContinuousFlowChanged() {
            if (continuousFlowLoader.item) {
                continuousFlowLoader.item.resetScrollState();
            }
            if (App.articleListModel.continuousFlow) {
                if (root.findBarOpen) {
                    root.closeFindBar();
                }
                if (root.articleId !== null) {
                    let idx = root.findRowById(root.articleId);
                    if (idx >= 0) {
                        root.scrollToArticleIndex(idx);
                    } else if (App.articleListModel.count > 0) {
                        root.setActiveArticle(0);
                        root.scrollToArticleIndex(0);
                    }
                } else if (App.articleListModel.count > 0) {
                    root.setActiveArticle(0);
                    root.scrollToArticleIndex(0);
                }
            } else if (root.articleId !== null) {
                Qt.callLater(function() {
                    if (App.articleListModel.continuousFlow || root.articleId === null) return;
                    App.articleListModel.hydrateActiveContent();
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
                return App.readerBridge.resolveUrl(linkUrl, base || root.articleUrl);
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
            if (App.articleListModel.continuousFlow && continuousFlowLoader.item) {
                continuousFlowLoader.item.scrollByPage(1);
            } else if (App.settings && App.settings.useReaderMode && readerModeLoader.item) {
                readerModeLoader.item.scrollByPage(1);
            } else if (App.settings && !App.settings.useReaderMode) {
                webArticleView.scrollByPage(1);
            }
        }
    }
    Shortcut {
        sequence: "Shift+Space"
        enabled: (applicationWindow() ? applicationWindow().singleKeyShortcutsEnabled : true) && !root.lightboxOpen && root.visible
        onActivated: {
            if (App.articleListModel.continuousFlow && continuousFlowLoader.item) {
                continuousFlowLoader.item.scrollByPage(-1);
            } else if (App.settings && App.settings.useReaderMode && readerModeLoader.item) {
                readerModeLoader.item.scrollByPage(-1);
            } else if (App.settings && !App.settings.useReaderMode) {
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
        sequence: "E"
        enabled: (applicationWindow() ? applicationWindow().singleKeyShortcutsEnabled : true) && root.visible && root.articleId !== null && !root.savingToIntegration
        onActivated: saveIntegrationAction.trigger()
    }
    Shortcut {
        sequence: "F"
        enabled: (applicationWindow() ? applicationWindow().singleKeyShortcutsEnabled : true) && root.visible && root.articleId !== null && root.articleUrl !== ""
        onActivated: openBrowserAction.trigger()
    }
    Shortcut {
        sequence: "N"
        enabled: (applicationWindow() ? applicationWindow().singleKeyShortcutsEnabled : true) && root.findBarOpen && root.findQuery !== "" && !App.articleListModel.continuousFlow && root.visible
        onActivated: root.stepFind(1)
    }
    Shortcut {
        sequence: "Shift+N"
        enabled: (applicationWindow() ? applicationWindow().singleKeyShortcutsEnabled : true) && root.findBarOpen && root.findQuery !== "" && !App.articleListModel.continuousFlow && root.visible
        onActivated: root.stepFind(-1)
    }
    Shortcut {
        sequence: "Escape"
        enabled: root.findBarOpen && !root.lightboxOpen && root.visible
        onActivated: root.closeFindBar()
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
                    App.articleListModel.markAsReadById(root.articleId, root.isUnread);
                }
            }
            displayHint: (App.settings && App.settings.showToolbarLabels) ? Kirigami.DisplayHint.NoPreference : Kirigami.DisplayHint.IconOnly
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
                    App.articleListModel.toggleStarredById(root.articleId);
                }
            }
            displayHint: (App.settings && App.settings.showToolbarLabels) ? Kirigami.DisplayHint.NoPreference : Kirigami.DisplayHint.IconOnly
        },
        Kirigami.Action {
            id: fullContentAction
            text: i18n("Full Content")
            icon.name: "download"
            enabled: root.articleId !== null
            onTriggered: {
                if (root.articleId !== null && App.syncEngine) {
                    App.syncEngine.fetchFullContent(root.articleId);
                }
            }
            displayHint: (App.settings && App.settings.showToolbarLabels) ? Kirigami.DisplayHint.NoPreference : Kirigami.DisplayHint.IconOnly
        },
        Kirigami.Action {
            id: saveIntegrationAction
            text: i18n("Save to Integration")
            icon.name: "bookmark-new"
            enabled: root.articleId !== null && !root.savingToIntegration
            onTriggered: {
                if (root.articleId !== null && App.syncEngine) {
                    root.savingToIntegration = true;
                    App.syncEngine.saveToIntegration(root.articleId);
                }
            }
            displayHint: (App.settings && App.settings.showToolbarLabels) ? Kirigami.DisplayHint.NoPreference : Kirigami.DisplayHint.IconOnly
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
            displayHint: (App.settings && App.settings.showToolbarLabels) ? Kirigami.DisplayHint.NoPreference : Kirigami.DisplayHint.IconOnly
        },
        Kirigami.Action {
            text: i18n("Always Fetch Full Content for This Feed")
            icon.name: "download"
            checkable: true
            enabled: root.articleFeedId !== null && root.articleFeedId > 0
            checked: (App.articleListModel.autoFullContentRevision >= 0) && root.articleFeedId !== null && root.articleFeedId > 0 && App.articleListModel.isAutoFullContentFeed(root.articleFeedId)
            onTriggered: {
                if (root.articleFeedId !== null && root.articleFeedId > 0) {
                    App.articleListModel.toggleAutoFullContentFeed(root.articleFeedId);
                }
            }
            displayHint: Kirigami.DisplayHint.AlwaysHide
        }
    ]

    Kirigami.PlaceholderMessage {
        anchors.centerIn: parent
        width: parent.width - Kirigami.Units.largeSpacing * 4
        visible: App.articleListModel.continuousFlow ? (App.articleListModel.count === 0) : (root.articleId === null)
        icon.name: "news-subscribe"
        text: App.articleListModel.continuousFlow ? i18n("No articles") : i18n("Select an article to read")
    }

    Loader {
        id: continuousFlowLoader
        anchors.fill: parent
        active: App.articleListModel.continuousFlow
        visible: App.articleListModel.continuousFlow && App.articleListModel.count > 0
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
                    root.scrollToArticleIndex(idx);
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
        active: !App.articleListModel.continuousFlow && (App.settings ? App.settings.useReaderMode : false)
        visible: !App.articleListModel.continuousFlow && root.articleId !== null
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
        active: !App.articleListModel.continuousFlow && root.articleId !== null && (root.appSettings ? !root.appSettings.useReaderMode : false)
        visible: !App.articleListModel.continuousFlow && root.articleId !== null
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
        onFindResultChanged: (current, total) => {
            root.findCurrent = current;
            root.findTotal = total;
        }
    }

    Rectangle {
        id: findBar
        z: 30
        visible: root.findBarOpen && !App.articleListModel.continuousFlow && root.articleId !== null
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: Kirigami.Units.largeSpacing
        radius: 6
        implicitWidth: findBarRow.implicitWidth + Kirigami.Units.smallSpacing * 2
        implicitHeight: findBarRow.implicitHeight + Kirigami.Units.smallSpacing * 2
        color: root.isDarkTheme ? Qt.rgba(0.16, 0.17, 0.19, 0.96) : Qt.rgba(0.98, 0.98, 0.99, 0.97)
        border.width: 1
        border.color: root.flowCardBorderColor

        RowLayout {
            id: findBarRow
            anchors.centerIn: parent
            spacing: 4

            QQC2.TextField {
                id: findInput
                Layout.preferredWidth: 190
                placeholderText: i18n("Find in article…")
                onTextChanged: {
                    root.findQuery = text;
                    root.updateFind();
                }
                Keys.onReturnPressed: (event) => root.stepFind((event.modifiers & Qt.ShiftModifier) ? -1 : 1)
                Keys.onEnterPressed: (event) => root.stepFind((event.modifiers & Qt.ShiftModifier) ? -1 : 1)
                Keys.onEscapePressed: root.closeFindBar()
            }

            QQC2.Label {
                Layout.minimumWidth: 42
                horizontalAlignment: Text.AlignHCenter
                text: root.findQuery === "" ? "" : (root.findCurrent + " / " + root.findTotal)
                font: App.settings ? App.settings.articleViewInfoFont : undefined
                color: (root.findQuery !== "" && root.findTotal === 0)
                    ? Kirigami.Theme.negativeTextColor
                    : Kirigami.Theme.disabledTextColor
            }

            QQC2.ToolButton {
                text: "Aa"
                checkable: true
                checked: root.findCaseSensitive
                QQC2.ToolTip.visible: hovered
                QQC2.ToolTip.text: i18n("Match case")
                onToggled: {
                    root.findCaseSensitive = checked;
                    root.updateFind();
                }
            }

            QQC2.ToolButton {
                icon.name: "go-up"
                enabled: root.findTotal > 0
                QQC2.ToolTip.visible: hovered
                QQC2.ToolTip.text: i18n("Previous match (Shift+N)")
                onClicked: root.stepFind(-1)
            }

            QQC2.ToolButton {
                icon.name: "go-down"
                enabled: root.findTotal > 0
                QQC2.ToolTip.visible: hovered
                QQC2.ToolTip.text: i18n("Next match (N)")
                onClicked: root.stepFind(1)
            }

            QQC2.ToolButton {
                icon.name: "dialog-close"
                QQC2.ToolTip.visible: hovered
                QQC2.ToolTip.text: i18n("Close (Esc)")
                onClicked: root.closeFindBar()
            }
        }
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
            font: App.settings ? App.settings.articleViewInfoFont : undefined
            color: root.themedTextColor
        }
    }
}
