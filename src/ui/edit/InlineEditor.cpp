#include "ui/edit/InlineEditor.hpp"

#include "engine/edit/StandardFont.hpp"

#include <QApplication>
#include <QDebug>
#include <QPainter>
#include <QAbstractTextDocumentLayout>
#include <QFontMetricsF>
#include <QInputMethod>
#include <QKeyEvent>
#include <QFocusEvent>
#include <QScrollBar>
#include <QWheelEvent>
#include <QTextBlock>
#include <QTextLayout>
#include <QTextLine>
#include <QTextBlockFormat>
#include <QTextCursor>
#include <QTextListFormat>
#include <QGraphicsOpacityEffect>
#include <QTimer>

#include <cmath>
#include <limits>
#include <utility>

InlineEditor::InlineEditor(QWidget *parent)
    : QTextEdit(parent)
{
    setObjectName(QStringLiteral("InlineEditor"));
    setFrameShape(QFrame::NoFrame);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    setLineWrapMode(QTextEdit::WidgetWidth);
    setAttribute(Qt::WA_DeleteOnClose, false);
    setContextMenuPolicy(Qt::NoContextMenu);
    auto *opacity = new QGraphicsOpacityEffect(this);
    opacity->setOpacity(1.0);
    setGraphicsEffect(opacity);

    document()->setDocumentMargin(0);
    m_caretTimer = new QTimer(this);
    m_caretTimer->setInterval(530);
    connect(m_caretTimer, &QTimer::timeout, this, [this]() {
        m_caretOn = !m_caretOn;
        viewport()->update();
    });
    m_caretTimer->start();
    for (QScrollBar *bar : { horizontalScrollBar(), verticalScrollBar() })
        connect(bar, &QScrollBar::valueChanged, this, [this, bar](int value) {
            if (value != 0 && usesEngineLayout()) bar->setValue(0);
        });
    connect(this, &QTextEdit::textChanged, this, [this]() {
        const QString now = toPlainText();
        if (now != m_lastText && !m_caretPinned) {
            m_caretOn = true;
            m_caretTimer->start();
        }
        m_lastText = now;
        relayout();
        Q_EMIT changed(now);
        QTimer::singleShot(0, this, &InlineEditor::updateVerticalAlignment);
    });
    connect(this, &QTextEdit::cursorPositionChanged, this, [this]() {
        if (usesEngineLayout()) viewport()->update();
        m_lookAt = -1;
        Q_EMIT lookChanged();
    });
}

bool InlineEditor::event(QEvent *e)
{
    // Undo and redo with Shift belong to the window, not to the text field's own redo.
    if (e->type() == QEvent::ShortcutOverride) {
        const QKeyCombination pressed = static_cast<QKeyEvent *>(e)->keyCombination();
        if (pressed == QKeyCombination(Qt::CTRL | Qt::SHIFT, Qt::Key_Z)
                || pressed == QKeyCombination(Qt::CTRL | Qt::SHIFT, Qt::Key_Y)) {
            e->ignore();
            return false;
        }
    }
    return QTextEdit::event(e);
}

bool InlineEditor::focusInFormatting()
{
    // The format bar and the text panel act on the open edit; moving there
    // must neither end it nor have the editor take the focus back.
    for (QWidget *w = QApplication::focusWidget(); w; w = w->parentWidget())
        if (w->objectName() == QLatin1String("TextPanel")
                || w->objectName() == QLatin1String("FormatBar"))
            return true;
    return false;
}

bool InlineEditor::usesEngineLayout() const
{
    return !m_glyphs && m_source;
}

