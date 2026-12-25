// SPDX-License-Identifier: GPL-3.0-or-later
#include "HtmlDocumentParser.h"

#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <algorithm>
#include <cmath>
#include <memory>

#include <KSyntaxHighlighting/AbstractHighlighter>
#include <KSyntaxHighlighting/Definition>
#include <KSyntaxHighlighting/Format>
#include <KSyntaxHighlighting/Repository>
#include <KSyntaxHighlighting/State>
#include <KSyntaxHighlighting/Theme>

#include <lexbor/dom/interfaces/attr.h>
#include <lexbor/dom/interfaces/character_data.h>
#include <lexbor/dom/interfaces/element.h>
#include <lexbor/dom/interfaces/node.h>
#include <lexbor/dom/interfaces/text.h>
#include <lexbor/html/interfaces/document.h>
#include <lexbor/html/parser.h>

namespace HtmlDocumentParser {

namespace {

struct LxbDocDeleter {
    void operator()(lxb_html_document_t *doc) const
    {
        if (doc) {
            lxb_html_document_destroy(doc);
        }
    }
};

using LxbDocPtr = std::unique_ptr<lxb_html_document_t, LxbDocDeleter>;

LxbDocPtr parseHtmlDom(const QString &html)
{
    if (html.isEmpty()) {
        return nullptr;
    }
    const QByteArray utf8 = html.toUtf8();
    LxbDocPtr doc(lxb_html_document_create());
    if (!doc) {
        return nullptr;
    }
    const lxb_status_t status = lxb_html_document_parse(
        doc.get(),
        reinterpret_cast<const lxb_char_t *>(utf8.constData()),
        static_cast<size_t>(utf8.size()));
    if (status != LXB_STATUS_OK) {
        return nullptr;
    }
    return doc;
}

lxb_dom_node_t *bodyNode(lxb_html_document_t *doc)
{
    if (!doc) {
        return nullptr;
    }
    auto *body = lxb_html_document_body_element(doc);
    return body ? lxb_dom_interface_node(body) : nullptr;
}

QString tagName(lxb_dom_node_t *node)
{
    if (!node || node->type != LXB_DOM_NODE_TYPE_ELEMENT) {
        return {};
    }
    size_t len = 0;
    const lxb_char_t *name = lxb_dom_element_local_name(lxb_dom_interface_element(node), &len);
    return name ? QString::fromUtf8(reinterpret_cast<const char *>(name), static_cast<qsizetype>(len)).toLower() : QString();
}

QString textNodeData(lxb_dom_node_t *node)
{
    if (!node || node->type != LXB_DOM_NODE_TYPE_TEXT) {
        return {};
    }
    const auto &cdata = lxb_dom_interface_text(node)->char_data.data;
    if (!cdata.data || cdata.length == 0) {
        return {};
    }
    return QString::fromUtf8(reinterpret_cast<const char *>(cdata.data), static_cast<qsizetype>(cdata.length));
}

QString getAttr(lxb_dom_element_t *el, const char *name)
{
    if (!el || !name) {
        return {};
    }
    size_t len = 0;
    const lxb_char_t *val = lxb_dom_element_get_attribute(
        el, reinterpret_cast<const lxb_char_t *>(name), strlen(name), &len);
    if (!val || len == 0) {
        return {};
    }
    return QString::fromUtf8(reinterpret_cast<const char *>(val), static_cast<qsizetype>(len));
}

bool hasAttr(lxb_dom_element_t *el, const char *name)
{
    if (!el || !name) {
        return false;
    }
    return lxb_dom_element_has_attribute(el, reinterpret_cast<const lxb_char_t *>(name), strlen(name));
}

int parseDimensionAttr(const QString &raw)
{
    if (raw.isEmpty()) {
        return 0;
    }
    static const QRegularExpression dimRe(QStringLiteral("^\\s*(\\d+)(?:px)?\\s*$"), QRegularExpression::CaseInsensitiveOption);
    const auto m = dimRe.match(raw);
    return m.hasMatch() ? m.captured(1).toInt() : 0;
}

bool isSkippedTag(const QString &tag)
{
    return tag == QLatin1String("script")
        || tag == QLatin1String("style")
        || tag == QLatin1String("noscript");
}

bool isBlockBreakForText(const QString &tag)
{
    return tag == QLatin1String("p") || tag == QLatin1String("div") || tag == QLatin1String("br")
        || tag == QLatin1String("li") || tag == QLatin1String("tr") || tag == QLatin1String("td")
        || tag == QLatin1String("th") || tag == QLatin1String("blockquote") || tag == QLatin1String("pre")
        || tag == QLatin1String("h1") || tag == QLatin1String("h2") || tag == QLatin1String("h3")
        || tag == QLatin1String("h4") || tag == QLatin1String("h5") || tag == QLatin1String("h6")
        || tag == QLatin1String("hr") || tag == QLatin1String("section") || tag == QLatin1String("article")
        || tag == QLatin1String("header") || tag == QLatin1String("footer") || tag == QLatin1String("figure")
        || tag == QLatin1String("figcaption");
}

void collectPlainText(lxb_dom_node_t *node, QString &out, bool preserveWhitespace = false)
{
    for (lxb_dom_node_t *child = lxb_dom_node_first_child(node); child; child = lxb_dom_node_next(child)) {
        if (child->type == LXB_DOM_NODE_TYPE_TEXT) {
            out.append(textNodeData(child));
        } else if (child->type == LXB_DOM_NODE_TYPE_ELEMENT) {
            const QString tag = tagName(child);
            if (isSkippedTag(tag)) {
                continue;
            }
            if (!preserveWhitespace && isBlockBreakForText(tag)) {
                out.append(QLatin1Char(' '));
            }
            collectPlainText(child, out, preserveWhitespace || tag == QLatin1String("pre"));
            if (!preserveWhitespace && isBlockBreakForText(tag)) {
                out.append(QLatin1Char(' '));
            }
        }
    }
}

bool containsMediaElement(lxb_dom_node_t *node)
{
    for (lxb_dom_node_t *child = lxb_dom_node_first_child(node); child; child = lxb_dom_node_next(child)) {
        if (child->type != LXB_DOM_NODE_TYPE_ELEMENT) {
            continue;
        }
        const QString tag = tagName(child);
        if (isSkippedTag(tag)) {
            continue;
        }
        if (tag == QLatin1String("img") || tag == QLatin1String("video") || tag == QLatin1String("iframe")) {
            return true;
        }
        if (containsMediaElement(child)) {
            return true;
        }
    }
    return false;
}

bool isWhitespaceOrNbspOnly(const QString &s)
{
    for (QChar ch : s) {
        if (!ch.isSpace() && ch != QChar(0x00A0)) {
            return false;
        }
    }
    return true;
}

bool isSameOrSubdomain(const QString &a, const QString &b)
{
    return a == b || a.endsWith(QLatin1Char('.') + b) || b.endsWith(QLatin1Char('.') + a);
}

QString normalizeComparableUrl(const QString &u)
{
    QString out = u.trimmed();
    static const QRegularExpression schemeHostRe(QStringLiteral("^(https?)://([^/?#]+)"), QRegularExpression::CaseInsensitiveOption);
    const auto m = schemeHostRe.match(out);
    if (m.hasMatch()) {
        out = QStringLiteral("https://") + m.captured(2).toLower() + out.mid(m.capturedLength());
    }
    while (out.endsWith(QLatin1Char('/'))) {
        out.chop(1);
    }
    return out;
}

QString escapeAttr(const QString &s)
{
    return s.toHtmlEscaped();
}

QString extractFirstSrcFromSrcset(const QString &srcset)
{
    const QString firstEntry = srcset.section(QLatin1Char(','), 0, 0).trimmed();
    if (firstEntry.isEmpty()) {
        return {};
    }
    return firstEntry.section(QRegularExpression(QStringLiteral("\\s+")), 0, 0).trimmed();
}

QString resolveImgSrc(lxb_dom_element_t *imgEl, const QUrl &baseUrl, lxb_dom_node_t *pictureParent = nullptr)
{
    QString raw = getAttr(imgEl, "src").trimmed();
    if (raw.isEmpty() && pictureParent) {
        for (lxb_dom_node_t *c = lxb_dom_node_first_child(pictureParent); c; c = lxb_dom_node_next(c)) {
            if (tagName(c) == QLatin1String("source")) {
                const QString srcset = getAttr(lxb_dom_interface_element(c), "srcset");
                raw = extractFirstSrcFromSrcset(srcset);
                if (!raw.isEmpty()) {
                    break;
                }
            }
        }
    }
    return raw.isEmpty() ? QString() : resolveUrl(raw, baseUrl);
}

lxb_dom_element_t *extractSingleImgChild(lxb_dom_node_t *container)
{
    lxb_dom_element_t *foundImg = nullptr;
    for (lxb_dom_node_t *c = lxb_dom_node_first_child(container); c; c = lxb_dom_node_next(c)) {
        if (c->type == LXB_DOM_NODE_TYPE_TEXT) {
            if (!isWhitespaceOrNbspOnly(textNodeData(c))) {
                return nullptr;
            }
            continue;
        }
        if (c->type != LXB_DOM_NODE_TYPE_ELEMENT) {
            continue;
        }
        const QString t = tagName(c);
        if (t == QLatin1String("img")) {
            if (foundImg) {
                return nullptr;
            }
            foundImg = lxb_dom_interface_element(c);
        } else if (t == QLatin1String("picture")) {
            lxb_dom_element_t *picImg = nullptr;
            for (lxb_dom_node_t *pc = lxb_dom_node_first_child(c); pc; pc = lxb_dom_node_next(pc)) {
                if (tagName(pc) == QLatin1String("img")) {
                    picImg = lxb_dom_interface_element(pc);
                    break;
                }
            }
            if (!picImg || foundImg) {
                return nullptr;
            }
            foundImg = picImg;
        } else {
            return nullptr;
        }
    }
    return foundImg;
}

bool isEmptySpacerNode(lxb_dom_node_t *node)
{
    if (!node) {
        return true;
    }
    if (node->type == LXB_DOM_NODE_TYPE_TEXT) {
        return isWhitespaceOrNbspOnly(textNodeData(node));
    }
    if (node->type != LXB_DOM_NODE_TYPE_ELEMENT) {
        return true;
    }
    const QString t = tagName(node);
    if (t == QLatin1String("br")) {
        return true;
    }
    if (t != QLatin1String("p") && t != QLatin1String("div") && t != QLatin1String("center") && t != QLatin1String("span")) {
        return false;
    }
    for (lxb_dom_node_t *c = lxb_dom_node_first_child(node); c; c = lxb_dom_node_next(c)) {
        if (!isEmptySpacerNode(c)) {
            return false;
        }
    }
    return true;
}

bool isSuspectLinkedImageAnchor(lxb_dom_node_t *node, const QUrl &baseUrl, const QString &articleHost)
{
    if (articleHost.isEmpty() || tagName(node) != QLatin1String("a")) {
        return false;
    }
    lxb_dom_element_t *aEl = lxb_dom_interface_element(node);
    lxb_dom_element_t *imgEl = extractSingleImgChild(node);
    if (!imgEl) {
        return false;
    }
    const QString rawHref = getAttr(aEl, "href").trimmed();
    if (rawHref.isEmpty()) {
        return false;
    }
    const QString resolvedHref = resolveUrl(rawHref, baseUrl);
    if (!resolvedHref.startsWith(QLatin1String("http://"), Qt::CaseInsensitive)
        && !resolvedHref.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) {
        return false;
    }
    const QString hrefHost = extractHostname(resolvedHref).toLower();
    if (hrefHost.isEmpty() || isSameOrSubdomain(hrefHost, articleHost)) {
        return false;
    }
    if (extractYouTubeInfo(resolvedHref).has_value()) {
        return false;
    }
    const QString resolvedSrc = resolveImgSrc(imgEl, baseUrl);
    if (!resolvedSrc.isEmpty() && normalizeComparableUrl(resolvedHref) == normalizeComparableUrl(resolvedSrc)) {
        return false;
    }
    return true;
}

// If node is a suspect <a><img></a> or a single-child wrapper (p/div/center/span) around one, return true.
bool isSuspectLinkedImageContainer(lxb_dom_node_t *node, const QUrl &baseUrl, const QString &articleHost)
{
    if (isSuspectLinkedImageAnchor(node, baseUrl, articleHost)) {
        return true;
    }
    const QString t = tagName(node);
    if (t != QLatin1String("p") && t != QLatin1String("div") && t != QLatin1String("center") && t != QLatin1String("span")) {
        return false;
    }
    lxb_dom_node_t *only = nullptr;
    for (lxb_dom_node_t *c = lxb_dom_node_first_child(node); c; c = lxb_dom_node_next(c)) {
        if (c->type == LXB_DOM_NODE_TYPE_TEXT && isWhitespaceOrNbspOnly(textNodeData(c))) {
            continue;
        }
        if (c->type == LXB_DOM_NODE_TYPE_ELEMENT && tagName(c) == QLatin1String("br")) {
            continue;
        }
        if (only) {
            return false;
        }
        only = c;
    }
    return only && isSuspectLinkedImageContainer(only, baseUrl, articleHost);
}

QSet<lxb_dom_node_t *> collectDroppedAdNodes(lxb_dom_node_t *parent, const QUrl &baseUrl, const QString &articleHost)
{
    QSet<lxb_dom_node_t *> dropped;
    if (articleHost.isEmpty() || !parent) {
        return dropped;
    }

    QList<lxb_dom_node_t *> run;
    auto flushRun = [&]() {
        if (run.size() >= 3) {
            for (lxb_dom_node_t *n : std::as_const(run)) {
                dropped.insert(n);
            }
        }
        run.clear();
    };

    for (lxb_dom_node_t *c = lxb_dom_node_first_child(parent); c; c = lxb_dom_node_next(c)) {
        if (isSuspectLinkedImageContainer(c, baseUrl, articleHost)) {
            run.append(c);
        } else if (!run.isEmpty() && isEmptySpacerNode(c)) {
            continue;
        } else {
            flushRun();
            if (c->type == LXB_DOM_NODE_TYPE_ELEMENT) {
                const QString t = tagName(c);
                if (!isSkippedTag(t) && t != QLatin1String("pre") && t != QLatin1String("table")) {
                    const auto nested = collectDroppedAdNodes(c, baseUrl, articleHost);
                    dropped.unite(nested);
                }
            }
        }
    }
    flushRun();
    return dropped;
}

class HtmlSyntaxHighlighter : public KSyntaxHighlighting::AbstractHighlighter
{
public:
    explicit HtmlSyntaxHighlighter(bool isDark)
        : m_repo(sharedRepository())
    {
        const auto themeType = isDark
            ? KSyntaxHighlighting::Repository::DarkTheme
            : KSyntaxHighlighting::Repository::LightTheme;
        setTheme(m_repo.defaultTheme(themeType));
    }

