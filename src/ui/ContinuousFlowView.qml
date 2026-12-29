// SPDX-License-Identifier: GPL-3.0-or-later
import org.kde.kiriflux
import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami

Item {
    id: flowRoot

    property var activeArticleId: null
    property int maxFlowCardWidth: 780
    property int maxMediaWidth: 720
    property color themedTextColor: Kirigami.Theme.textColor
    property color themedBgColor: Kirigami.Theme.backgroundColor
    property color flowCanvasColor: themedBgColor
    property color flowCardColor: themedBgColor
    property color flowHeaderBandColor: themedBgColor
    property color flowCardBorderColor: Qt.rgba(themedTextColor.r, themedTextColor.g, themedTextColor.b, 0.12)
    property var parseDocFunc: null

    property int pendingScrollIndex: -1
    property var pendingScrollArticleId: null
    property bool repositionQueued: false
    property bool programmaticScroll: false
    property bool userScrolled: false
    property bool scrolledDown: false
    property real lastFlowContentY: 0
    property int lastSyncedFlowIndex: -1

    signal activeIndexChanged(int index)
    signal cardSelected(int index)
    signal linkActivated(string link, string baseUrl, var gallery)
    signal linkHoverChanged(string url, string baseUrl)
    signal imageClicked(string src, var gallery)
    signal videoClicked(var videoInfo)
    signal copyRequested(string text)
    signal contextMenuRequested(Item targetText, string selectedText, string linkUrl, string baseUrl, Item sourceItem, real x, real y)

    function computeMaxImgWidth(containerWidth) {
        let w = (containerWidth > 0) ? containerWidth : flowRoot.width;
        let cardWidth = Math.min(flowRoot.maxFlowCardWidth, Math.max(0, w - Kirigami.Units.largeSpacing * 4));
        let contentWidth = cardWidth - 2 - Kirigami.Units.largeSpacing * 4;
        let raw = Math.min(Math.floor(contentWidth), flowRoot.maxMediaWidth);
        let bucket = Math.floor(raw / 64) * 64;
        return Math.max(80, bucket > 0 ? bucket : raw);
    }

    function clearPendingScroll() {
        flowRoot.pendingScrollIndex = -1;
        flowRoot.pendingScrollArticleId = null;
        flowRoot.repositionQueued = false;
    }

    function resolvePendingScrollIndex() {
        if (flowRoot.pendingScrollArticleId !== null && flowRoot.pendingScrollArticleId !== undefined) {
            let resolved = App.articleListModel.indexOfId(flowRoot.pendingScrollArticleId);
            if (resolved >= 0) {
                flowRoot.pendingScrollIndex = resolved;
                return resolved;
            }
            flowRoot.clearPendingScroll();
            return -1;
        }
        return flowRoot.pendingScrollIndex;
    }

    function schedulePendingScrollReanchor() {
        if (!flowRoot.programmaticScroll || flowRoot.pendingScrollIndex < 0 || flowRoot.repositionQueued) return;
        flowRoot.repositionQueued = true;
        Qt.callLater(function() {
            flowRoot.tryApplyPendingScroll(true);
        });
    }

    function resetScrollState() {
        flowScrollTimer.stop();
        flowActiveSyncTimer.stop();
        programmaticScrollSettleTimer.stop();
        flowRoot.userScrolled = false;
        flowRoot.scrolledDown = false;
        flowRoot.programmaticScroll = false;
        flowRoot.clearPendingScroll();
        flowRoot.lastSyncedFlowIndex = -1;
        App.articleListModel.clearViewportSeen(ArticleListModel.FlowViewport);
    }

    function resetUserScrollTracking() {
        flowRoot.userScrolled = false;
        flowRoot.scrolledDown = false;
        flowRoot.lastSyncedFlowIndex = -1;
        flowScrollTimer.stop();
    }

    function sampleVisibleRange() {
        if (flowRoot.programmaticScroll || flowListView.count === 0 || flowListView.height <= 0) return;
        let topY = Math.max(flowListView.originY + 1, flowListView.contentY + 1);
        let bottomY = Math.min(flowListView.originY + flowListView.contentHeight - 1, flowListView.contentY + flowListView.height - 1);
        if (bottomY < topY) return;
        let first = flowListView.indexAt(flowListView.width / 2, topY);
        if (first < 0) first = flowListView.indexAt(flowListView.width / 2, topY + 24);
        if (first < 0 && topY <= flowListView.originY + 8) first = 0;
        let last = flowListView.indexAt(flowListView.width / 2, bottomY);
        if (last < 0) last = flowListView.indexAt(flowListView.width / 2, bottomY - 24);
        if (last < 0 && bottomY >= flowListView.originY + flowListView.contentHeight - 16) last = flowListView.count - 1;
        if (first >= 0 && last >= first) {
            App.articleListModel.markViewportSeen(ArticleListModel.FlowViewport, first, last);
        }
    }

    function scrollToArticleIndex(index) {
        if (index < 0) return;
        let id = App.articleListModel.idAt(index);
        flowRoot.pendingScrollArticleId = (id >= 0) ? id : null;
        flowRoot.pendingScrollIndex = index;
        flowRoot.repositionQueued = false;
        flowRoot.userScrolled = false;
        flowRoot.scrolledDown = false;
        flowRoot.lastSyncedFlowIndex = index;
        flowScrollTimer.stop();
        flowRoot.programmaticScroll = true;
        programmaticScrollSettleTimer.restart();
        Qt.callLater(function() {
            flowRoot.tryApplyPendingScroll(false);
        });
    }

    function tryApplyPendingScroll(isReanchor) {
        flowRoot.repositionQueued = false;
        if (isReanchor && !flowRoot.programmaticScroll) return;
        let targetIndex = flowRoot.resolvePendingScrollIndex();
        if (targetIndex < 0) return;
        if (flowListView.height <= 0 || flowListView.count <= targetIndex) return;

        if (flowRoot.pendingScrollArticleId === null) {
            let id = App.articleListModel.idAt(targetIndex);
            if (id >= 0) {
                flowRoot.pendingScrollArticleId = id;
            }
        }

        if (isReanchor) {
            let item = flowListView.itemAtIndex(targetIndex);
            let maxY = flowListView.originY + Math.max(0, flowListView.contentHeight - flowListView.height);
            if (item && (Math.abs(item.y - flowListView.contentY) <= 2
                         || (flowListView.contentY >= maxY - 2 && item.y >= flowListView.contentY - 2))) {
                flowRoot.lastFlowContentY = flowListView.contentY;
                flowRoot.lastSyncedFlowIndex = targetIndex;
                return;
            }
        }

        flowRoot.programmaticScroll = true;
        flowRoot.userScrolled = false;
        flowRoot.scrolledDown = false;
        flowRoot.lastSyncedFlowIndex = targetIndex;
        flowScrollTimer.stop();
        flowListView.cancelFlick();
        flowListView.positionViewAtIndex(targetIndex, ListView.Beginning);
        flowRoot.lastFlowContentY = flowListView.contentY;
        if (!isReanchor) {
            programmaticScrollSettleTimer.restart();
        }
    }

    function markUserScrolled() {
        const hadPending = flowRoot.pendingScrollIndex >= 0;
        programmaticScrollSettleTimer.stop();
        flowRoot.programmaticScroll = false;
        flowRoot.clearPendingScroll();
        flowRoot.userScrolled = true;
        if (!hadPending) {
            flowRoot.sampleVisibleRange();
        }
    }

    function sampleActiveIndex() {
        if (flowListView.count === 0) return -1;
        if (flowListView.contentY <= flowListView.originY + 8) return 0;
        let maxY = flowListView.originY + Math.max(0, flowListView.contentHeight - flowListView.height);
        if (maxY > flowListView.originY && flowListView.contentY >= maxY - 8) return flowListView.count - 1;
        let probeY = flowListView.contentY + Math.min(220, flowListView.height * 0.25);
        let idx = flowListView.indexAt(flowListView.width / 2, probeY);
        if (idx < 0) {
            idx = flowListView.indexAt(flowListView.width / 2, probeY + 48);
        }
        return idx;
    }

    function syncActiveCardFromFlow() {
        if (flowRoot.programmaticScroll || flowListView.count === 0) return;
        let idx = flowRoot.sampleActiveIndex();
        if (idx >= 0 && idx !== flowRoot.lastSyncedFlowIndex) {
            flowRoot.lastSyncedFlowIndex = idx;
            flowRoot.activeIndexChanged(idx);
        }
    }

    function scrollByPage(direction) {
        let dir = (direction === undefined || direction === null) ? 1 : direction;
        flowRoot.markUserScrolled();
        flowRoot.sampleVisibleRange();
        if (dir > 0) {
            flowRoot.scrolledDown = true;
        } else {
            flowRoot.scrolledDown = false;
            flowScrollTimer.stop();
        }
        let minY = flowListView.originY;
        let maxY = flowListView.originY + Math.max(0, flowListView.contentHeight - flowListView.height);
        flowListView.contentY = Math.min(maxY, Math.max(minY, flowListView.contentY + flowListView.height * 0.85 * dir));
        flowRoot.lastFlowContentY = flowListView.contentY;
        flowRoot.sampleVisibleRange();
        flowRoot.syncActiveCardFromFlow();
        if (dir > 0) {
            flowScrollTimer.restart();
        }
    }

    Timer {
        id: programmaticScrollSettleTimer
        interval: 250
        repeat: false
        onTriggered: {
            flowRoot.clearPendingScroll();
            flowRoot.programmaticScroll = false;
            flowRoot.lastFlowContentY = flowListView.contentY;
            flowRoot.sampleVisibleRange();
        }
    }

    Timer {
        id: flowActiveSyncTimer
        interval: 100
        repeat: false
        onTriggered: flowRoot.syncActiveCardFromFlow()
    }

    Timer {
        id: flowScrollTimer
        interval: 200
        repeat: false
        onTriggered: {
            if (!flowRoot.userScrolled || !flowRoot.scrolledDown || flowRoot.programmaticScroll) return;
            if (!App.settings || !App.settings.markAsReadOnScroll) return;
            if (App.articleListModel.searchQuery.trim() !== "") return;
            if (flowListView.count === 0) return;

            let idx = flowRoot.sampleActiveIndex();
            if (idx > 0) {
                App.articleListModel.markSeenReadUpTo(ArticleListModel.FlowViewport, idx);
            }
        }
    }

    Rectangle {
        anchors.fill: parent
        color: flowRoot.flowCanvasColor
    }

    QQC2.ScrollView {
        id: flowScroll
        anchors.fill: parent
        rightPadding: 0
        QQC2.ScrollBar.horizontal.policy: QQC2.ScrollBar.AlwaysOff
        QQC2.ScrollBar.vertical: KirifluxScrollBar {
            id: flowScrollBar
            parent: flowScroll
            x: flowScroll.mirrored ? 0 : flowScroll.width - width
            y: flowScroll.topPadding
            height: flowScroll.availableHeight
        }

        property int debouncedMaxImgWidth: flowRoot.computeMaxImgWidth(flowListView.width > 0 ? flowListView.width : flowRoot.width)

        Component.onCompleted: {
            for (let i = 0; i < flowScroll.resources.length; ++i) {
                let r = flowScroll.resources[i];
                if (r && typeof r.wheel === "function") {
                    r.wheel.connect(function() {
                        flowRoot.markUserScrolled();
                        flowScrollBar.reveal();
                    });
                }
            }
        }

        ListView {
            id: flowListView
            model: App.articleListModel
            spacing: 0
            cacheBuffer: 700
            boundsBehavior: Flickable.StopAtBounds
            clip: true

            Timer {
                id: imgWidthDebounceTimer
                interval: 150
                repeat: false
                onTriggered: {
                    flowScroll.debouncedMaxImgWidth = flowRoot.computeMaxImgWidth(
                        flowListView.width > 0 ? flowListView.width : flowRoot.width);
                }
            }

            Connections {
                target: flowScroll.QQC2.ScrollBar.vertical
                function onPressedChanged() {
                    if (flowScroll.QQC2.ScrollBar.vertical && flowScroll.QQC2.ScrollBar.vertical.pressed) {
                        flowRoot.markUserScrolled();
                    }
                }
            }

            onWidthChanged: imgWidthDebounceTimer.restart()
            onContentHeightChanged: flowRoot.schedulePendingScrollReanchor()
            onHeightChanged: {
                Qt.callLater(function() {
                    flowRoot.tryApplyPendingScroll(false);
                });
                if (!flowRoot.programmaticScroll) Qt.callLater(flowRoot.sampleVisibleRange);
            }
            onCountChanged: {
                Qt.callLater(function() {
                    flowRoot.tryApplyPendingScroll(false);
                });
                if (!flowRoot.programmaticScroll) Qt.callLater(flowRoot.sampleVisibleRange);
            }

            onDraggingChanged: {
                if (dragging) {
                    flowRoot.markUserScrolled();
                } else if (!flicking && flowRoot.userScrolled && !flowRoot.programmaticScroll) {
                    flowActiveSyncTimer.stop();
                    flowRoot.syncActiveCardFromFlow();
                }
            }
            onFlickingChanged: {
                if (flicking) {
                    flowRoot.markUserScrolled();
                } else if (!dragging && flowRoot.userScrolled && !flowRoot.programmaticScroll) {
                    flowActiveSyncTimer.stop();
                    flowRoot.syncActiveCardFromFlow();
                }
            }
            onContentYChanged: {
                let delta = contentY - flowRoot.lastFlowContentY;
                flowRoot.lastFlowContentY = contentY;
                if (!flowRoot.programmaticScroll) {
                    flowRoot.sampleVisibleRange();
                    if (dragging || flicking || (flowScroll.QQC2.ScrollBar.vertical && flowScroll.QQC2.ScrollBar.vertical.pressed)) {
                        flowRoot.userScrolled = true;
                    }
                    if (flowRoot.userScrolled) {
                        if (delta > 0.1) {
                            flowRoot.scrolledDown = true;
                        } else if (delta < -0.1) {
                            flowRoot.scrolledDown = false;
                            flowScrollTimer.stop();
                        }
                        if (!flowActiveSyncTimer.running) {
                            flowActiveSyncTimer.start();
                        }
                        if (flowRoot.scrolledDown) {
                            flowScrollTimer.restart();
                        }
                    }
                }
            }

            Keys.onPressed: (event) => {
                if (event.key === Qt.Key_Down || event.key === Qt.Key_Up
                    || event.key === Qt.Key_PageDown || event.key === Qt.Key_PageUp
                    || event.key === Qt.Key_Home || event.key === Qt.Key_End) {
                    flowRoot.markUserScrolled();
                }
            }

            WheelHandler {
                acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                blocking: false
                onWheel: (event) => {
                    event.accepted = false;
                    flowRoot.markUserScrolled();
                    flowScrollBar.reveal();
                }
            }

            delegate: FlowArticleCard {
                id: flowCard
                width: ListView.view ? ListView.view.width : 0
                articleId: model.id
                articleIndex: index
                title: model.title || ""
                readerDoc: flowRoot.parseDocFunc
                    ? flowRoot.parseDocFunc(model.id, model.content || "", model.url || "", flowScroll.debouncedMaxImgWidth)
                    : ({ blocks: [], gallery: [] })
                articleUrl: model.url || ""
                feedTitle: model.feedTitle || ""
                feedId: model.feedId
                feedHasIcon: Boolean(model.feedHasIcon)
                feedIconId: model.feedIconId
                author: model.author || ""
                publishedAt: model.publishedAt
                status: model.status || ""
                isStarred: Boolean(model.starred)
                isActive: flowRoot.activeArticleId !== null && model.id === flowRoot.activeArticleId
                isLastItem: index === App.articleListModel.count - 1
                maxFlowCardWidth: flowRoot.maxFlowCardWidth
                maxMediaWidth: flowRoot.maxMediaWidth
                titleFont: App.settings.articleViewTitleFont
                infoFont: App.settings.articleViewInfoFont
                textFont: App.settings.articleViewTextFont
                themedTextColor: flowRoot.themedTextColor
                themedBgColor: flowRoot.themedBgColor
                cardColor: flowRoot.flowCardColor
                headerBandColor: flowRoot.flowHeaderBandColor
                cardBorderColor: flowRoot.flowCardBorderColor

                onCardClicked: flowRoot.cardSelected(index)
                onStarToggled: App.articleListModel.toggleStarredById(model.id)
                onReadToggled: App.articleListModel.markAsReadById(model.id, model.status === "unread")
                onOpenRequested: Qt.openUrlExternally(model.url)
                onLinkActivated: (link) => flowRoot.linkActivated(link, model.url || "", flowCard.readerDoc.gallery)
                onLinkHoverChanged: (url) => flowRoot.linkHoverChanged(url, model.url || "")
                onImageClicked: (src) => flowRoot.imageClicked(src, flowCard.readerDoc.gallery)
                onVideoClicked: (videoInfo) => flowRoot.videoClicked(videoInfo)
                onCopyRequested: (text) => flowRoot.copyRequested(text)
                onContextMenuRequested: (targetText, selectedText, linkUrl, x, y) => {
                    flowRoot.contextMenuRequested(targetText, selectedText, linkUrl, model.url || "", flowCard, x, y);
                }
            }
        }
    }

    Connections {
        target: App.articleListModel
        function onModelReset() {
            flowRoot.clearPendingScroll();
        }
        function onRowsAboutToBeInserted() {
            flowScrollTimer.stop();
            flowRoot.programmaticScroll = true;
            programmaticScrollSettleTimer.restart();
        }
        function onRowsAboutToBeRemoved() {
            flowScrollTimer.stop();
            flowRoot.programmaticScroll = true;
            programmaticScrollSettleTimer.restart();
        }
        function onRowsInserted() {
            Qt.callLater(function() {
                flowRoot.lastFlowContentY = flowListView.contentY;
                if (flowRoot.programmaticScroll && flowRoot.pendingScrollIndex >= 0) {
                    flowRoot.schedulePendingScrollReanchor();
                }
            });
        }
        function onRowsRemoved() {
            Qt.callLater(function() {
                flowRoot.lastFlowContentY = flowListView.contentY;
                if (flowRoot.programmaticScroll && flowRoot.pendingScrollIndex >= 0) {
                    flowRoot.schedulePendingScrollReanchor();
                }
            });
        }
    }

    Component.onCompleted: {
        Qt.callLater(function() {
            flowRoot.tryApplyPendingScroll(false);
        });
        Qt.callLater(flowRoot.sampleVisibleRange);
    }
}