void InlineEditor::applyStyle()
{

    QString family = m_family;
    family.remove(u'\'').remove(u'"');
    QStringList candidates;
    if (!m_standardFace && !family.isEmpty()) candidates << family;
    candidates << StandardFont::qtFamilies(StandardFont::kindOf(m_family));
    QStringList quoted;
    for (const QString &k : std::as_const(candidates))
        quoted << QStringLiteral("'%1'").arg(k);
    const QString familyList = quoted.join(QStringLiteral(", "));
    const qreal pad = usesEngineLayout() ? 0.0 : qMax(0.0, m_box.paddingPt * m_scale);
    const qreal tracking = m_box.characterSpacingPt * m_scale;
    QFont doc = styledFont(m_currentFontPx);
    if (!qFuzzyIsNull(tracking))
        doc.setLetterSpacing(QFont::AbsoluteSpacing, tracking);
    setFont(doc);
    document()->setDefaultFont(doc);
    // The ink keeps its opacity, as of text set gray as black under one.
    const QString ink = m_glyphs ? QStringLiteral("rgba(%1, %2, %3, %4)").arg(m_currentColor.red()).arg(m_currentColor.green())
                                       .arg(m_currentColor.blue()).arg(m_currentColor.alpha())
                                 : QStringLiteral("transparent");
    setStyleSheet(QString(
        "QTextEdit#InlineEditor {"
        "  background: transparent;"
        "  border: none;"
        "  font-family: %1;"
        "  font-weight: %2;"
        "  font-style: %3;"
        "  text-decoration: %8;"
        "  padding: %5px;"
        "  letter-spacing: %6px;"
        "  color: %4;"
        "  selection-color: %4;"
        "  selection-background-color: %7;"
        "}")
        .arg(familyList)
        .arg(m_bold ? 700 : 400)
        .arg(m_italic ? QStringLiteral("italic") : QStringLiteral("normal"))
        .arg(ink)
        .arg(pad, 0, 'f', 1)
        .arg(tracking, 0, 'f', 2)
        .arg(m_glyphs ? QStringLiteral("rgba(59,130,246,255)")
                      : QStringLiteral("transparent"))
        .arg(m_underline ? QStringLiteral("underline")
                         : QStringLiteral("none")));
    setCursorWidth(m_glyphs ? 1 : 0);
}

void InlineEditor::applyParagraphSpacing()
{
    if (usesEngineLayout()) return;
    const qreal spacing = qMax(0.0, m_box.paragraphSpacingPt * m_scale);
    QTextCursor cursor(document());
    cursor.beginEditBlock();
    for (QTextBlock block = document()->begin(); block.isValid(); block = block.next()) {
        QTextCursor blockCursor(block);
        QTextBlockFormat fmt = block.blockFormat();
        fmt.setBottomMargin(block.next().isValid() ? spacing : 0.0);
        Qt::Alignment alignment = Qt::AlignLeft;
        if (m_box.horizontalAlign == TextBoxProperties::HorizontalAlign::Center) alignment = Qt::AlignHCenter;
        else if (m_box.horizontalAlign == TextBoxProperties::HorizontalAlign::Right) alignment = Qt::AlignRight;
        else if (m_box.horizontalAlign == TextBoxProperties::HorizontalAlign::Justify) alignment = Qt::AlignJustify;
        fmt.setAlignment(alignment);
        fmt.setIndent(m_box.indentLevel);
        if (m_box.lineSpacingMultiplier > 0.0)
            fmt.setLineHeight(m_box.lineSpacingMultiplier * 100.0,
                              QTextBlockFormat::ProportionalHeight);
        else if (m_lineSpacingPt > 0.0)
            fmt.setLineHeight(m_lineSpacingPt * m_scale,
                              QTextBlockFormat::FixedHeight);
        else
            fmt.setLineHeight(100.0, QTextBlockFormat::ProportionalHeight);
        blockCursor.setBlockFormat(fmt);
    }
    QTextCursor all(document());
    all.select(QTextCursor::Document);
    if (m_box.listStyle == TextBoxProperties::ListStyle::None) {
        QTextBlockFormat fmt = all.blockFormat();
        fmt.setObjectIndex(-1);
        all.setBlockFormat(fmt);
    } else {
        QTextListFormat list;
        list.setStyle(m_box.listStyle == TextBoxProperties::ListStyle::Numbered
                          ? QTextListFormat::ListDecimal
                          : QTextListFormat::ListDisc);
        list.setIndent(qMax(1, m_box.indentLevel + 1));
        all.createList(list);
    }
    cursor.endEditBlock();
}

