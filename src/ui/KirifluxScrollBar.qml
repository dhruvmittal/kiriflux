// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami

QQC2.ScrollBar {
    id: control

    property bool wheelRevealed: false

    function reveal() {
        if (control.size < 1.0) {
            control.wheelRevealed = true;
            hideTimer.restart();
        }
    }

    policy: QQC2.ScrollBar.AsNeeded
    hoverEnabled: true
    implicitWidth: 12
    minimumSize: 0.06
    padding: 0

    Timer {
        id: hideTimer
        interval: 900
        repeat: false
        onTriggered: control.wheelRevealed = false
    }

    background: Item {}

    contentItem: Item {
        implicitWidth: 12
        implicitHeight: 32

        Rectangle {
            id: pill
            width: (control.hovered || control.pressed) ? 7 : 4
            anchors.right: parent.right
            anchors.rightMargin: (control.hovered || control.pressed) ? 2 : 3
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.topMargin: 3
            anchors.bottomMargin: 3
            radius: width / 2
            visible: control.size < 1.0
            opacity: (control.size < 1.0 && (control.wheelRevealed || control.hovered || control.pressed)) ? 1.0 : 0.0
            color: control.pressed
                ? Kirigami.Theme.highlightColor
                : Qt.rgba(
                    Kirigami.Theme.textColor.r,
                    Kirigami.Theme.textColor.g,
                    Kirigami.Theme.textColor.b,
                    control.hovered ? 0.55 : 0.35
                )

            Behavior on width {
                NumberAnimation { duration: 140; easing.type: Easing.OutCubic }
            }
            Behavior on anchors.rightMargin {
                NumberAnimation { duration: 140; easing.type: Easing.OutCubic }
            }
            Behavior on opacity {
                NumberAnimation { duration: 180; easing.type: Easing.OutCubic }
            }
            Behavior on color {
                ColorAnimation { duration: 140 }
            }
        }
    }
}