    QString highlight(const QString &code, const QString &language)
    {
        KSyntaxHighlighting::Definition def;
        if (!language.isEmpty()) {
            def = m_repo.definitionForName(language);
            if (!def.isValid()) {
                def = m_repo.definitionForFileName(QStringLiteral("file.") + language);
            }
        }
        if (!def.isValid()) {
            return code.toHtmlEscaped();
        }

        setDefinition(def);
        m_out.clear();
        m_out.reserve(code.size() * 2);

        const QStringList lines = code.split(QLatin1Char('\n'));
        KSyntaxHighlighting::State state;
        for (int i = 0; i < lines.size(); ++i) {
            if (i > 0) {
                m_out.append(QLatin1Char('\n'));
            }
            m_currentLine = lines.at(i);
            m_cursor = 0;
            state = highlightLine(m_currentLine, state);
            if (m_cursor < m_currentLine.size()) {
                m_out.append(m_currentLine.mid(m_cursor).toHtmlEscaped());
            }
        }
        return m_out;
    }

protected:
    void applyFormat(int offset, int length, const KSyntaxHighlighting::Format &format) override
    {
        if (length <= 0 || offset < 0 || offset >= m_currentLine.size()) {
            return;
        }
        if (offset > m_cursor) {
            m_out.append(m_currentLine.mid(m_cursor, offset - m_cursor).toHtmlEscaped());
        }
        const int clampedLen = qMin(length, static_cast<int>(m_currentLine.size()) - offset);
        const QString escaped = m_currentLine.mid(offset, clampedLen).toHtmlEscaped();
        m_cursor = offset + clampedLen;

        if (!format.isValid() || format.isDefaultTextStyle(theme())) {
            m_out.append(escaped);
            return;
        }

        QString style;
        if (format.hasTextColor(theme())) {
            style += QStringLiteral("color:") + format.textColor(theme()).name(QColor::HexRgb) + QLatin1Char(';');
        }
        if (format.isBold(theme())) {
            style += QStringLiteral("font-weight:bold;");
        }
        if (format.isItalic(theme())) {
            style += QStringLiteral("font-style:italic;");
        }
        if (style.isEmpty()) {
            m_out.append(escaped);
        } else {
            m_out.append(QStringLiteral("<span style=\"") + style + QStringLiteral("\">") + escaped + QStringLiteral("</span>"));
        }
    }

private:
    static KSyntaxHighlighting::Repository &sharedRepository()
    {
        static KSyntaxHighlighting::Repository repo;
        return repo;
    }