void InlineEditor::setBoxProperties(const TextBoxProperties &properties, qreal scale)
{
    m_box = properties;
    m_scale = qMax<qreal>(0.01, scale);
    applyStyle();
    applyParagraphSpacing();
    if (auto *effect = qobject_cast<QGraphicsOpacityEffect *>(graphicsEffect()))
        effect->setOpacity(qBound(0.0, m_box.opacity, 1.0));
    relayout();
    QTimer::singleShot(0, this, &InlineEditor::updateVerticalAlignment);
}

void InlineEditor::updateVerticalAlignment()
{
    int extra = 0;
    if (!usesEngineLayout() && m_box.verticalAlign != TextBoxProperties::VerticalAlign::Top) {
        const int content = qCeil(document()->documentLayout()->documentSize().height());
        const int free = qMax(0, height() - content);
        extra = m_box.verticalAlign == TextBoxProperties::VerticalAlign::Center
                    ? free / 2 : free;
    }
    setViewportMargins(0, extra, 0, 0);
}

void InlineEditor::resizeEvent(QResizeEvent *e)
{
    QTextEdit::resizeEvent(e);
    QTimer::singleShot(0, this, &InlineEditor::updateVerticalAlignment);
}

void InlineEditor::scrollContentsBy(int dx, int dy)
{
    if (usesEngineLayout()) return;
    QTextEdit::scrollContentsBy(dx, dy);
}

QFont InlineEditor::styledFont(qreal pixelFontSize) const
{
    const StandardFont::Kind art = StandardFont::kindOf(m_family);
    QFont f;
    if (m_standardFace) {
        f.setFamilies(StandardFont::qtFamilies(art));
    } else {
        f.setFamily(m_family.isEmpty() ? QStringLiteral("Helvetica") : m_family);
        f.setFamilies(QStringList(m_family) + StandardFont::qtFamilies(art));
    }
    f.setStyleHint(art == StandardFont::Kind::Mono  ? QFont::TypeWriter
                 : art == StandardFont::Kind::Serif ? QFont::Serif
                                                    : QFont::SansSerif);
    f.setPointSizeF(qMax(0.5, pixelFontSize) * 72.0 / screenDpi());
    f.setHintingPreference(QFont::PreferNoHinting);
    f.setBold(m_bold);
    f.setItalic(m_italic);
    f.setUnderline(m_underline);
    return f;
}

void InlineEditor::refreshMetrics()
{
    const QString text = plainText();
    if (!m_metricsStale && text == m_metricsText) return;
    const QList<TextLayout::Source> sources = charSources();
    const QList<TextLayout::Mark> marks = charMarks();
    if (m_metricsStale || !m_metrics.covers(text, sources, marks))
        m_metrics = m_source ? m_source(text) : TextLayout::Metrics();
    m_metricsText  = text;
    m_metricsStale = false;
    m_styles  = m_metrics.stylesOf(text, sources, marks);
    m_sizePt  = m_metrics.sizeFor(m_styles);
    m_advance = m_metrics.advanceFor(m_styles);
    m_onScan  = m_metrics.holdGaps ? m_metrics.onScan(text, sources, marks, m_styles) : TextLayout::OnScan();
    Q_EMIT lookChanged();
}

void InlineEditor::relayout()
{
    m_lines.clear();
    if (!usesEngineLayout()) return;
    refreshMetrics();
    if (!m_metrics.isValid()) return;

    const double size = m_sizePt;
    TextLayout::Params params;
    params.lineStepPt         = TextLayout::lineStep(size, m_lineSpacingPt);
    params.lineStepSet        = !qFuzzyIsNull(m_box.lineSpacingMultiplier);
    params.paragraphSpacingPt = m_box.paragraphSpacingPt;
    params.charSpacingPt      = m_box.characterSpacingPt;
    params.list               = m_box.listStyle;
    params.align              = m_box.horizontalAlign;
    params.anchor             = m_metrics.anchor;
    params.holdGaps           = m_metrics.holdGaps;
    params.scanWiderPt        = m_metrics.holdGaps ? m_box.characterSpacingPt - m_metrics.scanSpacingPt : 0.0;
    params.scanScale          = m_metrics.scanScale;
    if (m_metrics.holdGaps) {
        params.anew = m_onScan.anew;
        params.own  = m_metrics.advanceFor(m_onScan.own);
    }
    const TextLayout::Result result = TextLayout::layout(
        m_metricsText, params, m_box, QRectF(m_metrics.boxTopLeft, m_boundsPt), size,
        m_wraps, m_hasAnchor, m_anchorPt, m_metrics.originals, m_advance);
    m_lines  = result.lines;
    m_origin = result.firstBaseline;
    viewport()->update();
}

