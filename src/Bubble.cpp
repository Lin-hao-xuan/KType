#include "Internal.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QPainter>

#include <algorithm>
#include <cmath>
#include <limits>

namespace ktype {
namespace detail {

// 底图目录（由 setPictureDirectory 写入），只有本文件用
QString g_pictureDirectory;

// 底图目录找法（库里不再编任何图，图一律来自目录）：
//   1. setPictureDirectory() 指定的目录（想换成自己的图就用这个）
//   2. exe 同级的 images/、工作目录的 images/（发布包里就是这一份）
// 都没有就返回 exe 旁的 images/，让后面的“读不到图”报出一个有意义的路径。
QString resolvePictureDirectory()
{
    if (!g_pictureDirectory.isEmpty())
        return g_pictureDirectory;

    const QStringList candidates{
        QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("images")),
        QDir::current().filePath(QStringLiteral("images")),
    };
    for (const QString& candidate : candidates) {
        if (QFileInfo::exists(candidate))
            return candidate;
    }
    return candidates.first();
}

// 底图路径：空 = 目录里的通用图（先找 generic.png，没有再找 generic_down.png）；
// 绝对路径与 :/ 原样交给 QImage；相对名一律按图片目录拼（合并后图与图片预设的 json 同处 images/）。
QString resolveImagePath(const QString& image)
{
    const QString dir = resolvePictureDirectory();
    if (image.isEmpty()) {
        const QDir folder(dir);
        const QString plain = folder.filePath(QStringLiteral("generic.png"));
        if (QFileInfo::exists(plain))
            return plain;
        const QString down = folder.filePath(QStringLiteral("generic_down.png"));
        if (QFileInfo::exists(down))
            return down;
        return plain;  // 两张都不在：报错信息里给最常规的那个名字
    }
    if (image.startsWith(QLatin1String(":/")))
        return image;
    if (QFileInfo(image).isAbsolute())
        return image;
    return QDir(dir).filePath(image);
}

QRect detectBodyRect(const QImage& image)
{
    const int width = image.width();
    const int height = image.height();
    QVector<int> rowWidths(height, 0);
    for (int y = 0; y < height; ++y) {
        const QRgb* line = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        int count = 0;
        for (int x = 0; x < width; ++x) {
            if (qAlpha(line[x]) > 40)
                ++count;
        }
        rowWidths[y] = count;
    }
    const int maxRow = *std::max_element(rowWidths.cbegin(), rowWidths.cend());
    if (maxRow <= 0)
        return QRect();

    int top = -1, bottom = -1;
    for (int y = 0; y < height; ++y) {
        if (rowWidths.at(y) > 0.7 * maxRow) {
            if (top < 0)
                top = y;
            bottom = y;
        }
    }
    if (top < 0)
        return QRect();

    int left = width, right = -1;
    for (int y = top; y <= bottom; ++y) {
        const QRgb* line = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        for (int x = 0; x < width; ++x) {
            if (qAlpha(line[x]) > 40) {
                left = qMin(left, x);
                right = qMax(right, x);
            }
        }
    }
    if (right < left)
        return QRect();
    return QRect(left, top, right - left + 1, bottom - top + 1);
}

// 正文区（已内缩）再按比例收成排版区，并保持居中
QRect contentRectFor(const QRect& body, qreal widthRatio, qreal heightRatio, qreal extraPadding)
{
    const int insetX = qRound(body.width() * 0.055);
    const int insetTop = qRound(body.height() * 0.10);
    const int insetBottom = qRound(body.height() * 0.07);
    QRect base = body.adjusted(insetX, insetTop, -insetX, -insetBottom);

    // 额外的四周收边：按 base 宽高的比例，左右各收一半
    const qreal pad = qBound<qreal>(0.0, extraPadding, 0.4);
    if (pad > 0.0) {
        const int padX = qRound(base.width() * pad / 2.0);
        const int padY = qRound(base.height() * pad / 2.0);
        base = base.adjusted(padX, padY, -padX, -padY);
        if (base.width() < 1 || base.height() < 1)
            base = QRect(body.left() + insetX, body.top() + insetTop, 1, 1);
    }

    const int width = qMax(1, qRound(base.width() * widthRatio));
    const int height = qMax(1, qRound(base.height() * heightRatio));
    const int x = base.x() + (base.width() - width) / 2;
    const int y = base.y() + (base.height() - height) / 2;
    return QRect(x, y, width, height);
}

QImage composeFrame(const QImage& bubble, const TextLayout& layout, int visibleChars,
                    const QRect& area, const QColor& ink, qreal scrollY,
                    qreal lastCharAlpha, qreal hReveal)
{
    QImage frame(area.size(), QImage::Format_ARGB32);
    frame.fill(Qt::transparent);

    QPainter painter(&frame);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.translate(-area.x(), -area.y());
    painter.drawImage(0, 0, bubble);

    painter.setFont(layout.font);
    painter.setPen(ink);
    painter.setClipRect(layout.clipRect);  // 超宽滚动、字号过大，都在排版区边界上裁掉
    painter.translate(0, -scrollY);        // 竖直滚动：整段文字上移（裁切框不受影响）

    const QFontMetricsF metrics(layout.font);
    for (const Line& line : layout.lines) {
        const int count = qBound(0, visibleChars - line.start, int(line.text.size()));
        if (count <= 0)
            continue;
        const QString drawn = line.text.left(count);
        const qreal prefixWidth = metrics.horizontalAdvance(drawn);

        qreal x = line.x;
        if (line.fullWidth > layout.areaWidth + 0.5) {
            if (layout.leftAligned) {
                // 左对齐：光标推着窗口走，本行画到哪儿，左边界就退到哪儿。
                // hReveal 是限速后“最多已经退开多少像素”，追不上时窗口落在光标后面
                const qreal need = qMax<qreal>(0, prefixWidth - layout.areaWidth);
                x = layout.areaX - qMin(need, hReveal);
            } else {
                // 居中滚动：整行中心不动，文字往两边一起长，两侧同时被裁
                x = line.x + (line.fullWidth - prefixWidth) / 2.0;
            }
        }

        // 渐显：最后一个字单独用半透明画一遍，前面的字保持全实
        const bool fade = lastCharAlpha < 0.999 && line.start + count >= visibleChars;
        if (!fade) {
            painter.drawText(QPointF(x, line.baseline), drawn);
            continue;
        }
        const int tailLength = (drawn.size() >= 2 && drawn.at(drawn.size() - 1).isLowSurrogate()) ? 2 : 1;
        const QString head = drawn.left(drawn.size() - tailLength);
        if (!head.isEmpty())
            painter.drawText(QPointF(x, line.baseline), head);
        QColor faded = ink;
        faded.setAlphaF(qBound<qreal>(0.0, lastCharAlpha, 1.0));
        painter.setPen(faded);
        painter.drawText(QPointF(x + metrics.horizontalAdvance(head), line.baseline),
                         drawn.right(tailLength));
        painter.setPen(ink);
    }
    painter.end();
    return frame;
}

// 只画气泡本身并整体缩放（弹出动画用），不画文字。origin 是缩放原点（气泡轮廓左下角）
QImage composeScaledBubble(const QImage& bubble, qreal scale, const QPointF& origin)
{
    QImage frame(bubble.size(), QImage::Format_ARGB32);
    frame.fill(Qt::transparent);
    QPainter painter(&frame);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.translate(origin);
    painter.scale(scale, scale);
    painter.translate(-origin);
    painter.drawImage(0, 0, bubble);
    painter.end();
    return frame;
}

// 气泡轮廓（不透明像素）的包围盒，用来确定缩放原点
QRect alphaBounds(const QImage& image)
{
    int left = image.width();
    int right = -1;
    int top = image.height();
    int bottom = -1;
    for (int y = 0; y < image.height(); ++y) {
        const QRgb* line = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            if (qAlpha(line[x]) > 8) {
                left = qMin(left, x);
                right = qMax(right, x);
                top = qMin(top, y);
                bottom = y;
            }
        }
    }
    if (right < left)
        return image.rect();
    return QRect(left, top, right - left + 1, bottom - top + 1);
}