    KSyntaxHighlighting::Repository &m_repo;
    QString m_currentLine;
    QString m_out;
    int m_cursor = 0;
};

QString detectCodeLanguage(lxb_dom_element_t *preEl)
{
    auto fromClass = [](const QString &cls) -> QString {
        static const QRegularExpression langRe(
            QStringLiteral("(?:^|\\s)(?:language-|lang-|highlight-)([A-Za-z0-9_+#-]+)"),
            QRegularExpression::CaseInsensitiveOption);
        const auto m = langRe.match(cls);
        return m.hasMatch() ? m.captured(1) : QString();
    };

    QString lang = fromClass(getAttr(preEl, "class"));
    if (!lang.isEmpty()) {
        return lang;
    }
    for (lxb_dom_node_t *c = lxb_dom_node_first_child(lxb_dom_interface_node(preEl)); c; c = lxb_dom_node_next(c)) {
        if (tagName(c) == QLatin1String("code")) {
            lang = fromClass(getAttr(lxb_dom_interface_element(c), "class"));
            if (!lang.isEmpty()) {
                return lang;
            }
        }
    }
    return {};
}

struct ThemePalette {
    QString codeBgHex;
    QString quoteBgHex;
    QString accentHex;
    QString mutedHex;
    QString tableHeadHex;
    QString borderHex;
};

ThemePalette makePalette(const ReaderTheme &theme)
{
    ThemePalette p;
    p.codeBgHex = blendHex(theme.bgColor, theme.textColor, theme.isDarkTheme ? 0.09 : 0.06);
    p.quoteBgHex = blendHex(theme.bgColor, theme.highlightColor, theme.isDarkTheme ? 0.10 : 0.07);
    p.accentHex = colorToHex(theme.highlightColor);
    p.mutedHex = blendHex(theme.bgColor, theme.textColor, 0.78);
    p.tableHeadHex = blendHex(theme.bgColor, theme.textColor, theme.isDarkTheme ? 0.11 : 0.07);
    p.borderHex = blendHex(theme.bgColor, theme.textColor, theme.isDarkTheme ? 0.22 : 0.18);
    return p;
}

bool isGunkiGdprConsentParagraph(lxb_dom_node_t *n)
{
    if (!n || tagName(n) != QLatin1String("p")) {
        return false;
    }
    QString text;
    collectPlainText(n, text);
    return text.contains(QLatin1String("Load this video from YouTube?"), Qt::CaseInsensitive);
}

void consumeGunkiGdprTail(lxb_dom_node_t *&cursor)
{
    // Expected sequence: <p><strong>Load this video from YouTube?</strong></p>, <p>...cookies...</p>, <p><a ...>...</a></p>
    lxb_dom_node_t *next = cursor ? lxb_dom_node_next(cursor) : nullptr;
    while (next && next->type == LXB_DOM_NODE_TYPE_TEXT && isWhitespaceOrNbspOnly(textNodeData(next))) {
        next = lxb_dom_node_next(next);
    }
    if (!isGunkiGdprConsentParagraph(next)) {
        return;
    }
    lxb_dom_node_t *p1 = next;
    lxb_dom_node_t *p2 = lxb_dom_node_next(p1);
    while (p2 && p2->type == LXB_DOM_NODE_TYPE_TEXT && isWhitespaceOrNbspOnly(textNodeData(p2))) {
        p2 = lxb_dom_node_next(p2);
    }
    if (!p2 || tagName(p2) != QLatin1String("p")) {
        return;
    }
    QString p2Text;
    collectPlainText(p2, p2Text);
    if (!p2Text.contains(QLatin1String("cookies"), Qt::CaseInsensitive)) {
        return;
    }
    lxb_dom_node_t *p3 = lxb_dom_node_next(p2);
    while (p3 && p3->type == LXB_DOM_NODE_TYPE_TEXT && isWhitespaceOrNbspOnly(textNodeData(p3))) {
        p3 = lxb_dom_node_next(p3);
    }
    if (p3 && tagName(p3) == QLatin1String("p")) {
        cursor = p3;
    } else {
        cursor = p2;
    }
}

class DocumentBuilder
{
public:
    DocumentBuilder(const QUrl &baseUrl, const ReaderTheme &theme, const QSet<lxb_dom_node_t *> &dropped)
        : m_baseUrl(baseUrl)
        , m_theme(theme)
        , m_palette(makePalette(theme))
        , m_dropped(dropped)
    {
    }