void InlineEditor::setMetricsSource(MetricsSource source)
{
    m_source = std::move(source);
    m_metricsStale = true;
    if (usesEngineLayout()) setLineWrapMode(QTextEdit::NoWrap);
    applyStyle();
    relayout();
}

void InlineEditor::invalidateMetrics()
{
    m_metricsStale = true;
    relayout();
}

void InlineEditor::setLayoutBox(const QSizeF &boundsPt, bool wraps)
{
    m_boundsPt = boundsPt;
    m_wraps    = wraps;
    if (usesEngineLayout()) setLineWrapMode(QTextEdit::NoWrap);
    else setLineWrapMode(wraps ? QTextEdit::WidgetWidth : QTextEdit::NoWrap);
    relayout();
}

void InlineEditor::setPixelOffset(const QPointF &offset)
{
    if (offset == m_pixelOffset) return;
    m_pixelOffset = offset;
    viewport()->update();
}

void InlineEditor::setTextAnchor(bool valid, const QPointF &penOffsetPt)
{
    m_hasAnchor = valid;
    m_anchorPt  = penOffsetPt;
    relayout();
}

int InlineEditor::lineOf(int position) const
{
    int best = 0;
    for (int i = 0; i < m_lines.size(); ++i) {
        if (m_lines.at(i).start > position) break;
        best = i;
    }
    return best;
}

double InlineEditor::advanceTo(const TextLayout::Line &line, int position) const
{
    if (!m_advance) return 0.0;
    return TextLayout::xAt(line, m_metricsText, position, m_box.characterSpacingPt, m_advance);
}

QPointF InlineEditor::caretPointPt(int position) const
{
    if (m_lines.isEmpty()) return m_origin;
    const TextLayout::Line &line = m_lines.at(lineOf(position));
    return QPointF(m_origin.x() + line.x + advanceTo(line, position),
                   m_origin.y() + line.y);
}

QRectF InlineEditor::caretRectPx(int position) const
{
    const QPointF p = caretPointPt(position) * m_scale + m_pixelOffset;
    const double sizePx = m_sizePt * m_scale;
    return QRectF(p.x(), p.y() - sizePx * 0.85, qMax(1.0, sizePx / 11.0), sizePx * 1.1);
}

int InlineEditor::positionOnLine(int lineIndex, double xPt) const
{
    if (lineIndex < 0 || lineIndex >= m_lines.size()) return textCursor().position();
    const TextLayout::Line &line = m_lines.at(lineIndex);
    const int end = line.start + line.length;
    int best = line.start;
    double bestDistance = std::abs(xPt);
    for (int i = line.start; i < end;) {
        i += m_metricsText.at(i).isHighSurrogate() && i + 1 < end ? 2 : 1;
        const double d = std::abs(advanceTo(line, i) - xPt);
        if (d < bestDistance) { bestDistance = d; best = i; }
    }
    return best;
}

int InlineEditor::positionAt(const QPoint &viewportPos) const
{
    if (m_lines.isEmpty()) return cursorForPosition(viewportPos).position();
    const double yPt = (viewportPos.y() - m_pixelOffset.y()) / m_scale;
    const double size = m_sizePt;
    int lineIndex = 0;
    double bestDistance = std::numeric_limits<double>::max();
    for (int i = 0; i < m_lines.size(); ++i) {
        const double d = std::abs(yPt - (m_origin.y() + m_lines.at(i).y - size * 0.3));
        if (d < bestDistance) { bestDistance = d; lineIndex = i; }
    }
    const TextLayout::Line &line = m_lines.at(lineIndex);
    return positionOnLine(lineIndex, (viewportPos.x() - m_pixelOffset.x()) / m_scale
                                         - m_origin.x() - line.x);
}

