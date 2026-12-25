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
    property var articleFeedId: null
    property string hoveredLinkUrl: ""

    readonly property int maxReaderWidth: 760
    readonly property int maxMediaWidth: 720
    readonly property int maxFlowCardWidth: 780
    readonly property bool lightboxOpen: imageLightbox.opened || videoLightbox.opened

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
            : root.computeMaxImgWidth(root.width);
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

    function computeMaxImgWidth(containerWidth, isCard) {
        let w = (containerWidth > 0) ? containerWidth : root.width;
        let contentWidth;
        if (isCard) {
            let cardWidth = Math.min(root.maxFlowCardWidth, Math.max(0, w - Kirigami.Units.largeSpacing * 4));
            contentWidth = cardWidth - 2 - Kirigami.Units.largeSpacing * 4;
        } else {
            contentWidth = Math.min(root.maxReaderWidth, Math.max(0, w - Kirigami.Units.largeSpacing * 4));
        }
        let raw = Math.min(Math.floor(contentWidth), root.maxMediaWidth);
        let bucket = Math.floor(raw / 64) * 64;
        return Math.max(80, bucket > 0 ? bucket : raw);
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
        root.hoveredLinkUrl = "";
        root.articleId = article.id;
        root.articleFeedId = (article.feedId !== undefined) ? article.feedId : null;
        root.articleTitle = article.title || "";
        if (article.content !== undefined) {
            root.articleContent = article.content || "";
        }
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
        let article = articleListModel.continuousFlow
            ? articleListModel.getMetadata(index)
            : articleListModel.get(index);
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
        root.hoveredLinkUrl = "";
        root.articleId = null;
        root.articleFeedId = null;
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

    function updateActiveView() {
        if (articleListModel.continuousFlow) {
            return;
        }
        if (settings && settings.useReaderMode && readerModeLoader.item) {
            readerModeLoader.item.updateContent();
        } else if (settings && !settings.useReaderMode) {
            webArticleView.updateContent();
        }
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
        id: flowActiveSyncTimer
        interval: 100
        repeat: false
        onTriggered: root.syncActiveCardFromFlow()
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
            if (articleListModel.searchQuery.trim() !== "") return;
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
        function onRowsInserted(parent, first, last) {
            if (first === 0 && root.articleId === null) {
                root.userScrolled = false;
                root.scrolledDown = false;
                root.lastSyncedFlowIndex = -1;
                flowScrollTimer.stop();
            }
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

    component ReaderArticleBlock : RowLayout {
        id: articleBlock
        property var articleId: null
        property string title: ""
        property string metadata: ""
        property string html: ""
        property string articleUrl: ""
        property int maxImgWidth: root.maxMediaWidth
        readonly property var readerDoc: root.parseReaderDoc(articleBlock.articleId, articleBlock.html, articleBlock.articleUrl, articleBlock.maxImgWidth)

        Layout.fillWidth: true
        spacing: 0

        Item { Layout.fillWidth: true; Layout.minimumWidth: Kirigami.Units.largeSpacing * 2 }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.maximumWidth: root.maxReaderWidth
            spacing: Kirigami.Units.largeSpacing

            ReaderText {
                id: blockTitleText
                text: articleBlock.title
                font: settings.articleViewTitleFont
                themedTextColor: root.themedTextColor
                onLinkHoverChanged: (url) => {
                    root.hoveredLinkUrl = root.resolveDisplayHoverUrl(url, blockTitleText.baseUrl);
                }
                onContextMenuRequested: (selectedText, linkUrl, x, y) => {
                    root.openContextMenu(blockTitleText, selectedText, linkUrl, articleBlock.articleUrl, blockTitleText, x, y);
                }
            }

            ReaderText {
                id: blockMetaText
                text: articleBlock.metadata
                font: settings.articleViewInfoFont
                opacity: 0.7
                themedTextColor: root.themedTextColor
                onLinkHoverChanged: (url) => {
                    root.hoveredLinkUrl = root.resolveDisplayHoverUrl(url, blockMetaText.baseUrl);
                }
                onContextMenuRequested: (selectedText, linkUrl, x, y) => {
                    root.openContextMenu(blockMetaText, selectedText, linkUrl, articleBlock.articleUrl, blockMetaText, x, y);
                }
            }

            Kirigami.Separator { Layout.fillWidth: true }

            ReaderBlockList {
                id: blockBodyList
                Layout.fillWidth: true
                blocks: (articleBlock.readerDoc && articleBlock.readerDoc.blocks) ? articleBlock.readerDoc.blocks : []
                articleUrl: articleBlock.articleUrl
                textFont: settings.articleViewTextFont
                themedTextColor: root.themedTextColor
                themedBgColor: root.themedBgColor
                themedHighlightColor: root.themedHighlightColor
                isDarkTheme: root.isDarkTheme
                maxMediaWidth: articleBlock.maxImgWidth
                onLinkActivated: (link) => {
                    root.handleReaderLink(link, articleBlock.articleUrl, articleBlock.readerDoc.gallery);
                }
                onLinkHoverChanged: (url) => {
                    root.hoveredLinkUrl = root.resolveDisplayHoverUrl(url, articleBlock.articleUrl);
                }
                onImageClicked: (src) => {
                    root.hoveredLinkUrl = "";
                    root.openImageGallery(articleBlock.readerDoc.gallery, src);
                }
                onVideoClicked: (videoInfo) => {
                    root.openVideoBlock(videoInfo);
                }
                onCopyRequested: (text) => {
                    root.copyToClipboard(text);
                }
                onContextMenuRequested: (targetText, selectedText, linkUrl, x, y) => {
                    root.openContextMenu(targetText, selectedText, linkUrl, articleBlock.articleUrl, blockBodyList, x, y);
                }
            }
        }

        Item { Layout.fillWidth: true; Layout.minimumWidth: Kirigami.Units.largeSpacing * 2 }
    }

    Shortcut {
        sequence: "Space"
        enabled: (applicationWindow() ? applicationWindow().singleKeyShortcutsEnabled : true) && !root.lightboxOpen && root.visible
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
                    articleListModel.markAsReadById(root.articleId, root.isUnread)
                    root.isUnread = !root.isUnread
                }
            }
            displayHint: (settings && settings.showToolbarLabels) ? Kirigami.DisplayHint.NoPreference : Kirigami.DisplayHint.IconOnly
        },
        Kirigami.Action {
            id: starAction
            text: i18n("Star")
            icon.name: "favorite"
            enabled: root.articleId !== null
            onTriggered: {
                if (root.articleId !== null) {
                    articleListModel.toggleStarredById(root.articleId)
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
                    syncEngine.fetchFullContent(root.articleId)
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
                    Qt.openUrlExternally(root.articleUrl)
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
                    articleListModel.toggleAutoFullContentFeed(root.articleFeedId)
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
                property int debouncedMaxImgWidth: root.computeMaxImgWidth(flowListView.width > 0 ? flowListView.width : root.width, true)

                Component.onCompleted: {
                    for (let i = 0; i < flowScroll.resources.length; ++i) {
                        let r = flowScroll.resources[i];
                        if (r && typeof r.wheel === "function") {
                            r.wheel.connect(function() { root.markUserScrolled(); });
                        }
                    }
                }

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
                            flowScroll.debouncedMaxImgWidth = root.computeMaxImgWidth(flowListView.width > 0 ? flowListView.width : root.width, true);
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
                        } else if (!flicking && root.userScrolled && !root.programmaticScroll) {
                            flowActiveSyncTimer.stop();
                            root.syncActiveCardFromFlow();
                        }
                    }
                    onFlickingChanged: {
                        if (flicking) {
                            root.markUserScrolled();
                        } else if (!dragging && root.userScrolled && !root.programmaticScroll) {
                            flowActiveSyncTimer.stop();
                            root.syncActiveCardFromFlow();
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
                                if (delta > 0.1) {
                                    root.scrolledDown = true;
                                } else if (delta < -0.1) {
                                    root.scrolledDown = false;
                                    flowScrollTimer.stop();
                                }
                                if (!flowActiveSyncTimer.running) {
                                    flowActiveSyncTimer.start();
                                }
                                if (root.scrolledDown) {
                                    flowScrollTimer.restart();
                                }
                            }
                        }
                    }

                    Keys.onPressed: (event) => {
                        if (event.key === Qt.Key_Down || event.key === Qt.Key_Up
                            || event.key === Qt.Key_PageDown || event.key === Qt.Key_PageUp
                            || event.key === Qt.Key_Home || event.key === Qt.Key_End) {
                            root.markUserScrolled();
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

                    delegate: FlowArticleCard {
                        id: flowCard
                        width: ListView.view ? ListView.view.width : 0
                        articleId: model.id
                        articleIndex: index
                        title: model.title || ""
                        readerDoc: root.parseReaderDoc(model.id, model.content || "", model.url || "", flowScroll.debouncedMaxImgWidth)
                        articleUrl: model.url || ""
                        feedTitle: model.feedTitle || ""
                        feedId: model.feedId
                        feedHasIcon: Boolean(model.feedHasIcon)
                        feedIconId: model.feedIconId
                        author: model.author || ""
                        publishedAt: model.publishedAt
                        status: model.status || ""
                        isStarred: Boolean(model.starred)
                        isActive: root.articleId !== null && model.id === root.articleId
                        isLastItem: index === articleListModel.count - 1
                        maxFlowCardWidth: root.maxFlowCardWidth
                        maxMediaWidth: root.maxMediaWidth
                        titleFont: settings.articleViewTitleFont
                        infoFont: settings.articleViewInfoFont
                        textFont: settings.articleViewTextFont
                        themedTextColor: root.themedTextColor
                        themedBgColor: root.themedBgColor
                        cardColor: root.flowCardColor
                        headerBandColor: root.flowHeaderBandColor
                        cardBorderColor: root.flowCardBorderColor

                        onCardClicked: {
                            root.setActiveArticle(index);
                            root.activeIndexChanged(index);
                        }
                        onStarToggled: articleListModel.toggleStarredById(model.id)
                        onReadToggled: articleListModel.markAsReadById(model.id, model.status === "unread")
                        onOpenRequested: Qt.openUrlExternally(model.url)
                        onLinkActivated: (link) => root.handleReaderLink(link, model.url || "", flowCard.readerDoc.gallery)
                        onLinkHoverChanged: (url) => {
                            root.hoveredLinkUrl = root.resolveDisplayHoverUrl(url, model.url || "");
                        }
                        onImageClicked: (src) => {
                            root.hoveredLinkUrl = "";
                            root.openImageGallery(flowCard.readerDoc.gallery, src);
                        }
                        onVideoClicked: (videoInfo) => root.openVideoBlock(videoInfo)
                        onCopyRequested: (text) => root.copyToClipboard(text)
                        onContextMenuRequested: (targetText, selectedText, linkUrl, x, y) => {
                            root.openContextMenu(targetText, selectedText, linkUrl, model.url || "", flowCard, x, y);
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

                property int debouncedMaxImgWidth: root.computeMaxImgWidth(readerScroll.availableWidth > 0 ? readerScroll.availableWidth : readerScroll.width, false)

                Timer {
                    id: readerImgWidthDebounceTimer
                    interval: 150
                    repeat: false
                    onTriggered: {
                        readerScroll.debouncedMaxImgWidth = root.computeMaxImgWidth(readerScroll.availableWidth > 0 ? readerScroll.availableWidth : readerScroll.width, false);
                    }
                }

                onWidthChanged: readerImgWidthDebounceTimer.restart()
                onAvailableWidthChanged: readerImgWidthDebounceTimer.restart()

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
                        articleId: root.articleId
                        title: root.articleTitle
                        metadata: root.formatMetadata(root.feedTitle, root.author, root.publishedAt)
                        html: root.articleContent
                        articleUrl: root.articleUrl
                        maxImgWidth: readerScroll.debouncedMaxImgWidth
                    }

                    Item { Layout.fillWidth: true; Layout.preferredHeight: Kirigami.Units.largeSpacing * 4 }
                }

                Component.onCompleted: updateContent()
            }
        }
    }

    // ── Chromium WebEngine Mode (Heavy, Complex layout support) ──────────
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
        onLinkHovered: (url) => {
            root.hoveredLinkUrl = url;
        }
    }

    // ── Bottom-Left Link Hover URL Pill (click-through) ────────────────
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
