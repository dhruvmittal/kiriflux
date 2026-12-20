// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

TextEdit {
    id: readerText

    property color themedTextColor: Kirigami.Theme.textColor
    property string hoveredLinkUrl: ""

    signal linkHoverChanged(string url)
    signal contextMenuRequested(string selectedText, string linkUrl, real x, real y)

    readOnly: true
    selectByMouse: true
    activeFocusOnTab: false
    cursorVisible: false
    selectionColor: Kirigami.Theme.highlightColor
    selectedTextColor: Kirigami.Theme.highlightedTextColor
    color: readerText.themedTextColor
    wrapMode: TextEdit.WordWrap
    clip: true
    Layout.fillWidth: true

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.RightButton
        onClicked: (mouse) => {
            readerText.contextMenuRequested(
                readerText.selectedText,
                readerText.linkAt(mouse.x, mouse.y),
                mouse.x,
                mouse.y
            );
        }
    }

    onLinkHovered: (link) => {
        let urlStr = String(link || "");
        readerText.hoveredLinkUrl = urlStr;
        readerText.linkHoverChanged(urlStr);
    }

    HoverHandler {
        cursorShape: (readerText.linkAt(point.position.x, point.position.y) !== "") ? Qt.PointingHandCursor : Qt.IBeamCursor
        onHoveredChanged: {
            if (!hovered && readerText.hoveredLinkUrl !== "") {
                readerText.hoveredLinkUrl = "";
                readerText.linkHoverChanged("");
            }
        }
    }
}
