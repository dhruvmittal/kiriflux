// SPDX-License-Identifier: GPL-3.0-or-later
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
        articleListModel.searchQuery = "";
        root.searchVisible = false;
        articleListView.forceActiveFocus();
    }
    
    padding: 0
    leftPadding: 0
    rightPadding: 0
    topPadding: 0
    bottomPadding: 0

    // In multi-column mode, give the PageRow a preferred column width.
    // In 1-pane (SingleColumn) mode, let the ColumnView fill all available space.
    implicitWidth: (applicationWindow() && applicationWindow().layoutMode === 1) ? 0 : (settings ? settings.centerPaneWidth : 400)
    
    title: articleListModel.currentName

    readonly property font unreadTitleFont: root.fontWithWeight(settings ? settings.articleListTitleFont : null, Font.Bold)
    readonly property font readTitleFont: root.fontWithWeight(
        settings ? settings.articleListTitleFont : null,
        (settings && settings.articleListTitleFont) ? settings.articleListTitleFont.weight : Font.Normal)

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
            displayHint: (settings && settings.showToolbarLabels) ? Kirigami.DisplayHint.NoPreference : Kirigami.DisplayHint.IconOnly
        },
        Kirigami.Action {
            id: markReadAction
            text: i18n("Mark Read")
            icon.name: "mail-mark-read"
            visible: articleListModel.count > 0
            displayHint: (settings && settings.showToolbarLabels) ? Kirigami.DisplayHint.NoPreference : Kirigami.DisplayHint.IconOnly
            Kirigami.Action {
                text: articleListModel.searchQuery.trim() !== "" ? i18n("All Matching Unread") : i18n("All Unread")
                icon.name: "mail-mark-read"
                onTriggered: articleListModel.markOlderThanDays(0)
            }
            Kirigami.Action {
                text: i18n("Older than 1 day")
                onTriggered: articleListModel.markOlderThanDays(1)
            }
            Kirigami.Action {
                text: i18n("Older than 7 days")
                onTriggered: articleListModel.markOlderThanDays(7)
            }
            Kirigami.Action {
                text: i18n("Older than 1 month")
                onTriggered: articleListModel.markOlderThanDays(30)
            }
            Kirigami.Action {
                text: i18n("Older than 3 months")
                onTriggered: articleListModel.markOlderThanDays(90)
            }
        },
        Kirigami.Action {
            id: filterAction
            text: articleListModel.filterMode === "starred" ? i18n("Starred") : (articleListModel.filterMode === "unread" ? i18n("Unread") : i18n("All"))
            displayHint: (settings && settings.showToolbarLabels) ? Kirigami.DisplayHint.NoPreference : Kirigami.DisplayHint.IconOnly
            icon.name: articleListModel.filterMode === "starred" ? "favorite" : (articleListModel.filterMode === "unread" ? "mail-unread" : "view-list-details")
            Kirigami.Action {
                text: i18n("All")
                icon.name: "view-list-details"
                checkable: true
                checked: articleListModel.filterMode === "all"
                onTriggered: articleListModel.filterMode = "all"
            }
            Kirigami.Action {
                text: i18n("Unread")
                icon.name: "mail-unread"
                checkable: true
                checked: articleListModel.filterMode === "unread"
                onTriggered: articleListModel.filterMode = "unread"
            }
            Kirigami.Action {
                text: i18n("Starred")
                icon.name: "favorite"
                checkable: true
                checked: articleListModel.filterMode === "starred"
                onTriggered: articleListModel.filterMode = "starred"
            }
        }
    ]

    // Function to select and open an article (reused by click and shortcuts)
    function openArticle(index) {
        if (index < 0 || index >= articleListModel.count) return;
        
        articleListView.currentIndex = index
        let model = articleListModel.get(index);
        if (articleListModel.continuousFlow) {
            root.articleViewPage.setActiveArticle(index);
            root.articleViewPage.scrollToArticleIndex(index);
        } else {
            root.articleViewPage.loadArticle(model);
        }

        if (applicationWindow().pageStack.depth < 2) {
            applicationWindow().pageStack.push(root.articleViewPage);
        } else if (!applicationWindow().wideScreen) {
            applicationWindow().pageStack.currentIndex = 1;
        }

        // Automatic Read Marking: On Open
        if (settings.markAsReadOnOpen && model.status === "unread") {
            articleListModel.markAsRead(index, true);
        }

        // Per-feed Sticky Full Content (explicit opens only; never on passive Continuous Flow scroll)
        if (!articleListModel.continuousFlow && syncEngine) {
            syncEngine.fetchFullContentIfAuto(model.id, model.feedId);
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
            if (nextIndex < articleListModel.count) {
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
        target: articleListModel
        function onModelReset() { 
            articleListView.beginProgrammaticScroll(true);
            articleListView.currentIndex = -1;
            articleListView.positionViewAtIndex(0, ListView.Beginning);
            articleListView.lastContentY = articleListView.contentY;
            
            if (settings && settings.closeReadingPaneOnReset) {
                if (applicationWindow().pageStack.depth > 1) {
                    applicationWindow().pageStack.pop();
                }
                if (root.articleViewPage) {
                    root.articleViewPage.clearArticle();
                }
            } else if (articleListModel.continuousFlow && root.articleViewPage) {
                if (articleListModel.count > 0) {
                    root.articleViewPage.setActiveArticle(0);
                    root.articleViewPage.scrollToArticleIndex(0);
                } else {
                    root.articleViewPage.clearArticle();
                }
            } else {
                root.updateOpenArticle();
            }
        }
        function onDataChanged(topLeft, bottomRight) {
            if (!root.articleViewPage || root.articleViewPage.articleId === null) return;
            for (let r = topLeft.row; r <= bottomRight.row; ++r) {
                if (articleListModel.idAt(r) === root.articleViewPage.articleId) {
                    root.updateOpenArticle();
                    break;
                }
            }
        }
    }

    function updateOpenArticle() {
        if (root.articleViewPage && root.articleViewPage.articleId !== null) {
            let modelData = articleListModel.getById(root.articleViewPage.articleId);
            if (modelData && modelData.id !== undefined) {
                root.articleViewPage.syncUpdates(modelData);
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

            Kirigami.SearchField {
                id: searchField
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: Kirigami.Units.smallSpacing
                anchors.rightMargin: Kirigami.Units.smallSpacing
                delaySearch: true
                autoAccept: true
                placeholderText: i18n("Search title, author, content…")
                onAccepted: articleListModel.searchQuery = text
                Keys.onEscapePressed: root.closeSearch()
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
            QQC2.ScrollBar.horizontal.policy: QQC2.ScrollBar.AlwaysOff

            Component.onCompleted: {
                for (let i = 0; i < listScroll.resources.length; ++i) {
                    let r = listScroll.resources[i];
                    if (r && typeof r.wheel === "function") {
                        r.wheel.connect(function() { articleListView.markUserScrolled(); });
                    }
                }
            }

            ListView {
                id: articleListView
                model: articleListModel
                currentIndex: -1
                highlightFollowsCurrentItem: true
                boundsBehavior: Flickable.StopAtBounds

                property bool userScrolled: false
                property bool scrolledDown: false
                property bool programmaticScroll: false
                property real lastContentY: 0

                function markUserScrolled() {
                    listProgrammaticSettleTimer.stop();
                    programmaticScroll = false;
                    userScrolled = true;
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
                    onTriggered: articleListView.programmaticScroll = false
                }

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
                    if (!settings || !settings.markAsReadOnScroll) return;
                    if (articleListModel.searchQuery.trim() !== "") return;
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
                        if (!settings || !settings.markAsReadOnScroll) return;
                        if (!articleListView.userScrolled || !articleListView.scrolledDown || articleListView.programmaticScroll) return;
                        if (articleListModel.searchQuery.trim() !== "") return;
                        let topY = articleListView.contentY;
                        // Try sampling a few pixels down to hit a valid delegate bounds
                        let topIndex = articleListView.indexAt(articleListView.width / 2, topY + 10);
                        if (topIndex === -1) {
                            topIndex = articleListView.indexAt(articleListView.width / 2, topY + 40);
                        }
                        
                        if (topIndex > 0) {
                            articleListModel.markReadUpTo(topIndex);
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

                    contentItem: RowLayout {
                        spacing: Kirigami.Units.mediumSpacing

                        // 1. Prefix: Unread dot and Feed Icon
                        RowLayout {
                            Layout.alignment: Qt.AlignTop
                            Layout.topMargin: 2
                            spacing: Kirigami.Units.smallSpacing

                            Rectangle {
                                width: 8; height: 8; radius: 4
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
                                maximumLineCount: settings ? settings.titleLines : 1
                                wrapMode: (settings && settings.titleLines > 1) ? Text.WordWrap : Text.NoWrap
                                Layout.fillWidth: true
                                color: delegate.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor
                            }

                            QQC2.Label {
                                text: {
                                    let parts = [];
                                    if (articleListModel.currentFeedId === -1 && model.feedTitle)
                                        parts.push(model.feedTitle);
                                    if (model.author && model.author !== model.feedTitle)
                                        parts.push(model.author);
                                    if (model.formattedDate)
                                        parts.push(model.formattedDate);
                                    return parts.join(" • ");
                                }
                                font: settings.articleListInfoFont
                                opacity: delegate.highlighted ? 0.85 : 0.65
                                elide: Text.ElideRight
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
                    icon.name: articleListModel.filterMode === "starred" ? "favorite" : "mail-mark-read"
                    text: articleListModel.filterMode === "starred"
                        ? i18n("No starred articles")
                        : (articleListModel.filterMode === "unread" ? i18n("No unread articles") : i18n("No articles"))
                }
            }
        }
    }
}