    ReaderDocument build(lxb_dom_node_t *root)
    {
        if (root) {
            processChildren(root);
        }
        flushProse();
        return {std::move(m_blocks), std::move(m_gallery)};
    }

private:
    void flushProse()
    {
        if (m_proseBuffer.trimmed().isEmpty()) {
            m_proseBuffer.clear();
            return;
        }
        ReaderBlock block;
        block.type = ReaderBlock::Type::RichText;
        block.html = std::move(m_proseBuffer);
        m_blocks.append(std::move(block));
        m_proseBuffer.clear();
    }

    void addGalleryImage(const QString &src, const QString &caption)
    {
        if (src.isEmpty() || m_seenGallery.contains(src) || !extractYouTubeIdFromThumbUrl(src).isEmpty()) {
            return;
        }
        m_seenGallery.insert(src);
        m_gallery.append({src, caption.trimmed()});
    }

    void emitVideoBlock(const QString &kind, const QString &embedUrl, const QString &openUrl,
                        const QString &thumbUrl, const QString &title, const QString &label)
    {
        flushProse();
        ReaderBlock b;
        b.type = ReaderBlock::Type::Video;
        b.videoKind = kind;
        b.embedUrl = embedUrl;
        b.openUrl = openUrl.isEmpty() ? embedUrl : openUrl;
        b.thumbUrl = thumbUrl.isEmpty() ? QString() : toProviderImageUrl(thumbUrl);
        b.title = title;
        b.label = label.isEmpty() ? m_theme.playVideoLabel : label;
        m_blocks.append(std::move(b));
    }

    void emitImageBlock(const QString &resolvedSrc, const QString &caption, const QString &linkHref,
                        int origW, int origH)
    {
        if (origH > 0 && origH <= 1) {
            return;
        }
        addGalleryImage(resolvedSrc, caption);
        flushProse();
        ReaderBlock b;
        b.type = ReaderBlock::Type::Image;
        b.src = resolvedSrc;
        b.providerUrl = (origW > 0)
            ? toProviderImageUrl(resolvedSrc)
            : toProviderImageUrl(resolvedSrc, m_theme.maxMediaWidth);
        b.caption = caption.trimmed();
        b.linkHref = linkHref;
        b.intrinsicWidth = origW;
        b.intrinsicHeight = origH;
        m_blocks.append(std::move(b));
    }

    void serializeInlineAttrs(lxb_dom_element_t *el, QString &out, bool skipStyle = false)
    {
        for (lxb_dom_attr_t *attr = lxb_dom_element_first_attribute(el); attr; attr = lxb_dom_element_next_attribute(attr)) {
            size_t nlen = 0, vlen = 0;
            const lxb_char_t *namePtr = lxb_dom_attr_qualified_name(attr, &nlen);
            const lxb_char_t *valPtr = lxb_dom_attr_value(attr, &vlen);
            const QString name = QString::fromUtf8(reinterpret_cast<const char *>(namePtr), static_cast<qsizetype>(nlen)).toLower();
            if (skipStyle && name == QLatin1String("style")) {
                continue;
            }
            const QString val = (valPtr && vlen > 0)
                ? QString::fromUtf8(reinterpret_cast<const char *>(valPtr), static_cast<qsizetype>(vlen))
                : QString();
            out.append(QLatin1Char(' ') + name + QStringLiteral("=\"") + escapeAttr(val) + QLatin1Char('"'));
        }
    }

    static void clampDimensions(int w, int h, int maxW, int &outW, int &outH)
    {
        outW = w;
        outH = h;
        if (maxW > 0 && outW > maxW) {
            if (outH > 0) {
                outH = qMax(1, qRound(static_cast<double>(outH) * maxW / outW));
            }
            outW = maxW;
        }
    }

    void serializeTableHtml(lxb_dom_node_t *node, QString &out)
    {
        if (node->type == LXB_DOM_NODE_TYPE_TEXT) {
            out.append(textNodeData(node).toHtmlEscaped());
            return;
        }
        if (node->type != LXB_DOM_NODE_TYPE_ELEMENT) {
            return;
        }
        const QString t = tagName(node);
        if (isSkippedTag(t)) {
            return;
        }
        lxb_dom_element_t *el = lxb_dom_interface_element(node);
        out.append(QLatin1Char('<') + t);
        if (t == QLatin1String("table")) {
            serializeInlineAttrs(el, out);
            if (!hasAttr(el, "border")) {
                out.append(QStringLiteral(" border=\"1\" bordercolor=\"%1\" cellspacing=\"0\" cellpadding=\"6\" style=\"margin-top: 10px; margin-bottom: 10px; border-collapse: collapse;\"")
                               .arg(m_palette.borderHex));
            }
        } else if (t == QLatin1String("th")) {
            serializeInlineAttrs(el, out);
            if (!hasAttr(el, "bgcolor")) {
                out.append(QStringLiteral(" bgcolor=\"%1\" align=\"left\"").arg(m_palette.tableHeadHex));
            }
        } else if (t == QLatin1String("a")) {
            const QString href = getAttr(el, "href");
            if (!href.isEmpty()) {
                out.append(QStringLiteral(" href=\"") + escapeAttr(resolveUrl(href, m_baseUrl)) + QLatin1Char('"'));
            }
        } else if (t == QLatin1String("img")) {
            const QString src = resolveImgSrc(el, m_baseUrl);
            const int w = parseDimensionAttr(getAttr(el, "width"));
            const int h = parseDimensionAttr(getAttr(el, "height"));
            int outW = 0;
            int outH = 0;
            clampDimensions(w, h, m_theme.maxMediaWidth, outW, outH);
            const int provW = (outW > 0) ? outW : m_theme.maxMediaWidth;
            if (outW > 0) out.append(QStringLiteral(" width=\"%1\"").arg(outW));
            if (outH > 0) out.append(QStringLiteral(" height=\"%1\"").arg(outH));
            if (!src.isEmpty()) {
                out.append(QStringLiteral(" src=\"") + escapeAttr(toProviderImageUrl(src, provW)) + QLatin1Char('"'));
            }
            out.append(QLatin1Char('>'));
            return;
        } else {
            serializeInlineAttrs(el, out);
        }
        out.append(QLatin1Char('>'));
        if (t == QLatin1String("br") || t == QLatin1String("hr")) {
            return;
        }
        for (lxb_dom_node_t *c = lxb_dom_node_first_child(node); c; c = lxb_dom_node_next(c)) {
            serializeTableHtml(c, out);
        }
        out.append(QStringLiteral("</") + t + QLatin1Char('>'));
    }

