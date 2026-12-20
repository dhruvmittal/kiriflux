// SPDX-License-Identifier: GPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import QtWebEngine

QQC2.Popup {
    id: videoLightbox
    parent: QQC2.Overlay.overlay
    anchors.centerIn: parent
    width: parent ? parent.width : 800
    height: parent ? parent.height : 600
    modal: true
    focus: true
    padding: Kirigami.Units.largeSpacing * 2
    closePolicy: QQC2.Popup.CloseOnEscape | QQC2.Popup.CloseOnPressOutside

    property string videoKind: "iframe"
    property string embedUrl: ""
    property string openUrl: ""
    property string videoTitle: ""

    function escapeHtml(str) {
        return String(str || "")
            .replace(/&/g, "&amp;")
            .replace(/</g, "&lt;")
            .replace(/>/g, "&gt;")
            .replace(/"/g, "&quot;")
            .replace(/'/g, "&#39;");
    }

    function open(embedUrl, watchUrl, title, kind) {
        if (embedUrl !== undefined) {
            videoLightbox.videoKind = kind || "iframe";
            videoLightbox.embedUrl = embedUrl || "";
            videoLightbox.openUrl = (watchUrl !== undefined && watchUrl !== null && watchUrl !== "") ? watchUrl : videoLightbox.embedUrl;
            videoLightbox.videoTitle = title || "";
        }
        videoLightbox.visible = true;
    }

    background: Rectangle {
        color: Qt.rgba(0, 0, 0, 0.85)
        MouseArea {
            anchors.fill: parent
            onClicked: videoLightbox.close()
        }
    }

    contentItem: Item {
        MouseArea {
            anchors.fill: parent
            onClicked: videoLightbox.close()
        }

        Rectangle {
            id: videoFrame
            width: Math.min(parent.width, 1120)
            height: Math.min(parent.height, Math.round(width * 9 / 16) + 44)
            anchors.centerIn: parent
            color: "#111315"
            radius: 8
            clip: true

            MouseArea {
                anchors.fill: parent
                onClicked: {}
            }

            ColumnLayout {
                anchors.fill: parent
                spacing: 0

                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: 44
                    color: "#1b1e20"

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: Kirigami.Units.largeSpacing
                        anchors.rightMargin: Kirigami.Units.smallSpacing
                        spacing: Kirigami.Units.smallSpacing

                        QQC2.Label {
                            text: videoLightbox.videoTitle || i18n("Video")
                            color: "#eff0f1"
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }

                        QQC2.ToolButton {
                            text: i18n("Open in Browser")
                            icon.name: "internet-services"
                            visible: videoLightbox.openUrl !== ""
                            onClicked: {
                                Qt.openUrlExternally(videoLightbox.openUrl);
                                videoLightbox.close();
                            }
                        }

                        QQC2.ToolButton {
                            icon.name: "window-close"
                            QQC2.ToolTip.text: i18n("Close")
                            QQC2.ToolTip.visible: hovered
                            onClicked: videoLightbox.close()
                        }
                    }
                }

                Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true

                    // Lazy Loader destroys WebEngineView on close so playback/audio stop immediately.
                    Loader {
                        id: videoWebViewLoader
                        anchors.fill: parent
                        active: videoLightbox.opened && videoLightbox.embedUrl !== ""
                        sourceComponent: Component {
                            WebEngineView {
                                id: lightboxWebView
                                backgroundColor: "#000000"
                                settings.javascriptEnabled: true
                                settings.pluginsEnabled: false
                                settings.playbackRequiresUserGesture: false
                                settings.fullScreenSupportEnabled: true

                                Component.onCompleted: {
                                    let src = videoLightbox.escapeHtml(videoLightbox.embedUrl);
                                    if (videoLightbox.videoKind === "html5") {
                                        let html = "<!DOCTYPE html><html><head><style>html,body{margin:0;padding:0;width:100%;height:100%;background:#000;overflow:hidden;display:flex;align-items:center;justify-content:center;}video{width:100%;height:100%;background:#000;}</style></head><body>"
                                            + "<video controls autoplay playsinline src=\"" + src + "\"></video>"
                                            + "</body></html>";
                                        loadHtml(html, videoLightbox.openUrl || videoLightbox.embedUrl);
                                    } else {
                                        // Wrap iframe embeds in a document with an https baseUrl + referrer policy
                                        // so YouTube receives a valid HTTP Referer (avoids Error 153).
                                        let html = "<!DOCTYPE html><html><head>"
                                            + "<meta name=\"referrer\" content=\"strict-origin-when-cross-origin\">"
                                            + "<style>html,body{margin:0;padding:0;width:100%;height:100%;background:#000;overflow:hidden;}iframe{border:0;width:100%;height:100%;}</style>"
                                            + "</head><body>"
                                            + "<iframe src=\"" + src + "\" referrerpolicy=\"strict-origin-when-cross-origin\" "
                                            + "allow=\"autoplay; fullscreen; encrypted-media; picture-in-picture\" allowfullscreen></iframe>"
                                            + "</body></html>";
                                        loadHtml(html, "https://kiriflux.kde.org/");
                                    }
                                }

                                onFullScreenRequested: (request) => request.accept()

                                onNavigationRequested: (request) => {
                                    if (request.navigationType === WebEngineNavigationRequest.LinkClickedNavigation) {
                                        Qt.openUrlExternally(request.url);
                                        request.action = WebEngineNavigationRequest.IgnoreRequest;
                                    } else {
                                        request.action = WebEngineNavigationRequest.AcceptRequest;
                                    }
                                }

                                QQC2.BusyIndicator {
                                    anchors.centerIn: parent
                                    running: lightboxWebView.loading
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
