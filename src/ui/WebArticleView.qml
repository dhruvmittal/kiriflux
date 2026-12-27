// SPDX-License-Identifier: GPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Window
import org.kde.kirigami as Kirigami
import QtWebEngine

Item {
    id: webViewRoot

    // Avoid WebEngineView.settings shadowing the context "settings" object
    required property var appSettings
    property bool active: false

    property string articleTitle: ""
    property string articleContent: ""
    property string feedTitle: ""
    property string author: ""
    property var publishedAt: null
    property string articleMetadata: ""
    property string articleUrl: ""

    property color themedTextColor: Kirigami.Theme.textColor
    property color themedBgColor: Kirigami.Theme.backgroundColor
    property color themedAlternateBgColor: Kirigami.Theme.alternateBackgroundColor
    property color themedHighlightColor: Kirigami.Theme.highlightColor
    property color themedFocusColor: Kirigami.Theme.focusColor
    property real fontZoom: 1.0

    property string hoveredLinkUrl: ""

    signal linkHovered(string url)
    signal contentUpdateRequested()
    signal themeUpdateRequested()
    signal scrollByPageRequested(real direction)
    signal findRequested(string query, bool caseSensitive, bool backward)
    signal findResultChanged(int current, int total)

    function colorToCss(c) {
        return "rgba(" + Math.floor(c.r * 255) + "," + Math.floor(c.g * 255) + "," + Math.floor(c.b * 255) + "," + c.a + ")";
    }

    function fontSizeCss(f, fallback) {
        let zoom = (webViewRoot.fontZoom > 0) ? webViewRoot.fontZoom : 1.0;
        if (!f) {
            let m = String(fallback).match(/^([0-9.]+)(px|pt)$/);
            if (m) {
                return (parseFloat(m[1]) * zoom) + m[2];
            }
            return fallback;
        }
        if (f.pixelSize > 0) return (f.pixelSize * zoom) + "px";
        if (f.pointSize > 0) return (f.pointSize * zoom) + "pt";
        return fallback;
    }

    function formatMetadata() {
        if (webViewRoot.articleMetadata !== "") {
            return webViewRoot.articleMetadata;
        }
        let dateStr = webViewRoot.publishedAt ? new Date(webViewRoot.publishedAt).toLocaleString(Qt.locale(), Locale.ShortFormat) : "";
        let parts = [];
        if (webViewRoot.feedTitle) parts.push(webViewRoot.feedTitle);
        if (webViewRoot.author) parts.push(webViewRoot.author);
        if (dateStr) parts.push(dateStr);
        return parts.join(" • ");
    }

    function updateContent() {
        if (webViewLoader.item) {
            webViewRoot.contentUpdateRequested();
        }
    }

    function updateTheme() {
        if (webViewLoader.item) {
            webViewRoot.themeUpdateRequested();
        }
    }

    function scrollByPage(direction) {
        if (!webViewLoader.item) return;
        let dir = (direction === undefined || direction === null) ? 1 : direction;
        if (dir === 0) return;
        webViewRoot.scrollByPageRequested(dir);
    }

    function runFind(query, caseSensitive, backward) {
        if (!webViewLoader.item) return;
        webViewRoot.findRequested(query || "", Boolean(caseSensitive), Boolean(backward));
    }

    function clearFind() {
        if (!webViewLoader.item) return;
        webViewRoot.findRequested("", false, false);
    }

    onActiveChanged: {
        if (!active && webViewRoot.hoveredLinkUrl !== "") {
            webViewRoot.hoveredLinkUrl = "";
            webViewRoot.linkHovered("");
        }
    }

    onFontZoomChanged: webViewRoot.updateTheme()
    onThemedTextColorChanged: webViewRoot.updateTheme()
    onThemedBgColorChanged: webViewRoot.updateTheme()
    onThemedAlternateBgColorChanged: webViewRoot.updateTheme()
    onThemedHighlightColorChanged: webViewRoot.updateTheme()
    onThemedFocusColorChanged: webViewRoot.updateTheme()

    Loader {
        id: webViewLoader
        anchors.fill: parent
        active: webViewRoot.active
        sourceComponent: Component {
            WebEngineView {
                id: articleWebView
                backgroundColor: webViewRoot.themedBgColor

                settings.pluginsEnabled: false
                settings.javascriptEnabled: true

                lifecycleState: (!webViewRoot.visible || (webViewRoot.Window.window && webViewRoot.Window.window.visibility === Window.Minimized))
                    ? WebEngineView.LifecycleState.Frozen
                    : WebEngineView.LifecycleState.Active

                property bool webViewReady: false

                onLinkHovered: (hoveredUrl) => {
                    let urlStr = String(hoveredUrl || "");
                    webViewRoot.hoveredLinkUrl = urlStr;
                    webViewRoot.linkHovered(urlStr);
                }

                onNavigationRequested: function(request) {
                    if (request.navigationType === WebEngineNavigationRequest.LinkClickedNavigation) {
                        Qt.openUrlExternally(request.url);
                        request.action = WebEngineNavigationRequest.IgnoreRequest;
                    } else {
                        request.action = WebEngineNavigationRequest.AcceptRequest;
                    }
                }

                onLoadingChanged: (loadingInfo) => {
                    if (loadingInfo.status === WebEngineView.LoadSucceededStatus) {
                        if (!webViewReady) {
                            webViewReady = true;
                            updateTheme();
                            updateContent();
                        }
                        runJavaScript("window.scrollTo(0, 0);");
                    }
                }

                property var loadTemplate: function() {
                    let html = `
                        <html>
                        <head>
                            <style>
                                :root { 
                                    color-scheme: var(--color-scheme);
                                    --color-scheme: light;
                                    --text-color: #000;
                                    --bg-color: #fff;
                                    --alt-bg-color: #eee;
                                    --highlight-color: #3daee9;
                                    --focus-color: #3daee9;
                                    --body-font-family: serif;
                                    --body-font-size: 16px;
                                    --body-font-weight: normal;
                                    --body-font-style: normal;
                                    --title-font-family: sans-serif;
                                    --title-font-size: 18pt;
                                    --title-font-weight: bold;
                                    --title-font-style: normal;
                                    --meta-font-family: sans-serif;
                                    --meta-font-size: 10pt;
                                    --meta-font-weight: normal;
                                    --meta-font-style: normal;
                                }
                                body {
                                    font-family: var(--body-font-family), serif;
                                    font-size: var(--body-font-size);
                                    font-weight: var(--body-font-weight);
                                    font-style: var(--body-font-style);
                                    padding: 40px; line-height: 1.6;
                                    color: var(--text-color) !important; background-color: var(--bg-color) !important;
                                    margin: 0 auto; max-width: 800px;
                                }
                                .header { margin-bottom: 24px; border-bottom: 1px solid color-mix(in srgb, var(--text-color) 18%, transparent); padding-bottom: 16px; }
                                .title {
                                    font-family: var(--title-font-family), sans-serif;
                                    font-size: var(--title-font-size);
                                    font-weight: var(--title-font-weight);
                                    font-style: var(--title-font-style);
                                    line-height: 1.2; margin-bottom: 15px; color: var(--text-color);
                                }
                                .meta {
                                    font-family: var(--meta-font-family), sans-serif;
                                    font-size: var(--meta-font-size);
                                    font-weight: var(--meta-font-weight);
                                    font-style: var(--meta-font-style);
                                    opacity: 0.7; color: var(--text-color);
                                }
                                img { 
                                    max-width: 100% !important; 
                                    height: auto !important; 
                                    border-radius: 8px; 
                                    margin: 20px 0; 
                                    background-color: var(--alt-bg-color);
                                    transition: opacity 0.3s ease-in;
                                }
                                pre {
                                    background-color: var(--alt-bg-color) !important; padding: 15px; border-radius: 8px;
                                    overflow-x: auto; color: var(--text-color) !important;
                                    font-family: 'Fira Code', 'Cascadia Code', monospace; font-size: 14px;
                                }
                                code { font-family: monospace; background-color: var(--alt-bg-color); padding: 2px 4px; border-radius: 4px; }
                                a { color: var(--text-color) !important; font-weight: bold !important; text-decoration: none !important; border-bottom: 1px solid var(--highlight-color); }
                                a:hover { background-color: var(--highlight-color); color: var(--bg-color) !important; }
                                blockquote {
                                    border-left: 5px solid var(--focus-color); margin: 20px 0; padding: 10px 20px;
                                    background-color: var(--alt-bg-color); font-style: italic; border-radius: 0 8px 8px 0;
                                }
                                ::-webkit-scrollbar { width: 10px; height: 10px; }
                                ::-webkit-scrollbar-track { background: transparent; }
                                ::-webkit-scrollbar-thumb {
                                    background: var(--text-color); opacity: 0.2; border-radius: 5px;
                                    border: 3px solid transparent; background-clip: content-box;
                                }
                                ::-webkit-scrollbar-thumb:hover { background: var(--highlight-color); background-clip: content-box; }
                                p, div, span, h1, h2, h3, h4, h5, h6, li { color: var(--text-color) !important; }
                            </style>
                        </head>
                        <body>
                            <div class="header">
                                <div class="title" id="article-title"></div>
                                <div class="meta" id="article-meta"></div>
                            </div>
                            <div class="content" id="article-content">
                                <div style="display:flex; justify-content:center; align-items:center; height:50vh; color:#888;">Loading...</div>
                            </div>
                        </body>
                        </html>
                    `;
                    loadHtml(html);
                }

                property var updateTheme: function() {
                    let textColor = webViewRoot.themedTextColor;
                    let bgColor = webViewRoot.themedBgColor;
                    let alternateBgColor = webViewRoot.themedAlternateBgColor;
                    let highlightColor = webViewRoot.themedHighlightColor;
                    let focusColor = webViewRoot.themedFocusColor;

                    let isDark = (Application.styleHints.colorScheme === Qt.Dark) || 
                                 (Kirigami.Theme.backgroundColor.r + Kirigami.Theme.backgroundColor.g + Kirigami.Theme.backgroundColor.b) < 1.5;

                    let textCss = "";
                    let bgCss = "";
                    let altBgCss = "";
                    let highlightCss = "";
                    let focusCss = "";

                    if (Math.abs(textColor.r - bgColor.r) < 0.05 && 
                        Math.abs(textColor.g - bgColor.g) < 0.05 && 
                        Math.abs(textColor.b - bgColor.b) < 0.05) {
                        if (isDark) {
                            textCss = "#ffffff"; bgCss = "#2a2e32"; altBgCss = "#31363b";
                            highlightCss = "#3daee9"; focusCss = "#3daee9";
                        } else {
                            textCss = "#000000"; bgCss = "#ffffff"; altBgCss = "#eff0f1";
                            highlightCss = "#3daee9"; focusCss = "#3daee9";
                        }
                    } else {
                        textCss = webViewRoot.colorToCss(textColor);
                        bgCss = webViewRoot.colorToCss(bgColor);
                        altBgCss = webViewRoot.colorToCss(alternateBgColor);
                        highlightCss = webViewRoot.colorToCss(highlightColor);
                        focusCss = webViewRoot.colorToCss(focusColor);
                    }

                    if (!webViewReady) return;

                    let colorScheme = isDark ? 'dark' : 'light';
                    let bodyFont = webViewRoot.appSettings ? webViewRoot.appSettings.articleViewTextFont : null;
                    let titleFont = webViewRoot.appSettings ? webViewRoot.appSettings.articleViewTitleFont : null;
                    let infoFont = webViewRoot.appSettings ? webViewRoot.appSettings.articleViewInfoFont : null;

                    runJavaScript(`
                        let s = document.documentElement.style;
                        s.setProperty('--color-scheme', ${JSON.stringify(colorScheme)});
                        s.setProperty('--text-color', ${JSON.stringify(textCss)});
                        s.setProperty('--bg-color', ${JSON.stringify(bgCss)});
                        s.setProperty('--alt-bg-color', ${JSON.stringify(altBgCss)});
                        s.setProperty('--highlight-color', ${JSON.stringify(highlightCss)});
                        s.setProperty('--focus-color', ${JSON.stringify(focusCss)});
                        s.setProperty('--body-font-family', ${JSON.stringify(bodyFont ? bodyFont.family : "serif")});
                        s.setProperty('--body-font-size', ${JSON.stringify(webViewRoot.fontSizeCss(bodyFont, "16px"))});
                        s.setProperty('--body-font-weight', ${JSON.stringify(String(bodyFont ? bodyFont.weight : 400))});
                        s.setProperty('--body-font-style', ${JSON.stringify(bodyFont && bodyFont.italic ? "italic" : "normal")});
                        s.setProperty('--title-font-family', ${JSON.stringify(titleFont ? titleFont.family : "sans-serif")});
                        s.setProperty('--title-font-size', ${JSON.stringify(webViewRoot.fontSizeCss(titleFont, "18pt"))});
                        s.setProperty('--title-font-weight', ${JSON.stringify(String(titleFont ? titleFont.weight : 700))});
                        s.setProperty('--title-font-style', ${JSON.stringify(titleFont && titleFont.italic ? "italic" : "normal")});
                        s.setProperty('--meta-font-family', ${JSON.stringify(infoFont ? infoFont.family : "sans-serif")});
                        s.setProperty('--meta-font-size', ${JSON.stringify(webViewRoot.fontSizeCss(infoFont, "10pt"))});
                        s.setProperty('--meta-font-weight', ${JSON.stringify(String(infoFont ? infoFont.weight : 400))});
                        s.setProperty('--meta-font-style', ${JSON.stringify(infoFont && infoFont.italic ? "italic" : "normal")});
                    `);
                }

                Connections {
                    target: webViewRoot
                    function onContentUpdateRequested() {
                        articleWebView.updateContent();
                    }
                    function onThemeUpdateRequested() {
                        articleWebView.updateTheme();
                    }
                    function onScrollByPageRequested(direction) {
                        let sign = direction < 0 ? "-" : "";
                        let mult = Math.abs(direction);
                        if (mult === 1) {
                            articleWebView.runJavaScript("window.scrollBy(0, " + sign + "window.innerHeight);");
                        } else {
                            articleWebView.runJavaScript("window.scrollBy(0, " + sign + mult + " * window.innerHeight);");
                        }
                    }
                    function onFindRequested(query, caseSensitive, backward) {
                        if (!query || query.length === 0) {
                            articleWebView.findText("");
                            webViewRoot.findResultChanged(0, 0);
                            return;
                        }
                        let flags = 0;
                        if (caseSensitive) flags |= WebEngineView.FindCaseSensitively;
                        if (backward) flags |= WebEngineView.FindBackward;
                        articleWebView.findText(query, flags, function(result) {
                            if (result) {
                                webViewRoot.findResultChanged(result.activeMatch, result.numberOfMatches);
                            }
                        });
                    }
                }

                Connections {
                    target: Kirigami.Theme
                    function onBackgroundColorChanged() {
                        if (articleWebView.webViewReady) {
                            articleWebView.updateTheme();
                        }
                    }
                }

                Connections {
                    target: Application.styleHints
                    function onColorSchemeChanged() {
                        if (articleWebView.webViewReady) {
                            articleWebView.updateTheme();
                        }
                    }
                }

                readonly property font watchedTitleFont: webViewRoot.appSettings ? webViewRoot.appSettings.articleViewTitleFont : Qt.font({})
                readonly property font watchedInfoFont: webViewRoot.appSettings ? webViewRoot.appSettings.articleViewInfoFont : Qt.font({})
                readonly property font watchedTextFont: webViewRoot.appSettings ? webViewRoot.appSettings.articleViewTextFont : Qt.font({})
                onWatchedTitleFontChanged: if (webViewReady) updateTheme()
                onWatchedInfoFontChanged: if (webViewReady) updateTheme()
                onWatchedTextFontChanged: if (webViewReady) updateTheme()

                property var updateContent: function() {
                    if (!webViewReady) return;

                    if (webViewRoot.articleContent || webViewRoot.articleTitle) {
                        let metadata = webViewRoot.formatMetadata();
                        let titleText = webViewRoot.articleTitle || "";
                        let contentHtml = webViewRoot.articleContent || "<p>No content available.</p>";

                        runJavaScript(`
                            document.getElementById('article-title').textContent = ${JSON.stringify(titleText)};
                            document.getElementById('article-meta').textContent = ${JSON.stringify(metadata)};
                            document.getElementById('article-content').innerHTML = ${JSON.stringify(contentHtml)};
                            window.scrollTo(0, 0);
                        `);
                    } else {
                        let emptyHtml = "<div style='display:flex; justify-content:center; align-items:center; height:50vh; color:#888;'>Select an article to read.</div>";
                        runJavaScript(`
                            document.getElementById('article-title').textContent = "";
                            document.getElementById('article-meta').textContent = "";
                            document.getElementById('article-content').innerHTML = ${JSON.stringify(emptyHtml)};
                            window.scrollTo(0, 0);
                        `);
                    }
                }

                Component.onCompleted: {
                    initialLoadTimer.start();
                }

                Timer {
                    id: initialLoadTimer
                    interval: 50
                    repeat: false
                    onTriggered: {
                        articleWebView.loadTemplate();
                    }
                }
            }
        }
    }
}
