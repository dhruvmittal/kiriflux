// SPDX-License-Identifier: GPL-3.0-or-later
import org.kde.kiriflux
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Kirigami.GlobalDrawer {
    id: root

    property bool isMobile: Kirigami.Settings.isMobile
    width: App.settings ? App.settings.leftPaneWidth : 250

    // By default, pinning it acts as a permanent left pane on desktop
    modal: isMobile
    collapsed: false

    // Single shared right-click menu for all categories & feeds
    QQC2.Menu {
        id: scopeContextMenu
        property var targetFeedId: -1
        property var targetCategoryId: -1

        function openForCategory(catId) {
            targetFeedId = -1;
            targetCategoryId = catId;
            popup();
        }

        function openForFeed(feedId) {
            targetFeedId = feedId;
            targetCategoryId = -1;
            popup();
        }

        QQC2.MenuItem {
            text: i18n("Mark All Read")
            icon.name: "mail-mark-read"
            onTriggered: App.articleListModel.markScopeOlderThanDays(scopeContextMenu.targetFeedId, scopeContextMenu.targetCategoryId, 0)
        }
        QQC2.MenuSeparator {}
        QQC2.MenuItem {
            text: i18n("Mark Older Than 1 Day")
            onTriggered: App.articleListModel.markScopeOlderThanDays(scopeContextMenu.targetFeedId, scopeContextMenu.targetCategoryId, 1)
        }
        QQC2.MenuItem {
            text: i18n("Mark Older Than 7 Days")
            onTriggered: App.articleListModel.markScopeOlderThanDays(scopeContextMenu.targetFeedId, scopeContextMenu.targetCategoryId, 7)
        }
        QQC2.MenuItem {
            text: i18n("Mark Older Than 1 Month")
            onTriggered: App.articleListModel.markScopeOlderThanDays(scopeContextMenu.targetFeedId, scopeContextMenu.targetCategoryId, 30)
        }
        QQC2.MenuItem {
            text: i18n("Mark Older Than 3 Months")
            onTriggered: App.articleListModel.markScopeOlderThanDays(scopeContextMenu.targetFeedId, scopeContextMenu.targetCategoryId, 90)
        }
        QQC2.MenuSeparator {
            visible: scopeContextMenu.targetFeedId > 0
        }
        QQC2.MenuItem {
            text: i18n("Always Fetch Full Content")
            checkable: true
            visible: scopeContextMenu.targetFeedId > 0
            checked: (App.articleListModel.autoFullContentRevision >= 0) && scopeContextMenu.targetFeedId > 0 && App.articleListModel.isAutoFullContentFeed(scopeContextMenu.targetFeedId)
            onTriggered: {
                if (scopeContextMenu.targetFeedId > 0) {
                    App.articleListModel.toggleAutoFullContentFeed(scopeContextMenu.targetFeedId);
                }
            }
        }
    }

    component UnreadBadge : Rectangle {
        property int count: 0
        property bool highlighted: false
        visible: count > 0
        implicitWidth: Math.max(20, badgeLabel.implicitWidth + 8)
        implicitHeight: 16
        radius: 8
        color: highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.highlightColor
        QQC2.Label {
            id: badgeLabel
            anchors.centerIn: parent
            text: parent.count
            font.pointSize: 9
            font.bold: true
            color: parent.highlighted ? Kirigami.Theme.highlightColor : Kirigami.Theme.highlightedTextColor
        }
    }

    header: Kirigami.AbstractApplicationHeader {
        minimumHeight: applicationWindow()?.pageStack?.globalToolBar?.minimumHeight ?? (Kirigami.Units.iconSizes.medium + Kirigami.Units.smallSpacing * 2)
        maximumHeight: applicationWindow()?.pageStack?.globalToolBar?.maximumHeight ?? minimumHeight
        preferredHeight: applicationWindow()?.pageStack?.globalToolBar?.preferredHeight ?? minimumHeight
        leftPadding: Kirigami.Units.largeSpacing
        rightPadding: Kirigami.Units.mediumSpacing

        contentItem: RowLayout {
            anchors.fill: parent
            spacing: Kirigami.Units.smallSpacing

            Kirigami.Heading {
                text: i18n("Kiriflux")
                maximumLineCount: 1
                elide: Text.ElideRight
                Layout.fillWidth: true
            }

            Kirigami.ActionToolBar {
                Layout.alignment: Qt.AlignVCenter
                Layout.fillWidth: true
                Layout.fillHeight: true
                alignment: Qt.AlignRight
                actions: [
                    Kirigami.Action {
                        text: i18n("Sync")
                        icon.name: "view-refresh"
                        onTriggered: App.syncEngine.forceSync()
                        tooltip: App.syncEngine.lastSyncTimeText
                        displayHint: (App.settings && App.settings.showToolbarLabels) ? Kirigami.DisplayHint.NoPreference : Kirigami.DisplayHint.IconOnly
                    }
                ]
            }
        }
    }

    ListView {
        id: sidebarListView
        Layout.fillWidth: true
        Layout.fillHeight: true
        model: App.sidebarModel
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        QQC2.ScrollBar.vertical: KirifluxScrollBar {
            id: sidebarScrollBar
        }

        WheelHandler {
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            blocking: false
            onWheel: (event) => {
                event.accepted = false;
                sidebarScrollBar.reveal();
            }
        }

        MouseArea {
            id: leftResizeHandle
            anchors {
                top: parent.top
                bottom: parent.bottom
                right: parent.right
            }
            width: 6
            z: 50
            enabled: !root.modal && !(App.settings && App.settings.lockPaneWidths)
            visible: enabled
            hoverEnabled: true
            cursorShape: Qt.SplitHCursor
            preventStealing: true

            property real startX: 0
            property real startWidth: 0

            QQC2.ToolTip.visible: leftResizeHandle.containsMouse || leftResizeHandle.pressed
            QQC2.ToolTip.text: i18n("%1 px", Math.round(root.width))
            QQC2.ToolTip.delay: leftResizeHandle.pressed ? 0 : 400

            onPressed: (mouse) => {
                startX = leftResizeHandle.mapToItem(null, mouse.x, 0).x;
                startWidth = root.width;
            }
            onPositionChanged: (mouse) => {
                if (!pressed || !App.settings) return;
                const curX = leftResizeHandle.mapToItem(null, mouse.x, 0).x;
                App.settings.leftPaneWidth = Math.round(Math.max(100, Math.min(600, startWidth + (curX - startX))));
            }
            onReleased: {
                if (App.settings) App.settings.save();
            }
        }

        delegate: Item {
            id: rowRoot
            width: ListView.view ? ListView.view.width : 0
            implicitHeight: rowLoader.item ? rowLoader.item.implicitHeight : 0
            height: implicitHeight

            readonly property int rowType: model.rowType
            readonly property var itemId: model.itemId
            readonly property string rowTitle: model.title
            readonly property int unreadCount: model.unreadCount
            readonly property bool expanded: model.expanded
            readonly property var iconId: model.iconId
            readonly property bool hasIcon: model.hasIcon

            Loader {
                id: rowLoader
                width: rowRoot.width
                sourceComponent: {
                    switch (rowRoot.rowType) {
                    case 0: return allArticlesComponent;
                    case 1: return sectionHeaderComponent;
                    case 2: return categoryRowComponent;
                    case 3: return nestedFeedRowComponent;
                    case 4: return flatFeedRowComponent;
                    default: return null;
                    }
                }
                onLoaded: {
                    if (item && "rowData" in item) {
                        item.rowData = rowRoot;
                    }
                }
            }
        }
    }

    Component {
        id: allArticlesComponent
        QQC2.ItemDelegate {
            property var rowData: null
            font: App.settings.leftPaneFont
            highlighted: App.articleListModel.currentFeedId === -1 && App.articleListModel.currentCategoryId === -1
            text: rowData ? rowData.rowTitle : i18n("All Articles")
            icon.name: "view-list-details"
            onClicked: {
                App.articleListModel.currentFeedId = -1;
                App.articleListModel.currentCategoryId = -1;
            }
        }
    }

    Component {
        id: sectionHeaderComponent
        Kirigami.ListSectionHeader {
            property var rowData: null
            text: rowData ? rowData.rowTitle : ""
        }
    }

    Component {
        id: categoryRowComponent
        QQC2.ItemDelegate {
            id: categoryDelegate
            property var rowData: null
            font: App.settings.leftPaneFont
            highlighted: rowData && App.articleListModel.currentCategoryId === rowData.itemId
            onClicked: {
                if (rowData) {
                    App.articleListModel.currentCategoryId = rowData.itemId;
                }
            }

            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.RightButton
                onClicked: {
                    if (categoryDelegate.rowData) {
                        scopeContextMenu.openForCategory(categoryDelegate.rowData.itemId);
                    }
                }
            }

            contentItem: RowLayout {
                Kirigami.Icon {
                    source: (categoryDelegate.rowData && categoryDelegate.rowData.expanded) ? "arrow-down" : "arrow-right"
                    implicitWidth: Kirigami.Units.iconSizes.small
                    implicitHeight: Kirigami.Units.iconSizes.small
                    selected: categoryDelegate.highlighted
                    MouseArea {
                        anchors.fill: parent
                        onClicked: (mouse) => {
                            if (categoryDelegate.rowData) {
                                App.sidebarModel.toggleCategoryExpanded(categoryDelegate.rowData.itemId);
                            }
                            mouse.accepted = true;
                        }
                    }
                }
                QQC2.Label {
                    text: categoryDelegate.rowData ? categoryDelegate.rowData.rowTitle : ""
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    font.bold: categoryDelegate.rowData && categoryDelegate.rowData.unreadCount > 0
                    color: categoryDelegate.highlighted
                        ? Kirigami.Theme.highlightedTextColor
                        : Kirigami.Theme.textColor
                }
                UnreadBadge {
                    count: categoryDelegate.rowData ? categoryDelegate.rowData.unreadCount : 0
                    highlighted: categoryDelegate.highlighted
                }
            }
        }
    }

    Component {
        id: nestedFeedRowComponent
        QQC2.ItemDelegate {
            id: nestedFeedDelegate
            property var rowData: null
            font: App.settings.leftPaneFont
            leftPadding: Kirigami.Units.largeSpacing * 2
            highlighted: rowData && App.articleListModel.currentFeedId === rowData.itemId
            onClicked: {
                if (rowData) {
                    App.articleListModel.currentFeedId = rowData.itemId;
                }
            }

            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.RightButton
                onClicked: {
                    if (nestedFeedDelegate.rowData) {
                        scopeContextMenu.openForFeed(nestedFeedDelegate.rowData.itemId);
                    }
                }
            }

            contentItem: RowLayout {
                QQC2.Label {
                    text: nestedFeedDelegate.rowData ? nestedFeedDelegate.rowData.rowTitle : ""
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    font.bold: nestedFeedDelegate.rowData && nestedFeedDelegate.rowData.unreadCount > 0
                    color: nestedFeedDelegate.highlighted
                        ? Kirigami.Theme.highlightedTextColor
                        : Kirigami.Theme.textColor
                }
                UnreadBadge {
                    count: nestedFeedDelegate.rowData ? nestedFeedDelegate.rowData.unreadCount : 0
                    highlighted: nestedFeedDelegate.highlighted
                }
            }
        }
    }

    Component {
        id: flatFeedRowComponent
        QQC2.ItemDelegate {
            id: flatFeedDelegate
            property var rowData: null
            font: App.settings.leftPaneFont
            highlighted: rowData && App.articleListModel.currentFeedId === rowData.itemId
            onClicked: {
                if (rowData) {
                    App.articleListModel.currentFeedId = rowData.itemId;
                }
            }

            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.RightButton
                onClicked: {
                    if (flatFeedDelegate.rowData) {
                        scopeContextMenu.openForFeed(flatFeedDelegate.rowData.itemId);
                    }
                }
            }

            contentItem: RowLayout {
                Kirigami.Icon {
                    source: (flatFeedDelegate.rowData && flatFeedDelegate.rowData.hasIcon)
                        ? ("image://kiriflux/feed-icon/" + flatFeedDelegate.rowData.itemId + "?v=" + flatFeedDelegate.rowData.iconId)
                        : "rss"
                    fallback: "rss"
                    isMask: !(flatFeedDelegate.rowData && flatFeedDelegate.rowData.hasIcon)
                    implicitWidth: Kirigami.Units.iconSizes.small
                    implicitHeight: Kirigami.Units.iconSizes.small
                    selected: !(flatFeedDelegate.rowData && flatFeedDelegate.rowData.hasIcon) && flatFeedDelegate.highlighted
                }
                QQC2.Label {
                    text: flatFeedDelegate.rowData ? flatFeedDelegate.rowData.rowTitle : ""
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    font.bold: flatFeedDelegate.rowData && flatFeedDelegate.rowData.unreadCount > 0
                    color: flatFeedDelegate.highlighted
                        ? Kirigami.Theme.highlightedTextColor
                        : Kirigami.Theme.textColor
                }
                UnreadBadge {
                    count: flatFeedDelegate.rowData ? flatFeedDelegate.rowData.unreadCount : 0
                    highlighted: flatFeedDelegate.highlighted
                }
            }
        }
    }
}