void InlineEditor::placeCaretAt(const QPoint &viewportPos)
{
    m_goalXPt = -1.0;
    moveCursorTo(positionAt(viewportPos), false);
}

void InlineEditor::moveCursorTo(int position, bool keepAnchor)
{
    QTextCursor c = textCursor();
    c.setPosition(qBound(0, position, document()->characterCount() - 1),
                  keepAnchor ? QTextCursor::KeepAnchor : QTextCursor::MoveAnchor);
    setTextCursor(c);
    m_caretOn = true;
    if (!m_caretPinned) m_caretTimer->start();
    viewport()->update();
}

void InlineEditor::paintEvent(QPaintEvent *e)
{
    if (!m_paintsOnScreen) return;
    QTextEdit::paintEvent(e);
    if (!usesEngineLayout() || m_lines.isEmpty()) return;
    QPainter p(viewport());
    paintSelection(p);
    if (m_caretOn && (hasFocus() || m_caretPinned)) paintCaret(p);
}

void InlineEditor::paintCaret(QPainter &p) const
{
    p.fillRect(caretRectPx(textCursor().position()),
               m_currentColor.isValid() ? m_currentColor : QColor(Qt::black));
}

QString InlineEditor::plainText() const
{
    return toPlainText();
}

QString InlineEditor::laidOutText() const
{
    if (usesEngineLayout())
        return m_lines.isEmpty() ? plainText()
                                 : TextLayout::withSoftBreaks(plainText(), m_lines);

    (void)document()->size();
    QString out;
    for (QTextBlock block = document()->begin(); block.isValid();
         block = block.next()) {
        if (!out.isEmpty()) out += QLatin1Char('\n');
        const QTextLayout *layout = block.layout();
        if (!layout || layout->lineCount() <= 1) { out += block.text(); continue; }
        const QString text = block.text();
        for (int i = 0; i < layout->lineCount(); ++i) {
            const QTextLine line = layout->lineAt(i);
            if (i > 0) out += QLatin1Char('\n');
            out += QStringView(text).mid(line.textStart(), line.textLength())
                       .toString();
        }
    }
    return out;
}

qreal InlineEditor::firstBaselineOffset() const
{
    if (usesEngineLayout() && m_metrics.isValid()) return m_origin.y() * m_scale;
    const QTextBlock block = document()->firstBlock();
    if (block.isValid() && block.layout() && block.layout()->lineCount() > 0) {
        const QTextLine line = block.layout()->lineAt(0);
        return block.layout()->position().y() + line.y() + line.ascent();
    }
    return QFontMetricsF(styledFont(m_currentFontPx)).ascent();
}

QList<QList<double>> InlineEditor::paragraphCharXPt() const
{
    // Where each character of each paragraph is set, from where the paragraph
    // starts, and last where it ends, spaces at the end included.
    QList<QList<double>> out;
    if (!usesEngineLayout() || !m_metrics.isValid() || m_metricsText != toPlainText()) return out;
    QList<double> starts;
    for (const TextLayout::Line &line : m_lines) {
        while (out.size() <= line.paragraph) {
            out.append(QList<double>());
            starts.append(line.x);
        }
        QList<double> &xs = out[line.paragraph];
        if (!xs.isEmpty()) xs.removeLast();
        const double shift = line.x - starts.at(line.paragraph);
        for (int i = line.start; i <= line.start + line.length; ++i)
            xs.append(shift + advanceTo(line, i));
    }
    return out;
}

double InlineEditor::contentWidthPt() const
{
    if (usesEngineLayout() && m_metrics.isValid()) {
        double width = 0.0;
        // What the text needs, not where its alignment puts it in a wider box.
        for (const TextLayout::Line &line : m_lines)
            width = qMax(width, m_origin.x() + line.x - line.alignShift + line.width);
        return width + m_box.paddingPt;
    }
    qreal widest = 0.0;
    const QFontMetricsF fm(styledFont(m_currentFontPx));
    for (QTextBlock b = document()->begin(); b.isValid(); b = b.next())
        widest = qMax(widest, fm.horizontalAdvance(b.text()) / qMax(0.01, m_scale));
    return widest;
}

