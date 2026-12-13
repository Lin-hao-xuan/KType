#include "Internal.h"

#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QFontMetricsF>

#include <algorithm>
#include <cmath>

namespace ktype {

using namespace detail;

bool createEmojiGifChecked(const QString& text, const QString& saveFileName,
                           const Options& options, QString* errorMessage)
{
    auto fail = [&](const QString& message) {
        if (errorMessage)
            *errorMessage = message;
        return false;
    };

    QColor ink = options.text.color.isValid() ? options.text.color : QColor(28, 24, 19);
    ink.setAlpha(255);
    const int alphaThreshold = qBound(0, options.output.alphaThreshold, 255);
    const bool popOn = options.pop.enabled;
    // 全库唯一的单帧时长下限（厘秒）：GIF 的精度是 1cs，但延迟 1cs 的帧会被不少解码器
    // （Qt 自己也是）当成“没写延迟”按 100ms 播，所以默认夹到 2cs。
    // 正文段、弹出段、滚动补帧三处都用它，别再各写一套。
    const int minFrameCs = options.timeline.strictTiming ? 1 : 2;

    const QString bubblePath = resolveImagePath(options.image);
    QImage bubble(bubblePath);
    if (bubble.isNull())
        return fail(QStringLiteral("无法加载气泡底图：%1").arg(bubblePath));
    bubble = bubble.convertToFormat(QImage::Format_ARGB32);

    const QRect body = detectBodyRect(bubble);
    if (body.isEmpty())
        return fail(QStringLiteral("气泡底图全透明，无法定位正文区域：%1").arg(bubblePath));

    // 排版区：autoContent 走旧的“包围盒内缩”算法（Options{} 的默认行为）；
    // 关掉就用 content 这个归一化矩形，按图片宽高换算成像素。
    QRect content;
    if (options.layout.autoContent) {
        content = contentRectFor(body, 1.0, 1.0, 0.0);
    } else {
        const ContentBox& c = options.layout.content;
        const int x = qRound(c.x * bubble.width());
        const int y = qRound(c.y * bubble.height());
        const int w = qMax(1, qRound(c.w * bubble.width()));
        const int h = qMax(1, qRound(c.h * bubble.height()));
        content = QRect(x, y, w, h).intersected(QRect(0, 0, bubble.width(), bubble.height()));
        if (content.isEmpty())  // 数值全在画布外：退回自动区，别把整帧裁没
            content = contentRectFor(body, 1.0, 1.0, 0.0);
    }
    // 字形直接用传进来的 font（默认值就是 defaultTextFont()，即雅黑 DemiBold）
    const QFont textFont = options.text.font;
    const TextLayout layout =
        buildLayout(text, content, textFont, options.text, options.layout.autoLeftAlign);

    // 用“全部文字显示完”的画面统计调色板，保证逐帧颜色一致
    const QImage finalFrame = composeFrame(bubble, layout, layout.charCount, bubble.rect(), ink,
                                           layout.verticalScroll ? layout.scrollSpan : 0.0);

    qint64 paperR = 0, paperG = 0, paperB = 0, paperCount = 0;
    for (int y = 0; y < finalFrame.height(); ++y) {
        const QRgb* line = reinterpret_cast<const QRgb*>(finalFrame.constScanLine(y));
        for (int x = 0; x < finalFrame.width(); ++x) {
            if (qAlpha(line[x]) < alphaThreshold)
                continue;
            paperR += qRed(line[x]);
            paperG += qGreen(line[x]);
            paperB += qBlue(line[x]);
            ++paperCount;
        }
    }
    const QRgb paper = paperCount ? qRgb(int(paperR / paperCount), int(paperG / paperCount),
                                         int(paperB / paperCount))
                                  : qRgb(200, 190, 170);

    Quantizer quantizer;
    quantizer.build(finalFrame, ink.rgb(), paper, options.output.paletteColors);

    GifWriter writer;
    QDir().mkpath(QFileInfo(saveFileName).absolutePath());
    if (!writer.open(saveFileName, bubble.width(), bubble.height(), quantizer.palette(),
                     qBound(0, options.output.loopCount, 65535)))
        return fail(QStringLiteral("无法写入文件：%1").arg(saveFileName));

    auto encode = [&](const QImage& image, const QRect& area) {
        QVector<quint8> indices;
        indices.reserve(area.width() * area.height());
        for (int y = 0; y < image.height(); ++y) {
            const QRgb* line = reinterpret_cast<const QRgb*>(image.constScanLine(y));
            for (int x = 0; x < image.width(); ++x) {
                const QRgb c = line[x];
                indices.push_back(qAlpha(c) < alphaThreshold ? quint8(kTransparentIndex)
                                                            : quantizer.indexOf(c));
            }
        }
        return indices;
    };

    // 第 0 帧：空白气泡
    QImage previous = composeFrame(bubble, layout, 0, bubble.rect(), ink);

    // 一个字一帧：空格和换行不产生帧。
    // revealAt 是“这个字出现之后该传给 composeFrame 的可见字数”，按行累计，换行符不占位——
    // 否则每遇到一个 '\n' 后面的字就会晚一拍，换行多了后面的字甚至永远出不来。
    QVector<int> revealAt;
    QVector<QChar> typedChars;
    QVector<bool> followedBySpace;
    for (const Line& line : layout.lines) {
        for (int k = 0; k < line.text.size(); ++k) {
            const QChar c = line.text.at(k);
            if (c.isSpace())
                continue;
            revealAt.push_back(line.start + k + 1);
            typedChars.push_back(c);
            // 后面紧跟空格 → 打完这个字多停一拍。行尾也要看：自动换行吞掉行尾空格时
            // 这一行是靠“词间断”断开的（line.pauseAfter），节奏上仍是空格后停顿；
            // 关掉自动换行则行尾空格还在行里，走 k+1 那条判据，两边结果一致。
            const bool spaceAfter = (k + 1 < line.text.size()) ? line.text.at(k + 1).isSpace()
                                                               : line.pauseAfter;
            followedBySpace.push_back(spaceAfter);
        }
    }

    const int interval = qBound(0, options.timing.charIntervalMs, 5000);  // 0 = 与下一个字同一刻出现
    const int hold = qBound(100, options.timing.tailHoldMs, 30000);
    const int leadHold = qBound(0, options.timing.leadingHoldMs, 30000);
    const int punctPause = qBound(0, options.timing.punctuationPauseMs, 5000);
    const int spacePause = qBound(0, options.timing.spacePauseMs, 5000);
    const int fadeMs = qBound(0, options.timing.charFadeMs, 5000);
    const bool fade = fadeMs > 0;
    const QFontMetricsF metrics(layout.font);
    const int count = int(revealAt.size());

    // ---- 每个可见字的间隔：默认值 → 数组 → 回调，再叠加标点/空格停顿
    QVector<int> gaps(count, interval);
    for (int i = 0; i < count; ++i) {
        const QChar c = typedChars.at(i);
        int gap = interval;
        if (i < options.timing.charIntervalsMs.size()) {
            const int custom = options.timing.charIntervalsMs.at(i);
            if (custom >= 0)
                gap = custom;
        }
        if (options.timing.charIntervalProvider)
            gap = options.timing.charIntervalProvider(i, c, gap);
        gap = qBound(0, gap, 60000);
        if (isPausePunctuation(c))
            gap += punctPause;
        if (followedBySpace.at(i))
            gap += spacePause;
        gaps[i] = gap;
    }

    // ---- 绝对时刻（厘秒）。延迟一律由相邻时刻差得到，不逐帧累加，避免舍入漂移。
    // 时间原点：不带弹出动画时 = 那张空白气泡帧的开始（它自己撑 leadHold/interval 的时长）；
    // 带弹出动画时 = 弹出段结束的那一刻，所以静默期要单独补一帧（下面 popOn && leadHold）。
    // 原点本身也至少撑住 minFrameCs，否则开场那张空白气泡会变成 1cs 帧（解码器会当成 100ms）。
    qint64 cursorMs = popOn ? leadHold : (leadHold > 0 ? leadHold : interval);
    cursorMs = qMax<qint64>(cursorMs, qint64(minFrameCs) * 10);
    QVector<int> charCs(count, 0);
    int previousCs = 0;
    for (int i = 0; i < count; ++i) {
        const int cs = qMax(qRound(cursorMs / 10.0), previousCs);  // 四舍五入 + 单调不减
        charCs[i] = cs;
        previousCs = cs;
        cursorMs += gaps.at(i);
    }

    // ---- 竖直滚动的起止时刻：起点 = “最后一条不用滚也能完整显示的行”打完之后
    int scrollFrom = count;  // 默认不滚
    if (layout.verticalScroll && count >= 2) {
        int index = 0;
        while (index < count && revealAt.at(index) < layout.scrollTriggerChar)
            ++index;
        scrollFrom = qBound(0, index - 1, count - 2);
    }
    const bool verticalActive = layout.verticalScroll && count >= 2 && scrollFrom < count - 1;
    const int vStartCs = verticalActive ? charCs.at(scrollFrom + 1) : 0;
    const int vEndCs = verticalActive ? charCs.at(count - 1) : 0;
    const qreal span = layout.scrollSpan;
    const qreal ease = qBound<qreal>(0.0, options.timeline.scrollEase, 1.0);

    // 只有 0/1 个可见字时没有“逐字推进”的时间跨度可滚，但竖直滚动仍必须把那个字滚出来，
    // 否则整段 GIF 一帧文字都没有（典型：文本以若干空行开头、正文正好落在被裁掉的最后一行）。
    // 这种情况下直接把偏移定在“让这个字所在行刚好露出来”的位置。
    qreal loneOffset = 0.0;
    if (layout.verticalScroll && span > 0.5 && count >= 1 && count < 2) {
        int lineIndex = int(layout.lines.size()) - 1;
        for (int i = 0; i < layout.lines.size(); ++i) {
            const Line& ln = layout.lines.at(i);
            if (ln.start <= count - 1 && count - 1 < ln.start + int(ln.text.size())) {
                lineIndex = i;
                break;
            }
        }
        // 把该行拉成“最底下那行可见”所需的偏移
        loneOffset = qBound<qreal>(0.0, span - qreal(int(layout.lines.size()) - 1 - lineIndex) * layout.lineHeight,
                                   span);
    }

    // 竖向偏移：速度优先；速度太慢走不完全程时，把剩余距离摊到结束时刻（保证末帧构图完整）
    auto scrollAt = [&](int tCs) -> qreal {
        if (!layout.verticalScroll || span <= 0.5)
            return 0.0;
        if (count < 2)
            return loneOffset;
        // 跨度退化（要滚的那行就是最后一行字所在行）：最后一个字出现的那一刻瞬间滚到底
        if (vEndCs <= vStartCs)
            return tCs < vEndCs ? 0.0 : span;
        if (tCs <= vStartCs)
            return 0.0;
        qreal durationCs = qreal(vEndCs - vStartCs);
        const int speed = qBound(0, options.timeline.vSpeedPxPerSec, 20000);
        if (speed > 0) {
            const qreal neededCs = span / qreal(speed) * 100.0;
            durationCs = qMin(durationCs, neededCs);  // 够快就提前滚完，剩下时间停在底部
        }
        qreal p = qBound<qreal>(0.0, qreal(tCs - vStartCs) / durationCs, 1.0);
        if (ease > 0.0) {
            const qreal smooth = p * p * (3.0 - 2.0 * p);  // smoothstep
            p = p * (1.0 - ease) + smooth * ease;
        }
        return span * p;
    };

    // ---- 时间轴采样点：字符事件（含渐显）+ 竖向滚动的补帧
    struct Entry {
        int timeCs = 0;
        int chars = -1;  // -1 = 网格帧，取当前已有的字数
        qreal alpha = 1.0;
        bool event = true;
    };
    QVector<Entry> entries;
    if (count == 0) {
        entries.push_back({0, 0, 1.0, true});
    } else {
        // t=0 的空白气泡：不带弹出动画时它就是开场帧；带弹出动画时只在需要静默期才补
        if (!popOn || leadHold > 0)
            entries.push_back({0, 0, 1.0, true});
        const int fadeHalfCs = fade ? qMax(1, (fadeMs / 2) / 10) : 0;
        for (int i = 0; i < count; ++i) {
            if (fade) {
                const int t = qMax(0, charCs.at(i) - fadeHalfCs);
                entries.push_back({t, revealAt.at(i), 0.5, true});
            }
            entries.push_back({charCs.at(i), revealAt.at(i), 1.0, true});
        }
        if (options.timeline.enabled && verticalActive && vEndCs > vStartCs) {
            // 补帧时刻按“序号 × 100/fps 再取整”，不是累加整数步长：
            // 后者会把 30fps 走成 33.3fps（100/30 取整成 3cs）、60fps 走成 50fps（取整成 2cs）。
            // 但单帧延迟不能低于 minFrameCs（1cs 帧会被解码器当成 100ms 重播），
            // 所以默认把 fps 上限压到 100/minFrameCs = 50；strictTiming 才放开到 60。
            const int fpsLimit = qMax(5, 100 / minFrameCs);
            const int fps = qMin(qBound(5, options.timeline.scrollFps, 60), fpsLimit);
            for (int k = 1;; ++k) {
                const int t = vStartCs + qRound(k * 100.0 / fps);
                if (t >= vEndCs)
                    break;
                entries.push_back({t, -1, 1.0, false});
            }
        }
    }

    std::stable_sort(entries.begin(), entries.end(),
                     [](const Entry& a, const Entry& b) { return a.timeCs < b.timeCs; });
    // 同一时刻的采样点合并：字数取大、透明度取实、只要有一个是字符事件就算事件
    QVector<Entry> samples;
    for (const Entry& e : entries) {
        if (!samples.isEmpty() && samples.last().timeCs == e.timeCs) {
            Entry& last = samples.last();
            if (e.chars > last.chars) {
                last.chars = e.chars;
                last.alpha = e.alpha;
            }
            last.alpha = qMax(last.alpha, e.alpha);
            last.event = last.event || e.event;
            continue;
        }
        samples.push_back(e);
    }
    // 补帧离上一个采样点太近就丢掉：延迟低于 minFrameCs 的帧写进 GIF 时会被抬到 minFrameCs，
    // 那样整段就比采样表越来越晚（30fps 时每个“1cs 缝”都要多等 1cs）。补帧本身只是滚动位置的
    // 中间态，丢一帧不影响构图，还能保住绝对时刻。字符事件永远保留。
    if (minFrameCs > 1) {
        QVector<Entry> kept;
        kept.reserve(samples.size());
        for (const Entry& e : samples) {
            if (!e.event && !kept.isEmpty() && e.timeCs - kept.last().timeCs < minFrameCs)
                continue;
            kept.push_back(e);
        }
        samples = kept;
    }
    // 网格帧的字数/透明度取“上一个字符事件”的状态
    int carriedChars = 0;
    qreal carriedAlpha = 1.0;
    for (Entry& e : samples) {
        if (e.chars < 0) {
            e.chars = carriedChars;
            e.alpha = carriedAlpha;
        } else {
            carriedChars = e.chars;
            carriedAlpha = e.alpha;
        }
    }

    // ---- 横向：限速跟随（0 = 瞬时跟随）。追不上时把剩余距离摊到最后一个采样点
    QVector<qreal> reveal(samples.size(), 1.0e9);
    const int hSpeed = qBound(0, options.timeline.hSpeedPxPerSec, 20000);
    if (hSpeed > 0 && layout.scrolling && layout.leftAligned) {
        auto naturalOffset = [&](int visible) -> qreal {
            qreal need = 0;
            for (const Line& line : layout.lines) {
                if (line.fullWidth <= layout.areaWidth + 0.5)
                    continue;
                const int n = qBound(0, visible - line.start, int(line.text.size()));
                if (n <= 0)
                    continue;
                need = qMax(need, metrics.horizontalAdvance(line.text.left(n)) - layout.areaWidth);
            }
            return qMax<qreal>(0.0, need);
        };
        int firstCs = -1;
        qreal needMax = 0;
        for (int k = 0; k < samples.size(); ++k) {
            const qreal need = naturalOffset(samples.at(k).chars);
            if (need > 0.5 && firstCs < 0)
                firstCs = samples.at(k).timeCs;
            needMax = qMax(needMax, need);
        }
        if (firstCs >= 0) {
            const int lastCs = samples.last().timeCs;
            const qreal availableSec = qMax<qreal>(0.001, qreal(lastCs - firstCs) / 100.0);
            const qreal speed = qMax<qreal>(hSpeed, needMax / availableSec);
            for (int k = 0; k < samples.size(); ++k)
                reveal[k] = qMax<qreal>(0.0, speed * qreal(samples.at(k).timeCs - firstCs) / 100.0);
        }
    }

    // 只把和上一帧不同的像素写进补丁：未变像素写透明索引，disposal=1 会保留上一帧的内容，
    // 所以静止的行不占字节，滚动行也只有真正变化的部分进 GIF
    auto sparsePatch = [](const QImage& current, const QImage& prev, const QRect& rect) {
        QImage patch(rect.size(), QImage::Format_ARGB32);
        patch.fill(Qt::transparent);
        for (int y = 0; y < rect.height(); ++y) {
            const QRgb* src =
                reinterpret_cast<const QRgb*>(current.constScanLine(rect.top() + y)) + rect.left();
            const QRgb* ref =
                reinterpret_cast<const QRgb*>(prev.constScanLine(rect.top() + y)) + rect.left();
            QRgb* dst = reinterpret_cast<QRgb*>(patch.scanLine(y));
            for (int x = 0; x < rect.width(); ++x) {
                const QRgb c = src[x];
                const QRgb r = ref[x];
                if (qAbs(qAlpha(c) - qAlpha(r)) > 1 || qAbs(qRed(c) - qRed(r)) > 1
                    || qAbs(qGreen(c) - qGreen(r)) > 1 || qAbs(qBlue(c) - qBlue(r)) > 1)
                    dst[x] = c | 0xff000000u;
            }
        }
        return patch;
    };

    // 开场：要么先弹气泡（默认从轮廓左下角 start → overshoot → 1.0），要么保留一张 100ms 的空白气泡
    if (popOn) {
        const QRect bounds = alphaBounds(bubble);
        QPointF origin(bounds.left(), bounds.bottom() + 1);
        switch (options.pop.origin) {
        case PopOrigin::BubbleBottomRight:
            origin = QPointF(bounds.right() + 1, bounds.bottom() + 1);
            break;
        case PopOrigin::CanvasCenter:
            origin = QPointF(bubble.width() / 2.0, bubble.height() / 2.0);
            break;
        case PopOrigin::BubbleTopLeft:
            origin = QPointF(bounds.left(), bounds.top());
            break;
        case PopOrigin::BubbleTopRight:
            origin = QPointF(bounds.right() + 1, bounds.top());
            break;
        case PopOrigin::BubbleBottomLeft:
            break;
        }
        const int frameMs = qBound(10, options.pop.frameMs, 500);
        const int duration = qBound(30, options.pop.durationMs, 10000);
        // GIF 的时间精度是 1 厘秒，而延迟 1cs 的帧会被不少解码器（Qt 自己也是）当成“没写延迟”
        // 重新按 100ms 播，所以每帧至少 2cs（strictTiming 时放开到 1cs）。
        // 时长很短时宁可少几帧，也不要让单帧延迟掉到 1cs，否则整段会被播成十倍长。
        const int totalCs = qMax(1, qRound(duration / 10.0));
        const int floorCs = minFrameCs;
        int steps = qBound(3, qRound(qreal(duration) / frameMs), 24);
        steps = qBound(1, qMin(steps, qMax(2, totalCs / floorCs) - 1), 24);
        const int popFrames = steps + 1;
        // 把总时长均摊到各帧（余数给前面几帧），末帧结束时正好等于 durationMs
        auto popDelayCs = [&](int index) {
            const int base = totalCs / popFrames;
            const int extra = totalCs % popFrames;
            return base + (index < extra ? 1 : 0);
        };
        // 缩放会让气泡外沿的像素重新变透明，而 GIF 的透明索引只是“不画”，擦不掉已画的内容。
        // 所以弹出段每帧都发整张画布，并用 disposal=3 让下一帧从干净的透明画布重来；
        // 最后一帧（scale 正好 1.0）改用 disposal=1，把气泡留在画布上，后面逐字帧接着贴小补丁。
        for (int i = 0; i < popFrames; ++i) {
            const QImage frame =
                composeScaledBubble(bubble, popScale(qreal(i) / steps, options.pop), origin);
            const int disposal = (i == steps) ? 1 : 3;
            if (!writer.addFrame(bubble.rect(), encode(frame, bubble.rect()), popDelayCs(i) * 10,
                                 disposal, 1))
                return fail(QStringLiteral("写入弹出帧失败：%1").arg(saveFileName));
            previous = frame;
        }
        // 上一行结束时正好是 scale=1.0 的完整气泡，可以直接接着打字
    }
    // 不带弹出动画时不再额外发一张“空白气泡”：空白气泡就是 t=0 的那个空文本采样点
    // （它会被强制发整张画布），这样它的时长天然等于“第一个字之前等的那一拍”。

    // ---- 按采样表出帧：延迟 = 相邻时刻差；“没有任何像素变化的滚动补帧”并进下一帧
    int pendingCs = 0;
    const int minCs = minFrameCs;
    for (int k = 0; k < samples.size(); ++k) {
        const Entry& e = samples.at(k);
        const bool isLast = (k + 1 == samples.size());
        int delayCs = isLast ? qRound(hold / 10.0) : (samples.at(k + 1).timeCs - e.timeCs);
        if (delayCs < 0)
            delayCs = 0;

        const QImage frame = composeFrame(bubble, layout, e.chars, bubble.rect(), ink,
                                          scrollAt(e.timeCs), e.alpha, reveal.at(k));

        // 带弹出动画时，最后一帧发整张画布 + disposal=2：放完把画布还原成透明背景，
        // 下一轮才不会把上一轮的字留在新气泡外面（透明索引擦不掉已画内容）。
        // 不带弹出动画时第 0 帧就是整张不透明气泡，天然盖住上一轮，不需要这一步。
        const bool clearAfterLast = isLast && popOn;
        // 第 0 帧必须整张画布：它是 GIF 画布的底（否则只有一小块补丁浮在透明底上）
        const bool fullFrame = !options.output.diffFrames || clearAfterLast || k == 0;
        if (fullFrame) {
            const int disposal = clearAfterLast ? 2 : 1;
            if (!writer.addFrame(bubble.rect(), encode(frame, bubble.rect()),
                                 (delayCs + pendingCs) * 10, disposal, minCs))
                return fail(QStringLiteral("写入第 %1 帧失败：%2").arg(k + 1).arg(saveFileName));
            pendingCs = 0;
            previous = frame;
            continue;
        }

        // 每帧都与上一帧做差分：静止不动的行不会被重新编码，只有真正变化的区域进 GIF
        const QRect changed = diffRect(previous, frame);
        if (changed.isEmpty()) {
            if (!e.event && !isLast) {
                // 滚动补帧没有带来任何像素变化（已滚到底之类）：不发帧，时间并进下一帧
                pendingCs += delayCs;
                continue;
            }
            // 字符事件必须有帧，否则节奏会丢：占一帧透明补丁
            QImage idle(1, 1, QImage::Format_ARGB32);
            idle.fill(Qt::transparent);
            if (!writer.addFrame(QRect(0, 0, 1, 1), encode(idle, QRect(0, 0, 1, 1)),
                                 (delayCs + pendingCs) * 10, 1, minCs))
                return fail(QStringLiteral("写入第 %1 帧失败：%2").arg(k + 1).arg(saveFileName));
        } else {
            const QImage patch = sparsePatch(frame, previous, changed);
            if (!writer.addFrame(changed, encode(patch, changed), (delayCs + pendingCs) * 10, 1,
                                 minCs))
                return fail(QStringLiteral("写入第 %1 帧失败：%2").arg(k + 1).arg(saveFileName));
        }
        pendingCs = 0;
        previous = frame;
    }

    if (!writer.close())
        return fail(QStringLiteral("保存 GIF 失败：%1").arg(saveFileName));
    return true;
}

}  // namespace ktype