    void serializeInlineProse(lxb_dom_node_t *node, QString &out)
    {
        if (m_dropped.contains(node)) {
            return;
        }
        if (node->type == LXB_DOM_NODE_TYPE_TEXT) {
            out.append(textNodeData(node).toHtmlEscaped());
            return;
        }
        if (node->type != LXB_DOM_NODE_TYPE_ELEMENT) {
            return;
        }
        const QString t = tagName(node);
        if (isSkippedTag(t)) {
            return;
        }
        lxb_dom_element_t *el = lxb_dom_interface_element(node);

        if (t == QLatin1String("img")) {
            const QString src = resolveImgSrc(el, m_baseUrl);
            const int w = parseDimensionAttr(getAttr(el, "width"));
            const int h = parseDimensionAttr(getAttr(el, "height"));
            if (src.isEmpty() || (h > 0 && h <= 1)) {
                return;
            }
            int outW = 0;
            int outH = 0;
            clampDimensions(w, h, m_theme.maxMediaWidth, outW, outH);
            const int provW = (outW > 0) ? outW : m_theme.maxMediaWidth;
            const QString prov = toProviderImageUrl(src, provW);
            out.append(QStringLiteral("<a href=\"kiriflux-img:") + QString::fromUtf8(QUrl::toPercentEncoding(src)) + QStringLiteral("\"><img"));
            if (outW > 0) out.append(QStringLiteral(" width=\"%1\"").arg(outW));
            if (outH > 0) out.append(QStringLiteral(" height=\"%1\"").arg(outH));
            out.append(QStringLiteral(" src=\"") + escapeAttr(prov) + QStringLiteral("\"></a>"));
            if (!(w > 0 && w <= 64)) {
                const QString cap = getAttr(el, "title").isEmpty() ? getAttr(el, "alt") : getAttr(el, "title");
                addGalleryImage(src, cap);
            }
            return;
        }
        if (t == QLatin1String("a")) {
            const QString rawHref = getAttr(el, "href");
            const QString resolvedHref = rawHref.isEmpty() ? QString() : resolveUrl(rawHref, m_baseUrl);
            if (!resolvedHref.isEmpty()) {
                out.append(QStringLiteral("<a href=\"") + escapeAttr(resolvedHref) + QLatin1Char('"'));
                const QString title = getAttr(el, "title");
                if (!title.isEmpty()) {
                    out.append(QStringLiteral(" title=\"") + escapeAttr(title) + QLatin1Char('"'));
                }
                out.append(QLatin1Char('>'));
            }
            for (lxb_dom_node_t *c = lxb_dom_node_first_child(node); c; c = lxb_dom_node_next(c)) {
                serializeInlineProse(c, out);
            }
            if (!resolvedHref.isEmpty()) {
                out.append(QStringLiteral("</a>"));
            }
            return;
        }
        if (t == QLatin1String("code")) {
            if (hasAttr(el, "style")) {
                out.append(QStringLiteral("<code style=\"") + escapeAttr(getAttr(el, "style")) + QStringLiteral("\">"));
            } else {
                out.append(QStringLiteral("<code style=\"font-family: monospace; background-color: %1;\">").arg(m_palette.codeBgHex));
            }
            for (lxb_dom_node_t *c = lxb_dom_node_first_child(node); c; c = lxb_dom_node_next(c)) {
                serializeInlineProse(c, out);
            }
            out.append(QStringLiteral("</code>"));
            return;
        }
        if (t == QLatin1String("blockquote")) {
            QString inner;
            for (lxb_dom_node_t *c = lxb_dom_node_first_child(node); c; c = lxb_dom_node_next(c)) {
                serializeInlineProse(c, inner);
            }
            out.append(QStringLiteral("<table width=\"100%\" cellspacing=\"0\" cellpadding=\"8\" style=\"margin-top: 10px; margin-bottom: 10px;\">"
                                      "<tr><td width=\"4\" bgcolor=\"%1\"></td>"
                                      "<td bgcolor=\"%2\" style=\"color: %3;\">%4</td></tr></table>")
                           .arg(m_palette.accentHex, m_palette.quoteBgHex, m_palette.mutedHex, inner));
            return;
        }
        if (t == QLatin1String("br") || t == QLatin1String("hr")) {
            out.append(QLatin1Char('<') + t + QLatin1Char('>'));
            return;
        }
        if (t == QLatin1String("p") && isEmptySpacerNode(node)) {
            return;
        }

        // Standard structural/inline prose tag
        out.append(QLatin1Char('<') + t + QLatin1Char('>'));
        for (lxb_dom_node_t *c = lxb_dom_node_first_child(node); c; c = lxb_dom_node_next(c)) {
            serializeInlineProse(c, out);
        }
        out.append(QStringLiteral("</") + t + QLatin1Char('>'));
    }

    bool nodeHasSplitChild(lxb_dom_node_t *node)
    {
        for (lxb_dom_node_t *c = lxb_dom_node_first_child(node); c; c = lxb_dom_node_next(c)) {
            if (c->type != LXB_DOM_NODE_TYPE_ELEMENT) {
                continue;
            }
            const QString t = tagName(c);
            if (isSkippedTag(t)) {
                continue;
            }
            if (t == QLatin1String("pre") || t == QLatin1String("table") || t == QLatin1String("iframe")
                || t == QLatin1String("video") || t == QLatin1String("figure") || t == QLatin1String("picture")) {
                return true;
            }
            if (t == QLatin1String("img")) {
                const int w = parseDimensionAttr(getAttr(lxb_dom_interface_element(c), "width"));
                const int h = parseDimensionAttr(getAttr(lxb_dom_interface_element(c), "height"));
                if (!(h > 0 && h <= 1) && !(w > 0 && w <= 64)) {
                    return true;
                }
            }
            if (t == QLatin1String("a")) {
                if (lxb_dom_element_t *img = extractSingleImgChild(c)) {
                    const QString resolvedHref = resolveUrl(getAttr(lxb_dom_interface_element(c), "href"), m_baseUrl);
                    if (extractYouTubeInfo(resolvedHref).has_value()) {
                        return true;
                    }
                    const int w = parseDimensionAttr(getAttr(img, "width"));
                    if (!(w > 0 && w <= 64)) {
                        return true;
                    }
                }
            }
            if (t != QLatin1String("blockquote") && t != QLatin1String("li") && t != QLatin1String("ul") && t != QLatin1String("ol")
                && nodeHasSplitChild(c)) {
                return true;
            }
        }
        return false;
    }

