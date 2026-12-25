// SPDX-License-Identifier: GPL-3.0-or-later
.pragma library

// Pure JS HTML/video/image rewrite pipeline for ArticleViewPage.qml.
//
// Options contract (all fields optional; defaults match light Breeze-like fallback):
// {
//     themedBgColor:        { r, g, b }  // QML color or RGB object in [0, 1]
//     themedTextColor:      { r, g, b }  // QML color or RGB object in [0, 1]
//     themedHighlightColor: { r, g, b }  // QML color or RGB object in [0, 1]
//     isDarkTheme:          boolean      // Defaults to (bg.r + bg.g + bg.b) < 1.5
//     maxMediaWidth:        number       // Upper bound in px (default: 720)
//     playVideoLabel:       string       // Fallback button label (default: "Play Video")
//     emptyPlaceholder:     string       // HTML returned when input is empty
// }

function colorToHex(c) {
    let toHex = function(v) {
        let n = Math.max(0, Math.min(255, Math.round(v * 255)));
        let s = n.toString(16);
        return s.length < 2 ? ("0" + s) : s;
    };
    return "#" + toHex(c.r) + toHex(c.g) + toHex(c.b);
}

function blendHex(base, overlay, alpha) {
    let a = Math.max(0, Math.min(1, alpha));
    return colorToHex({
        r: base.r * (1 - a) + overlay.r * a,
        g: base.g * (1 - a) + overlay.g * a,
        b: base.b * (1 - a) + overlay.b * a,
        a: 1.0
    });
}

function resolveImageUrl(rawOrScheme, baseUrl) {
    let effBaseUrl = (baseUrl !== undefined && baseUrl !== null) ? String(baseUrl) : "";
    if (!rawOrScheme) return "";
    let rawStr = String(rawOrScheme);
    let raw = rawStr.startsWith("kiriflux-img:")
        ? decodeURIComponent(rawStr.slice("kiriflux-img:".length))
        : rawStr;
    if (!raw) return "";
    if (/^https?:\/\/|^data:/i.test(raw)) {
        return raw;
    }
    if (raw.startsWith("//")) {
        let scheme = (effBaseUrl && effBaseUrl.startsWith("http:")) ? "http:" : "https:";
        return scheme + raw;
    }
    if (!effBaseUrl) {
        return raw;
    }
    // Handle root-relative paths before `new URL`: Qt 6.12 QJSEngine's URL("/p", "https://h/a/b")
    // erroneously resolves them against the directory instead of the origin.
    if (raw.startsWith("/")) {
        let m = effBaseUrl.match(/^https?:\/\/[^\/]+/i);
        return (m ? m[0] : "") + raw;
    }
    try {
        return new URL(raw, effBaseUrl).href;
    } catch (e) {
        let base = effBaseUrl.replace(/\/[^\/]*$/, "/");
        return base + raw;
    }
}

function toProviderImageUrl(url, maxWidth) {
    if (url && /^https?:\/\//i.test(url)) {
        if (maxWidth !== undefined && maxWidth > 0) {
            return "image://kiriflux/img/maxw=" + Math.round(maxWidth) + "/" + encodeURIComponent(url);
        }
        return "image://kiriflux/img/" + encodeURIComponent(url);
    }
    return url;
}