// 弹出曲线：start → overshoot（前 overshootAt 段缓出冲出）→ 1.0（剩下部分回落）
// allowOvershoot 关掉时，整段时长不变，改成 start → 1.0 单调缓出，没有回冲
qreal popScale(qreal t, const PopAnimation& pop)
{
    const qreal start = qBound<qreal>(0.0, pop.startScale, 1.0);
    if (t <= 0.0)
        return start;
    if (t >= 1.0)
        return 1.0;
    if (!pop.allowOvershoot) {
        const qreal eased = 1.0 - std::pow(1.0 - t, 3.0);
        return start + (1.0 - start) * eased;
    }
    const qreal over = qMax<qreal>(1.0, pop.overshoot);
    const qreal split = qBound<qreal>(0.05, pop.overshootAt, 0.95);
    if (t < split) {
        const qreal u = t / split;
        const qreal eased = 1.0 - std::pow(1.0 - u, 3.0);  // easeOutCubic 冲到 overshoot
        return start + (over - start) * eased;
    }
    const qreal u = (t - split) / (1.0 - split);
    const qreal eased = 1.0 - std::pow(1.0 - u, 3.0);      // 回落的“缓出”，越接近 1.0 越慢
    return over - (over - 1.0) * eased;
}

// 打完会多停顿一下的标点（中英文都在里面）
bool isPausePunctuation(QChar c)
{
    static const QString kPunct = QStringLiteral(",.;:!?…，。、；：！？—");
    return kPunct.contains(c);
}