double InlineEditor::contentHeightPt() const
{
    if (usesEngineLayout() && m_metrics.isValid()) {
        const double size = m_sizePt;
        const bool anchored = m_hasAnchor && qFuzzyIsNull(m_box.paddingPt)
                           && m_box.verticalAlign == TextBoxProperties::VerticalAlign::Top;
        const double first = anchored ? m_anchorPt.y() : m_box.paddingPt + size * 0.8;
        const double last  = m_lines.isEmpty() ? 0.0 : m_lines.constLast().y;
        return first + last + size * 0.3 + m_box.paddingPt;
    }
    return document()->size().height() / qMax(0.01, m_scale);
}

void InlineEditor::present(const QString &text, qreal pixelFontSize, const QColor &color,
                           const QString &family, bool bold, bool italic,
                           bool underline)
{
    m_currentColor  = color.isValid() ? color : QColor(0x11, 0x11, 0x11);
    m_currentFontPx = qMax(0.5, qreal(pixelFontSize));
    m_family        = family;
    m_bold          = bold;
    m_italic        = italic;
    m_underline     = underline;
    m_metricsStale  = true;
    m_goalXPt       = -1.0;
    applyStyle();
    // The new text takes nothing of the format the last one ended in.
    setCurrentCharFormat(QTextCharFormat());
    setPlainText(TextLayout::withoutSoftBreaks(text));
    applyParagraphSpacing();
    moveCursor(QTextCursor::End);
    relayout();
    show();
}

void InlineEditor::setFontSize(int pixelFontSize)
{
    setFontSizeF(pixelFontSize);
}

void InlineEditor::setFontSizeF(qreal pixelFontSize)
{
    m_currentFontPx = qMax(0.5, pixelFontSize);
    applyStyle();
}

void InlineEditor::paintSelection(QPainter &p) const
{
    const QTextCursor c = textCursor();
    if (!c.hasSelection()) return;
    const int from = qMin(c.anchor(), c.position());
    const int to = qMax(c.anchor(), c.position());
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(59, 130, 246, 38));
    const double sizePx = m_sizePt * m_scale;
    for (const TextLayout::Line &line : m_lines) {
        const int a = qMax(from, line.start);
        const int b = qMin(to, line.start + line.length);
        if (a >= b) continue;
        const double x0 = (m_origin.x() + line.x + advanceTo(line, a)) * m_scale + m_pixelOffset.x();
        const double x1 = (m_origin.x() + line.x + advanceTo(line, b)) * m_scale + m_pixelOffset.x();
        const double baseline = (m_origin.y() + line.y) * m_scale + m_pixelOffset.y();
        p.drawRect(QRectF(x0, baseline - sizePx * 0.85, x1 - x0, sizePx * 1.1));
    }
}

qreal InlineEditor::screenDpi() const
{
    const qreal dpi = logicalDpiY();
    return dpi > 1.0 ? dpi : 96.0;
}

void InlineEditor::setCaretVisible(bool on)
{
    m_caretPinned = true;
    m_caretTimer->stop();
    m_caretOn = on;
    viewport()->update();
}

void InlineEditor::setLineSpacingPt(qreal pt)
{
    if (qFuzzyCompare(m_lineSpacingPt + 1.0, pt + 1.0)) return;
    m_lineSpacingPt = qMax(0.0, pt);
    applyParagraphSpacing();
    relayout();
}

void InlineEditor::setGlyphsVisible(bool on)
{
    if (m_glyphs == on) return;
    m_glyphs = on;
    applyStyle();
    relayout();
}

void InlineEditor::setColor(const QColor &color)
{
    if (!color.isValid()) return;
    m_currentColor = color;
    applyStyle();
}

void InlineEditor::setStandardFace(bool on)
{
    if (m_standardFace == on) return;
    m_standardFace = on;
    applyStyle();
}

void InlineEditor::setTextFont(const QString &family, bool bold, bool italic,
                               bool underline)
{
    m_family    = family;
    m_bold      = bold;
    m_italic    = italic;
    m_underline = underline;
    applyStyle();
}

