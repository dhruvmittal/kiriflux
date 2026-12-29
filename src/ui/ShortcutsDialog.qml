// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

QQC2.Dialog {
    id: root
    title: i18n("Keyboard Shortcuts")
    modal: true
    standardButtons: QQC2.Dialog.Close
    width: Math.min(parent ? parent.width * 0.9 : 620, 620)
    height: Math.min(parent ? parent.height * 0.85 : 520, implicitHeight)
    anchors.centerIn: parent

    readonly property var groups: [
        {
            heading: i18n("Navigation"),
            items: [
                { label: i18n("Next / Previous article"), key: "J / K" },
                { label: i18n("Next / Previous category"), key: "Shift+J / K" },
                { label: i18n("Scroll down / up"), key: "Space / Shift+Space" },
                { label: i18n("Find in article"), key: "/" },
                { label: i18n("Next / Previous match"), key: "N / Shift+N" },
                { label: i18n("Search articles"), key: "Ctrl+F" }
            ]
        },
        {
            heading: i18n("Reading & Triage"),
            items: [
                { label: i18n("Mark read / unread"), key: "M" },
                { label: i18n("Star / unstar"), key: "S" },
                { label: i18n("Fetch full content"), key: "D" },
                { label: i18n("Save to integration"), key: "E" },
                { label: i18n("Open in browser"), key: "F" },
                { label: i18n("Mark all read"), key: "Shift+A" }
            ]
        },
        {
            heading: i18n("View & Sync"),
            items: [
                { label: i18n("Toggle Continuous Flow"), key: "C" },
                { label: i18n("1 / 2 / 3 column layout"), key: "Ctrl+1 / 2 / 3" },
                { label: i18n("Sync now"), key: "R" },
                { label: i18n("Preferences"), key: "Ctrl+," }
            ]
        },
        {
            heading: i18n("Filter & Lightbox"),
            items: [
                { label: i18n("All / Unread / Starred"), key: "Alt+1 / 2 / 3" },
                { label: i18n("Previous / Next image"), key: "← / →" },
                { label: i18n("Close popup / search"), key: "Esc" },
                { label: i18n("Keyboard shortcuts"), key: "?" }
            ]
        }
    ]

    contentItem: QQC2.ScrollView {
        id: scroll
        clip: true
        contentWidth: availableWidth
        QQC2.ScrollBar.horizontal.policy: QQC2.ScrollBar.AlwaysOff

        GridLayout {
            width: scroll.availableWidth
            columns: width >= 500 ? 2 : 1
            columnSpacing: Kirigami.Units.largeSpacing * 3
            rowSpacing: Kirigami.Units.largeSpacing * 2

            Repeater {
                model: root.groups
                delegate: ColumnLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignTop
                    spacing: Kirigami.Units.smallSpacing

                    QQC2.Label {
                        text: modelData.heading
                        font.bold: true
                        color: Kirigami.Theme.highlightColor
                        Layout.fillWidth: true
                    }

                    Kirigami.Separator { Layout.fillWidth: true }

                    Repeater {
                        model: modelData.items
                        delegate: RowLayout {
                            required property var modelData
                            Layout.fillWidth: true
                            spacing: Kirigami.Units.largeSpacing

                            QQC2.Label {
                                text: modelData.label
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                            }

                            Rectangle {
                                implicitWidth: keyLabel.implicitWidth + Kirigami.Units.largeSpacing
                                implicitHeight: keyLabel.implicitHeight + Kirigami.Units.smallSpacing
                                radius: 4
                                color: Kirigami.Theme.alternateBackgroundColor
                                border.width: 1
                                border.color: Qt.rgba(Kirigami.Theme.textColor.r, Kirigami.Theme.textColor.g, Kirigami.Theme.textColor.b, 0.2)

                                QQC2.Label {
                                    id: keyLabel
                                    anchors.centerIn: parent
                                    text: modelData.key
                                    font.family: "monospace"
                                    font.pointSize: Math.max(8, Kirigami.Theme.smallFont.pointSize)
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
