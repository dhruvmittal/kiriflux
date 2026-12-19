// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

QQC2.Popup {
    id: lightbox
    parent: QQC2.Overlay.overlay
    anchors.centerIn: parent
    width: parent ? parent.width : 800
    height: parent ? parent.height : 600
    modal: true
    focus: true
    padding: 0
    closePolicy: QQC2.Popup.CloseOnEscape | QQC2.Popup.CloseOnPressOutside

    property var images: []
    property int currentIndex: 0
    property real zoomFactor: 1.0
    property var imageUrlTransform: null

    readonly property var currentItem: (images && currentIndex >= 0 && currentIndex < images.length) ? images[currentIndex] : null
    readonly property string currentSrc: currentItem ? (currentItem.src || "") : ""
    readonly property string currentCaption: currentItem ? (currentItem.caption || "") : ""

    function resetScrollAndZoom() {
        lightbox.zoomFactor = 1.0;
        imgFlick.contentX = 0;
        imgFlick.contentY = 0;
    }

    function openGallery(list, startIndex) {
        if (!list || list.length === 0) return;
        lightbox.images = list;
        let idx = (startIndex !== undefined && startIndex >= 0 && startIndex < list.length) ? startIndex : 0;
        lightbox.currentIndex = idx;
        lightbox.resetScrollAndZoom();
        lightbox.open();
    }

    function openSingle(src, caption) {
        if (!src) return;
        lightbox.openGallery([{ src: src, caption: caption || "" }], 0);
    }

    function prev() {
        if (!lightbox.images || lightbox.images.length <= 1) return;
        lightbox.currentIndex = (lightbox.currentIndex - 1 + lightbox.images.length) % lightbox.images.length;
        lightbox.resetScrollAndZoom();
    }

    function next() {
        if (!lightbox.images || lightbox.images.length <= 1) return;
        lightbox.currentIndex = (lightbox.currentIndex + 1) % lightbox.images.length;
        lightbox.resetScrollAndZoom();
    }

    function toggleZoom() {
        if (lightbox.zoomFactor > 1.05) {
            lightbox.resetScrollAndZoom();
        } else {
            lightbox.zoomFactor = 2.0;
        }
    }

    function adjustZoom(delta) {
        let nextZoom = Math.max(1.0, Math.min(3.0, lightbox.zoomFactor + delta));
        if (nextZoom <= 1.01) {
            lightbox.resetScrollAndZoom();
        } else {
            lightbox.zoomFactor = nextZoom;
        }
    }

    Shortcut {
        sequence: "Left"
        enabled: lightbox.opened && lightbox.images && lightbox.images.length > 1
        onActivated: lightbox.prev()
    }

    Shortcut {
        sequence: "Right"
        enabled: lightbox.opened && lightbox.images && lightbox.images.length > 1
        onActivated: lightbox.next()
    }

    background: Rectangle {
        color: Qt.rgba(0, 0, 0, 0.88)
    }

    contentItem: Item {
        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // Top bar
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: 44
                color: Qt.rgba(0.08, 0.09, 0.10, 0.85)

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: Kirigami.Units.largeSpacing
                    anchors.rightMargin: Kirigami.Units.smallSpacing
                    spacing: Kirigami.Units.smallSpacing

                    QQC2.Label {
                        text: (lightbox.currentIndex + 1) + " / " + (lightbox.images ? lightbox.images.length : 0)
                        visible: lightbox.images && lightbox.images.length > 1
                        color: "#eff0f1"
                    }

                    Item { Layout.fillWidth: true }

                    QQC2.ToolButton {
                        text: Math.round(lightbox.zoomFactor * 100) + "%"
                        QQC2.ToolTip.text: i18n("Toggle Zoom")
                        QQC2.ToolTip.visible: hovered
                        palette.buttonText: "#eff0f1"
                        onClicked: lightbox.toggleZoom()
                    }

                    QQC2.ToolButton {
                        icon.name: "internet-services"
                        text: i18n("Open in Browser")
                        visible: lightbox.currentSrc !== ""
                        palette.buttonText: "#eff0f1"
                        onClicked: Qt.openUrlExternally(lightbox.currentSrc)
                    }

                    QQC2.ToolButton {
                        icon.name: "window-close"
                        QQC2.ToolTip.text: i18n("Close")
                        QQC2.ToolTip.visible: hovered
                        palette.buttonText: "#eff0f1"
                        onClicked: lightbox.close()
                    }
                }
            }

            // Center zoomable image stage
            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true

                Flickable {
                    id: imgFlick
                    anchors.fill: parent
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    interactive: lightbox.zoomFactor > 1.01
                    contentWidth: Math.max(width, imgContainer.width)
                    contentHeight: Math.max(height, imgContainer.height)

                    MouseArea {
                        anchors.fill: parent
                        enabled: lightbox.zoomFactor <= 1.01
                        onClicked: lightbox.close()
                    }

                    Item {
                        id: imgContainer
                        width: Math.max(imgFlick.width, Math.round(lightboxImage.fitWidth * lightbox.zoomFactor))
                        height: Math.max(imgFlick.height, Math.round(lightboxImage.fitHeight * lightbox.zoomFactor))

                        Image {
                            id: lightboxImage
                            anchors.centerIn: parent
                            asynchronous: true
                            fillMode: Image.PreserveAspectFit
                            source: lightbox.currentSrc
                                ? (lightbox.imageUrlTransform ? lightbox.imageUrlTransform(lightbox.currentSrc) : lightbox.currentSrc)
                                : ""

                            readonly property real availW: Math.max(100, imgFlick.width - 96)
                            readonly property real availH: Math.max(100, imgFlick.height - 32)
                            readonly property real imgAspect: (implicitWidth > 0 && implicitHeight > 0) ? (implicitWidth / implicitHeight) : 1.0
                            readonly property real boxAspect: availW / availH
                            readonly property real fitWidth: (imgAspect >= boxAspect) ? availW : (availH * imgAspect)
                            readonly property real fitHeight: (imgAspect >= boxAspect) ? (availW / imgAspect) : availH

                            width: Math.round(fitWidth * lightbox.zoomFactor)
                            height: Math.round(fitHeight * lightbox.zoomFactor)

                            TapHandler {
                                onDoubleTapped: lightbox.toggleZoom()
                            }

                            WheelHandler {
                                acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                                onWheel: (event) => {
                                    if (event.angleDelta.y !== 0) {
                                        lightbox.adjustZoom(event.angleDelta.y > 0 ? 0.25 : -0.25);
                                        event.accepted = true;
                                    }
                                }
                            }
                        }

                        QQC2.BusyIndicator {
                            anchors.centerIn: parent
                            running: lightboxImage.status === Image.Loading
                        }
                    }
                }

                QQC2.RoundButton {
                    anchors.left: parent.left
                    anchors.leftMargin: Kirigami.Units.largeSpacing
                    anchors.verticalCenter: parent.verticalCenter
                    icon.name: "arrow-left"
                    visible: lightbox.images && lightbox.images.length > 1
                    QQC2.ToolTip.text: i18n("Previous Image (Left)")
                    QQC2.ToolTip.visible: hovered
                    onClicked: lightbox.prev()
                }

                QQC2.RoundButton {
                    anchors.right: parent.right
                    anchors.rightMargin: Kirigami.Units.largeSpacing
                    anchors.verticalCenter: parent.verticalCenter
                    icon.name: "arrow-right"
                    visible: lightbox.images && lightbox.images.length > 1
                    QQC2.ToolTip.text: i18n("Next Image (Right)")
                    QQC2.ToolTip.visible: hovered
                    onClicked: lightbox.next()
                }
            }

            // Bottom caption bar (alt / title hover text)
            Rectangle {
                Layout.fillWidth: true
                visible: lightbox.currentCaption !== ""
                implicitHeight: captionLabel.implicitHeight + Kirigami.Units.largeSpacing * 2
                color: Qt.rgba(0.08, 0.09, 0.10, 0.90)

                QQC2.Label {
                    id: captionLabel
                    anchors.centerIn: parent
                    width: Math.min(parent.width - Kirigami.Units.largeSpacing * 6, 840)
                    text: lightbox.currentCaption
                    color: "#eff0f1"
                    wrapMode: Text.WordWrap
                    horizontalAlignment: Text.AlignHCenter
                }
            }
        }
    }
}