void InlineEditor::mousePressEvent(QMouseEvent *e)
{
#ifdef OPENPDF_MOBILE
    // On selected text Qt would begin its own drag, which fails on Android.
    QTextCursor selected = textCursor();
    const int anchor = selected.anchor();
    if (usesEngineLayout() && selected.hasSelection()) {
        selected.clearSelection();
        setTextCursor(selected);
    }
#endif
    QTextEdit::mousePressEvent(e);
    if (!usesEngineLayout() || e->button() != Qt::LeftButton) return;
    m_goalXPt = -1.0;
#ifdef OPENPDF_MOBILE
    if (e->modifiers() & Qt::ShiftModifier) moveCursorTo(anchor, false);
#endif
    moveCursorTo(positionAt(e->position().toPoint()),
                 e->modifiers() & Qt::ShiftModifier);
}

void InlineEditor::mouseMoveEvent(QMouseEvent *e)
{
    QTextEdit::mouseMoveEvent(e);
    if (!usesEngineLayout() || !(e->buttons() & Qt::LeftButton)) return;
    moveCursorTo(positionAt(e->position().toPoint()), true);
}

void InlineEditor::mouseDoubleClickEvent(QMouseEvent *e)
{
    if (!usesEngineLayout() || e->button() != Qt::LeftButton) {
        QTextEdit::mouseDoubleClickEvent(e);
        return;
    }
    QTextCursor c(document());
    c.setPosition(positionAt(e->position().toPoint()));
    c.select(QTextCursor::WordUnderCursor);
    setTextCursor(c);
    viewport()->update();
}

QVariant InlineEditor::inputMethodQuery(Qt::InputMethodQuery query) const
{
    if (usesEngineLayout() && query == Qt::ImCursorRectangle)
        return caretRectPx(textCursor().position()).translated(viewport()->pos());
#ifdef OPENPDF_MOBILE
    if (usesEngineLayout() && query == Qt::ImAnchorRectangle)
        return caretRectPx(textCursor().anchor()).translated(viewport()->pos());
    // Asked several times per key; Qt would put together data for the clipboard for it.
    if (query == Qt::ImCurrentSelection && !textCursor().hasSelection()) return QString();
#endif
    return QTextEdit::inputMethodQuery(query);
}

#ifdef OPENPDF_MOBILE
QVariant InlineEditor::inputMethodQuery(Qt::InputMethodQuery query, QVariant argument) const
{
    const bool place = argument.userType() == QMetaType::QPointF || argument.userType() == QMetaType::QPoint;
    if (usesEngineLayout() && place
            && (query == Qt::ImCursorPosition || query == Qt::ImAbsolutePosition)) {
        const int position = positionAt(argument.toPointF().toPoint() - viewport()->pos());
        return query == Qt::ImAbsolutePosition ? position : position - textCursor().block().position();
    }
    if (!argument.isValid()) return inputMethodQuery(query);
    return QTextEdit::inputMethodQuery(query, argument);
}

void InlineEditor::inputMethodEvent(QInputMethodEvent *e)
{
    if (m_settling) return;
    const QString word = e->preeditString();
    if (word.isEmpty() || !usesEngineLayout()) {
        QTextEdit::inputMethodEvent(e);
        return;
    }
    // Only what is in the text is drawn, so a word the keyboard still holds goes there at once.
    QTextCursor cursor = textCursor();
    cursor.removeSelectedText();
    const int start = cursor.position() + e->replacementStart();
    cursor.setPosition(start);
    cursor.setPosition(start + e->replacementLength(), QTextCursor::KeepAnchor);
    const QString had = cursor.selectedText();
    // A key has changed the text since: the keyboard would put its old word back and starts over instead.
    if (had != word && word == m_heldWord && e->replacementLength() > 0) {
        QMetaObject::invokeMethod(QGuiApplication::inputMethod(), &QInputMethod::reset, Qt::QueuedConnection);
    } else {
        int same = 0;
        while (same < qMin(had.size(), word.size()) && had.at(same) == word.at(same)) ++same;
        cursor.setPosition(start + same);
        cursor.setPosition(start + int(had.size()), QTextCursor::KeepAnchor);
        if (had != word) cursor.insertText(word.mid(same));
        for (const QInputMethodEvent::Attribute &a : e->attributes()) {
            if (a.type != QInputMethodEvent::Cursor || start + a.start == textCursor().position()) continue;
            cursor.setPosition(start + a.start);
            setTextCursor(cursor);
        }
    }
    // Told that the word is in, the keyboard goes on with it; what it sends for that is there already.
    m_heldWord = word;
    m_settling = true;
    QGuiApplication::inputMethod()->commit();
    m_settling = false;
}
#endif

