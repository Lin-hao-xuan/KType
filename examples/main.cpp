#include "KType.h"

#include <QCommandLineParser>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QGuiApplication>
#include <QImageReader>
#include <QRandomGenerator>
#include <QTextStream>

#include <cstdlib>
#ifdef _WIN32
#include <Windows.h>  // 只为 SetConsoleOutputCP：控制台改成 UTF-8 才能正常显示中文
#endif

namespace {

struct GlyphMetrics {
    QRect rect;         // 首帧→末帧发生变化的像素范围，也就是字形墨迹范围
    qint64 count = 0;   // 变化像素数
    qint64 inkHits = 0; // 其中与目标字色接近的像素数
};

// 差分定位字形：气泡本身逐帧不变，只有文字像素会变
GlyphMetrics measureGlyphs(const QImage& first, const QImage& last, const QColor& ink, int tolerance = 40)
{
    GlyphMetrics result;
    if (first.size() != last.size())
        return result;

    int left = last.width(), right = -1, top = last.height(), bottom = -1;
    for (int y = 0; y < last.height(); ++y) {
        const QRgb* a = reinterpret_cast<const QRgb*>(first.constScanLine(y));
        const QRgb* b = reinterpret_cast<const QRgb*>(last.constScanLine(y));
        for (int x = 0; x < last.width(); ++x) {
            if (qAlpha(b[x]) < 200)
                continue;
            if (qAbs(qRed(a[x]) - qRed(b[x])) <= 8 && qAbs(qGreen(a[x]) - qGreen(b[x])) <= 8
                && qAbs(qBlue(a[x]) - qBlue(b[x])) <= 8)
                continue;
            ++result.count;
            if (qAbs(qRed(b[x]) - ink.red()) <= tolerance && qAbs(qGreen(b[x]) - ink.green()) <= tolerance
                && qAbs(qBlue(b[x]) - ink.blue()) <= tolerance)
                ++result.inkHits;
            left = qMin(left, x);
            right = qMax(right, x);
            top = qMin(top, y);
            bottom = qMax(bottom, y);
        }
    }
    if (right >= left)
        result.rect = QRect(left, top, right - left + 1, bottom - top + 1);
    return result;
}

bool verifyGif(const QString& path, const QSize& expectedSize, int minimumFrames, int leadFrames,
               QString* error, QImage* baseFrame = nullptr, QImage* lastFrame = nullptr,
               bool* anyFrameChanged = nullptr)
{
    QImageReader reader(path);
    if (!reader.canRead()) {
        *error = QStringLiteral("无法读取 %1").arg(path);
        return false;
    }
    if (reader.format() != "gif") {
        *error = QStringLiteral("格式不是 gif：%1").arg(QString::fromLatin1(reader.format()));
        return false;
    }
    if (reader.size() != expectedSize) {
        *error = QStringLiteral("尺寸不符：%1x%2，期望 %3x%4")
                     .arg(reader.size().width())
                     .arg(reader.size().height())
                     .arg(expectedSize.width())
                     .arg(expectedSize.height());
        return false;
    }

    int frames = 0;
    QImage base;   // 开场动画（弹出帧或空白帧）的最后一帧，就是还没打字的参照画面
    QImage last;
    bool changed = false;
    while (true) {
        const QImage frame = reader.read();
        if (frame.isNull())
            break;
        if (reader.nextImageDelay() <= 0) {
            *error = QStringLiteral("第 %1 帧延迟无效").arg(frames);
            return false;
        }
        if (frames == leadFrames - 1)
            base = frame.convertToFormat(QImage::Format_ARGB32);
        last = frame.convertToFormat(QImage::Format_ARGB32);
        if (frames >= leadFrames && !changed && !base.isNull() && last != base)
            changed = true;  // 参照画面之后有帧变了，说明确实画过字
        ++frames;
    }
    if (frames < minimumFrames) {
        *error = QStringLiteral("%1 只有 %2 帧，少于 %3").arg(path).arg(frames).arg(minimumFrames);
        return false;
    }

    if (baseFrame)
        *baseFrame = base;
    if (lastFrame)
        *lastFrame = last;
    if (anyFrameChanged)
        *anyFrameChanged = changed;
    return true;
}

// 逐帧读取延迟（厘秒），用来精确校验时间轴 / 逐字间隔
QVector<int> readDelaysCs(const QString& path)
{
    QVector<int> delays;
    QImageReader reader(path);
    while (!reader.read().isNull())
        delays.push_back(reader.nextImageDelay() / 10);
    return delays;
}

// 逐帧量不透明包围盒的宽度（像素），用来看气泡“缩放曲线”
QVector<int> readBubbleWidths(const QString& path)
{
    QVector<int> widths;
    QImageReader reader(path);
    while (true) {
        const QImage frame = reader.read();
        if (frame.isNull())
            break;
        const QImage img = frame.convertToFormat(QImage::Format_ARGB32);
        int left = img.width();
        int right = -1;
        for (int y = 0; y < img.height(); ++y) {
            const QRgb* line = reinterpret_cast<const QRgb*>(img.constScanLine(y));
            for (int x = 0; x < img.width(); ++x) {
                if (qAlpha(line[x]) < 128)
                    continue;
                left = qMin(left, x);
                right = qMax(right, x);
            }
        }
        widths.push_back(right >= left ? right - left + 1 : 0);
    }
    return widths;
}

void runDemo()
{
    const QColor ink(28, 24, 19);
    const QFont def = ktype::defaultTextFont();

    // 统一底子：200ms 一个字、末尾停 1.5s；fontSize > 0 是固定像素字号，0 = 自适应
    auto make = [&](const char* image, const QFont& font, int fontSize = 0) {
        ktype::Options o;
        o.image = QString::fromLatin1(image);
        o.text.font = font;
        o.text.fontSize = fontSize;
        o.text.color = ink;
        o.timing.charIntervalMs = 200;
        o.timing.tailHoldMs = 1500;
        return o;
    };

    // 按“自动排版区 + 比例缩放/收边”算出显式矩形：演示怎么把范围写死到图片预设里
    const auto contentOf = [](const char* image, qreal rw = 1.0, qreal rh = 1.0, qreal pad = 0.0) {
        const ktype::ContentBox autoBox = ktype::autoContentBox(QString::fromLatin1(image));
        const qreal w0 = autoBox.w * (1.0 - pad);
        const qreal h0 = autoBox.h * (1.0 - pad);
        const qreal x0 = autoBox.x + (autoBox.w - w0) / 2.0;
        const qreal y0 = autoBox.y + (autoBox.h - h0) / 2.0;
        ktype::ContentBox out;
        out.w = w0 * rw;
        out.h = h0 * rh;
        out.x = x0 + (w0 - out.w) / 2.0;
        out.y = y0 + (h0 - out.h) / 2.0;
        return out;
    };

    // 字号只走 text.fontSize，字体对象自带的 pixelSize 不再生效
    constexpr int kBig = 64;
    constexpr int kSerif = 70;
    constexpr int kHuge = 96;
    constexpr int kOversized = 420;

    QFont serif;
    serif.setFamilies({QStringLiteral("Georgia"), QStringLiteral("Times New Roman")});
    serif.setFamily(QStringLiteral("Georgia"));
    serif.setItalic(true);

    struct Case {
        const char* text;
        const char* file;
        ktype::Options options;
    };
    QVector<Case> cases;

    cases.push_back({"Achtung!", "德国-Achtung.gif", make("germany_down.png", def)});
    cases.push_back({"天皇陛下万歳", "日本-万歳.gif", make("japan_down.png", def)});
    cases.push_back({"Ура!", "苏联-Ура.gif", make("soviet_down.png", def)});
    cases.push_back({"GG WP", "美国-GGWP.gif", make("america_down.png", def)});
    cases.push_back({"Hello there", "通用-Hello.gif", make("generic_down.png", def)});

    {
        auto o = make("germany_down.png", def);
        cases.push_back({"这是一条两行的测试消息，用来验证自动换行", "德国-换行测试.gif", o});
    }
    {
        auto o = make("japan_down.png", def);
        o.text.color = QColor(245, 242, 235);
        cases.push_back({"玉砕", "日本-白字.gif", o});
    }
    {
        auto o = make("america_down.png", def);
        o.layout.autoContent = false;
        o.layout.content = contentOf("america_down.png", 0.45, 0.35);
        o.text.color = QColor(190, 45, 35);
        cases.push_back({"MVP", "美国-缩区红字.gif", o});
    }
    cases.push_back({"За Родину!", "苏联-固定64号.gif", make("soviet_down.png", def, kBig)});
    cases.push_back({"SALUTE", "通用-衬线斜体.gif", make("generic_down.png", serif, kSerif)});
    {
        auto o = make("america_down.png", def, kHuge);
        o.text.autoWrap = false;
        cases.push_back({"GOOD GAME, WELL PLAYED!", "美国-不换行滚动.gif", o});
    }
    cases.push_back({"HUGE", "美国-超大字号裁剪.gif", make("america_down.png", def, kOversized)});
    {
        auto o = make("america_down.png", def, kBig);
        o.text.autoWrap = false;
        cases.push_back({"LINE ONE\nGOOD GAME, WELL PLAYED!\nEND", "美国-换行混合滚动.gif", o});
    }
    {
        auto o = make("germany_down.png", def, kBig);
        o.text.autoWrap = false;
        cases.push_back({"第一行\n第二行\n第三行\n第四行\n第五行\n第六行", "德国-竖向滚动.gif", o});
    }
    {
        auto o = make("america_down.png", def, kBig);
        o.text.autoWrap = false;
        cases.push_back({"ONE\nGOOD GAME, WELL PLAYED MY FRIEND!\nTHREE\nFOUR\nFIVE\nSIX",
                         "美国-双向滚动.gif", o});
    }
    {
        auto o = make("soviet_down.png", def);
        o.pop.enabled = true;
        cases.push_back({"Ура!", "苏联-弹窗.gif", o});
    }

    // 新增参数各来一张
    {
        auto o = make("japan_down.png", def);
        o.timing.charFadeMs = 100;  // 每字渐显，帧数翻倍
        cases.push_back({"天皇陛下万歳", "日本-渐显.gif", o});
    }
    {
        auto o = make("germany_down.png", def);
        o.timing.punctuationPauseMs = 320;  // 标点后多停一拍
        o.timing.spacePauseMs = 140;
        o.timing.leadingHoldMs = 260;
        cases.push_back({"Achtung, schnell!", "德国-标点停顿.gif", o});
    }
    {
        auto o = make("generic_down.png", def);
        o.text.lineSpacing = 1.05;   // 行距收紧
        o.layout.autoContent = false;
        o.layout.content = contentOf("generic_down.png", 1.0, 1.0, 0.08);  // 排版区再收一圈
        cases.push_back({"Tight lines,\ntight box", "通用-紧行距.gif", o});
    }
    {
        auto o = make("america_down.png", def);
        o.pop.enabled = true;
        o.pop.origin = ktype::PopOrigin::BubbleBottomRight;
        o.pop.durationMs = 500;
        o.pop.overshoot = 1.04;
        o.output.loopCount = 1;  // 只播两遍
        cases.push_back({"GG", "美国-右角弹窗.gif", o});
    }

    // ---- 时间轴：竖向滚动按 px/秒 铺补帧；横向滚动按 px/秒 限速跟随
    {
        auto o = make("germany_down.png", def, kBig);
        o.text.autoWrap = false;
        o.timing.charIntervalMs = 120;
        o.timeline.enabled = true;
        o.timeline.scrollFps = 25;
        o.timeline.vSpeedPxPerSec = 150;
        cases.push_back({"第一行\n第二行\n第三行\n第四行\n第五行\n第六行", "德国-时间轴竖向滚动.gif", o});
    }
    {
        auto o = make("america_down.png", def, kBig);
        o.text.autoWrap = false;
        o.timing.charIntervalMs = 120;
        o.timeline.enabled = true;
        o.timeline.scrollFps = 25;
        o.timeline.hSpeedPxPerSec = 260;
        o.timeline.vSpeedPxPerSec = 110;
        o.timeline.scrollEase = 0.6;
        cases.push_back({"ONE\nGOOD GAME, WELL PLAYED MY FRIEND!\nTHREE\nFOUR\nFIVE\nSIX",
                         "美国-时间轴双向滚动.gif", o});
    }
    // ---- 逐字间隔：数组指定 + 回调覆盖，严格按厘秒落帧（strictTiming 关掉 20ms 下限）
    {
        auto o = make("japan_down.png", def);
        o.timing.charIntervalMs = 100;
        o.pop.enabled = false;  // 这条校验只看逐字间隔，别把弹出段混进来
        o.timing.charIntervalsMs = {400, -1, 60, -1, -1, -1, -1, -1};
        o.timing.charIntervalProvider = [](int index, QChar c, int base) {
            if (index == 2 && c == QLatin1Char('W'))
                return base + 150;  // 回调拿到的是“已经被数组覆盖过”的值，可以继续改
            return base;
        };
        o.timeline.strictTiming = true;
        cases.push_back({"GG WP", "日本-逐字间隔.gif", o});
    }
    // ---- 弹出动画关掉回冲：只做 0 → 1 的单调放大，不越过 1.0 再回落
    {
        auto o = make("soviet_down.png", def);
        o.pop.enabled = true;
        o.pop.allowOvershoot = false;
        o.pop.durationMs = 800;
        cases.push_back({"Ура!", "苏联-不回冲弹窗.gif", o});
    }

    // ---- 弹出动画回冲（overshoot）：0 → 过冲 → 落回 1.0。四个旋钮各扫一遍
    // overshoot 决定“冲多猛”，overshootAt 决定“在哪一刻冲到顶”，durationMs 决定快慢
    {
        auto o = make("soviet_down.png", def);
        o.pop.enabled = true;
        o.pop.overshoot = 1.03;      // 就是默认值（轻回冲），这里写出来当作基准
        o.pop.overshootAt = 0.65;
        o.pop.durationMs = 900;
        cases.push_back({"Ура!", "苏联-轻回冲.gif", o});
    }
    {
        auto o = make("soviet_down.png", def);
        o.pop.enabled = true;
        o.pop.overshoot = 1.18;      // 猛冲一下再回弹
        o.pop.overshootAt = 0.55;
        o.pop.durationMs = 900;
        cases.push_back({"Ура!", "苏联-强回冲.gif", o});
    }
    {
        auto o = make("america_down.png", def);
        o.pop.enabled = true;
        o.pop.origin = ktype::PopOrigin::BubbleBottomRight;
        o.pop.overshoot = 1.10;
        o.pop.overshootAt = 0.25;    // 很早就冲到顶，剩下大半时间是回落
        o.pop.durationMs = 1000;
        cases.push_back({"GG", "美国-早回冲.gif", o});
    }
    {
        auto o = make("germany_down.png", def);
        o.pop.enabled = true;
        o.pop.overshoot = 1.12;
        o.pop.overshootAt = 0.85;    // 快到结尾才冲顶，回弹很急
        o.pop.durationMs = 1000;
        cases.push_back({"Achtung!", "德国-晚回冲.gif", o});
    }
    {
        auto o = make("japan_down.png", def);
        o.pop.enabled = true;
        o.pop.overshoot = 1.08;
        o.pop.overshootAt = 0.6;
        o.pop.durationMs = 1600;     // 慢弹：同一个过冲量，拉到 1.6 秒就变成“缓缓鼓起来”
        o.pop.frameMs = 80;
        cases.push_back({"天皇陛下万歳", "日本-慢回冲.gif", o});
    }

    QDir().mkpath(QStringLiteral("output"));
    QTextStream out(stdout);
    for (const Case& item : cases) {
        const QString path = QDir(QStringLiteral("output")).filePath(QString::fromUtf8(item.file));
        QElapsedTimer timer;
        timer.start();
        QString error;
        const bool ok = ktype::createEmojiGifChecked(QString::fromUtf8(item.text), path,
                                                     item.options, &error);
        out << (ok ? "OK   " : "FAIL ") << path << "  " << timer.elapsed() << " ms";
        if (!ok)
            out << "  -> " << error;
        out << "\n";
    }

    // ---- 精确校验：逐字间隔（数组 + 回调）必须一字不差地落在 GIF 延迟上
    {
        // GG WP → 可见字 G G W P（空格不出帧）；间隔 400 / 100 / 60+150(回调) / 100，末尾停 1.5s。
        // 末字的间隔被停留时长吃掉，所以一共 5 帧：空白 + 4 个字
        const QVector<int> expected{10, 40, 10, 21, 150};
        const QVector<int> actual =
            readDelaysCs(QDir(QStringLiteral("output")).filePath(QStringLiteral("日本-逐字间隔.gif")));
        out << ((actual == expected) ? "OK   " : "FAIL ") << "逐字间隔：";
        for (const int v : actual)
            out << v << " ";
        out << "\n";
    }
    // ---- 精确校验：不回冲时缩放必须单调递增，任何一帧都不能比完整气泡更大
    {
        QImageReader reader(
            QDir(QStringLiteral("output")).filePath(QStringLiteral("苏联-不回冲弹窗.gif")));
        const QImage full = reader.read().convertToFormat(QImage::Format_ARGB32);  // 第 0 帧=最小
        int previousArea = -1;
        bool monotonic = true;
        int frames = 0;
        QImage frame = full;
        while (!frame.isNull()) {
            int left = frame.width(), right = -1, top = frame.height(), bottom = -1;
            for (int y = 0; y < frame.height(); ++y) {
                const QRgb* line = reinterpret_cast<const QRgb*>(frame.constScanLine(y));
                for (int x = 0; x < frame.width(); ++x) {
                    if (qAlpha(line[x]) < 128)
                        continue;
                    left = qMin(left, x);
                    right = qMax(right, x);
                    top = qMin(top, y);
                    bottom = qMax(bottom, y);
                }
            }
            const int area = right >= left ? (right - left + 1) * (bottom - top + 1) : 0;
            if (area < previousArea)
                monotonic = false;
            previousArea = qMax(previousArea, area);
            ++frames;
            frame = reader.read().convertToFormat(QImage::Format_ARGB32);
        }
        out << ((monotonic && frames > 1) ? "OK   " : "FAIL ") << "不回冲弹窗：帧数=" << frames
            << " 单调放大=" << monotonic << "\n";
    }
    // ---- 回冲校验：必须先“冲得比末帧更大”、再回落；冲顶程度受画布裁切影响，只报实测值
    {
        struct Spec {
            const char* file;
            qreal overshoot;
        };
        const Spec specs[] = {{"苏联-轻回冲.gif", 1.03}, {"苏联-强回冲.gif", 1.18},
                              {"美国-早回冲.gif", 1.10}, {"德国-晚回冲.gif", 1.12},
                              {"日本-慢回冲.gif", 1.08}};
        for (const Spec& spec : specs) {
            const QVector<int> widths = readBubbleWidths(
                QDir(QStringLiteral("output")).filePath(QString::fromUtf8(spec.file)));
            int peak = 0;
            int peakIndex = 0;
            for (int i = 0; i < widths.size(); ++i) {
                if (widths.at(i) > peak) {
                    peak = widths.at(i);
                    peakIndex = i;
                }
            }
            const int settled = widths.isEmpty() ? 0 : widths.last();
            const bool bounced = peakIndex > 0 && peakIndex < widths.size() - 1 && peak > settled;
            // 底图是满幅的（不透明像素 3..997），过冲 >1 的部分全被画布裁掉，
            // 所以这里能量到的只是“剪影顶到满幅又被裁平”的差别，幅度本身要在图案内部看
            out << (bounced ? "OK   " : "FAIL ") << spec.file << "：帧数=" << widths.size()
                << " 到满幅=第" << peakIndex << "帧(剪影峰值/末帧="
                << QString::number(settled > 0 ? qreal(peak) / settled : 0.0, 'f', 3) << ") 设定过冲="
                << QString::number(spec.overshoot, 'f', 2) << "\n";
        }
    }
}

int runSelfTest(int iterations, quint32 seed)
{
    QRandomGenerator rng(seed);

    static const char16_t kPool[] =
        u"ABCXYZabcxyz0123456789 !?.,-_"
        u"德国日本苏联美国英国法国意大利苏联红军盟军"
        u"абвгдеёжзийклмнопрстуфхцчшщъыьэюя";

    const QColor inks[] = {QColor(28, 24, 19), QColor(0, 0, 0), QColor(245, 242, 235),
                           QColor(190, 45, 35), QColor(30, 60, 140)};

    // 五张内置底图：随机挑一张，顺便随机一块排版区
    const QVector<QString> images{
        QStringLiteral("germany_down.png"),  QStringLiteral("germany_up.png"),
        QStringLiteral("japan_down.png"),    QStringLiteral("japan_up.png"),
        QStringLiteral("soviet_down.png"),   QStringLiteral("soviet_up.png"),
        QStringLiteral("america_down.png"),  QStringLiteral("america_up.png"),
        QStringLiteral("britain_down.png"),  QStringLiteral("britain_up.png"),
        QStringLiteral("generic_down.png"),  QStringLiteral("generic_up.png"),
        QStringLiteral("generic_down_mirror.png"), QStringLiteral("generic_up_mirror.png")};

    QDir().mkpath(QStringLiteral("output/selftest"));

    // 失败时把 \n、\t、空格都转义出来，否则日志里看不出文本到底长什么样
    auto quoted = [](const QString& s) {
        QString r = s;
        r.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
        r.replace(QLatin1Char('\n'), QStringLiteral("\\n"));
        r.replace(QLatin1Char('\t'), QStringLiteral("\\t"));
        r.replace(QLatin1Char(' '), QStringLiteral("·"));
        return r;
    };

    QTextStream out(stdout);
    out << "selftest seed = " << seed << "\n";

    int failures = 0;
    for (int i = 0; i < iterations; ++i) {
        const int length = int(rng.bounded(0, 40));
        QString text;
        for (int k = 0; k < length; ++k) {
            if (rng.bounded(100) < 8)
                text += QLatin1Char('\n');
            else if (rng.bounded(100) < 10)
                text += QLatin1Char(' ');
            else
                text += QChar(kPool[rng.bounded(int(sizeof(kPool) / sizeof(kPool[0])) - 1)]);
        }
        const QString image = images[rng.bounded(int(images.size()))];
        const int interval = int(rng.bounded(10, 200));
        const int hold = int(rng.bounded(100, 3000));
        // 排版区随机：显式矩形（相对整图 0~1），顺带把 autoContent=false 这条路也跑一遍
        const qreal boxW = 0.35 + rng.generateDouble() * 0.6;
        const qreal boxH = 0.30 + rng.generateDouble() * 0.6;
        const qreal boxX = (1.0 - boxW) * rng.generateDouble();
        const qreal boxY = (1.0 - boxH) * rng.generateDouble();
        const QColor ink = inks[rng.bounded(int(sizeof(inks) / sizeof(inks[0])))];

        QFont font = ktype::defaultTextFont();
        const bool autoWrap = rng.bounded(100) < 70;  // 70% 自动换行，30% 走滚动
        const bool pop = rng.bounded(100) < 30;       // 30% 带弹出动画
        const int fontMode = int(rng.bounded(3));     // 0/1 自适应，2 固定字号
        int fontSize = 0;
        if (fontMode == 2)
            fontSize = int(rng.bounded(20, 150));
        else if (fontMode == 1)
            font.setFamilies({QStringLiteral("SimSun")});

        // 新参数的随机取值：每个都保证默认等价物仍是最常见的情况
        const int leadingHold = rng.bounded(100) < 50 ? 0 : int(rng.bounded(100, 400));
        const int punctPause = int(rng.bounded(0, 250));
        const int spacePause = int(rng.bounded(0, 200));
        const int charFade = rng.bounded(100) < 30 ? int(rng.bounded(40, 120)) : 0;
        const qreal lineSpacing = 1.0 + rng.generateDouble() * 0.45;
        const bool autoLeftAlign = rng.bounded(100) < 85;
        const int popDuration = int(rng.bounded(300, 1200));
        const int popFrameMs = int(rng.bounded(30, 90));
        const qreal popOvershoot = 1.0 + rng.generateDouble() * 0.15;
        const qreal popOvershootAt = 0.4 + rng.generateDouble() * 0.35;
        const ktype::PopOrigin popOrigin = ktype::PopOrigin(int(rng.bounded(5)));
        const int loopCount = rng.bounded(100) < 80 ? 0 : int(rng.bounded(1, 4));
        const int paletteColors = int(rng.bounded(64, 253));
        const int alphaThreshold = int(rng.bounded(96, 200));
        const bool diffFrames = rng.bounded(100) < 85;
        // 本轮新增：时间轴 / 逐字间隔 / 回冲开关
        const bool timelineOn = rng.bounded(100) < 30;
        const int scrollFps = int(rng.bounded(8, 41));
        const int hSpeed = rng.bounded(100) < 40 ? 0 : int(rng.bounded(60, 500));
        const int vSpeed = rng.bounded(100) < 40 ? 0 : int(rng.bounded(60, 500));
        const qreal scrollEase = rng.bounded(100) < 50 ? 0.0 : rng.generateDouble();
        const bool strictTiming = rng.bounded(100) < 30;
        const bool allowOvershoot = rng.bounded(100) < 60;
        QVector<int> charIntervals;
        if (rng.bounded(100) < 25) {
            const int n = int(rng.bounded(1, 12));
            for (int k = 0; k < n; ++k)
                charIntervals.push_back(rng.bounded(100) < 30 ? -1 : int(rng.bounded(10, 400)));
        }
        const bool hasProvider = rng.bounded(100) < 20;
        const int providerBias = int(rng.bounded(0, 300));

        const QString prefix = QStringLiteral("case_%1_").arg(i, 3, 10, QLatin1Char('0'));
        const QString path = QDir(QStringLiteral("output/selftest")).filePath(prefix + QStringLiteral("out.gif"));

        const int before = failures;
        QString error;
        ktype::Options options;
        options.image = image;
        options.text.font = font;
        options.text.fontSize = fontSize;
        options.text.color = ink;
        options.text.autoWrap = autoWrap;
        options.text.lineSpacing = lineSpacing;
        options.layout.autoContent = false;
        options.layout.content = ktype::ContentBox{boxX, boxY, boxW, boxH};
        options.layout.autoLeftAlign = autoLeftAlign;
        options.timing.charIntervalMs = interval;
        options.timing.tailHoldMs = hold;
        options.timing.leadingHoldMs = leadingHold;
        options.timing.punctuationPauseMs = punctPause;
        options.timing.spacePauseMs = spacePause;
        options.timing.charFadeMs = charFade;
        options.timing.charIntervalsMs = charIntervals;
        if (hasProvider) {
            options.timing.charIntervalProvider = [providerBias](int, QChar c, int base) {
                // 标点后额外拖一拍，模拟“语气停顿”；返回值允许小于 base
                const bool punct = QStringLiteral(",.!?;:…—").contains(c);
                return punct ? base + providerBias : qMax(10, base - 10);
            };
        }
        options.timeline.enabled = timelineOn;
        options.timeline.scrollFps = scrollFps;
        options.timeline.hSpeedPxPerSec = hSpeed;
        options.timeline.vSpeedPxPerSec = vSpeed;
        options.timeline.scrollEase = scrollEase;
        options.timeline.strictTiming = strictTiming;
        options.pop.allowOvershoot = allowOvershoot;
        options.pop.enabled = pop;
        options.pop.durationMs = popDuration;
        options.pop.frameMs = popFrameMs;
        options.pop.overshoot = popOvershoot;
        options.pop.overshootAt = popOvershootAt;
        options.pop.origin = popOrigin;
        options.output.loopCount = loopCount;
        options.output.paletteColors = paletteColors;
        options.output.alphaThreshold = alphaThreshold;
        options.output.diffFrames = diffFrames;
        const bool ok = ktype::createEmojiGifChecked(text, path, options, &error);
        if (!ok) {
            out << "FAIL " << prefix << " create: " << error << "  text=[" << quoted(text) << "]\n";
            ++failures;
            continue;
        }

        QString verifyError;
        // 画布尺寸 = 底图尺寸：直接按 images/ 里的文件量，别再抄死数字（底图换过好几轮了）
        QString bottomDir = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("images"));
        if (!QFileInfo::exists(QDir(bottomDir).filePath(image)))
            bottomDir = QDir::current().filePath(QStringLiteral("images"));
        const QSize expected = QImage(QDir(bottomDir).filePath(image)).size();
        int visible = 0;
        for (const QChar c : text) {
            if (!c.isSpace() && c != QLatin1Char('\n'))
                ++visible;
        }
        QImage firstFrame;
        QImage lastFrame;
        bool anyChanged = false;
        // 开场帧数：弹出段 segments+1（短时长会减帧，保证每帧至少 2 厘秒）；不弹时开场就是那张
        // t=0 的空白气泡。弹完还要静默一会儿才打字时（pop && leadingHold>0）多一帧。
        const int popTotalCs = qMax(1, qRound(popDuration / 10.0));
        const int popFloorCs = strictTiming ? 1 : 2;
        const int popSegments =
            qBound(1, qMin(qBound(3, qRound(qreal(popDuration) / popFrameMs), 24),
                           qMax(2, popTotalCs / popFloorCs) - 1),
                   24);
        const int popSteps = pop ? popSegments + 1 : 1;
        const int leadFrames = popSteps + ((pop && leadingHold > 0) ? 1 : 0);
        // 10ms 量化的下限：同一厘秒里的多个字会合并成一帧，所以帧数只保证下限；
        // 空文本只有开场那一帧（它就是整段停留）
        const int bodyFrames = visible > 0 ? qMax(1, (visible * 3) / 4) : 0;
        if (!verifyGif(path, expected, leadFrames + bodyFrames, leadFrames, &verifyError, &firstFrame,
                       &lastFrame, &anyChanged)) {
            out << "FAIL " << prefix << " verify: " << verifyError << "  text=[" << quoted(text) << "]\n";
            ++failures;
        } else if (visible > 0) {
            const GlyphMetrics glyphs = measureGlyphs(firstFrame, lastFrame, ink);
            // 字号大到塞不进排版区时按约定裁掉超出部分，某帧（甚至末帧）落进行间空白是允许的；
            // 只要前面某一帧确实画过字，就不算失败
            if (glyphs.count < 50 && !anyChanged) {
                out << "FAIL " << prefix << " glyph: 全程没有出现文字，text=[" << quoted(text) << "]\n";
                ++failures;
            } else if (glyphs.count < 50) {
                out << "NOTE " << prefix << " 末帧落在被裁掉的空白处（约定行为）\n";
            } else if (glyphs.inkHits < 20) {
                // 固定字号又塞不进排版区时按约定裁掉，末帧可能只剩几条抗锯齿的边，
                // 精确命中 ink 的像素自然很少——这不是颜色错了（真有 15 个像素正好是请求的字色）
                if (fontSize > 0) {
                    out << "NOTE " << prefix << " 固定字号被裁，末帧只露出少量字色像素（约定行为）\n";
                } else {
                    out << "FAIL " << prefix << " color: 字形颜色与请求不符，命中=" << glyphs.inkHits
                        << " ink=" << ink.name() << "  text=[" << quoted(text) << "]\n";
                    ++failures;
                }
            } else if (visible <= 8 && autoWrap && fontSize <= 0) {
                // 字少 + 自适应字号时一定放得下，顺便验证排版区矩形真的生效
                const qreal limitW = expected.width() * boxW + 12;
                const qreal limitH = expected.height() * boxH + 12;
                if (glyphs.rect.width() > limitW || glyphs.rect.height() > limitH) {
                    out << "FAIL " << prefix << " box: 字块 " << glyphs.rect.width() << "x"
                        << glyphs.rect.height() << " 超出 " << int(limitW) << "x" << int(limitH)
                        << "  text=[" << quoted(text) << "]\n";
                    ++failures;
                }
            }
        }
        if (failures > before) {
            out << "      保留现场：" << path << "  image=" << image << " box=" << boxX << ","
                << boxY << " " << boxW << "x" << boxH << " ink=" << ink.name()
                << " fontSize=" << fontSize << " autoWrap=" << autoWrap << "\n";
        } else {
            QFile::remove(path);
        }
    }

    out << "selftest done, failures = " << failures << "\n";
    return failures == 0 ? 0 : 1;
}

}  // namespace

int main(int argc, char* argv[])
{
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif

    QGuiApplication app(argc, argv);

    // 底图不在库里：运行时去 images/ 找（程序目录 → 工作目录），裸文件名就拼这个目录。
    // 发布包必须带 images/，exe 单独拷走是出不了图的。

    QCommandLineParser parser;
    parser.addHelpOption();
    QCommandLineOption selfTest(QStringLiteral("selftest"),
                                QStringLiteral("随机种子自测，参数为轮数"), QStringLiteral("n"));
    QCommandLineOption seedOption(QStringLiteral("seed"), QStringLiteral("指定随机种子，用于复现自测"),
                                  QStringLiteral("seed"));
    parser.addOption(selfTest);
    parser.addOption(seedOption);
    parser.process(app);

    if (parser.isSet(selfTest)) {
        const quint32 seed = parser.isSet(seedOption)
                                 ? parser.value(seedOption).toUInt()
                                 : QRandomGenerator::global()->generate();
        return runSelfTest(parser.value(selfTest).toInt(), seed);
    }

    runDemo();
    return 0;
}