// 两张同尺寸图之间像素不一致的包围盒（逐字帧只发这块区域）
QRect diffRect(const QImage& a, const QImage& b)
{
    int left = a.width();
    int right = -1;
    int top = a.height();
    int bottom = -1;
    for (int y = 0; y < a.height(); ++y) {
        const QRgb* la = reinterpret_cast<const QRgb*>(a.constScanLine(y));
        const QRgb* lb = reinterpret_cast<const QRgb*>(b.constScanLine(y));
        for (int x = 0; x < a.width(); ++x) {
            const QRgb ca = la[x];
            const QRgb cb = lb[x];
            if (qAbs(qAlpha(ca) - qAlpha(cb)) > 1 || qAbs(qRed(ca) - qRed(cb)) > 1
                || qAbs(qGreen(ca) - qGreen(cb)) > 1 || qAbs(qBlue(ca) - qBlue(cb)) > 1) {
                left = qMin(left, x);
                right = qMax(right, x);
                top = qMin(top, y);
                bottom = y;
            }
        }
    }
    if (right < left)
        return QRect();
    return QRect(left, top, right - left + 1, bottom - top + 1);
}

}  // namespace detail

void setPictureDirectory(const QString& directory) { detail::g_pictureDirectory = directory; }

ContentBox autoContentBox(const QString& image)
{
    const QImage bubble(detail::resolveImagePath(image));
    if (bubble.isNull())
        return ContentBox();  // 读不到图：整张图当排版区，调用方自己判断
    const QRect body = detail::detectBodyRect(bubble.convertToFormat(QImage::Format_ARGB32));
    if (body.isEmpty())
        return ContentBox();
    const QRect r = detail::contentRectFor(body, 1.0, 1.0, 0.0);
    ContentBox box;
    box.x = qreal(r.x()) / bubble.width();
    box.y = qreal(r.y()) / bubble.height();
    box.w = qreal(r.width()) / bubble.width();
    box.h = qreal(r.height()) / bubble.height();
    return box;
}

}  // namespace ktype
