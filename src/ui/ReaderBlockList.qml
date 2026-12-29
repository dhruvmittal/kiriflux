// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Column {
    id: root

    property var blocks: []
    property string articleUrl: ""
    property font textFont: Kirigami.Theme.defaultFont
    property color themedTextColor: Kirigami.Theme.textColor
    property color themedBgColor: Kirigami.Theme.backgroundColor
    property color themedHighlightColor: Kirigami.Theme.highlightColor
    property bool isDarkTheme: (themedBgColor.r + themedBgColor.g + themedBgColor.b) < 1.5
    property int maxMediaWidth: 720

    signal linkActivated(string link)
    signal linkHoverChanged(string url)
    signal imageClicked(string src)
    signal videoClicked(var videoInfo)
    signal copyRequested(string text)
    signal contextMenuRequested(Item targetText, string selectedText, string linkUrl, real x, real y)
    signal bodyTapped()

    spacing: Kirigami.Units.mediumSpacing

    function searchableTextItems() {
        let items = [];
        for (let i = 0; i < blockRepeater.count; ++i) {
            let loader = blockRepeater.itemAt(i);
            if (!loader || !loader.item) continue;
            if (typeof loader.item.getText === "function") {
                items.push(loader.item);
            } else if ("textItem" in loader.item && loader.item.textItem && typeof loader.item.textItem.getText === "function") {
                items.push(loader.item.textItem);
            }
        }
        return items;
    }

    Repeater {
        id: blockRepeater
        model: root.blocks

        delegate: Loader {
            id: blockLoader
            width: root.width
            readonly property var blockData: modelData
            sourceComponent: {
                if (!modelData || !modelData.type) return null;
                switch (modelData.type) {
                case "richtext": return richTextComponent;
                case "image": return imageComponent;
                case "code": return codeComponent;
                case "video": return videoComponent;
                case "table": return tableComponent;
                default: return null;
                }
            }
            onLoaded: {
                if (item && "blockData" in item) {
                    item.blockData = modelData;
                }
            }
        }
    }

    Component {
        id: richTextComponent
        ReaderText {
            id: rt
            property var blockData: null
            width: root.width
            textFormat: TextEdit.RichText
            baseUrl: root.articleUrl
            font: root.textFont
            text: (blockData && blockData.html) ? blockData.html : ""
            themedTextColor: root.themedTextColor
            onLinkActivated: (link) => root.linkActivated(link)
            onLinkHoverChanged: (url) => root.linkHoverChanged(url)
            onPlainTextTapped: root.bodyTapped()
            onContextMenuRequested: (selectedText, linkUrl, x, y) => {
                const pos = rt.mapToItem(root, x, y);
                root.contextMenuRequested(rt, selectedText, linkUrl, pos.x, pos.y);
            }
        }
    }

    Component {
        id: imageComponent
        Column {
            id: imgBlock
            property var blockData: null
            width: root.width
            spacing: Kirigami.Units.smallSpacing

            readonly property int intrinsicW: (blockData && blockData.intrinsicWidth > 0) ? blockData.intrinsicWidth : 0
            readonly property int intrinsicH: (blockData && blockData.intrinsicHeight > 0) ? blockData.intrinsicHeight : 0
            readonly property string imgSrc: (blockData && blockData.src) ? blockData.src : ""
            readonly property string imgCaption: (blockData && blockData.caption) ? blockData.caption : ""

            Image {
                id: nativeImg
                anchors.horizontalCenter: parent.horizontalCenter
                asynchronous: true
                fillMode: Image.PreserveAspectFit
                source: (imgBlock.blockData && imgBlock.blockData.providerUrl) ? imgBlock.blockData.providerUrl : ""

                width: {
                    const maxW = Math.max(80, Math.min(root.width, root.maxMediaWidth));
                    if (imgBlock.intrinsicW > 0) {
                        return Math.min(maxW, imgBlock.intrinsicW);
                    }
                    if (status === Image.Ready && implicitWidth > 0) {
                        return Math.min(maxW, implicitWidth);
                    }
                    return maxW;
                }
                height: {
                    if (imgBlock.intrinsicW > 0 && imgBlock.intrinsicH > 0) {
                        return Math.round(width * imgBlock.intrinsicH / imgBlock.intrinsicW);
                    }
                    if (status === Image.Ready && implicitWidth > 0) {
                        return Math.round(width * implicitHeight / implicitWidth);
                    }
                    if (status === Image.Loading && source !== "") {
                        return Math.min(Math.round(width * 0.45), 260);
                    }
                    return 0;
                }

                TapHandler {
                    gesturePolicy: TapHandler.ReleaseWithinBounds
                    onTapped: {
                        if (imgBlock.imgSrc !== "") {
                            root.imageClicked(imgBlock.imgSrc);
                        }
                    }
                }

                HoverHandler {
                    cursorShape: Qt.PointingHandCursor
                    onHoveredChanged: {
                        root.linkHoverChanged(hovered ? imgBlock.imgSrc : "");
                    }
                }

                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.RightButton
                    onClicked: (mouse) => {
                        const pos = nativeImg.mapToItem(root, mouse.x, mouse.y);
                        root.contextMenuRequested(null, "", "kiriflux-img:" + encodeURIComponent(imgBlock.imgSrc), pos.x, pos.y);
                    }
                }
            }

            QQC2.Label {
                anchors.horizontalCenter: parent.horizontalCenter
                width: Math.min(parent.width, nativeImg.width > 0 ? nativeImg.width : parent.width)
                visible: imgBlock.imgCaption !== ""
                text: imgBlock.imgCaption
                wrapMode: Text.WordWrap
                horizontalAlignment: Text.AlignHCenter
                opacity: 0.72
                font.pointSize: Kirigami.Theme.smallFont.pointSize
                color: root.themedTextColor
            }
        }
    }

    Component {
        id: codeComponent
        Rectangle {
            id: codeCard
            property var blockData: null
            width: root.width
            implicitHeight: codeCol.implicitHeight
            height: implicitHeight
            radius: 6
            color: root.isDarkTheme
                ? Qt.rgba(root.themedTextColor.r, root.themedTextColor.g, root.themedTextColor.b, 0.08)
                : Qt.rgba(root.themedTextColor.r, root.themedTextColor.g, root.themedTextColor.b, 0.05)
            border.width: 1
            border.color: Qt.rgba(root.themedTextColor.r, root.themedTextColor.g, root.themedTextColor.b, root.isDarkTheme ? 0.14 : 0.12)
            clip: true

            readonly property string rawCode: (blockData && blockData.rawCode) ? blockData.rawCode : ""
            readonly property string language: (blockData && blockData.language) ? blockData.language : ""
            property alias textItem: codeText

            Column {
                id: codeCol
                width: parent.width

                Rectangle {
                    width: parent.width
                    height: 30
                    color: Qt.rgba(root.themedTextColor.r, root.themedTextColor.g, root.themedTextColor.b, root.isDarkTheme ? 0.06 : 0.04)

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: Kirigami.Units.largeSpacing
                        anchors.rightMargin: Kirigami.Units.smallSpacing

                        QQC2.Label {
                            text: codeCard.language !== "" ? codeCard.language : i18n("Code")
                            opacity: 0.7
                            font.pointSize: Kirigami.Theme.smallFont.pointSize
                            color: root.themedTextColor
                            Layout.fillWidth: true
                        }

                        QQC2.ToolButton {
                            flat: true
                            display: QQC2.AbstractButton.TextBesideIcon
                            text: i18n("Copy")
                            icon.name: "edit-copy"
                            icon.width: 14
                            icon.height: 14
                            font.pointSize: Kirigami.Theme.smallFont.pointSize
                            onClicked: root.copyRequested(codeCard.rawCode)
                        }
                    }
                }

                Kirigami.Separator {
                    width: parent.width
                }

                Flickable {
                    id: codeFlick
                    width: parent.width
                    height: Math.max(24, codeText.implicitHeight + Kirigami.Units.largeSpacing * 2)
                    contentWidth: Math.max(width, codeText.implicitWidth + Kirigami.Units.largeSpacing * 2)
                    contentHeight: height
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds

                    TextEdit {
                        id: codeText
                        x: Kirigami.Units.largeSpacing
                        y: Kirigami.Units.largeSpacing
                        readOnly: true
                        selectByMouse: true
                        persistentSelection: true
                        activeFocusOnTab: false
                        cursorVisible: false
                        wrapMode: TextEdit.NoWrap
                        textFormat: TextEdit.RichText
                        font.family: "monospace"
                        font.pixelSize: Math.max(12, (root.textFont.pixelSize > 0 ? root.textFont.pixelSize : 15) - 1)
                        color: root.themedTextColor
                        selectionColor: root.themedHighlightColor
                        selectedTextColor: Kirigami.Theme.highlightedTextColor
                        text: (codeCard.blockData && codeCard.blockData.html)
                            ? ("<pre style=\"margin:0; font-family:monospace;\">" + codeCard.blockData.html + "</pre>")
                            : ""

                        TapHandler {
                            acceptedButtons: Qt.LeftButton
                            onTapped: {
                                if (tapCount === 1 && codeText.selectedText === "") {
                                    root.bodyTapped();
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    Component {
        id: videoComponent
        Item {
            id: videoBlock
            property var blockData: null
            width: root.width
            implicitHeight: videoCard.height
            height: implicitHeight

            readonly property string embedUrl: (blockData && blockData.embedUrl) ? blockData.embedUrl : ""
            readonly property string openUrl: (blockData && blockData.openUrl) ? blockData.openUrl : embedUrl
            readonly property string thumbUrl: (blockData && blockData.thumbUrl) ? blockData.thumbUrl : ""
            readonly property string videoLabel: (blockData && blockData.label) ? blockData.label : i18n("Play Video")

            Rectangle {
                id: videoCard
                anchors.horizontalCenter: parent.horizontalCenter
                width: Math.max(80, Math.min(root.width, root.maxMediaWidth))
                height: videoCol.implicitHeight
                radius: 8
                color: "#181a1c"
                border.width: 1
                border.color: "#444"
                clip: true

                Column {
                    id: videoCol
                    width: parent.width

                    Image {
                        width: parent.width
                        height: (visible && status === Image.Ready && implicitWidth > 0)
                            ? Math.round(width * implicitHeight / implicitWidth)
                            : (visible ? Math.round(width * 9 / 16) : 0)
                        visible: videoBlock.thumbUrl !== ""
                        source: videoBlock.thumbUrl
                        asynchronous: true
                        fillMode: Image.PreserveAspectCrop
                    }

                    Rectangle {
                        width: parent.width
                        height: playLabel.implicitHeight + Kirigami.Units.largeSpacing * 1.5
                        color: "#232629"

                        QQC2.Label {
                            id: playLabel
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.leftMargin: Kirigami.Units.largeSpacing * 1.5
                            anchors.rightMargin: Kirigami.Units.largeSpacing * 1.5
                            text: "▶  " + videoBlock.videoLabel
                            color: "#eff0f1"
                            font.bold: true
                            elide: Text.ElideRight
                        }
                    }
                }

                TapHandler {
                    gesturePolicy: TapHandler.ReleaseWithinBounds
                    onTapped: {
                        if (videoBlock.blockData) {
                            root.videoClicked(videoBlock.blockData);
                        }
                    }
                }

                HoverHandler {
                    cursorShape: Qt.PointingHandCursor
                    onHoveredChanged: {
                        root.linkHoverChanged(hovered ? videoBlock.openUrl : "");
                    }
                }

                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.RightButton
                    onClicked: (mouse) => {
                        if (videoBlock.blockData) {
                            const payload = JSON.stringify({
                                kind: videoBlock.blockData.videoKind || "iframe",
                                embedUrl: videoBlock.embedUrl,
                                openUrl: videoBlock.openUrl,
                                title: videoBlock.blockData.title || ""
                            });
                            const pos = videoCard.mapToItem(root, mouse.x, mouse.y);
                            root.contextMenuRequested(null, "", "kiriflux-video:" + encodeURIComponent(payload), pos.x, pos.y);
                        }
                    }
                }
            }
        }
    }

    Component {
        id: tableComponent
        Flickable {
            id: tableFlick
            property var blockData: null
            width: root.width
            implicitHeight: tableText.implicitHeight
            height: implicitHeight
            contentWidth: Math.max(width, tableText.implicitWidth)
            contentHeight: height
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            ReaderText {
                id: tableText
                width: Math.max(tableFlick.width, implicitWidth)
                wrapMode: TextEdit.NoWrap
                textFormat: TextEdit.RichText
                baseUrl: root.articleUrl
                font: root.textFont
                themedTextColor: root.themedTextColor
                text: (tableFlick.blockData && tableFlick.blockData.html) ? tableFlick.blockData.html : ""
                onLinkActivated: (link) => root.linkActivated(link)
                onLinkHoverChanged: (url) => root.linkHoverChanged(url)
                onPlainTextTapped: root.bodyTapped()
                onContextMenuRequested: (selectedText, linkUrl, x, y) => {
                    const pos = tableText.mapToItem(root, x, y);
                    root.contextMenuRequested(tableText, selectedText, linkUrl, pos.x, pos.y);
                }
            }
        }
    }
}