    void processFigure(lxb_dom_node_t *figNode)
    {
        QString caption;
        lxb_dom_element_t *imgEl = nullptr;
        lxb_dom_node_t *picNode = nullptr;
        QString linkHref;

        for (lxb_dom_node_t *c = lxb_dom_node_first_child(figNode); c; c = lxb_dom_node_next(c)) {
            if (c->type != LXB_DOM_NODE_TYPE_ELEMENT) {
                continue;
            }
            const QString t = tagName(c);
            if (t == QLatin1String("figcaption")) {
                collectPlainText(c, caption);
                caption = caption.simplified();
            } else if (t == QLatin1String("img") && !imgEl) {
                imgEl = lxb_dom_interface_element(c);
            } else if (t == QLatin1String("picture") && !imgEl) {
                picNode = c;
                for (lxb_dom_node_t *pc = lxb_dom_node_first_child(c); pc; pc = lxb_dom_node_next(pc)) {
                    if (tagName(pc) == QLatin1String("img")) {
                        imgEl = lxb_dom_interface_element(pc);
                        break;
                    }
                }
            } else if (t == QLatin1String("a") && !imgEl) {
                if (lxb_dom_element_t *aImg = extractSingleImgChild(c)) {
                    imgEl = aImg;
                    linkHref = resolveUrl(getAttr(lxb_dom_interface_element(c), "href"), m_baseUrl);
                }
            }
        }

        if (!imgEl) {
            processChildren(figNode);
            return;
        }

        if (!linkHref.isEmpty()) {
            if (auto yt = extractYouTubeInfo(linkHref)) {
                const QString thumb = resolveImgSrc(imgEl, m_baseUrl, picNode);
                const QString label = caption.isEmpty() ? QStringLiteral("Play YouTube Video") : (QStringLiteral("Play Video: ") + caption);
                emitVideoBlock(QStringLiteral("iframe"), yt->embedUrl, yt->openUrl, thumb.isEmpty() ? yt->thumbUrl : thumb, caption, label);
                return;
            }
        }

        const QString src = resolveImgSrc(imgEl, m_baseUrl, picNode);
        if (src.isEmpty()) {
            return;
        }
        if (caption.isEmpty()) {
            caption = getAttr(imgEl, "title");
            if (caption.isEmpty()) {
                caption = getAttr(imgEl, "alt");
            }
        }
        emitImageBlock(src, caption, linkHref,
                       parseDimensionAttr(getAttr(imgEl, "width")),
                       parseDimensionAttr(getAttr(imgEl, "height")));
    }

    void processChildren(lxb_dom_node_t *parent)
    {
        for (lxb_dom_node_t *c = lxb_dom_node_first_child(parent); c; c = lxb_dom_node_next(c)) {
            if (m_dropped.contains(c)) {
                continue;
            }
            if (c->type == LXB_DOM_NODE_TYPE_TEXT) {
                const QString txt = textNodeData(c);
                if (!m_proseBuffer.isEmpty() || !isWhitespaceOrNbspOnly(txt)) {
                    m_proseBuffer.append(txt.toHtmlEscaped());
                }
                continue;
            }
            if (c->type != LXB_DOM_NODE_TYPE_ELEMENT) {
                continue;
            }

            const QString t = tagName(c);
            if (isSkippedTag(t)) {
                continue;
            }
            lxb_dom_element_t *el = lxb_dom_interface_element(c);

            if (t == QLatin1String("pre")) {
                flushProse();
                QString rawCode;
                collectPlainText(c, rawCode, /*preserveWhitespace=*/true);
                const QString lang = detectCodeLanguage(el);
                HtmlSyntaxHighlighter highlighter(m_theme.isDarkTheme);
                ReaderBlock b;
                b.type = ReaderBlock::Type::Code;
                b.rawCode = rawCode;
                b.language = lang;
                b.html = highlighter.highlight(rawCode, lang);
                m_blocks.append(std::move(b));
                continue;
            }

            if (t == QLatin1String("table")) {
                flushProse();
                QString html;
                serializeTableHtml(c, html);
                ReaderBlock b;
                b.type = ReaderBlock::Type::Table;
                b.html = std::move(html);
                m_blocks.append(std::move(b));
                continue;
            }

            if (t == QLatin1String("iframe")) {
                const QString rawSrc = getAttr(el, "src").trimmed();
                if (rawSrc.isEmpty()) {
                    continue;
                }
                const QString resolved = resolveUrl(rawSrc, m_baseUrl);
                const QString title = getAttr(el, "title");
                if (auto yt = extractYouTubeInfo(resolved)) {
                    const QString label = title.isEmpty() ? QStringLiteral("Play YouTube Video") : (QStringLiteral("Play Video: ") + title);
                    emitVideoBlock(QStringLiteral("iframe"), yt->embedUrl, yt->openUrl, yt->thumbUrl,
                                   title.isEmpty() ? QStringLiteral("YouTube Video") : title, label);
                } else if (isKnownVideoEmbedUrl(resolved)) {
                    const QString host = extractHostname(resolved);
                    const QString label = !title.isEmpty()
                        ? (QStringLiteral("Play Video: ") + title)
                        : (!host.isEmpty() ? QStringLiteral("Play Embedded Video (%1)").arg(host) : QStringLiteral("Play Embedded Video"));
                    emitVideoBlock(QStringLiteral("iframe"), resolved, resolved, QString(),
                                   title.isEmpty() ? (host.isEmpty() ? QStringLiteral("Video") : host) : title, label);
                }
                continue;
            }

            if (t == QLatin1String("video")) {
                const QString rawPoster = getAttr(el, "poster").trimmed();
                const QString poster = rawPoster.isEmpty() ? QString() : resolveUrl(rawPoster, m_baseUrl);
                QString rawSrc = getAttr(el, "src").trimmed();
                if (rawSrc.isEmpty()) {
                    for (lxb_dom_node_t *sc = lxb_dom_node_first_child(c); sc; sc = lxb_dom_node_next(sc)) {
                        if (tagName(sc) == QLatin1String("source")) {
                            rawSrc = getAttr(lxb_dom_interface_element(sc), "src").trimmed();
                            if (!rawSrc.isEmpty()) {
                                break;
                            }
                        }
                    }
                }
                if (!rawSrc.isEmpty()) {
                    const QString resolved = resolveUrl(rawSrc, m_baseUrl);
                    emitVideoBlock(QStringLiteral("html5"), resolved, resolved, poster, QStringLiteral("Video"), m_theme.playVideoLabel);
                }
                continue;
            }

            if (t == QLatin1String("figure")) {
                processFigure(c);
                continue;
            }

            if (t == QLatin1String("picture")) {
                lxb_dom_element_t *imgEl = nullptr;
                for (lxb_dom_node_t *pc = lxb_dom_node_first_child(c); pc; pc = lxb_dom_node_next(pc)) {
                    if (tagName(pc) == QLatin1String("img")) {
                        imgEl = lxb_dom_interface_element(pc);
                        break;
                    }
                }
                if (imgEl) {
                    const QString src = resolveImgSrc(imgEl, m_baseUrl, c);
                    const QString cap = getAttr(imgEl, "title").isEmpty() ? getAttr(imgEl, "alt") : getAttr(imgEl, "title");
                    emitImageBlock(src, cap, QString(),
                                   parseDimensionAttr(getAttr(imgEl, "width")),
                                   parseDimensionAttr(getAttr(imgEl, "height")));
                }
                continue;
            }

            if (t == QLatin1String("a")) {
                if (lxb_dom_element_t *imgEl = extractSingleImgChild(c)) {
                    const QString resolvedHref = resolveUrl(getAttr(el, "href"), m_baseUrl);
                    const QString resolvedImg = resolveImgSrc(imgEl, m_baseUrl);
                    if (auto yt = extractYouTubeInfo(resolvedHref)) {
                        const QString title = getAttr(el, "title").isEmpty() ? getAttr(imgEl, "alt") : getAttr(el, "title");
                        const QString label = title.isEmpty() ? QStringLiteral("Play YouTube Video") : (QStringLiteral("Play Video: ") + title);
                        emitVideoBlock(QStringLiteral("iframe"), yt->embedUrl, yt->openUrl,
                                       resolvedImg.isEmpty() ? yt->thumbUrl : resolvedImg,
                                       title.isEmpty() ? QStringLiteral("YouTube Video") : title, label);
                        continue;
                    }
                    const int w = parseDimensionAttr(getAttr(imgEl, "width"));
                    const int h = parseDimensionAttr(getAttr(imgEl, "height"));
                    if (w > 0 && w <= 64) {
                        serializeInlineProse(c, m_proseBuffer);
                        continue;
                    }
                    if (!resolvedImg.isEmpty() && !(h > 0 && h <= 1)) {
                        const QString cap = getAttr(imgEl, "title").isEmpty() ? getAttr(imgEl, "alt") : getAttr(imgEl, "title");
                        emitImageBlock(resolvedImg, cap, resolvedHref, w, h);
                        continue;
                    }
                }
                serializeInlineProse(c, m_proseBuffer);
                continue;
            }

            if (t == QLatin1String("img")) {
                const QString resolvedImg = resolveImgSrc(el, m_baseUrl);
                if (resolvedImg.isEmpty()) {
                    continue;
                }
                const QString vidId = extractYouTubeIdFromThumbUrl(resolvedImg);
                if (!vidId.isEmpty()) {
                    auto yt = extractYouTubeInfo(QStringLiteral("https://www.youtube.com/watch?v=") + vidId);
                    if (yt) {
                        const QString alt = getAttr(el, "alt").trimmed();
                        const QString cleanTitle = (!alt.isEmpty() && alt.compare(QLatin1String("youtube video preview"), Qt::CaseInsensitive) != 0)
                            ? alt
                            : QString();
                        const QString label = cleanTitle.isEmpty() ? QStringLiteral("Play YouTube Video") : (QStringLiteral("Play Video: ") + cleanTitle);
                        emitVideoBlock(QStringLiteral("iframe"), yt->embedUrl, yt->openUrl,
                                       resolvedImg, cleanTitle.isEmpty() ? QStringLiteral("YouTube Video") : cleanTitle, label);
                        consumeGunkiGdprTail(c);
                        continue;
                    }
                }
                const int w = parseDimensionAttr(getAttr(el, "width"));
                const int h = parseDimensionAttr(getAttr(el, "height"));
                if (h > 0 && h <= 1) {
                    continue;
                }
                if (w > 0 && w <= 64) {
                    serializeInlineProse(c, m_proseBuffer);
                    continue;
                }
                const QString cap = getAttr(el, "title").isEmpty() ? getAttr(el, "alt") : getAttr(el, "title");
                emitImageBlock(resolvedImg, cap, QString(), w, h);
                continue;
            }

            if (t == QLatin1String("p") && isEmptySpacerNode(c)) {
                continue;
            }

            if ((t == QLatin1String("div") || t == QLatin1String("section") || t == QLatin1String("article")
                 || t == QLatin1String("main") || t == QLatin1String("header") || t == QLatin1String("footer")
                 || t == QLatin1String("center") || t == QLatin1String("p")
                 || t == QLatin1String("dl") || t == QLatin1String("dt") || t == QLatin1String("dd"))
                && nodeHasSplitChild(c)) {
                processChildren(c);
                continue;
            }

            serializeInlineProse(c, m_proseBuffer);
        }
    }

