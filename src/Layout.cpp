#include "Internal.h"

#include <QChar>

#include <algorithm>
#include <limits>

namespace ktype {
namespace detail {

QVector<Token> tokenize(const QString& text)
{
    QVector<Token> tokens;
    int i = 0;
    while (i < text.size()) {
        const QChar c = text.at(i);
        if (c == QLatin1Char('\n')) {
            tokens.push_back({QString(c), i, true});
            ++i;
            continue;
        }
        if (c == QLatin1Char('\r')) {
            // CR / CRLF 都算一次换行。以前 '\r' 走 isSpace() 变成一个空格 token，
            // 于是 Windows 换行多占一个字宽、还会误触发 spacePauseMs
            const int start = i;
            ++i;
            if (i < text.size() && text.at(i) == QLatin1Char('\n'))
                ++i;
            tokens.push_back({QStringLiteral("\n"), start, true});
            continue;
        }
        if (c.isSpace()) {
            tokens.push_back({QString(c), i, false});
            ++i;
            continue;
        }
        if (c.unicode() < 128 && (c.isLetterOrNumber() || c == QLatin1Char('\'') || c == QLatin1Char('-'))) {
            int j = i;
            while (j < text.size()) {
                const QChar d = text.at(j);
                if (d.unicode() >= 128)
                    break;
                if (!d.isLetterOrNumber() && d != QLatin1Char('\'') && d != QLatin1Char('-')
                    && d != QLatin1Char('_'))
                    break;
                ++j;
            }
            tokens.push_back({text.mid(i, j - i), i, false});
            i = j;
            continue;
        }
        const int length = (c.isHighSurrogate() && i + 1 < text.size()) ? 2 : 1;
        tokens.push_back({text.mid(i, length), i, false});
        i += length;
    }
    return tokens;
}

QVector<WrappedLine> wrapTokens(const QVector<Token>& tokens, const QFontMetricsF& metrics,
                                qreal maxWidth)
{
    QVector<WrappedLine> lines;
    QVector<Token> current;
    qreal currentWidth = 0;

    auto flush = [&](bool droppedSpace) {
        lines.push_back({current, droppedSpace});
        current.clear();
        currentWidth = 0;
    };

    for (const Token& token : tokens) {
        if (token.newline) {
            flush(false);
            continue;
        }
        const qreal width = metrics.horizontalAdvance(token.text);
        if (!current.isEmpty() && currentWidth + width > maxWidth) {
            if (token.text.trimmed().isEmpty()) {  // 行尾空格直接吞掉
                flush(true);
                continue;
            }
            flush(false);
        }
        if (width > maxWidth && token.text.size() > 1) {  // 超长单词按字符拆
            int k = 0;
            while (k < token.text.size()) {
                const QChar c = token.text.at(k);
                const int length = (c.isHighSurrogate() && k + 1 < token.text.size()) ? 2 : 1;
                const QString piece = token.text.mid(k, length);
                const qreal pieceWidth = metrics.horizontalAdvance(piece);
                if (!current.isEmpty() && currentWidth + pieceWidth > maxWidth)
                    flush(false);
                current.push_back({piece, token.start + k, false});
                currentWidth += pieceWidth;
                k += length;
            }
            continue;
        }
        current.push_back(token);
        currentWidth += width;
    }
    if (!current.isEmpty())
        flush(false);
    if (lines.isEmpty())
        lines.push_back({});
    return lines;
}

// 关掉自动换行时只按 '\n' 断行，宽度交给滚动（行尾空格原样留在行里，所以不存在“吞空格”）
QVector<WrappedLine> splitByNewline(const QVector<Token>& tokens)
{
    QVector<WrappedLine> lines;
    QVector<Token> current;
    for (const Token& token : tokens) {
        if (token.newline) {
            lines.push_back({current, false});
            current.clear();
            continue;
        }
        current.push_back(token);
    }
    // 末尾的换行不再补一个空行：和 wrapTokens 同一口径，否则 "AB\n" 在关掉自动换行时
    // 会多出一行、自适应字号被压小，同一句文本的排版结果取决于 autoWrap
    if (!current.isEmpty())
        lines.push_back({current, false});
    if (lines.isEmpty())
        lines.push_back({});
    return lines;
}

TextLayout buildLayout(const QString& text, const QRect& content, const QFont& requested,
                       const TextStyle& style, bool autoLeftAlign)
{
    const bool autoWrap = style.autoWrap;
    const qreal lineSpacing = qMax<qreal>(0.8, style.lineSpacing);
    const int minSize = qBound(1, style.minFontPixelSize, 512);
    TextLayout layout;
    QFont base = requested;
    base.setStyleStrategy(QFont::PreferAntialias);

    // 字号只看 style.fontSize：>0 固定（绝不缩，超出按排版区裁），<=0 自适应。
    // font 自带的 pixelSize / pointSize 一律忽略——QFont() 天生带 9pt，
    // 靠“点数是否等于默认值”去猜“有没有设字号”永远有歧义（显式 9pt 与没设无法区分）。
    const int fixedSize = style.fontSize > 0 ? qBound(1, style.fontSize, 2000) : 0;

    const QVector<Token> tokens = tokenize(text);
    const qreal maxWidth = content.width();
    const qreal maxHeight = content.height();

    int chosenSize = 0;
    QVector<WrappedLine> chosenLines;
    if (fixedSize > 0) {
        // 显式设了字号就完全按它排：不为了塞进排版区而缩，放不下的部分交给裁切
        chosenSize = fixedSize;
        QFont probe = base;
        probe.setPixelSize(chosenSize);
        const QFontMetricsF metrics(probe);
        chosenLines = autoWrap ? wrapTokens(tokens, metrics, maxWidth) : splitByNewline(tokens);
    } else {
        // 自适应：从最大可用字号往下试，宽高都要放得下
        const qreal autoMax = qMin(maxHeight * qMax<qreal>(0.05, style.autoFitHeightFactor),
                                   maxWidth * qMax<qreal>(0.05, style.autoFitWidthFactor));
        const qreal startSize = qMax<qreal>(autoMax, minSize);
        chosenSize = minSize;
        for (qreal size = startSize; size >= minSize; size -= 1.0) {
            QFont probe = base;
            probe.setPixelSize(qRound(size));
            const QFontMetricsF metrics(probe);
            const QVector<WrappedLine> probeLines =
                autoWrap ? wrapTokens(tokens, metrics, maxWidth) : splitByNewline(tokens);
            if (probeLines.size() * metrics.height() * lineSpacing > maxHeight)
                continue;
            qreal widest = 0;
            for (const WrappedLine& line : probeLines) {
                qreal lineWidth = 0;
                for (const Token& token : line.tokens)
                    lineWidth += metrics.horizontalAdvance(token.text);
                widest = qMax(widest, lineWidth);
            }
            if (widest > maxWidth)
                continue;
            chosenSize = qRound(size);
            chosenLines = probeLines;
            break;
        }
        if (chosenLines.isEmpty()) {
            QFont probe = base;
            probe.setPixelSize(chosenSize);
            const QFontMetricsF metrics(probe);
            chosenLines = autoWrap ? wrapTokens(tokens, metrics, maxWidth) : splitByNewline(tokens);
        }
    }

    layout.font = base;
    layout.font.setPixelSize(chosenSize);
    const QFontMetricsF metrics(layout.font);
    layout.lineHeight = metrics.height() * lineSpacing;
    layout.areaX = content.x();
    layout.areaWidth = content.width();

    // 只要有一行超宽，整段都左对齐（可关）；否则每行各自居中
    bool anyOverflow = false;
    for (const WrappedLine& line : chosenLines) {
        qreal lineWidth = 0;
        for (const Token& token : line.tokens)
            lineWidth += metrics.horizontalAdvance(token.text);
        if (lineWidth > maxWidth + 0.5) {
            anyOverflow = true;
            break;
        }
    }
    const bool leftAlign = anyOverflow && autoLeftAlign;
    layout.leftAligned = leftAlign;

    const int lineCount = chosenLines.size();
    const qreal blockHeight = lineCount * layout.lineHeight;

    // 多行装不下才竖直滚；单行本身比排版区高（超大字号）仍按居中裁切处理
    layout.verticalScroll = lineCount >= 2 && blockHeight > maxHeight + 0.5;

    // 竖直滚动时贴顶排，否则按 em 盒居中（行盒含 15% 行距，直接按行盒居中会让字偏下）
    qreal blockTop = 0;
    if (layout.verticalScroll) {
        blockTop = content.y() - (layout.lineHeight - metrics.height()) / 2.0;
    } else {
        const qreal inkHeight = lineCount * metrics.height();
        blockTop = content.y() + (content.height() - inkHeight) / 2.0
                   - (layout.lineHeight - metrics.height()) / 2.0;
    }
    // 滚到底时最后一行刚好贴住排版区底边，所以超出量按整块的实际底边算
    layout.scrollSpan = layout.verticalScroll
                            ? qMax<qreal>(0.0, blockTop + blockHeight - (content.y() + maxHeight))
                            : 0.0;
    qreal y = blockTop;

    int drawn = 0;  // 逐行累计“已经画过去的字数”，换行符不占位
    for (const WrappedLine& plan : chosenLines) {
        Line line;
        line.start = drawn;
        line.pauseAfter = plan.droppedSpaceAfter;
        for (const Token& token : plan.tokens)
            line.text += token.text;

        line.fullWidth = metrics.horizontalAdvance(line.text);
        // 左对齐时统一贴左；否则一律居中（超宽行就是左右同时被裁）
        line.x = leftAlign ? content.x() : content.x() + (maxWidth - line.fullWidth) / 2.0;
        line.baseline = y + metrics.ascent() + (layout.lineHeight - metrics.height()) / 2.0;
        if (line.fullWidth > maxWidth + 0.5)
            layout.scrolling = true;

        drawn += int(line.text.size());
        layout.lines.push_back(line);
        y += layout.lineHeight;
    }
    layout.charCount = drawn;

    // 竖直滚动的起点：最后一条“不滚动也能完整显示”的行的下一行
    if (layout.verticalScroll) {
        int fullyVisible = int(maxHeight / layout.lineHeight);
        fullyVisible = qBound(1, fullyVisible, lineCount - 1);
        layout.scrollTriggerChar = layout.lines.at(fullyVisible).start;
    }

    // 居中的情况下，如果整段墨迹跟排版区一点不挨着（字号过大 + 空行，正好把窗口落在行间空白里），
    // 就把离窗口中心最近的那一行挪进窗口中心，避免生成一张全空的 GIF
    if (!layout.verticalScroll) {
        const qreal areaTop = content.y();
        const qreal areaBottom = content.y() + content.height();
        bool anyVisible = false;
        int nearest = -1;
        qreal nearestDistance = std::numeric_limits<qreal>::max();
        const qreal areaCenter = areaTop + content.height() / 2.0;
        for (int i = 0; i < layout.lines.size(); ++i) {
            const Line& line = layout.lines.at(i);
            if (line.text.trimmed().isEmpty())
                continue;  // 空行、纯空格行没有墨迹，不能拿来填窗口
            // 用实际字形墨迹判断（tightBoundingRect），而不是 ascent/descent 行盒：
            // 下划线这类贴在基线下的字形，行盒看着在窗口里，墨迹其实已经在窗口外了
            const QRectF ink = metrics.tightBoundingRect(line.text);
            const qreal top = line.baseline + ink.top();
            const qreal bottom = top + ink.height();
            const qreal visibleTop = qMax(top, areaTop);
            const qreal visibleBottom = qMin(bottom, areaBottom);
            const qreal visibleHeight = qMax<qreal>(0.0, visibleBottom - visibleTop);
            if (visibleHeight > ink.height() * 0.25)
                anyVisible = true;
            const qreal distance = qAbs((top + bottom) / 2.0 - areaCenter);
            if (distance < nearestDistance) {
                nearestDistance = distance;
                nearest = i;
            }
        }

        if (!anyVisible && nearest >= 0) {
            const Line& line = layout.lines.at(nearest);
            const QRectF ink = metrics.tightBoundingRect(line.text);
            const qreal inkCenter = line.baseline + ink.top() + ink.height() / 2.0;
            const qreal shift = areaCenter - inkCenter;
            for (Line& each : layout.lines)
                each.baseline += shift;
        }
    }

    layout.clipRect = QRectF(content);  // 一律裁在排版区内，超出的部分不画
    return layout;
}

}  // namespace detail
}  // namespace ktype
