// SPDX-License-Identifier: GPL-3.0-or-later
import org.kde.kiriflux
import QtQuick
import QtQuick.Window
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami

import Qt.labs.platform as Platform

import "ui"

Kirigami.ApplicationWindow {
    id: root

    title: "Kiriflux"
    width: App.settings ? App.settings.windowWidth : 1200
    height: App.settings ? App.settings.windowHeight : 800
    minimumWidth: layoutMode === 1 ? 320 : 900
    minimumHeight: layoutMode === 1 ? 400 : 600
    property bool sessionReady: false

    Timer {
        id: saveGeometryTimer
        interval: 300
        repeat: false
        onTriggered: {
            if (!App.settings || root.visibility !== Window.Windowed) return;
            App.settings.windowWidth = Math.max(320, Math.round(root.width));
            App.settings.windowHeight = Math.max(400, Math.round(root.height));
            App.settings.save();
        }
    }

    onWidthChanged: {
        if (root.sessionReady && root.visibility === Window.Windowed) {
            saveGeometryTimer.restart();
        }
    }

    onHeightChanged: {
        if (root.sessionReady && root.visibility === Window.Windowed) {
            saveGeometryTimer.restart();
        }
    }

    onVisibilityChanged: {
        if (!root.sessionReady || !App.settings) return;
        if (root.visibility !== Window.Minimized && root.visibility !== Window.Hidden) {
            App.settings.windowMaximized = (root.visibility === Window.Maximized);
            App.settings.save();
        }
    }

    onClosing: {
        saveGeometryTimer.stop();
        if (!App.settings) return;
        if (root.visibility !== Window.Minimized && root.visibility !== Window.Hidden) {
            App.settings.windowMaximized = (root.visibility === Window.Maximized);
            if (root.visibility === Window.Windowed) {
                App.settings.windowWidth = Math.max(320, Math.round(root.width));
                App.settings.windowHeight = Math.max(400, Math.round(root.height));
            }
        }
        App.settings.save();
    }

    Component.onCompleted: {
        if (App.settings && App.settings.windowMaximized) {
            root.visibility = Window.Maximized;
        }
        root.sessionReady = true;
    }

    // ── Preferences & About Dialogs ────────────────────────────────
    SettingsPage {
        id: settingsDialog
    }

    ShortcutsDialog {
        id: shortcutsDialog
    }

    readonly property bool singleKeyShortcutsEnabled: !settingsDialog.opened
        && !aboutDialog.opened
        && !shortcutsDialog.opened
        && !articleViewPageInstance.lightboxOpen
        && !(activeFocusItem && ("readOnly" in activeFocusItem ? !activeFocusItem["readOnly"] : (activeFocusItem instanceof TextInput || activeFocusItem instanceof TextEdit)))

    QQC2.Dialog {
        id: aboutDialog
        title: i18n("About Kiriflux")
        modal: true
        standardButtons: QQC2.Dialog.Close
        width: Math.min(root.width * 0.9, 540)
        height: Math.min(root.height * 0.85, 580)
        anchors.centerIn: parent

        contentItem: QQC2.ScrollView {
            id: aboutScroll
            clip: true
            contentWidth: availableWidth
            QQC2.ScrollBar.horizontal.policy: QQC2.ScrollBar.AlwaysOff

            Loader {
                active: aboutDialog.opened
                width: aboutScroll.availableWidth
                sourceComponent: Kirigami.AboutItem {
                    getInvolvedUrl: ""
                    donateUrl: ""
                    aboutData: App.aboutData
                }
            }
        }
    }

    Connections {
        target: App.syncEngine
        function onArticleBookmarkToggled(entryId) {
             root.showPassiveNotification(i18n("Article star status updated."));
        }
        function onArticleSavedToIntegration(entryId, success, message) {
            if (success) {
                root.showPassiveNotification(i18n("Saved to third-party integration."));
            } else {
                root.showPassiveNotification(i18n("Could not save: %1", message));
            }
        }
        function onSyncError(msg) {
            root.showPassiveNotification(i18n("Sync error: %1", msg));
        }
    }

    Connections {
        target: App.articleListModel
        function onBulkMarkedRead(count) {
            root.showPassiveNotification(
                i18np("Marked 1 article as read", "Marked %1 articles as read", count),
                "long",
                i18n("Undo"),
                function() { App.articleListModel.undoLastBulkMarkRead(); }
            );
        }
    }

    // ── Layout Control Properties ──────────────────────────────────
    // 3 columns: Drawer pinned (modal=false) + pageStack wide
    // 2 columns: Drawer modal (closeable) + pageStack wide
    // 1 column:  Drawer modal + pageStack narrow (one page at a time)
    property int layoutMode: App.settings ? App.settings.layoutMode : 3

    // Imperative drawerOpen keeps manual hamburger toggling working in 1/2-column modes
    onLayoutModeChanged: {
        globalDrawer.drawerOpen = (layoutMode === 3 && !Kirigami.Settings.isMobile);
        if (root.sessionReady && App.settings) {
            App.settings.layoutMode = layoutMode;
            App.settings.save();
        }
    }

    pageStack.globalToolBar.style: Kirigami.ApplicationHeaderStyle.ToolBar
    pageStack.globalToolBar.showNavigationButtons: Kirigami.ApplicationHeaderStyle.ShowBackButton
    pageStack.columnView.columnResizeMode: root.layoutMode === 1
        ? Kirigami.ColumnView.SingleColumn
        : Kirigami.ColumnView.FixedColumns
    pageStack.columnView.columnWidth: App.settings ? App.settings.centerPaneWidth : 450

    // wideScreen controls back-button visibility and drawer modal default.
    wideScreen: layoutMode !== 1

    // ── Layout Menu ────────────────────────────────────────────────
    Platform.MenuBar {
        id: globalMenuBar

        Platform.Menu {
            title: i18n("&File")
            Platform.MenuItem {
                text: i18n("&Sync Now")
                icon.name: "view-refresh"
                shortcut: "Ctrl+R"
                onTriggered: App.syncEngine.forceSync()
            }
            Platform.MenuSeparator {}
            Platform.MenuItem {
                text: i18n("&Quit")
                icon.name: "application-exit"
                shortcut: "Ctrl+Q"
                onTriggered: Qt.quit()
            }
        }

        Platform.Menu {
            title: i18n("&View")

            Platform.MenuItem {
                text: i18n("3-Column Layout (Pinned Drawer)")
                checkable: true
                checked: root.layoutMode === 3
                onTriggered: root.layoutMode = 3
            }
            Platform.MenuItem {
                text: i18n("2-Column Layout (Collapsible Drawer)")
                checkable: true
                checked: root.layoutMode === 2
                onTriggered: root.layoutMode = 2
            }
            Platform.MenuItem {
                text: i18n("1-Column Layout (Mobile Style)")
                checkable: true
                checked: root.layoutMode === 1
                onTriggered: root.layoutMode = 1
            }

            Platform.MenuSeparator {}
            
            Platform.Menu {
                title: i18n("Title Lines")
                Platform.MenuItem {
                    text: i18n("1 Line")
                    checkable: true
                    checked: App.settings.titleLines === 1
                    onTriggered: {
                        App.settings.titleLines = 1;
                        App.settings.save();
                    }
                }
                Platform.MenuItem {
                    text: i18n("2 Lines")
                    checkable: true
                    checked: App.settings.titleLines === 2
                    onTriggered: {
                        App.settings.titleLines = 2;
                        App.settings.save();
                    }
                }
                Platform.MenuItem {
                    text: i18n("3 Lines")
                    checkable: true
                    checked: App.settings.titleLines === 3
                    onTriggered: {
                        App.settings.titleLines = 3;
                        App.settings.save();
                    }
                }
            }

            Platform.MenuSeparator {}

            Platform.MenuItem {
                text: i18n("Use Native Reader Mode")
                checkable: true
                checked: App.settings.useReaderMode
                onTriggered: {
                    App.settings.useReaderMode = !App.settings.useReaderMode;
                    App.settings.save();
                }
            }

            Platform.MenuItem {
                text: i18n("Continuous Flow")
                checkable: true
                checked: App.articleListModel.continuousFlow
                onTriggered: App.articleListModel.toggleContinuousFlow()
            }

            Platform.MenuSeparator {}

            Platform.MenuItem {
                text: i18n("&All Articles")
                icon.name: "view-list-details"
                onTriggered: {
                    App.articleListModel.currentFeedId = -1;
                    App.articleListModel.currentCategoryId = -1;
                }
            }
        }

        Platform.Menu {
            title: i18n("&Settings")
            Platform.MenuItem {
                text: i18n("&Configure Kiriflux…")
                icon.name: "settings-configure"
                shortcut: "Ctrl+Shift+,"
                onTriggered: settingsDialog.open()
            }
        }

        Platform.Menu {
            title: i18n("&Help")
            Platform.MenuItem {
                text: i18n("&Keyboard Shortcuts…")
                icon.name: "configure-shortcuts"
                onTriggered: shortcutsDialog.open()
            }
            Platform.MenuItem {
                text: i18n("&About Kiriflux")
                icon.name: "help-about"
                onTriggered: aboutDialog.open()
            }
        }
    }

    Shortcut {
        sequence: "Ctrl+,"
        onActivated: settingsDialog.open()
    }

    // ── Global Drawer (Left Pane: Feeds) ───────────────────────────
    globalDrawer: FeedsDrawer {
        modal: root.layoutMode !== 3 || Kirigami.Settings.isMobile
        drawerOpen: root.layoutMode === 3 && !Kirigami.Settings.isMobile
    }

    // ── Global Keyboard Shortcuts ──────────────────────────────────
    Shortcut {
        sequence: "R"
        enabled: root.singleKeyShortcutsEnabled
        onActivated: App.syncEngine.forceSync()
    }

    Shortcut {
        sequence: "Ctrl+1"
        onActivated: root.layoutMode = 1
    }
    Shortcut {
        sequence: "Ctrl+2"
        onActivated: root.layoutMode = 2
    }
    Shortcut {
        sequence: "Ctrl+3"
        onActivated: root.layoutMode = 3
    }

    Shortcut {
        sequence: "Alt+1"
        onActivated: App.articleListModel.filterMode = "all"
    }
    Shortcut {
        sequence: "Alt+2"
        onActivated: App.articleListModel.filterMode = "unread"
    }
    Shortcut {
        sequence: "Alt+3"
        onActivated: App.articleListModel.filterMode = "starred"
    }

    Shortcut {
        sequence: "C"
        enabled: root.singleKeyShortcutsEnabled
        onActivated: App.articleListModel.toggleContinuousFlow()
    }

    Shortcut {
        sequence: "?"
        enabled: root.singleKeyShortcutsEnabled
        onActivated: shortcutsDialog.open()
    }

    Shortcut {
        sequence: "/"
        enabled: root.singleKeyShortcutsEnabled
        onActivated: {
            if (articleViewPageInstance.visible && articleViewPageInstance.articleId !== null && !App.articleListModel.continuousFlow) {
                articleViewPageInstance.openFindBar();
            } else {
                articleListPage.openSearch();
            }
        }
    }

    Shortcut {
        sequence: "Ctrl+F"
        enabled: !settingsDialog.opened && !aboutDialog.opened && !shortcutsDialog.opened
        onActivated: articleListPage.openSearch()
    }

    Shortcut {
        sequence: "Shift+J"
        enabled: root.singleKeyShortcutsEnabled
        onActivated: {
            let nextId = App.sidebarModel.getNextCategoryId(App.articleListModel.currentCategoryId)
            if (nextId !== -1) {
                App.articleListModel.currentCategoryId = nextId
                App.articleListModel.currentFeedId = -1
            }
        }
    }
    Shortcut {
        sequence: "Shift+K"
        enabled: root.singleKeyShortcutsEnabled
        onActivated: {
            let prevId = App.sidebarModel.getPreviousCategoryId(App.articleListModel.currentCategoryId)
            if (prevId !== -1) {
                App.articleListModel.currentCategoryId = prevId
                App.articleListModel.currentFeedId = -1
            }
        }
    }

    Shortcut {
        sequence: "Shift+A"
        enabled: root.singleKeyShortcutsEnabled
        onActivated: App.articleListModel.markAllAsRead()
    }

    // ── Pre-instantiated Pages ─────────────────────────────────────
    ArticleListPage {
        id: articleListPage
        articleViewPage: articleViewPageInstance
    }

    ArticleViewPage {
        id: articleViewPageInstance
        visible: false
    }

    // ── Main Content (Middle Pane: Article List) ───────────────────
    pageStack.initialPage: articleListPage

    // Guaranteed visible progress bar overlay
    Item {
        id: syncProgressOverlay
        parent: root.overlay
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        height: 3
        z: 99999
        readonly property bool windowVisibleForAnim: root.visible && root.visibility !== Window.Minimized && Qt.application.state === Qt.ApplicationActive
        visible: App.syncEngine.isSyncing && root.visible && root.visibility !== Window.Minimized

        Rectangle {
            id: progressIndicator
            height: parent.height
            width: parent.width * 0.3
            color: Kirigami.Theme.highlightColor
            y: 0
            
            NumberAnimation on x {
                loops: Animation.Infinite
                from: -progressIndicator.width
                to: root.width
                duration: 1000
                running: App.syncEngine.isSyncing && syncProgressOverlay.windowVisibleForAnim
            }
        }
    }
}