    QUrl m_baseUrl;
    ReaderTheme m_theme;
    ThemePalette m_palette;
    const QSet<lxb_dom_node_t *> &m_dropped;
    QString m_proseBuffer;
    QList<ReaderBlock> m_blocks;
    QList<GalleryImage> m_gallery;
    QSet<QString> m_seenGallery;
};

} // namespace

QString colorToHex(const QColor &c)
{
    return QStringLiteral("#%1%2%3")
        .arg(qBound(0, c.red(), 255), 2, 16, QLatin1Char('0'))
        .arg(qBound(0, c.green(), 255), 2, 16, QLatin1Char('0'))
        .arg(qBound(0, c.blue(), 255), 2, 16, QLatin1Char('0'));
}

QString blendHex(const QColor &base, const QColor &overlay, double alpha)
{
    const double a = qBound(0.0, alpha, 1.0);
    const QColor blended(
        qRound(base.red() * (1.0 - a) + overlay.red() * a),
        qRound(base.green() * (1.0 - a) + overlay.green() * a),
        qRound(base.blue() * (1.0 - a) + overlay.blue() * a));
    return colorToHex(blended);
}

QString resolveUrl(const QString &rawOrScheme, const QUrl &baseUrl)
{
    if (rawOrScheme.isEmpty()) {
        return {};
    }
    QString raw = rawOrScheme;
    if (raw.startsWith(QLatin1String("kiriflux-img:"))) {
        raw = QUrl::fromPercentEncoding(raw.mid(13).toUtf8());
    }
    raw = raw.trimmed();
    if (raw.isEmpty()) {
        return {};
    }
    if (raw.startsWith(QLatin1String("http://"), Qt::CaseInsensitive)
        || raw.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)
        || raw.startsWith(QLatin1String("data:"), Qt::CaseInsensitive)) {
        return raw;
    }
    if (raw.startsWith(QLatin1String("//"))) {
        const QString scheme = (baseUrl.isValid() && baseUrl.scheme().compare(QLatin1String("http"), Qt::CaseInsensitive) == 0)
            ? QStringLiteral("http:")
            : QStringLiteral("https:");
        return scheme + raw;
    }
    if (!baseUrl.isValid() || baseUrl.isEmpty()) {
        return raw;
    }
    const QUrl resolved = baseUrl.resolved(QUrl(raw));
    return resolved.isValid() ? resolved.toString() : raw;
}

QString toProviderImageUrl(const QString &url, int maxWidth)
{
    if (url.startsWith(QLatin1String("http://"), Qt::CaseInsensitive)
        || url.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) {
        const QString encoded = QString::fromUtf8(QUrl::toPercentEncoding(url));
        if (maxWidth > 0) {
            return QStringLiteral("image://kiriflux/img/maxw=%1/%2").arg(maxWidth).arg(encoded);
        }
        return QStringLiteral("image://kiriflux/img/") + encoded;
    }
    return url;
}

