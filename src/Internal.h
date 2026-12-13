#pragma once

#include "KType.h"

#include <QByteArray>
#include <QColor>
#include <QFont>
#include <QFontMetricsF>
#include <QImage>
#include <QPointF>
#include <QRect>
#include <QRectF>
#include <QString>
#include <QVector>

#include <QtGlobal>

// 库内部的私有实现：不进 KType.h，也不导出。命名空间 ktype::detail。
// 拆成多个 .cpp 之后，原来放在匿名命名空间里的东西必须提升到 detail 里才能跨编译单元使用；
// 只有单个 .cpp 用到的辅助函数仍留在各自的匿名命名空间里。
namespace ktype {
namespace detail {

// ---------------------------------------------------------------- 调色板常量

constexpr int kPaletteSize = 256;
constexpr int kTransparentIndex = 255;  // 保留：透明
constexpr int kInkIndex = 254;          // 保留：正文墨色
constexpr int kInkBlendStrongIndex = 253;
constexpr int kInkBlendSoftIndex = 252;

// ---------------------------------------------------------------- GIF 编码器

class GifWriter
{
public:
    bool open(const QString& path, int width, int height, const QVector<QRgb>& palette,
              int loopCount = 0);
    bool addFrame(const QRect& rect, const QVector<quint8>& indices, int delayMs, int disposal = 1,
                  int minDelayCs = 2);
    bool close();

private:
    QString m_path;
    QByteArray m_data;
};

// ---------------------------------------------------------------- 颜色量化

// 中位切分 + 5bit 查找表缓存，输出 256 色索引
class Quantizer
{
public:
    void build(const QImage& image, QRgb ink, QRgb paper, int paletteColors = kInkBlendSoftIndex);
    quint8 indexOf(QRgb color);
    const QVector<QRgb>& palette() const { return m_palette; }

private:
    QVector<QRgb> m_palette;
    QVector<int> m_order;
    QVector<quint16> m_lut;
};

// ---------------------------------------------------------------- 排版

struct Token {
    QString text;
    int start = 0;
    bool newline = false;
};

// 一行排好之后的结果。droppedSpaceAfter：这行结尾之所以断开，是因为按宽度换行吞掉了一个空格，
// 节奏上要当成“词间断开”处理（spacePauseMs 才不会被软换行吃掉）。
struct WrappedLine {
    QVector<Token> tokens;
    bool droppedSpaceAfter = false;
};

struct Line {
    QString text;
    int start = 0;  // 本行第一个字在“已画出的字数”里的序号（不数换行符）
    qreal x = 0;
    qreal baseline = 0;
    qreal fullWidth = 0;
    bool pauseAfter = false;  // 行尾是因为软换行吞掉空格而断开的：最后一字之后要停一拍
};

struct TextLayout {
    QFont font;
    QVector<Line> lines;
    int charCount = 0;            // 全部行加起来的字数，也就是“写完”时该传的可见字数
    qreal lineHeight = 0;
    qreal areaX = 0;
    qreal areaWidth = 0;
    bool scrolling = false;       // 存在超宽行：该行横向跟随光标
    bool leftAligned = false;     // 全体左对齐（否则每行各自居中）
    bool verticalScroll = false;  // 多行且整块高度超出排版区：竖直滚动
    qreal scrollSpan = 0;         // 竖直方向的总超出量（像素）
    int scrollTriggerChar = 0;    // 开始竖直滚动的那一行的行首字符下标
    QRectF clipRect;
};

QVector<Token> tokenize(const QString& text);
QVector<WrappedLine> wrapTokens(const QVector<Token>& tokens, const QFontMetricsF& metrics,
                                qreal maxWidth);
QVector<WrappedLine> splitByNewline(const QVector<Token>& tokens);
TextLayout buildLayout(const QString& text, const QRect& content, const QFont& requested,
                       const TextStyle& style, bool autoLeftAlign);

// ---------------------------------------------------------------- 底图与合成

QRect detectBodyRect(const QImage& image);
QRect contentRectFor(const QRect& body, qreal widthRatio, qreal heightRatio, qreal extraPadding);
QImage composeFrame(const QImage& bubble, const TextLayout& layout, int visibleChars,
                    const QRect& area, const QColor& ink, qreal scrollY = 0.0,
                    qreal lastCharAlpha = 1.0, qreal hReveal = 1.0e9);
QImage composeScaledBubble(const QImage& bubble, qreal scale, const QPointF& origin);
QRect alphaBounds(const QImage& image);
qreal popScale(qreal t, const PopAnimation& pop);
bool isPausePunctuation(QChar c);
QRect diffRect(const QImage& a, const QImage& b);

QString resolvePictureDirectory();
QString resolveImagePath(const QString& image);

}  // namespace detail
}  // namespace ktype