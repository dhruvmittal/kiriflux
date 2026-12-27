// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Item {
    id: cardRoot

    property var articleId: null
    property int articleIndex: -1
    property string title: ""
    property var readerDoc: ({ blocks: [], gallery: [] })
    property string articleUrl: ""
    property string feedTitle: ""
    property var feedId: null
    property bool feedHasIcon: false
    property var feedIconId: ""
    property string author: ""
    property var publishedAt: null
    property string status: ""
    property bool isStarred: false
    property bool isActive: false
    property bool isLastItem: false

    property int maxFlowCardWidth: 780
    property int maxMediaWidth: 720

    property font titleFont: Qt.font({ bold: true, pointSize: 16 })
    property font infoFont: Qt.font({})
    property font textFont: Qt.font({})

    property color themedTextColor: Kirigami.Theme.textColor
    property color themedBgColor: Kirigami.Theme.backgroundColor
    readonly property bool isDarkTheme: (themedBgColor.r + themedBgColor.g + themedBgColor.b) < 1.5
    property color cardColor: isDarkTheme ? Qt.lighter(themedBgColor, 1.10) : Qt.lighter(themedBgColor, 1.05)
    property color headerBandColor: isDarkTheme ? Qt.lighter(themedBgColor, 1.22) : Qt.darker(themedBgColor, 1.03)
    property color cardBorderColor: Qt.rgba(themedTextColor.r, themedTextColor.g, themedTextColor.b, isDarkTheme ? 0.10 : 0.12)

    readonly property bool isReadCard: cardRoot.status === "read"
    readonly property bool isUnreadCard: cardRoot.status === "unread"

    // Narrow-pane card geometry (matches computeMaxImgWidth(..., isCard = true))
    readonly property int cardWidth: Math.min(cardRoot.maxFlowCardWidth, Math.max(0, cardRoot.width - Kirigami.Units.largeSpacing * 4))
    readonly property int contentWidth: cardRoot.cardWidth - 2 - Kirigami.Units.largeSpacing * 4
    readonly property int maxImgWidth: Math.max(80, Math.min(Math.floor(cardRoot.contentWidth), cardRoot.maxMediaWidth))

    signal cardClicked()
    signal starToggled()
    signal readToggled()
    signal openRequested()
    signal linkActivated(string link)
    signal linkHoverChanged(string url)
    signal imageClicked(string src)
    signal videoClicked(var videoInfo)
    signal copyRequested(string text)
    signal contextMenuRequested(Item targetText, string selectedText, string linkUrl, real x, real y)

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

    implicitHeight: cardSurface.height + Kirigami.Units.largeSpacing * 1.5 + (cardRoot.isLastItem ? Kirigami.Units.largeSpacing * 2 : 0)
    height: implicitHeight

    // Use Rectangle instead of Kirigami.ShadowedRectangle: its mediump (fp16) SDF shader quantizes borders/corners on tall cards on NVIDIA.
    Rectangle {
        id: cardSurface
        width: cardRoot.cardWidth
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: Kirigami.Units.largeSpacing * 1.5
        height: cardColumn.implicitHeight + 2
        radius: 10
        color: cardRoot.cardColor
        opacity: (!cardRoot.isActive && cardRoot.isReadCard) ? 0.68 : 1.0

        Behavior on opacity {
            NumberAnimation { duration: 160 }
        }

        Rectangle {
            anchors.fill: parent
            z: 2
            color: "transparent"
            radius: cardSurface.radius
            border.width: 1
            border.color: cardRoot.isActive ? Kirigami.Theme.highlightColor : cardRoot.cardBorderColor
        }

        TapHandler {
            acceptedButtons: Qt.LeftButton
            onTapped: (eventPoint) => {
                if (!cardRoot.isActive || eventPoint.position.y <= headerBand.height + 1) {
                    cardRoot.cardClicked();
                }
            }
        }

        ColumnLayout {
            id: cardColumn
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 1
            spacing: 0

            Rectangle {
                id: headerBand
                Layout.fillWidth: true
                implicitHeight: headerBandRow.implicitHeight + Kirigami.Units.mediumSpacing * 2
                color: cardRoot.headerBandColor
                radius: 9

                readonly property bool actionsVisible: headerHover.hovered || hoverActionStar.hovered || hoverActionRead.hovered || hoverActionOpen.hovered

                HoverHandler {
                    id: headerHover
                }

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 9
                    color: cardRoot.headerBandColor
                }

                RowLayout {
                    id: headerBandRow
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: Kirigami.Units.largeSpacing * 2
                    anchors.rightMargin: Kirigami.Units.largeSpacing * 2
                    spacing: Kirigami.Units.mediumSpacing

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Kirigami.Units.smallSpacing

                        Kirigami.Icon {
                            source: cardRoot.feedHasIcon ? ("image://kiriflux/feed-icon/" + cardRoot.feedId + "?v=" + cardRoot.feedIconId) : "rss"
                            fallback: "rss"
                            isMask: !cardRoot.feedHasIcon
                            implicitWidth: 16
                            implicitHeight: 16
                            Layout.alignment: Qt.AlignVCenter
                        }

                        QQC2.Label {
                            text: cardRoot.feedTitle
                            font: cardRoot.fontWithWeight(cardRoot.infoFont, Font.Medium)
                            elide: Text.ElideRight
                            Layout.maximumWidth: 260
                        }

                        QQC2.Label {
                            text: (cardRoot.author && cardRoot.author !== cardRoot.feedTitle) ? ("• " + cardRoot.author) : ""
                            visible: text !== ""
                            font: cardRoot.infoFont
                            opacity: 0.65
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                    }

                    RowLayout {
                        spacing: Kirigami.Units.mediumSpacing
                        opacity: headerBand.actionsVisible ? 0.0 : 1.0

                        Behavior on opacity {
                            NumberAnimation { duration: 120 }
                        }

                        QQC2.Label {
                            text: cardRoot.publishedAt ? new Date(cardRoot.publishedAt).toLocaleString(Qt.locale(), Locale.ShortFormat) : ""
                            visible: text !== ""
                            font: cardRoot.infoFont
                            opacity: 0.7
                        }

                        Kirigami.Icon {
                            source: "favorite"
                            visible: cardRoot.isStarred
                            implicitWidth: 14
                            implicitHeight: 14
                            color: Kirigami.Theme.neutralTextColor
                            Layout.alignment: Qt.AlignVCenter
                        }

                        Rectangle {
                            implicitWidth: 7
                            implicitHeight: 7
                            radius: 3.5
                            color: Kirigami.Theme.highlightColor
                            visible: cardRoot.isUnreadCard
                            Layout.alignment: Qt.AlignVCenter
                        }
                    }
                }

                // Right-edge overlay quick actions on header hover (cross-fades with date/indicators)
                Rectangle {
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.rightMargin: Kirigami.Units.largeSpacing * 2
                    implicitWidth: hoverActionsRow.implicitWidth + Kirigami.Units.smallSpacing * 2
                    width: implicitWidth
                    height: parent.height - 4
                    radius: 6
                    color: cardRoot.headerBandColor
                    opacity: headerBand.actionsVisible ? 1.0 : 0.0
                    visible: opacity > 0

                    Behavior on opacity {
                        NumberAnimation { duration: 120 }
                    }

                    RowLayout {
                        id: hoverActionsRow
                        anchors.centerIn: parent
                        spacing: 2

                        QQC2.ToolButton {
                            id: hoverActionStar
                            flat: true
                            display: QQC2.AbstractButton.IconOnly
                            icon.name: "favorite"
                            icon.width: 16
                            icon.height: 16
                            icon.color: cardRoot.isStarred ? Kirigami.Theme.neutralTextColor : Kirigami.Theme.textColor
                            QQC2.ToolTip.text: cardRoot.isStarred ? i18n("Unstar") : i18n("Star")
                            QQC2.ToolTip.visible: hovered
                            onClicked: cardRoot.starToggled()
                        }

                        QQC2.ToolButton {
                            id: hoverActionRead
                            flat: true
                            display: QQC2.AbstractButton.IconOnly
                            icon.name: cardRoot.isUnreadCard ? "mail-mark-read" : "mail-mark-unread"
                            icon.width: 16
                            icon.height: 16
                            QQC2.ToolTip.text: cardRoot.isUnreadCard ? i18n("Mark Read") : i18n("Mark Unread")
                            QQC2.ToolTip.visible: hovered
                            onClicked: cardRoot.readToggled()
                        }

                        QQC2.ToolButton {
                            id: hoverActionOpen
                            flat: true
                            display: QQC2.AbstractButton.IconOnly
                            icon.name: "globe"
                            icon.width: 16
                            icon.height: 16
                            visible: cardRoot.articleUrl !== ""
                            QQC2.ToolTip.text: i18n("Open in Browser")
                            QQC2.ToolTip.visible: hovered
                            onClicked: cardRoot.openRequested()
                        }
                    }
                }
            }

            Kirigami.Separator {
                Layout.fillWidth: true
                opacity: 0.7
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.margins: Kirigami.Units.largeSpacing * 2
                spacing: Kirigami.Units.largeSpacing

                ReaderText {
                    id: titleText
                    text: cardRoot.title
                    font: cardRoot.titleFont
                    themedTextColor: cardRoot.themedTextColor
                    onLinkHoverChanged: (url) => cardRoot.linkHoverChanged(url)
                    onPlainTextTapped: cardRoot.cardClicked()
                    onContextMenuRequested: (selectedText, linkUrl, x, y) => {
                        const pos = titleText.mapToItem(cardRoot, x, y);
                        cardRoot.contextMenuRequested(titleText, selectedText, linkUrl, pos.x, pos.y);
                    }
                }

                ReaderBlockList {
                    id: bodyBlocks
                    Layout.fillWidth: true
                    blocks: (cardRoot.readerDoc && cardRoot.readerDoc.blocks) ? cardRoot.readerDoc.blocks : []
                    articleUrl: cardRoot.articleUrl
                    textFont: cardRoot.textFont
                    themedTextColor: cardRoot.themedTextColor
                    themedBgColor: cardRoot.themedBgColor
                    maxMediaWidth: cardRoot.maxImgWidth
                    onLinkActivated: (link) => cardRoot.linkActivated(link)
                    onLinkHoverChanged: (url) => cardRoot.linkHoverChanged(url)
                    onImageClicked: (src) => cardRoot.imageClicked(src)
                    onVideoClicked: (videoInfo) => cardRoot.videoClicked(videoInfo)
                    onCopyRequested: (text) => cardRoot.copyRequested(text)
                    onBodyTapped: {
                        if (!cardRoot.isActive) {
                            cardRoot.cardClicked();
                        }
                    }
                    onContextMenuRequested: (targetText, selectedText, linkUrl, x, y) => {
                        const pos = bodyBlocks.mapToItem(cardRoot, x, y);
                        cardRoot.contextMenuRequested(targetText, selectedText, linkUrl, pos.x, pos.y);
                    }
                }
            }
        }
    }
}
