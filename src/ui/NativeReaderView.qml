// SPDX-License-Identifier: GPL-3.0-or-later
import org.kde.kiriflux
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

QQC2.ScrollView {
    id: readerScroll
    rightPadding: 0
    QQC2.ScrollBar.horizontal.policy: QQC2.ScrollBar.AlwaysOff
    QQC2.ScrollBar.vertical: KirifluxScrollBar {
        id: readerScrollBar
        parent: readerScroll
        x: readerScroll.mirrored ? 0 : readerScroll.width - width
        y: readerScroll.topPadding
        height: readerScroll.availableHeight
    }
    contentWidth: availableWidth

    WheelHandler {
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        blocking: false
        onWheel: (event) => {
            event.accepted = false;
            readerScrollBar.reveal();
        }
    }

    property var articleId: null
    property string articleTitle: ""
    property string articleMetadata: ""
    property string articleContent: ""
    property string articleUrl: ""
    property int maxReaderWidth: 760
    property int maxMediaWidth: 720
    property color themedTextColor: Kirigami.Theme.textColor
    property color themedBgColor: Kirigami.Theme.backgroundColor
    property color themedHighlightColor: Kirigami.Theme.highlightColor
    property bool isDarkTheme: (themedBgColor.r + themedBgColor.g + themedBgColor.b) < 1.5
    property var parseDocFunc: null

    signal linkActivated(string link, string baseUrl, var gallery)
    signal linkHoverChanged(string url, string baseUrl)
    signal imageClicked(string src, var gallery)
    signal videoClicked(var videoInfo)
    signal copyRequested(string text)
    signal contextMenuRequested(Item targetText, string selectedText, string linkUrl, string baseUrl, Item sourceItem, real x, real y)

    function computeMaxImgWidth(containerWidth) {
        let w = (containerWidth > 0) ? containerWidth : width;
        let contentWidth = Math.min(maxReaderWidth, Math.max(0, w - Kirigami.Units.largeSpacing * 4));
        let raw = Math.min(Math.floor(contentWidth), maxMediaWidth);
        let bucket = Math.floor(raw / 64) * 64;
        return Math.max(80, bucket > 0 ? bucket : raw);
    }

    function resetScroll() {
        if (readerScroll.contentItem) {
            readerScroll.contentItem.contentY = 0;
        }
    }

    function scrollByPage(direction) {
        let flick = readerScroll.contentItem;
        if (!flick) return;
        let dir = (direction === undefined || direction === null) ? 1 : direction;
        if (dir > 0) {
            let maxScroll = Math.max(0, flick.contentHeight - flick.height);
            flick.contentY = Math.min(flick.contentY + flick.height * dir, maxScroll);
        } else if (dir < 0) {
            flick.contentY = Math.max(flick.contentY + flick.height * dir, 0);
        }
    }

    property var findMatches: []
    property int findMatchIndex: -1

    function collectSearchableItems() {
        return [blockTitleText, blockMetaText].concat(blockBodyList.searchableTextItems());
    }

    function clearFind() {
        let items = collectSearchableItems();
        for (let i = 0; i < items.length; ++i) {
            items[i].deselect();
        }
        findMatches = [];
        findMatchIndex = -1;
    }

    function selectMatch(idx) {
        let items = collectSearchableItems();
        for (let i = 0; i < items.length; ++i) {
            items[i].deselect();
        }
        if (idx < 0 || idx >= findMatches.length) return;
        let m = findMatches[idx];
        m.item.select(m.start, m.end);
        let flick = readerScroll.contentItem;
        if (!flick) return;
        let rect = m.item.positionToRectangle(m.start);
        let pos = m.item.mapToItem(readerContentCol, 0, rect.y);
        let maxScroll = Math.max(0, flick.contentHeight - flick.height);
        let targetY = pos.y - flick.height * 0.35;
        flick.contentY = Math.max(0, Math.min(maxScroll, targetY));
    }

    function runFind(query, caseSensitive) {
        clearFind();
        if (!query || query.length === 0) {
            return { current: 0, total: 0 };
        }
        let needle = caseSensitive ? query : query.toLowerCase();
        let items = collectSearchableItems();
        let matches = [];
        for (let i = 0; i < items.length; ++i) {
            let item = items[i];
            if (!item || item.length <= 0) continue;
            let rawText = item.getText(0, item.length);
            let haystack = caseSensitive ? rawText : rawText.toLowerCase();
            let pos = 0;
            while (pos <= haystack.length - needle.length) {
                let found = haystack.indexOf(needle, pos);
                if (found < 0) break;
                matches.push({ item: item, start: found, end: found + needle.length });
                pos = found + Math.max(1, needle.length);
            }
        }
        findMatches = matches;
        if (matches.length > 0) {
            findMatchIndex = 0;
            selectMatch(0);
            return { current: 1, total: matches.length };
        }
        findMatchIndex = -1;
        return { current: 0, total: 0 };
    }

    function stepFind(delta) {
        if (findMatches.length === 0) {
            return { current: 0, total: 0 };
        }
        let next = (findMatchIndex + delta + findMatches.length) % findMatches.length;
        findMatchIndex = next;
        selectMatch(next);
        return { current: next + 1, total: findMatches.length };
    }

    property int debouncedMaxImgWidth: computeMaxImgWidth(availableWidth > 0 ? availableWidth : width)
    readonly property var readerDoc: parseDocFunc
        ? parseDocFunc(articleId, articleContent, articleUrl, debouncedMaxImgWidth)
        : ({ blocks: [], gallery: [] })

    Timer {
        id: readerImgWidthDebounceTimer
        interval: 150
        repeat: false
        onTriggered: {
            readerScroll.debouncedMaxImgWidth = readerScroll.computeMaxImgWidth(
                readerScroll.availableWidth > 0 ? readerScroll.availableWidth : readerScroll.width);
        }
    }

    onWidthChanged: readerImgWidthDebounceTimer.restart()
    onAvailableWidthChanged: readerImgWidthDebounceTimer.restart()

    ColumnLayout {
        id: readerContentCol
        width: readerScroll.availableWidth
        spacing: Kirigami.Units.largeSpacing

        Item { Layout.fillWidth: true; Layout.preferredHeight: Kirigami.Units.largeSpacing }

        RowLayout {
            Layout.fillWidth: true
            spacing: 0

            Item { Layout.fillWidth: true; Layout.minimumWidth: Kirigami.Units.largeSpacing * 2 }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.maximumWidth: readerScroll.maxReaderWidth
                spacing: Kirigami.Units.largeSpacing

                ReaderText {
                    id: blockTitleText
                    text: readerScroll.articleTitle
                    font: App.settings.articleViewTitleFont
                    themedTextColor: readerScroll.themedTextColor
                    onLinkHoverChanged: (url) => readerScroll.linkHoverChanged(url, blockTitleText.baseUrl)
                    onContextMenuRequested: (selectedText, linkUrl, x, y) => {
                        readerScroll.contextMenuRequested(blockTitleText, selectedText, linkUrl, readerScroll.articleUrl, blockTitleText, x, y);
                    }
                }

                ReaderText {
                    id: blockMetaText
                    text: readerScroll.articleMetadata
                    font: App.settings.articleViewInfoFont
                    opacity: 0.7
                    themedTextColor: readerScroll.themedTextColor
                    onLinkHoverChanged: (url) => readerScroll.linkHoverChanged(url, blockMetaText.baseUrl)
                    onContextMenuRequested: (selectedText, linkUrl, x, y) => {
                        readerScroll.contextMenuRequested(blockMetaText, selectedText, linkUrl, readerScroll.articleUrl, blockMetaText, x, y);
                    }
                }

                Kirigami.Separator { Layout.fillWidth: true }

                ReaderBlockList {
                    id: blockBodyList
                    Layout.fillWidth: true
                    blocks: (readerScroll.readerDoc && readerScroll.readerDoc.blocks) ? readerScroll.readerDoc.blocks : []
                    articleUrl: readerScroll.articleUrl
                    textFont: App.settings.articleViewTextFont
                    themedTextColor: readerScroll.themedTextColor
                    themedBgColor: readerScroll.themedBgColor
                    themedHighlightColor: readerScroll.themedHighlightColor
                    isDarkTheme: readerScroll.isDarkTheme
                    maxMediaWidth: readerScroll.debouncedMaxImgWidth
                    onLinkActivated: (link) => readerScroll.linkActivated(link, readerScroll.articleUrl, readerScroll.readerDoc.gallery)
                    onLinkHoverChanged: (url) => readerScroll.linkHoverChanged(url, readerScroll.articleUrl)
                    onImageClicked: (src) => readerScroll.imageClicked(src, readerScroll.readerDoc.gallery)
                    onVideoClicked: (videoInfo) => readerScroll.videoClicked(videoInfo)
                    onCopyRequested: (text) => readerScroll.copyRequested(text)
                    onContextMenuRequested: (targetText, selectedText, linkUrl, x, y) => {
                        readerScroll.contextMenuRequested(targetText, selectedText, linkUrl, readerScroll.articleUrl, blockBodyList, x, y);
                    }
                }
            }

            Item { Layout.fillWidth: true; Layout.minimumWidth: Kirigami.Units.largeSpacing * 2 }
        }

        Item { Layout.fillWidth: true; Layout.preferredHeight: Kirigami.Units.largeSpacing * 4 }
    }

    Component.onCompleted: resetScroll()
}