function escapeHtml(str) {
    return String(str || "")
        .replace(/&/g, "&amp;")
        .replace(/</g, "&lt;")
        .replace(/>/g, "&gt;")
        .replace(/"/g, "&quot;")
        .replace(/'/g, "&#39;");
}

function extractAttr(attributes, name) {
    if (!attributes) return "";
    let re = new RegExp("(?:^|\\s)" + name + "\\s*=\\s*(?:\"([^\"]*)\"|'([^']*)'|([^\\s\"'=<>`]+))", "i");
    let m = attributes.match(re);
    if (!m) return "";
    return (m[1] !== undefined ? m[1] : (m[2] !== undefined ? m[2] : (m[3] || ""))).replace(/&amp;/gi, "&");
}

function extractYouTubeInfo(urlStr) {
    if (!urlStr) return null;
    let normalized = String(urlStr);
    if (normalized.startsWith("//")) normalized = "https:" + normalized;
    let m = normalized.match(/(?:youtube\.com\/embed\/|youtube-nocookie\.com\/embed\/|youtube\.com\/shorts\/|youtu\.be\/|youtube\.com\/watch\?(?:[^#]*&)?v=)([A-Za-z0-9_-]{6,})/i);
    if (!m) return null;
    let videoId = m[1];
    let startMatch = normalized.match(/[?&](?:start|t)=(\d+)/i);
    let start = startMatch ? parseInt(startMatch[1], 10) : 0;
    let embedQuery = "?autoplay=1&rel=0" + (start > 0 ? "&start=" + start : "");
    let openQuery = start > 0 ? "&t=" + start : "";
    return {
        videoId: videoId,
        thumbUrl: "https://i.ytimg.com/vi/" + videoId + "/hqdefault.jpg",
        embedUrl: "https://www.youtube-nocookie.com/embed/" + videoId + embedQuery,
        openUrl: "https://www.youtube.com/watch?v=" + videoId + openQuery
    };
}

function extractYouTubeIdFromThumbUrl(urlStr) {
    if (!urlStr) return "";
    let u = String(urlStr);
    let m = u.match(/(?:(?:i|img)\.ytimg\.com\/vi(?:_webp)?\/|img\.youtube\.com\/vi\/)([A-Za-z0-9_-]{11})\//i);
    if (m) return m[1];
    let m2 = u.match(/\/youtube\/([A-Za-z0-9_-]{11})\.(?:jpe?g|png|webp)(?:\?|$)/i);
    return m2 ? m2[1] : "";
}

function isKnownVideoEmbedUrl(urlStr) {
    if (!urlStr) return false;
    let u = String(urlStr);
    return /(?:youtube\.com\/embed\/|youtube-nocookie\.com\/embed\/|youtu\.be\/|youtube\.com\/watch\?|player\.vimeo\.com\/video\/|\/videos\/embed\/|dailymotion\.com\/embed\/video\/|player\.twitch\.tv|clips\.twitch\.tv\/embed|odysee\.com\/\$\/embed\/|rumble\.com\/embed\/|bitchute\.com\/embed\/)/i.test(u);
}

function extractHostname(urlStr) {
    try {
        return new URL(urlStr).hostname.replace(/^www\./i, "");
    } catch (e) {
        let m = String(urlStr || "").match(/^https?:\/\/(?:www\.)?([^\/:?#]+)/i);
        return m ? m[1] : "";
    }
}

function decodeHtmlEntities(str) {
    if (!str) return "";
    return String(str)
        .replace(/&amp;/gi, "&")
        .replace(/&lt;/gi, "<")
        .replace(/&gt;/gi, ">")
        .replace(/&quot;/gi, "\"")
        .replace(/&apos;|&#39;/gi, "'")
        .replace(/&nbsp;/gi, " ")
        .replace(/&mdash;/gi, "—")
        .replace(/&ndash;/gi, "–")
        .replace(/&hellip;/gi, "…")
        .replace(/&#x([0-9a-f]+);/gi, function(_, hex) { return String.fromCodePoint(parseInt(hex, 16)); })
        .replace(/&#(\d+);/g, function(_, dec) { return String.fromCodePoint(parseInt(dec, 10)); });
}

function cleanReaderHtml(html, baseUrl) {
    if (!html) return "";
    let emptyParaRe = /<p\b[^>]*>\s*(?:&nbsp;|&#160;|&#xA0;|\u00a0|<br\s*\/?>|\s)*<\/p>/gi;
    let out = String(html).replace(emptyParaRe, "");
    let effBaseUrl = (baseUrl !== undefined && baseUrl !== null) ? String(baseUrl) : "";
    let articleHost = extractHostname(effBaseUrl).toLowerCase();
    if (!articleHost) return out;

    let isSameOrSubdomain = function(a, b) {
        return a === b || a.endsWith("." + b) || b.endsWith("." + a);
    };
    let normalizeComparableUrl = function(u) {
        return String(u || "")
            .replace(/^(https?):\/\/([^\/?#]+)/i, function(_, _scheme, host) {
                return "https://" + host.toLowerCase();
            })
            .replace(/\/+$/, "");
    };

    let re = /<a\b([^>]*)>\s*<img\b([^>]*)>\s*<\/a>/gi;
    let gapRe = /^(?:\s|<br\s*\/?>|&nbsp;|&#160;|&#xA0;|\u00a0|<\/?(?:p|div|center|span)\b[^>]*>)*$/i;
    let removals = [];
    let run = [];
    let flushRun = function() {
        if (run.length >= 3) {
            for (let i = 0; i < run.length; ++i) {
                removals.push(run[i]);
            }
        }
        run = [];
    };

    let m;
    while ((m = re.exec(out)) !== null) {
        let rawHref = extractAttr(m[1], "href");
        let rawSrc = extractAttr(m[2], "src");
        let resolvedHref = rawHref ? resolveImageUrl(rawHref, effBaseUrl) : "";
        let resolvedSrc = rawSrc ? resolveImageUrl(rawSrc, effBaseUrl) : "";
        let hrefHost = resolvedHref ? extractHostname(resolvedHref).toLowerCase() : "";

        let isSuspect = /^https?:\/\//i.test(resolvedHref)
            && hrefHost !== ""
            && !isSameOrSubdomain(hrefHost, articleHost)
            && (!resolvedSrc || normalizeComparableUrl(resolvedHref) !== normalizeComparableUrl(resolvedSrc))
            && !extractYouTubeInfo(resolvedHref);

        if (isSuspect) {
            if (run.length > 0 && !gapRe.test(out.slice(run[run.length - 1].end, m.index))) {
                flushRun();
            }
            run.push({ start: m.index, end: re.lastIndex });
        } else {
            flushRun();
        }
    }
    flushRun();

    if (removals.length > 0) {
        let rebuilt = "";
        let cursor = 0;
        for (let i = 0; i < removals.length; ++i) {
            rebuilt += out.slice(cursor, removals[i].start);
            cursor = removals[i].end;
        }
        rebuilt += out.slice(cursor);
        out = rebuilt.replace(emptyParaRe, "");
    }

    return out;
}

function extractArticleImages(html, baseUrl) {
    if (!html) return [];
    let effBaseUrl = (baseUrl !== undefined && baseUrl !== null) ? String(baseUrl) : "";
    let cleaned = cleanReaderHtml(html, effBaseUrl);
    let seen = {};
    let results = [];
    let re = /<img([^>]*)>/gi;
    let m;
    while ((m = re.exec(cleaned)) !== null) {
        let attrs = m[1] || "";
        let rawSrc = extractAttr(attrs, "src");
        if (!rawSrc) continue;
        let resolvedSrc = resolveImageUrl(rawSrc, effBaseUrl);
        if (!resolvedSrc || seen[resolvedSrc]) continue;
        if (extractYouTubeIdFromThumbUrl(resolvedSrc)) continue;
        let widthMatch = attrs.match(/(?:^|\s)width=["']?(\d+)(?:px)?["']?/i);
        let heightMatch = attrs.match(/(?:^|\s)height=["']?(\d+)(?:px)?["']?/i);
        let w = widthMatch ? parseInt(widthMatch[1], 10) : 0;
        let h = heightMatch ? parseInt(heightMatch[1], 10) : 0;
        if ((w > 0 && w <= 64) || (h > 0 && h <= 1)) continue;
        seen[resolvedSrc] = true;
        let caption = decodeHtmlEntities(extractAttr(attrs, "title") || extractAttr(attrs, "alt") || "").trim();
        results.push({ src: resolvedSrc, caption: caption });
    }
    return results;
}

function resolveDisplayHoverUrl(link, baseUrl) {
    if (!link) return "";
    let s = String(link);
    if (s.startsWith("kiriflux-img:")) {
        return resolveImageUrl(s, baseUrl);
    }
    if (s.startsWith("kiriflux-video:")) {
        let info = parseVideoLink(s);
        return info ? (info.openUrl || info.embedUrl || "") : "";
    }
    return s;
}

function styleReaderRichElements(html, options) {
    if (!html) return "";
    let opts = options || {};
    let themedBgColor = opts.themedBgColor || { r: 1.0, g: 1.0, b: 1.0 };
    let themedTextColor = opts.themedTextColor || { r: 0.137, g: 0.149, b: 0.161 };
    let themedHighlightColor = opts.themedHighlightColor || { r: 0.239, g: 0.682, b: 0.914 };
    let isDarkTheme = (opts.isDarkTheme !== undefined)
        ? Boolean(opts.isDarkTheme)
        : ((themedBgColor.r + themedBgColor.g + themedBgColor.b) < 1.5);

    let codeBgHex = blendHex(themedBgColor, themedTextColor, isDarkTheme ? 0.09 : 0.06);
    let quoteBgHex = blendHex(themedBgColor, themedHighlightColor, isDarkTheme ? 0.10 : 0.07);
    let accentHex = colorToHex(themedHighlightColor);
    let mutedHex = blendHex(themedBgColor, themedTextColor, 0.78);
    let tableHeadHex = blendHex(themedBgColor, themedTextColor, isDarkTheme ? 0.11 : 0.07);
    let borderHex = blendHex(themedBgColor, themedTextColor, isDarkTheme ? 0.22 : 0.18);

    let out = html;

    // 1. Style article <table> / <th> / <td> BEFORE Kiriflux injects image/video/quote/pre wrapper tables
    out = out.replace(/<table([^>]*)>/gi, function(match, attrs) {
        if (/(?:^|\s)border\s*=/i.test(attrs)) return match;
        return `<table${attrs} border="1" bordercolor="${borderHex}" cellspacing="0" cellpadding="6" style="margin-top: 10px; margin-bottom: 10px; border-collapse: collapse;">`;
    });
    out = out.replace(/<th([^>]*)>/gi, function(match, attrs) {
        if (/(?:^|\s)bgcolor\s*=/i.test(attrs)) return match;
        return `<th${attrs} bgcolor="${tableHeadHex}" align="left">`;
    });

    // 2. Wrap <pre> blocks in full-width shaded table (QTextDocument-safe)
    let preBlocks = [];
    out = out.replace(/<pre([^>]*)>([\s\S]*?)<\/pre>/gi, function(_, attrs, body) {
        let token = `<!--KIRIFLUX_PRE_BLOCK_${preBlocks.length}-->`;
        preBlocks.push(
            `<table width="100%" cellspacing="0" cellpadding="10" bgcolor="${codeBgHex}" style="margin-top: 10px; margin-bottom: 10px;">`
            + `<tr><td><pre${attrs} style="font-family: monospace; white-space: pre-wrap;">${body}</pre></td></tr></table>`
        );
        return token;
    });

    // 3. Inline <code> outside <pre>
    out = out.replace(/<code([^>]*)>/gi, function(match, attrs) {
        if (/(?:^|\s)style\s*=/i.test(attrs)) return match;
        return `<code${attrs} style="font-family: monospace; background-color: ${codeBgHex};">`;
    });

    // 4. Innermost-first <blockquote> wrapping (safe up to 5 nesting levels)
    for (let depth = 0; depth < 5; ++depth) {
        let replaced = false;
        out = out.replace(/<blockquote[^>]*>((?:(?!<blockquote\b)[\s\S])*?)<\/blockquote>/gi, function(_, body) {
            replaced = true;
            return `<table width="100%" cellspacing="0" cellpadding="8" style="margin-top: 10px; margin-bottom: 10px;">`
                + `<tr><td width="4" bgcolor="${accentHex}"></td>`
                + `<td bgcolor="${quoteBgHex}" style="color: ${mutedHex};">${body}</td></tr></table>`;
        });
        if (!replaced) break;
    }

    // Restore protected <pre> blocks
    for (let i = 0; i < preBlocks.length; ++i) {
        out = out.replace(`<!--KIRIFLUX_PRE_BLOCK_${i}-->`, function() { return preBlocks[i]; });
    }
    return out;
}

function buildVideoCardHtml(payload, thumbUrl, labelText, maxWidth, options) {
    let opts = options || {};
    let maxMediaWidth = (opts.maxMediaWidth !== undefined && opts.maxMediaWidth > 0) ? opts.maxMediaWidth : 720;
    let playVideoLabel = (opts.playVideoLabel !== undefined && opts.playVideoLabel !== null) ? String(opts.playVideoLabel) : "Play Video";
    let href = "kiriflux-video:" + encodeURIComponent(JSON.stringify(payload));
    let cardWidth = Math.max(80, Math.min(maxWidth - 2, maxMediaWidth));
    let safeLabel = escapeHtml(labelText || playVideoLabel);
    if (thumbUrl) {
        let providerThumb = toProviderImageUrl(thumbUrl);
        return `<table align="center" width="${cardWidth}" cellpadding="0" cellspacing="0" style="margin-top: 12px; margin-bottom: 12px; border: 1px solid #444; background-color: #181a1c;">`
            + `<tr><td><a href="${href}"><img src="${providerThumb}" width="${cardWidth}"></a></td></tr>`
            + `<tr><td style="padding: 8px 12px; background-color: #232629;"><a href="${href}" style="color: #eff0f1; text-decoration: none; font-weight: bold;">&#9654;&nbsp;&nbsp;${safeLabel}</a></td></tr>`
            + `</table>`;
    }
    return `<table align="center" cellpadding="0" cellspacing="0" style="margin-top: 12px; margin-bottom: 12px; border: 1px solid #444; background-color: #232629;">`
        + `<tr><td style="padding: 12px 18px;"><a href="${href}" style="color: #eff0f1; text-decoration: none; font-weight: bold;">&#9654;&nbsp;&nbsp;${safeLabel}</a></td></tr>`
        + `</table>`;
}

function parseVideoLink(link) {
    if (!link || !String(link).startsWith("kiriflux-video:")) return null;
    try {
        let raw = decodeURIComponent(String(link).slice("kiriflux-video:".length));
        let parsed = JSON.parse(raw);
        if (parsed && typeof parsed === "object" && parsed.embedUrl) {
            return parsed;
        }
    } catch (e) {
        return null;
    }
    return null;
}

function formatReaderHtml(html, baseUrl, maxImgWidth, options) {
    let opts = options || {};
    let emptyPlaceholder = (opts.emptyPlaceholder !== undefined && opts.emptyPlaceholder !== null)
        ? String(opts.emptyPlaceholder)
        : "<p style='color:#888; text-align:center;'>Select an article to read.</p>";
    if (!html) return emptyPlaceholder;
    let maxMediaWidth = (opts.maxMediaWidth !== undefined && opts.maxMediaWidth > 0) ? opts.maxMediaWidth : 720;
    let effBaseUrl = (baseUrl !== undefined && baseUrl !== null) ? baseUrl : "";
    let effMaxWidth = (maxImgWidth !== undefined && maxImgWidth > 0)
        ? Math.min(maxImgWidth, maxMediaWidth)
        : maxMediaWidth;
    let videoCards = [];
    let stashVideoCard = function(cardHtml) {
        let token = `<!--KIRIFLUX_VIDEO_CARD_${videoCards.length}-->`;
        videoCards.push(cardHtml);
        return token;
    };

    // Pass 0 (pre-wrapper): Collapse empty spacer paragraphs, drop stacked external ad/icon runs, and style article tables, <pre>, inline <code>, and <blockquote>
    let cleaned = cleanReaderHtml(html, effBaseUrl);
    if (!cleaned.trim()) return emptyPlaceholder;
    let result = styleReaderRichElements(cleaned, opts);

    // Pass 1 (pre-<img>): Promote linked YouTube thumbnails (<a href="...youtube..."><img ...></a>)
    result = result.replace(/<a([^>]*)>\s*<img([^>]*)>\s*<\/a>/gi, function(match, aAttrs, imgAttrs) {
        let rawHref = extractAttr(aAttrs, "href");
        if (!rawHref) return match;
        let resolvedHref = resolveImageUrl(rawHref, effBaseUrl);
        let yt = extractYouTubeInfo(resolvedHref);
        if (!yt) return match;
        let rawImgSrc = extractAttr(imgAttrs, "src");
        let resolvedImgSrc = rawImgSrc ? resolveImageUrl(rawImgSrc, effBaseUrl) : yt.thumbUrl;
        let title = extractAttr(aAttrs, "title") || extractAttr(imgAttrs, "alt") || "";
        let label = title ? ("Play Video: " + title) : "Play YouTube Video";
        return stashVideoCard(buildVideoCardHtml({
            kind: "iframe",
            embedUrl: yt.embedUrl,
            openUrl: yt.openUrl,
            title: title || "YouTube Video"
        }, resolvedImgSrc, label, effMaxWidth, opts));
    });

    // Pass 2 (pre-<img>): Promote standalone YouTube preview images (and optional GDPR consent boilerplate)
    result = result.replace(/<img([^>]*)>(?:\s*<p>\s*<strong>\s*Load this video from YouTube\?\s*<\/strong>\s*<\/p>\s*<p>[^<]*cookies[^<]*<\/p>\s*<p>[\s\S]*?<\/p>)?/gi, function(match, imgAttrs) {
        let rawSrc = extractAttr(imgAttrs, "src");
        if (!rawSrc) return match;
        let resolvedSrc = resolveImageUrl(rawSrc, effBaseUrl);
        let vidId = extractYouTubeIdFromThumbUrl(resolvedSrc);
        if (!vidId) return match;
        let yt = extractYouTubeInfo("https://www.youtube.com/watch?v=" + vidId);
        if (!yt) return match;
        let alt = extractAttr(imgAttrs, "alt");
        let cleanTitle = (alt && !/^youtube video preview$/i.test(alt.trim())) ? alt.trim() : "";
        let label = cleanTitle ? ("Play Video: " + cleanTitle) : "Play YouTube Video";
        return stashVideoCard(buildVideoCardHtml({
            kind: "iframe",
            embedUrl: yt.embedUrl,
            openUrl: yt.openUrl,
            title: cleanTitle || "YouTube Video"
        }, resolvedSrc || yt.thumbUrl, label, effMaxWidth, opts));
    });

    result = result.replace(/<img([^>]*)>/gi, function(match, attributes) {
        let srcMatch = attributes.match(/(?:^|\s)src=["']([^"']+)["']/i);
        let widthMatch = attributes.match(/(?:^|\s)width=["']?(\d+)(?:px)?["']?/i);
        let heightMatch = attributes.match(/(?:^|\s)height=["']?(\d+)(?:px)?["']?/i);
        let origWidth = widthMatch ? parseInt(widthMatch[1], 10) : 0;
        let origHeight = heightMatch ? parseInt(heightMatch[1], 10) : 0;
        let sizeAttrs = "";
        let useMaxWidthRoute = false;
        if (origWidth > 0) {
            let targetWidth = (origWidth < effMaxWidth) ? origWidth : effMaxWidth;
            sizeAttrs = `width="${targetWidth}"`;
            if (origHeight > 0) {
                let targetHeight = Math.round(origHeight * targetWidth / origWidth);
                sizeAttrs += ` height="${targetHeight}"`;
            }
        } else {
            useMaxWidthRoute = true;
        }
        let cleanAttrs = attributes.replace(/(^|\s)(?:width|height)=["'][^"']*["']/gi, "$1");
        cleanAttrs = cleanAttrs.replace(/(^|\s)(?:width|height)=\d+(?:px)?(?=\s|$)/gi, "$1");
        let rawSrc = (srcMatch && srcMatch[1]) ? srcMatch[1].replace(/&amp;/gi, "&") : "";
        let resolvedSrc = rawSrc ? resolveImageUrl(rawSrc, effBaseUrl) : "";
        if (resolvedSrc) {
            let providerSrc = useMaxWidthRoute
                ? toProviderImageUrl(resolvedSrc, effMaxWidth)
                : toProviderImageUrl(resolvedSrc);
            cleanAttrs = cleanAttrs.replace(/(^|\s)src=["'][^"']*["']/i, `$1src="${providerSrc}"`);
        }
        let imgTag = sizeAttrs ? `<img ${sizeAttrs} ${cleanAttrs}>` : `<img ${cleanAttrs}>`;
        if (resolvedSrc) {
            imgTag = `<a href="kiriflux-img:${encodeURIComponent(resolvedSrc)}">${imgTag}</a>`;
        }
        return (origWidth > 64) ? `<table align="center" border="0" cellpadding="0" cellspacing="0" style="margin-top: 12px; margin-bottom: 12px;"><tr><td>${imgTag}</td></tr></table>` : imgTag;
    });

    // Pass A: Convert video <iframe> embeds AFTER <img> pass so thumbnails are not wrapped in kiriflux-img:
    result = result.replace(/<iframe([^>]*)>[\s\S]*?<\/iframe>|<iframe([^>]*)\/?>/gi, function(match, attrs1, attrs2) {
        let attrs = attrs1 !== undefined ? attrs1 : (attrs2 || "");
        let rawSrc = extractAttr(attrs, "src");
        if (!rawSrc) return match;
        let resolvedSrc = resolveImageUrl(rawSrc, effBaseUrl);
        let title = extractAttr(attrs, "title");
        let yt = extractYouTubeInfo(resolvedSrc);
        if (yt) {
            let label = title ? ("Play Video: " + title) : "Play YouTube Video";
            return buildVideoCardHtml({
                kind: "iframe",
                embedUrl: yt.embedUrl,
                openUrl: yt.openUrl,
                title: title || "YouTube Video"
            }, yt.thumbUrl, label, effMaxWidth, opts);
        }
        if (isKnownVideoEmbedUrl(resolvedSrc)) {
            let host = extractHostname(resolvedSrc);
            let label = title ? ("Play Video: " + title) : (host ? ("Play Embedded Video (" + host + ")") : "Play Embedded Video");
            return buildVideoCardHtml({
                kind: "iframe",
                embedUrl: resolvedSrc,
                openUrl: resolvedSrc,
                title: title || (host ? host : "Video")
            }, "", label, effMaxWidth, opts);
        }
        return match;
    });

    // Pass B: Convert HTML5 <video> elements
    result = result.replace(/<video([^>]*)>([\s\S]*?)<\/video>/gi, function(match, attrs, body) {
        let rawPoster = extractAttr(attrs, "poster");
        let resolvedPoster = rawPoster ? resolveImageUrl(rawPoster, effBaseUrl) : "";
        let rawSrc = extractAttr(attrs, "src");
        if (!rawSrc && body) {
            let sourceMatch = body.match(/<source([^>]*)>/i);
            if (sourceMatch) {
                rawSrc = extractAttr(sourceMatch[1], "src");
            }
        }
        if (!rawSrc) return match;
        let resolvedVideoSrc = resolveImageUrl(rawSrc, effBaseUrl);
        return buildVideoCardHtml({
            kind: "html5",
            embedUrl: resolvedVideoSrc,
            openUrl: resolvedVideoSrc,
            title: "Video"
        }, resolvedPoster, "Play Video", effMaxWidth, opts);
    });

    // Restore placeholder-protected video cards promoted before the generic <img> pass
    for (let i = 0; i < videoCards.length; ++i) {
        result = result.replace(`<!--KIRIFLUX_VIDEO_CARD_${i}-->`, function() { return videoCards[i]; });
    }

    return result;
}