void InlineEditor::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Escape) {
        Q_EMIT cancelled();
        return;
    }
    if (e->matches(QKeySequence::Copy) && !textCursor().hasSelection()) {
        copyAll();
        return;
    }

    if (e->key() == Qt::Key_Delete) {
        const QTextCursor c = textCursor();
        const int selStart = qMin(c.anchor(), c.position());
        const int selEnd   = qMax(c.anchor(), c.position());
        if (selStart == 0 && selEnd == toPlainText().length() && selEnd > 0) {
            if (!m_committing) {
                m_committing = true;
                Q_EMIT committed(QString());
            }
            return;
        }
    }

    const bool plainMove = !(e->modifiers() & ~(Qt::ShiftModifier | Qt::KeypadModifier));
    if (usesEngineLayout() && !m_lines.isEmpty() && plainMove) {
        const bool keep = e->modifiers() & Qt::ShiftModifier;
        const int position = textCursor().position();
        const int lineIndex = lineOf(position);
        const TextLayout::Line line = m_lines.at(lineIndex);
        switch (e->key()) {
        case Qt::Key_Up:
        case Qt::Key_Down: {
            if (m_goalXPt < 0.0) m_goalXPt = caretPointPt(position).x();
            const double goal = m_goalXPt;
            const int target = lineIndex + (e->key() == Qt::Key_Up ? -1 : 1);
            if (target < 0) moveCursorTo(0, keep);
            else if (target >= m_lines.size())
                moveCursorTo(document()->characterCount() - 1, keep);
            else
                moveCursorTo(positionOnLine(target, goal - m_origin.x() - m_lines.at(target).x),
                             keep);
            m_goalXPt = goal;
            return;
        }
        case Qt::Key_Home:
            m_goalXPt = -1.0;
            moveCursorTo(line.start, keep);
            return;
        case Qt::Key_End:
            m_goalXPt = -1.0;
            moveCursorTo(line.start + line.length, keep);
            return;
        default:
            break;
        }
    }
    m_goalXPt = -1.0;
    QTextEdit::keyPressEvent(e);
}

void InlineEditor::wheelEvent(QWheelEvent *e)
{

    e->accept();
    QWidget *w = parentWidget();
    while (w && !qobject_cast<QAbstractScrollArea *>(w))
        w = w->parentWidget();
    if (auto *area = qobject_cast<QAbstractScrollArea *>(w)) {
        QWidget *vp = area->viewport();
        QWheelEvent copy(vp->mapFromGlobal(e->globalPosition().toPoint()),
                         e->globalPosition(), e->pixelDelta(), e->angleDelta(),
                         e->buttons(), e->modifiers(), e->phase(),
                         e->inverted());
        QApplication::sendEvent(vp, &copy);
    }
}

void InlineEditor::focusOutEvent(QFocusEvent *e)
{
    // A menu opened over the edit, its context menu included, does not end it.
    if (e->reason() == Qt::PopupFocusReason) {
        QTextEdit::focusOutEvent(e);
        return;
    }
    if (m_suppressFocusOut || m_dragMode) {
        m_suppressFocusOut = false;
        QTextEdit::focusOutEvent(e);
        return;
    }
    QTextEdit::focusOutEvent(e);
#ifdef OPENPDF_MOBILE
    // A list to pick from is a window of its own here, and when it goes, so does
    // the focus for a moment. Leaving the app ends the edit elsewhere.
    if (e->reason() == Qt::ActiveWindowFocusReason) return;
#endif

    if (focusInFormatting()) return;
    if (!m_committing) {
        m_committing = true;
        Q_EMIT committed(toPlainText());
    }
}
