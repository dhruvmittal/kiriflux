// SPDX-License-Identifier: GPL-3.0-or-later
import org.kde.kiriflux
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Kirigami.Page {
    id: root
    property var articleViewPage: null
    property bool searchVisible: false

    function openSearch() {
        root.searchVisible = true;
        Qt.callLater(function() {
            searchField.forceActiveFocus();
            searchField.selectAll();
        });
    }

    function closeSearch() {
        searchField.text = "";
        App.articleListModel.searchQuery = "";
        root.searchVisible = false;
        articleListView.forceActiveFocus();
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

    QQC2.Menu {
        id: articleContextMenu
        property int targetRow: -1
        property var targetId: -1
        property string targetUrl: ""
        property bool targetUnread: false
        property bool targetStarred: false

        function openForRow(row, id, url, isUnread, isStarred) {
            targetRow = row;
            targetId = id;
            targetUrl = url || "";
            targetUnread = isUnread;
            targetStarred = isStarred;
            popup();
        }

        QQC2.MenuItem {
            text: articleContextMenu.targetUnread ? i18n("Mark as Read") : i18n("Mark as Unread")
            icon.name: articleContextMenu.targetUnread ? "mail-mark-read" : "mail-mark-unread"
            onTriggered: {
                if (articleContextMenu.targetId >= 0) {
                    App.articleListModel.markAsReadById(articleContextMenu.targetId, articleContextMenu.targetUnread);
                }
            }
        }
        QQC2.MenuItem {
            text: articleContextMenu.targetStarred ? i18n("Remove Star") : i18n("Add Star")
            icon.name: articleContextMenu.targetStarred ? "rating-unrated" : "rating"
            onTriggered: {
                if (articleContextMenu.targetId >= 0) {
                    App.articleListModel.toggleStarredById(articleContextMenu.targetId);
                }
            }
        }
        QQC2.MenuSeparator {}
        QQC2.MenuItem {
            text: i18n("Mark Above as Read")
            icon.name: "go-up"
            enabled: articleContextMenu.targetRow > 0
            onTriggered: App.articleListModel.markAboveAsRead(articleContextMenu.targetRow)
        }
        QQC2.MenuItem {
            text: i18n("Mark Below as Read")
            icon.name: "go-down"
            enabled: articleContextMenu.targetRow >= 0 && articleContextMenu.targetRow < articleListView.count - 1
            onTriggered: App.articleListModel.markBelowAsRead(articleContextMenu.targetRow)
        }
        QQC2.MenuSeparator {}
        QQC2.MenuItem {
            text: i18n("Save to Integration")
            icon.name: "bookmark-new"
            enabled: articleContextMenu.targetId >= 0 && Boolean(App.syncEngine)
            onTriggered: App.syncEngine.saveToIntegration(articleContextMenu.targetId)
        }
        QQC2.MenuSeparator {}
        QQC2.MenuItem {
            text: i18n("Copy Link")
            icon.name: "edit-copy"
            enabled: articleContextMenu.targetUrl.length > 0
            onTriggered: {
                root.copyToClipboard(articleContextMenu.targetUrl);
                if (applicationWindow()) {
                    applicationWindow().showPassiveNotification(i18n("Link copied to clipboard"));
                }
            }
        }
        QQC2.MenuItem {
            text: i18n("Open in Browser")
            icon.name: "internet-web-browser"
            enabled: articleContextMenu.targetUrl.length > 0
            onTriggered: Qt.openUrlExternally(articleContextMenu.targetUrl)
        }
    }
    
    padding: 0
    leftPadding: 0
    rightPadding: 0
    topPadding: 0
    bottomPadding: 0

    // In multi-column mode, give the PageRow a preferred column width.
    // In 1-pane (SingleColumn) mode, let the ColumnView fill all available space.
    implicitWidth: (App.settings && App.settings.layoutMode === 1) ? 0 : (App.settings ? App.settings.centerPaneWidth : 400)
    
    title: App.articleListModel.currentName

    readonly property font unreadTitleFont: root.fontWithWeight(App.settings ? App.settings.articleListTitleFont : null, Font.Bold)
    readonly property font readTitleFont: root.fontWithWeight(
        App.settings ? App.settings.articleListTitleFont : null,
        (App.settings && App.settings.articleListTitleFont) ? App.settings.articleListTitleFont.weight : Font.Normal)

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

    actions: [
        Kirigami.Action {
            text: i18n("Search")
            icon.name: "search"
            checkable: true
            checked: root.searchVisible
            onTriggered: root.searchVisible ? root.closeSearch() : root.openSearch()
            displayHint: (App.settings && App.settings.showToolbarLabels) ? Kirigami.DisplayHint.NoPreference : Kirigami.DisplayHint.IconOnly
        },
        Kirigami.Action {
            id: markReadAction
            text: i18n("Mark Read")
            icon.name: "mail-mark-read"
            visible: App.articleListModel.count > 0
            displayHint: (App.settings && App.settings.showToolbarLabels) ? Kirigami.DisplayHint.NoPreference : Kirigami.DisplayHint.IconOnly
            Kirigami.Action {
                text: App.articleListModel.searchQuery.trim() !== "" ? i18n("All Matching Unread") : i18n("All Unread")
                icon.name: "mail-mark-read"
                onTriggered: App.articleListModel.markOlderThanDays(0)
            }
            Kirigami.Action {
                text: i18n("Older than 1 day")
                onTriggered: App.articleListModel.markOlderThanDays(1)
            }
            Kirigami.Action {
                text: i18n("Older than 7 days")
                onTriggered: App.articleListModel.markOlderThanDays(7)
            }
            Kirigami.Action {
                text: i18n("Older than 1 month")
                onTriggered: App.articleListModel.markOlderThanDays(30)
            }
            Kirigami.Action {
                text: i18n("Older than 3 months")
                onTriggered: App.articleListModel.markOlderThanDays(90)
            }
        },
        Kirigami.Action {
            id: filterAction
            text: App.articleListModel.filterMode === "starred" ? i18n("Starred") : (App.articleListModel.filterMode === "unread" ? i18n("Unread") : i18n("All"))
            displayHint: (App.settings && App.settings.showToolbarLabels) ? Kirigami.DisplayHint.NoPreference : Kirigami.DisplayHint.IconOnly
            icon.name: App.articleListModel.filterMode === "starred" ? "favorite" : (App.articleListModel.filterMode === "unread" ? "mail-unread" : "view-list-details")
            Kirigami.Action {
                text: i18n("All")
                icon.name: "view-list-details"
                checkable: true
                checked: App.articleListModel.filterMode === "all"
                onTriggered: App.articleListModel.filterMode = "all"
            }
            Kirigami.Action {
                text: i18n("Unread")
                icon.name: "mail-unread"
                checkable: true
                checked: App.articleListModel.filterMode === "unread"
                onTriggered: App.articleListModel.filterMode = "unread"
            }
            Kirigami.Action {
                text: i18n("Starred")
                icon.name: "favorite"
                checkable: true
                checked: App.articleListModel.filterMode === "starred"
                onTriggered: App.articleListModel.filterMode = "starred"
            }
            Kirigami.Action {
                separator: true
            }
            Kirigami.Action {
                text: i18n("Newest First")
                checkable: true
                checked: App.articleListModel.sortOrder !== "asc"
                onTriggered: App.articleListModel.sortOrder = "desc"
            }
            Kirigami.Action {
                text: i18n("Oldest First")
                checkable: true
                checked: App.articleListModel.sortOrder === "asc"
                onTriggered: App.articleListModel.sortOrder = "asc"
            }
        }
    ]

    // Function to select and open an article (reused by click and shortcuts)
    function openArticle(index) {
        if (index < 0 || index >= App.articleListModel.count) return;
        
        articleListView.currentIndex = index
        App.articleListModel.selectArticle(index, !App.articleListModel.continuousFlow);
        if (App.articleListModel.continuousFlow) {
            root.articleViewPage.scrollToArticleIndex(index);
        }

        if (applicationWindow().pageStack.depth < 2) {
            applicationWindow().pageStack.push(root.articleViewPage);
        } else if (!applicationWindow().wideScreen) {
            applicationWindow().pageStack.currentIndex = 1;
        }

        // Automatic Read Marking: On Open (MVVM #4 follow-up)
        if (App.settings.markAsReadOnOpen && App.articleListModel.activeIsUnread) {
            App.articleListModel.markAsRead(index, true);
        }

        // Per-feed Sticky Full Content (explicit opens only; never on passive Continuous Flow scroll)
        if (!App.articleListModel.continuousFlow && App.syncEngine) {
            App.syncEngine.fetchFullContentIfAuto(App.articleListModel.activeArticleId, App.articleListModel.activeFeedId);
        }
    }

    Connections {
        target: root.articleViewPage
        function onActiveIndexChanged(idx) {
            if (idx < 0 || idx >= articleListView.count) return;
            articleListView.beginProgrammaticScroll(false);
            articleListView.currentIndex = idx;
            articleListView.positionViewAtIndex(idx, ListView.Contain);
            articleListView.lastContentY = articleListView.contentY;
        }
    }

    Shortcut {
        sequence: "J"
        enabled: applicationWindow() ? applicationWindow().singleKeyShortcutsEnabled : true
        onActivated: {
            let nextIndex = articleListView.currentIndex + 1;
            if (nextIndex < App.articleListModel.count) {
                root.openArticle(nextIndex);
            }
        }
    }
    Shortcut {
        sequence: "K"
        enabled: applicationWindow() ? applicationWindow().singleKeyShortcutsEnabled : true
        onActivated: {
            let prevIndex = articleListView.currentIndex - 1;
            if (prevIndex >= 0) {
                root.openArticle(prevIndex);
            }
        }
    }

    Connections {
        target: App.articleListModel
        function onRowsAboutToBeInserted() {
            articleListView.beginProgrammaticScroll(false);
        }
        function onRowsAboutToBeRemoved() {
            articleListView.beginProgrammaticScroll(false);
        }
        function onRowsInserted() {
            Qt.callLater(function() {
                articleListView.lastContentY = articleListView.contentY;
            });
        }
        function onRowsRemoved() {
            Qt.callLater(function() {
                articleListView.lastContentY = articleListView.contentY;
            });
        }
        function onModelReset() {
            if (!App.articleListModel.lastResetWasScopeChange() && App.articleListModel.hasActiveArticle) {
                let restoredIdx = App.articleListModel.indexOfId(App.articleListModel.activeArticleId);
                if (restoredIdx >= 0) {
                    articleListView.beginProgrammaticScroll(false);
                    articleListView.currentIndex = restoredIdx;
                    articleListView.positionViewAtIndex(restoredIdx, ListView.Contain);
                    articleListView.lastContentY = articleListView.contentY;
                    if (App.articleListModel.continuousFlow && root.articleViewPage) {
                        root.articleViewPage.scrollToArticleIndex(restoredIdx);
                    }
                    return;
                }
            }

            articleListView.beginProgrammaticScroll(true);
            articleListView.currentIndex = -1;
            articleListView.positionViewAtIndex(0, ListView.Beginning);
            articleListView.lastContentY = articleListView.contentY;
            
            if (App.settings && App.settings.closeReadingPaneOnReset) {
                if (applicationWindow().pageStack.depth > 1) {
                    applicationWindow().pageStack.pop();
                }
                if (root.articleViewPage) {
                    root.articleViewPage.clearArticle();
                }
            } else if (App.articleListModel.continuousFlow && root.articleViewPage) {
                if (App.articleListModel.count > 0) {
                    root.articleViewPage.setActiveArticle(0);
                    root.articleViewPage.scrollToArticleIndex(0);
                } else {
                    root.articleViewPage.clearArticle();
                }
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            Layout.fillWidth: true
            visible: root.searchVisible
            implicitHeight: searchField.implicitHeight + Kirigami.Units.smallSpacing * 2
            color: Kirigami.Theme.alternateBackgroundColor

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: Kirigami.Units.smallSpacing
                anchors.rightMargin: Kirigami.Units.smallSpacing
                spacing: Kirigami.Units.smallSpacing

                Kirigami.SearchField {
                    id: searchField
                    Layout.fillWidth: true
                    delaySearch: true
                    autoAccept: true
                    placeholderText: i18n("Search title, author, content…")
                    onAccepted: App.articleListModel.searchQuery = text
                    Keys.onEscapePressed: root.closeSearch()
                }

                Rectangle {
                    visible: App.articleListModel.searchQuery.trim() !== ""
                    radius: height / 2
                    implicitWidth: matchCountLabel.implicitWidth + Kirigami.Units.mediumSpacing * 2
                    implicitHeight: matchCountLabel.implicitHeight + 4
                    color: App.articleListModel.totalCount === 0
                        ? Qt.rgba(Kirigami.Theme.negativeTextColor.r, Kirigami.Theme.negativeTextColor.g, Kirigami.Theme.negativeTextColor.b, 0.16)
                        : Qt.rgba(Kirigami.Theme.highlightColor.r, Kirigami.Theme.highlightColor.g, Kirigami.Theme.highlightColor.b, 0.18)
                    border.width: 1
                    border.color: App.articleListModel.totalCount === 0
                        ? Qt.rgba(Kirigami.Theme.negativeTextColor.r, Kirigami.Theme.negativeTextColor.g, Kirigami.Theme.negativeTextColor.b, 0.4)
                        : Qt.rgba(Kirigami.Theme.highlightColor.r, Kirigami.Theme.highlightColor.g, Kirigami.Theme.highlightColor.b, 0.35)

                    QQC2.Label {
                        id: matchCountLabel
                        anchors.centerIn: parent
                        text: App.articleListModel.totalCount === 1
                            ? i18n("1 match")
                            : i18n("%1 matches", App.articleListModel.totalCount)
                        font.pointSize: Math.max(8, Kirigami.Theme.smallFont.pointSize)
                        font.weight: Font.DemiBold
                        color: App.articleListModel.totalCount === 0
                            ? Kirigami.Theme.negativeTextColor
                            : Kirigami.Theme.highlightColor
                    }
                }
            }

            Kirigami.Separator {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
            }
        }

        QQC2.ScrollView {
            id: listScroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            rightPadding: 0
            QQC2.ScrollBar.horizontal.policy: QQC2.ScrollBar.AlwaysOff
            QQC2.ScrollBar.vertical: KirifluxScrollBar {
                id: listScrollBar
                parent: listScroll
                x: listScroll.mirrored ? 0 : listScroll.width - width
                y: listScroll.topPadding
                height: listScroll.availableHeight
            }

            Component.onCompleted: {
                for (let i = 0; i < listScroll.resources.length; ++i) {
                    let r = listScroll.resources[i];
                    if (r && typeof r.wheel === "function") {
                        r.wheel.connect(function() {
                            articleListView.markUserScrolled();
                            listScrollBar.reveal();
                        });
                    }
                }
            }

            ListView {
                id: articleListView
                model: App.articleListModel
                currentIndex: -1
                highlightFollowsCurrentItem: true
                boundsBehavior: Flickable.StopAtBounds

                property bool userScrolled: false
                property bool scrolledDown: false
                property bool programmaticScroll: false
                property real lastContentY: 0

                function sampleVisibleRange() {
                    if (programmaticScroll || count === 0 || height <= 0) return;
                    let topY = Math.max(originY + 1, contentY + 1);
                    let bottomY = Math.min(originY + contentHeight - 1, contentY + height - 1);
                    if (bottomY < topY) return;
                    let first = indexAt(width / 2, topY);
                    if (first < 0) first = indexAt(width / 2, topY + 24);
                    if (first < 0 && topY <= originY + 8) first = 0;
                    let last = indexAt(width / 2, bottomY);
                    if (last < 0) last = indexAt(width / 2, bottomY - 24);
                    if (last < 0 && bottomY >= originY + contentHeight - 16) last = count - 1;
                    if (first >= 0 && last >= first) {
                        App.articleListModel.markViewportSeen(ArticleListModel.ListViewport, first, last);
                    }
                }

                function markUserScrolled() {
                    listProgrammaticSettleTimer.stop();
                    programmaticScroll = false;
                    userScrolled = true;
                    sampleVisibleRange();
                }

                function beginProgrammaticScroll(resetUserScroll) {
                    programmaticScroll = true;
                    if (resetUserScroll) {
                        userScrolled = false;
                        scrolledDown = false;
                        scrollMarkTimer.stop();
                    }
                    listProgrammaticSettleTimer.restart();
                }

                Timer {
                    id: listProgrammaticSettleTimer
                    interval: 180
                    repeat: false
                    onTriggered: {
                        articleListView.programmaticScroll = false;
                        articleListView.sampleVisibleRange();
                    }
                }

                Component.onCompleted: Qt.callLater(articleListView.sampleVisibleRange)
                onCountChanged: if (!programmaticScroll) Qt.callLater(articleListView.sampleVisibleRange)
                onHeightChanged: if (!programmaticScroll) Qt.callLater(articleListView.sampleVisibleRange)

                Connections {
                    target: listScroll.QQC2.ScrollBar.vertical
                    function onPressedChanged() {
                        if (listScroll.QQC2.ScrollBar.vertical && listScroll.QQC2.ScrollBar.vertical.pressed) {
                            articleListView.markUserScrolled();
                        }
                    }
                }

                onDraggingChanged: {
                    if (dragging) {
                        markUserScrolled();
                    }
                }

                onFlickingChanged: {
                    if (flicking) {
                        markUserScrolled();
                    }
                }

                WheelHandler {
                    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                    blocking: false
                    onWheel: (event) => {
                        event.accepted = false;
                        articleListView.markUserScrolled();
                        listScrollBar.reveal();
                    }
                }

                Keys.onPressed: (event) => {
                    if (event.key === Qt.Key_Down || event.key === Qt.Key_Up
                        || event.key === Qt.Key_PageDown || event.key === Qt.Key_PageUp
                        || event.key === Qt.Key_Home || event.key === Qt.Key_End) {
                        articleListView.markUserScrolled();
                    }
                }

                onContentYChanged: {
                    let delta = contentY - lastContentY;
                    lastContentY = contentY;
                    if (programmaticScroll) return;
                    sampleVisibleRange();
                    if (dragging || flicking || (listScroll.QQC2.ScrollBar.vertical && listScroll.QQC2.ScrollBar.vertical.pressed)) {
                        userScrolled = true;
                    }
                    if (!userScrolled) return;
                    if (delta > 0.1) {
                        scrolledDown = true;
                    } else if (delta < -0.1) {
                        scrolledDown = false;
                        scrollMarkTimer.stop();
                    }
                    if (!App.settings || !App.settings.markAsReadOnScroll) return;
                    if (App.articleListModel.searchQuery.trim() !== "") return;
                    if (contentY <= originY) return;
                    if (scrolledDown) {
                        scrollMarkTimer.restart();
                    }
                }

                Timer {
                    id: scrollMarkTimer
                    interval: 300
                    repeat: false
                    onTriggered: {
                        if (!App.settings || !App.settings.markAsReadOnScroll) return;
                        if (!articleListView.userScrolled || !articleListView.scrolledDown || articleListView.programmaticScroll) return;
                        if (App.articleListModel.searchQuery.trim() !== "") return;
                        let topY = articleListView.contentY;
                        // Try sampling a few pixels down to hit a valid delegate bounds
                        let topIndex = articleListView.indexAt(articleListView.width / 2, topY + 10);
                        if (topIndex === -1) {
                            topIndex = articleListView.indexAt(articleListView.width / 2, topY + 40);
                        }
                        
                        if (topIndex > 0) {
                            App.articleListModel.markSeenReadUpTo(ArticleListModel.ListViewport, topIndex);
                        }
                    }
                }

                delegate: QQC2.ItemDelegate {
                    id: delegate
                    width: ListView.view.width
                    highlighted: ListView.isCurrentItem

                    QQC2.ToolTip.visible: hovered && titleLabel.truncated
                    QQC2.ToolTip.text: model.title
                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                    
                    onClicked: root.openArticle(index)

                    MouseArea {
                        anchors.fill: parent
                        acceptedButtons: Qt.RightButton
                        onClicked: articleContextMenu.openForRow(
                            index,
                            model.id,
                            model.url || "",
                            model.status === "unread",
                            Boolean(model.starred)
                        )
                    }

                    contentItem: RowLayout {
                        spacing: Kirigami.Units.mediumSpacing

                        // 1. Prefix: Unread dot and Feed Icon
                        RowLayout {
                            Layout.alignment: Qt.AlignTop
                            Layout.topMargin: 2
                            spacing: Kirigami.Units.smallSpacing

                            Rectangle {
                                implicitWidth: 8; implicitHeight: 8; radius: 4
                                color: delegate.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.highlightColor
                                opacity: model.status === "unread" ? 1 : 0
                                Layout.alignment: Qt.AlignVCenter
                            }
                            
                            Kirigami.Icon {
                                source: model.feedHasIcon ? ("image://kiriflux/feed-icon/" + model.feedId + "?v=" + model.feedIconId) : "rss"
                                fallback: "rss"
                                isMask: !model.feedHasIcon
                                implicitWidth: Kirigami.Units.iconSizes.small
                                implicitHeight: Kirigami.Units.iconSizes.small
                                Layout.alignment: Qt.AlignVCenter
                            }
                        }

                        // 2. Content: Title and Metadata (Aligned)
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2

                            QQC2.Label {
                                id: titleLabel
                                text: model.title
                                textFormat: Text.PlainText
                                font: model.status === "unread" ? root.unreadTitleFont : root.readTitleFont
                                elide: Text.ElideRight
                                maximumLineCount: App.settings ? App.settings.titleLines : 1
                                wrapMode: (App.settings && App.settings.titleLines > 1) ? Text.WordWrap : Text.NoWrap
                                Layout.fillWidth: true
                                color: delegate.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor
                            }

                            QQC2.Label {
                                text: {
                                    let parts = [];
                                    if (App.articleListModel.currentFeedId === -1 && model.feedTitle)
                                        parts.push(model.feedTitle);
                                    if (model.author && model.author !== model.feedTitle)
                                        parts.push(model.author);
                                    if (model.formattedDate)
                                        parts.push(model.formattedDate);
                                    return parts.join(" • ");
                                }
                                font: App.settings.articleListInfoFont
                                opacity: delegate.highlighted ? 0.85 : 0.65
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                                color: delegate.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor
                            }

                            QQC2.Label {
                                visible: App.articleListModel.searchQuery.trim() !== "" && Boolean(model.searchSnippet)
                                text: model.searchSnippet || ""
                                textFormat: Text.StyledText
                                font: App.settings.articleListInfoFont
                                opacity: delegate.highlighted ? 0.9 : 0.78
                                elide: Text.ElideRight
                                maximumLineCount: 1
                                Layout.fillWidth: true
                                color: delegate.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor
                            }
                        }

                        Kirigami.Icon {
                            source: "rating"
                            visible: model.starred
                            implicitWidth: 14
                            implicitHeight: 14
                            color: delegate.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.neutralTextColor
                            Layout.alignment: Qt.AlignTop
                            Layout.topMargin: 3
                        }
                    }
                }

                Kirigami.PlaceholderMessage {
                    anchors.centerIn: parent
                    width: parent.width - Kirigami.Units.largeSpacing * 4
                    visible: articleListView.count === 0
                    icon.name: App.articleListModel.filterMode === "starred" ? "favorite" : "mail-mark-read"
                    text: App.articleListModel.filterMode === "starred"
                        ? i18n("No starred articles")
                        : (App.articleListModel.filterMode === "unread" ? i18n("No unread articles") : i18n("No articles"))
                }
            }
        }
    }

    MouseArea {
        id: centerResizeHandle
        anchors {
            top: parent.top
            bottom: parent.bottom
            right: parent.right
        }
        width: 6
        z: 50
        enabled: Boolean(App.settings) && App.settings.layoutMode !== 1 && !App.settings.lockPaneWidths
        visible: enabled
        hoverEnabled: true
        cursorShape: Qt.SplitHCursor
        preventStealing: true

        property real startX: 0
        property real startWidth: 0

        onPressed: (mouse) => {
            startX = centerResizeHandle.mapToItem(null, mouse.x, 0).x;
            startWidth = root.width;
        }
        onPositionChanged: (mouse) => {
            if (!pressed || !App.settings) return;
            const curX = centerResizeHandle.mapToItem(null, mouse.x, 0).x;
            App.settings.centerPaneWidth = Math.round(Math.max(200, Math.min(1000, startWidth + (curX - startX))));
        }
        onReleased: {
            if (App.settings) App.settings.save();
        }
    }
}