std::optional<YouTubeInfo> extractYouTubeInfo(const QString &urlStr)
{
    if (urlStr.isEmpty()) {
        return std::nullopt;
    }
    QString normalized = urlStr;
    if (normalized.startsWith(QLatin1String("//"))) {
        normalized.prepend(QLatin1String("https:"));
    }
    static const QRegularExpression ytRe(
        QStringLiteral("(?:youtube\\.com/embed/|youtube-nocookie\\.com/embed/|youtube\\.com/shorts/|youtu\\.be/|youtube\\.com/watch\\?(?:[^#]*&)?v=)([A-Za-z0-9_-]{6,})"),
        QRegularExpression::CaseInsensitiveOption);
    const auto m = ytRe.match(normalized);
    if (!m.hasMatch()) {
        return std::nullopt;
    }
    const QString videoId = m.captured(1);
    static const QRegularExpression startRe(QStringLiteral("[?&](?:start|t)=(\\d+)"), QRegularExpression::CaseInsensitiveOption);
    const auto sm = startRe.match(normalized);
    const int start = sm.hasMatch() ? sm.captured(1).toInt() : 0;

    YouTubeInfo info;
    info.videoId = videoId;
    info.thumbUrl = QStringLiteral("https://i.ytimg.com/vi/%1/hqdefault.jpg").arg(videoId);
    info.embedUrl = QStringLiteral("https://www.youtube-nocookie.com/embed/%1?autoplay=1&rel=0%2")
                        .arg(videoId, start > 0 ? QStringLiteral("&start=%1").arg(start) : QString());
    info.openUrl = QStringLiteral("https://www.youtube.com/watch?v=%1%2")
                       .arg(videoId, start > 0 ? QStringLiteral("&t=%1").arg(start) : QString());
    return info;
}

QString extractYouTubeIdFromThumbUrl(const QString &urlStr)
{
    if (urlStr.isEmpty()) {
        return {};
    }
    static const QRegularExpression re1(
        QStringLiteral("(?:(?:i|img)\\.ytimg\\.com/vi(?:_webp)?/|img\\.youtube\\.com/vi/)([A-Za-z0-9_-]{11})/"),
        QRegularExpression::CaseInsensitiveOption);
    const auto m1 = re1.match(urlStr);
    if (m1.hasMatch()) {
        return m1.captured(1);
    }
    static const QRegularExpression re2(
        QStringLiteral("/youtube/([A-Za-z0-9_-]{11})\\.(?:jpe?g|png|webp)(?:\\?|$)"),
        QRegularExpression::CaseInsensitiveOption);
    const auto m2 = re2.match(urlStr);
    return m2.hasMatch() ? m2.captured(1) : QString();
}

bool isKnownVideoEmbedUrl(const QString &urlStr)
{
    if (urlStr.isEmpty()) {
        return false;
    }
    static const QRegularExpression embedRe(
        QStringLiteral("(?:youtube\\.com/embed/|youtube-nocookie\\.com/embed/|youtu\\.be/|youtube\\.com/watch\\?|player\\.vimeo\\.com/video/|/videos/embed/|dailymotion\\.com/embed/video/|player\\.twitch\\.tv|clips\\.twitch\\.tv/embed|odysee\\.com/\\$/embed/|rumble\\.com/embed/|bitchute\\.com/embed/)"),
        QRegularExpression::CaseInsensitiveOption);
    return embedRe.match(urlStr).hasMatch();
}

QString extractHostname(const QString &urlStr)
{
    const QUrl u(urlStr);
    if (u.isValid() && !u.host().isEmpty()) {
        QString host = u.host();
        if (host.startsWith(QLatin1String("www."), Qt::CaseInsensitive)) {
            host.remove(0, 4);
        }
        return host;
    }
    return {};
}

QString stripHtmlToPlainText(const QString &html)
{
    auto doc = parseHtmlDom(html);
    lxb_dom_node_t *body = bodyNode(doc.get());
    if (!body) {
        return {};
    }
    QString raw;
    collectPlainText(body, raw);
    raw.replace(QChar(0x00A0), QLatin1Char(' '));
    static const QRegularExpression wsRe(QStringLiteral("\\s+"));
    raw.replace(wsRe, QStringLiteral(" "));
    return raw.trimmed();
}

bool hasMeaningfulHtmlContent(const QString &html)
{
    if (html.trimmed().isEmpty()) {
        return false;
    }
    auto doc = parseHtmlDom(html);
    lxb_dom_node_t *body = bodyNode(doc.get());
    if (!body) {
        return false;
    }
    if (containsMediaElement(body)) {
        return true;
    }
    QString text;
    collectPlainText(body, text);
    return !isWhitespaceOrNbspOnly(text);
}

static void collectImageUrlsRecursive(lxb_dom_node_t *node, const QUrl &baseUrl, QSet<QUrl> &seen, QList<QUrl> &out)
{
    for (lxb_dom_node_t *c = lxb_dom_node_first_child(node); c; c = lxb_dom_node_next(c)) {
        if (c->type != LXB_DOM_NODE_TYPE_ELEMENT) {
            continue;
        }
        const QString t = tagName(c);
        if (isSkippedTag(t)) {
            continue;
        }
        if (t == QLatin1String("img")) {
            const QString resolvedStr = resolveImgSrc(lxb_dom_interface_element(c), baseUrl);
            const QUrl resolved(resolvedStr);
            const bool validScheme = (resolved.scheme() == QLatin1String("http") || resolved.scheme() == QLatin1String("https"));
            if (resolved.isValid() && validScheme && !resolved.host().isEmpty() && !seen.contains(resolved)) {
                seen.insert(resolved);
                out.append(resolved);
            }
        } else {
            collectImageUrlsRecursive(c, baseUrl, seen, out);
        }
    }
}

QList<QUrl> extractImageUrls(const QString &html, const QUrl &baseUrl)
{
    auto doc = parseHtmlDom(html);
    lxb_dom_node_t *body = bodyNode(doc.get());
    if (!body) {
        return {};
    }
    QSet<QUrl> seen;
    QList<QUrl> urls;
    collectImageUrlsRecursive(body, baseUrl, seen, urls);
    return urls;
}

QList<GalleryImage> extractArticleImages(const QString &html, const QUrl &baseUrl)
{
    return parseReaderDocument(html, baseUrl).gallery;
}

ReaderDocument parseReaderDocument(const QString &html, const QUrl &baseUrl, const ReaderTheme &theme)
{
    if (html.trimmed().isEmpty()) {
        return {};
    }
    auto doc = parseHtmlDom(html);
    lxb_dom_node_t *body = bodyNode(doc.get());
    if (!body) {
        return {};
    }
    const QString articleHost = extractHostname(baseUrl.toString()).toLower();
    const QSet<lxb_dom_node_t *> dropped = collectDroppedAdNodes(body, baseUrl, articleHost);
    DocumentBuilder builder(baseUrl, theme, dropped);
    return builder.build(body);
}

} // namespace HtmlDocumentParser
