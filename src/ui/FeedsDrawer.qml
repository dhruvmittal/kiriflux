// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Kirigami.GlobalDrawer {
    id: root

    property bool isMobile: Kirigami.Settings.isMobile
    width: settings ? settings.leftPaneWidth : 250

    // By default, pinning it acts as a permanent left pane on desktop
    modal: isMobile
    collapsed: false

    // Single shared right-click menu for all categories & feeds
    QQC2.Menu {
        id: scopeContextMenu
        property var targetFeedId: -1
        property var targetCategoryId: -1
        property string targetTitle: ""

        function openForCategory(catId, title) {
            targetFeedId = -1;
            targetCategoryId = catId;
            targetTitle = title || "";
            popup();
        }

        function openForFeed(feedId, title) {
            targetFeedId = feedId;
            targetCategoryId = -1;
            targetTitle = title || "";
            popup();
        }

        QQC2.MenuItem {
            text: i18n("Mark All Read")
            icon.name: "mail-mark-read"
            onTriggered: articleListModel.markScopeOlderThanDays(scopeContextMenu.targetFeedId, scopeContextMenu.targetCategoryId, 0)
        }
        QQC2.MenuSeparator {}
        QQC2.MenuItem {
            text: i18n("Mark Older Than 1 Day")
            onTriggered: articleListModel.markScopeOlderThanDays(scopeContextMenu.targetFeedId, scopeContextMenu.targetCategoryId, 1)
        }
        QQC2.MenuItem {
            text: i18n("Mark Older Than 7 Days")
            onTriggered: articleListModel.markScopeOlderThanDays(scopeContextMenu.targetFeedId, scopeContextMenu.targetCategoryId, 7)
        }
        QQC2.MenuItem {
            text: i18n("Mark Older Than 1 Month")
            onTriggered: articleListModel.markScopeOlderThanDays(scopeContextMenu.targetFeedId, scopeContextMenu.targetCategoryId, 30)
        }
        QQC2.MenuItem {
            text: i18n("Mark Older Than 3 Months")
            onTriggered: articleListModel.markScopeOlderThanDays(scopeContextMenu.targetFeedId, scopeContextMenu.targetCategoryId, 90)
        }
        QQC2.MenuSeparator {
            visible: scopeContextMenu.targetFeedId > 0
        }
        QQC2.MenuItem {
            text: i18n("Always Fetch Full Content")
            checkable: true
            visible: scopeContextMenu.targetFeedId > 0
            checked: (articleListModel.autoFullContentRevision >= 0) && scopeContextMenu.targetFeedId > 0 && articleListModel.isAutoFullContentFeed(scopeContextMenu.targetFeedId)
            onTriggered: {
                if (scopeContextMenu.targetFeedId > 0) {
                    articleListModel.toggleAutoFullContentFeed(scopeContextMenu.targetFeedId);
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
                        onTriggered: syncEngine.forceSync()
                        tooltip: syncEngine.lastSyncTimeText
                        displayHint: (settings && settings.showToolbarLabels) ? Kirigami.DisplayHint.NoPreference : Kirigami.DisplayHint.IconOnly
                    }
                ]
            }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 0

            // 1. All Articles
            QQC2.ItemDelegate {
                font: settings.leftPaneFont
                Layout.fillWidth: true
                highlighted: articleListModel.currentFeedId === -1 && articleListModel.currentCategoryId === -1
                text: i18n("All Articles")
                icon.name: "view-list-details"
                onClicked: {
                    articleListModel.currentFeedId = -1;
                    articleListModel.currentCategoryId = -1;
                }
            }

            // 2. Categories Section
            Kirigami.ListSectionHeader {
                Layout.fillWidth: true
                text: i18n("Categories")
            }

            Repeater {
                model: categoryListModel
                delegate: ColumnLayout {
                    id: categoryItem
                    Layout.fillWidth: true
                    spacing: 0
                    property bool expanded: false
                    property var catId: model.id

                    QQC2.ItemDelegate {
                        id: categoryDelegate
                        font: settings.leftPaneFont
                        Layout.fillWidth: true
                        highlighted: articleListModel.currentCategoryId === categoryItem.catId
                        onClicked: {
                            articleListModel.currentCategoryId = categoryItem.catId;
                        }

                        MouseArea {
                            anchors.fill: parent
                            acceptedButtons: Qt.RightButton
                            onClicked: scopeContextMenu.openForCategory(categoryItem.catId, model.title)
                        }

                        contentItem: RowLayout {
                            Kirigami.Icon {
                                source: categoryItem.expanded ? "arrow-down" : "arrow-right"
                                implicitWidth: Kirigami.Units.iconSizes.small
                                implicitHeight: Kirigami.Units.iconSizes.small
                                selected: categoryDelegate.highlighted
                                MouseArea {
                                    anchors.fill: parent
                                    onClicked: (mouse) => {
                                        categoryItem.expanded = !categoryItem.expanded
                                        mouse.accepted = true
                                    }
                                }
                            }
                            QQC2.Label {
                                text: model.title
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                font.bold: model.unreadCount > 0
                                color: categoryDelegate.highlighted
                                    ? Kirigami.Theme.highlightedTextColor
                                    : Kirigami.Theme.textColor
                            }
                            UnreadBadge {
                                count: model.unreadCount
                                highlighted: categoryDelegate.highlighted
                            }
                        }
                    }

                    // Feeds in this category
                    // shortcut: expanded categories filter full feedListModel; switch to a QSortFilterProxyModel if expanding many categories with 200+ feeds
                    Repeater {
                        model: categoryItem.expanded ? feedListModel : null
                        delegate: QQC2.ItemDelegate {
                            id: nestedFeedDelegate
                            font: settings.leftPaneFont
                            Layout.fillWidth: true
                            visible: model.categoryId === categoryItem.catId
                            Layout.leftMargin: Kirigami.Units.largeSpacing
                            highlighted: articleListModel.currentFeedId === model.id
                            onClicked: articleListModel.currentFeedId = model.id

                            MouseArea {
                                anchors.fill: parent
                                acceptedButtons: Qt.RightButton
                                onClicked: scopeContextMenu.openForFeed(model.id, model.title)
                            }
                            
                            contentItem: RowLayout {
                                QQC2.Label {
                                    text: model.title
                                    Layout.fillWidth: true
                                    elide: Text.ElideRight
                                    font.bold: model.unreadCount > 0
                                    color: nestedFeedDelegate.highlighted
                                        ? Kirigami.Theme.highlightedTextColor
                                        : Kirigami.Theme.textColor
                                }
                                UnreadBadge {
                                    count: model.unreadCount
                                    highlighted: nestedFeedDelegate.highlighted
                                }
                            }
                        }
                    }
                }
            }

            // 3. Feeds Section (Flat list)
            Kirigami.ListSectionHeader {
                Layout.fillWidth: true
                text: i18n("Feeds")
            }

            Repeater {
                model: feedListModel
                delegate: QQC2.ItemDelegate {
                    id: flatFeedDelegate
                    font: settings.leftPaneFont
                    Layout.fillWidth: true
                    highlighted: articleListModel.currentFeedId === model.id
                    onClicked: articleListModel.currentFeedId = model.id

                    MouseArea {
                        anchors.fill: parent
                        acceptedButtons: Qt.RightButton
                        onClicked: scopeContextMenu.openForFeed(model.id, model.title)
                    }
                    
                    contentItem: RowLayout {
                        Kirigami.Icon {
                            source: model.hasIcon ? ("image://kiriflux/feed-icon/" + model.id + "?v=" + model.iconId) : "rss"
                            fallback: "rss"
                            isMask: !model.hasIcon
                            implicitWidth: Kirigami.Units.iconSizes.small
                            implicitHeight: Kirigami.Units.iconSizes.small
                            selected: !model.hasIcon && flatFeedDelegate.highlighted
                        }
                        QQC2.Label {
                            text: model.title
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            font.bold: model.unreadCount > 0
                            color: flatFeedDelegate.highlighted
                                ? Kirigami.Theme.highlightedTextColor
                                : Kirigami.Theme.textColor
                        }
                        UnreadBadge {
                            count: model.unreadCount
                            highlighted: flatFeedDelegate.highlighted
                        }
                    }
                }
            }

            Item {
                Layout.fillHeight: true
            }
    }
}
