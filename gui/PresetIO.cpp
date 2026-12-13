#include "PresetIO.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QSaveFile>

#include <algorithm>

// 面板刚打开时的正文。预设没写 content 就回到这一句——跟“没写的参数用默认值”一个口径
QString defaultMessageText()
{
    return QStringLiteral("GG WP");
}

// 把一档状态压成一串字，用来判断“这次提交跟栈顶是不是同一个样子”。
// 少了这一步，输错一个字又改回来、把预设点两遍，都会白占一档，撤销要按好几次才动。
QString stateKey(const UiState& state)
{
    const ktype::Options& o = state.options;
    const QFont& f = o.text.font;
    QStringList parts;
    parts << state.text << QString::number(state.preset)
          << o.image
          << f.family() << QString::number(int(f.weight())) << (f.italic() ? QStringLiteral("1") : QStringLiteral("0"))
          << o.text.color.name(QColor::HexArgb)
          << QString::number(o.text.fontSize)
          << (o.text.autoWrap ? QStringLiteral("1") : QStringLiteral("0"))
          << QString::number(o.text.lineSpacing, 'g', 17)
          << QString::number(o.text.minFontPixelSize)
          << QString::number(o.text.autoFitHeightFactor, 'g', 17)
          << QString::number(o.text.autoFitWidthFactor, 'g', 17)
          << QString::number(o.layout.content.x, 'g', 17)
          << QString::number(o.layout.content.y, 'g', 17)
          << QString::number(o.layout.content.w, 'g', 17)
          << QString::number(o.layout.content.h, 'g', 17)
          << (o.layout.autoContent ? QStringLiteral("1") : QStringLiteral("0"))
          << (o.layout.autoLeftAlign ? QStringLiteral("1") : QStringLiteral("0"))
          << QString::number(o.timing.charIntervalMs)
          << QString::number(o.timing.leadingHoldMs)
          << QString::number(o.timing.tailHoldMs)
          << QString::number(o.timing.punctuationPauseMs)
          << QString::number(o.timing.spacePauseMs)
          << QString::number(o.timing.charFadeMs)
          << (o.timing.charIntervalProvider ? QStringLiteral("1") : QStringLiteral("0"));
    QStringList intervals;
    for (int ms : o.timing.charIntervalsMs)
        intervals << QString::number(ms);
    parts << intervals.join(QLatin1Char(','));
    parts << (o.timeline.enabled ? QStringLiteral("1") : QStringLiteral("0"))
          << QString::number(o.timeline.scrollFps)
          << QString::number(o.timeline.hSpeedPxPerSec)
          << QString::number(o.timeline.vSpeedPxPerSec)
          << QString::number(o.timeline.scrollEase, 'g', 17)
          << (o.timeline.strictTiming ? QStringLiteral("1") : QStringLiteral("0"))
          << (o.pop.enabled ? QStringLiteral("1") : QStringLiteral("0"))
          << QString::number(o.pop.durationMs)
          << QString::number(o.pop.frameMs)
          << QString::number(o.pop.startScale, 'g', 17)
          << (o.pop.allowOvershoot ? QStringLiteral("1") : QStringLiteral("0"))
          << QString::number(o.pop.overshoot, 'g', 17)
          << QString::number(o.pop.overshootAt, 'g', 17)
          << QString::number(int(o.pop.origin))
          << QString::number(o.output.loopCount)
          << QString::number(o.output.paletteColors)
          << QString::number(o.output.alphaThreshold)
          << (o.output.diffFrames ? QStringLiteral("1") : QStringLiteral("0"));
    return parts.join(QLatin1Char('\x1f'));
}

// ---------------------------------------------------------------- 预设文件
// 一个预设一个 JSON：{"kind":"ktype-emoji-preset","version":1,"name":"...", ...参数分组...}
// "kind" 是预设标记：预设目录里只认带这个标记的 json，别的工具的 json 不会被当成预设；
// 导入时没有标记也直接拒绝。读参数时缺哪个字段就保持当前值（补丁语义）。

bool isPresetRoot(const QJsonObject& root)
{
    return root.value(QStringLiteral("kind")).toString() == QLatin1String(kPresetKind);
}

// 底图路径归一化（定义在下面，跟底图目录一起）：这里写会话时要用

// includeImage：底图与排版区属于“图片预设”那一轴，风格预设不该碰它们，
// 所以导出风格预设时传 false（会话快照传 true，要把图和你调过的范围一起记住）。
QJsonObject optionsToJson(const ktype::Options& o, const QString& sourceText, bool includeImage)
{
    QJsonObject text;
    // 预设里连正文一起存：换个预设就把那套词也摆上来，不用再手抄一遍
    text.insert(QStringLiteral("content"), sourceText);
    text.insert(QStringLiteral("family"), o.text.font.family());
    text.insert(QStringLiteral("weight"), int(o.text.font.weight()));
    text.insert(QStringLiteral("italic"), o.text.font.italic());
    text.insert(QStringLiteral("color"), o.text.color.name(QColor::HexRgb));
    text.insert(QStringLiteral("fontSize"), o.text.fontSize);
    text.insert(QStringLiteral("autoWrap"), o.text.autoWrap);
    text.insert(QStringLiteral("lineSpacing"), o.text.lineSpacing);
    text.insert(QStringLiteral("minFontPixelSize"), o.text.minFontPixelSize);
    text.insert(QStringLiteral("autoFitHeightFactor"), o.text.autoFitHeightFactor);
    text.insert(QStringLiteral("autoFitWidthFactor"), o.text.autoFitWidthFactor);

    QJsonObject layout;
    if (includeImage) {
        QJsonObject box;
        box.insert(QStringLiteral("x"), o.layout.content.x);
        box.insert(QStringLiteral("y"), o.layout.content.y);
        box.insert(QStringLiteral("w"), o.layout.content.w);
        box.insert(QStringLiteral("h"), o.layout.content.h);
        layout.insert(QStringLiteral("content"), box);
        layout.insert(QStringLiteral("autoContent"), o.layout.autoContent);
    }
    layout.insert(QStringLiteral("autoLeftAlign"), o.layout.autoLeftAlign);

    QJsonObject timing;
    timing.insert(QStringLiteral("charIntervalMs"), o.timing.charIntervalMs);
    timing.insert(QStringLiteral("leadingHoldMs"), o.timing.leadingHoldMs);
    timing.insert(QStringLiteral("tailHoldMs"), o.timing.tailHoldMs);
    timing.insert(QStringLiteral("punctuationPauseMs"), o.timing.punctuationPauseMs);
    timing.insert(QStringLiteral("spacePauseMs"), o.timing.spacePauseMs);
    timing.insert(QStringLiteral("charFadeMs"), o.timing.charFadeMs);
    // 逐字间隔写成稀疏对；有原文时补上第三项字符注释，纯粹方便人读
    QString visibleText;
    for (QChar ch : sourceText) {
        if (!ch.isSpace())
            visibleText.append(ch);
    }
    QJsonArray rules;
    for (int i = 0; i < o.timing.charIntervalsMs.size(); ++i) {
        const int ms = o.timing.charIntervalsMs.at(i);
        if (ms < 0)
            continue;
        QJsonArray pair;
        pair.append(i);
        pair.append(qBound(0, ms, 5000));
        if (i < visibleText.size())
            pair.append(QString(visibleText.at(i)));
        rules.append(pair);
    }
    timing.insert(QStringLiteral("charIntervalRules"), rules);

    QJsonObject timeline;
    timeline.insert(QStringLiteral("enabled"), o.timeline.enabled);
    timeline.insert(QStringLiteral("scrollFps"), o.timeline.scrollFps);
    timeline.insert(QStringLiteral("hSpeedPxPerSec"), o.timeline.hSpeedPxPerSec);
    timeline.insert(QStringLiteral("vSpeedPxPerSec"), o.timeline.vSpeedPxPerSec);
    timeline.insert(QStringLiteral("scrollEase"), o.timeline.scrollEase);
    timeline.insert(QStringLiteral("strictTiming"), o.timeline.strictTiming);

    QJsonObject pop;
    pop.insert(QStringLiteral("enabled"), o.pop.enabled);
    pop.insert(QStringLiteral("durationMs"), o.pop.durationMs);
    pop.insert(QStringLiteral("frameMs"), o.pop.frameMs);
    pop.insert(QStringLiteral("startScale"), o.pop.startScale);
    pop.insert(QStringLiteral("allowOvershoot"), o.pop.allowOvershoot);
    pop.insert(QStringLiteral("overshoot"), o.pop.overshoot);
    pop.insert(QStringLiteral("overshootAt"), o.pop.overshootAt);
    pop.insert(QStringLiteral("origin"), int(o.pop.origin));

    QJsonObject output;
    output.insert(QStringLiteral("loopCount"), o.output.loopCount);
    output.insert(QStringLiteral("paletteColors"), o.output.paletteColors);
    output.insert(QStringLiteral("alphaThreshold"), o.output.alphaThreshold);
    output.insert(QStringLiteral("diffFrames"), o.output.diffFrames);

    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    if (includeImage)
        root.insert(QStringLiteral("image"), portableImagePath(o.image));  // 会话里尽量存裸名，换台机器也认
    root.insert(QStringLiteral("text"), text);
    root.insert(QStringLiteral("layout"), layout);
    root.insert(QStringLiteral("timing"), timing);
    root.insert(QStringLiteral("timeline"), timeline);
    root.insert(QStringLiteral("pop"), pop);
    root.insert(QStringLiteral("output"), output);
    return root;
}

// 会话快照：跟预设同一套字段，另外连底图和排版区一起记（风格预设刻意不写它们）。
QJsonObject sessionToJson(const ktype::Options& o, const QString& content, const QString& imagePreset)
{
    QJsonObject root = optionsToJson(o, content, true);
    root.insert(QStringLiteral("imagePreset"), imagePreset);
    return root;
}

// 取值小工具：类型不对就用默认值，不抛错
int intOf(const QJsonObject& obj, const char* key, int fallback)
{
    const QJsonValue value = obj.value(QLatin1String(key));
    return value.isDouble() ? int(value.toDouble()) : fallback;
}

double doubleOf(const QJsonObject& obj, const char* key, double fallback)
{
    const QJsonValue value = obj.value(QLatin1String(key));
    return value.isDouble() ? value.toDouble() : fallback;
}

bool boolOf(const QJsonObject& obj, const char* key, bool fallback)
{
    const QJsonValue value = obj.value(QLatin1String(key));
    return value.isBool() ? value.toBool() : fallback;
}

int visibleCharCount(const QString& text)
{
    int n = 0;
    for (QChar ch : text) {
        if (!ch.isSpace())
            ++n;
    }
    return n;
}

// 补丁语义：文件里写了的字段覆盖，没写的保持 base 不变。
// 这样预设文件可以只写它关心的几项（比如“经典打字机”只关弹窗、定节奏），
// 而“导出”永远写全，导入即精确还原。
// fallbackText：文件里没写 content 时，拿面板上当前的文字来校验逐字间隔的序号。
ktype::Options patchOptions(ktype::Options o, const QJsonObject& root, PresetText* presetText,
                            QStringList* warnings, const QString& fallbackText)
{
    const QJsonObject text = root.value(QStringLiteral("text")).toObject();
    if (!text.isEmpty()) {
        const QJsonValue content = text.value(QStringLiteral("content"));
        if (presetText && content.isString()) {
            presetText->specified = true;
            presetText->value = content.toString();
        }
        const QString family = text.value(QStringLiteral("family")).toString();
        QFont font = o.text.font;
        if (!family.isEmpty())
            font.setFamily(family);
        font.setWeight(QFont::Weight(qBound(int(QFont::Thin), intOf(text, "weight", int(font.weight())),
                                            int(QFont::Black))));
        font.setItalic(boolOf(text, "italic", font.italic()));
        o.text.font = font;
        const QColor color(text.value(QStringLiteral("color")).toString());
        if (color.isValid())
            o.text.color = color;
        o.text.fontSize = intOf(text, "fontSize", o.text.fontSize);
        o.text.autoWrap = boolOf(text, "autoWrap", o.text.autoWrap);
        o.text.lineSpacing = doubleOf(text, "lineSpacing", o.text.lineSpacing);
        o.text.minFontPixelSize = intOf(text, "minFontPixelSize", o.text.minFontPixelSize);
        o.text.autoFitHeightFactor = doubleOf(text, "autoFitHeightFactor", o.text.autoFitHeightFactor);
        o.text.autoFitWidthFactor = doubleOf(text, "autoFitWidthFactor", o.text.autoFitWidthFactor);
    }

    const QJsonObject layout = root.value(QStringLiteral("layout")).toObject();
    // 排版区只在会话快照里出现；风格预设没有这一节，就保持 base（面板当前值）
    const QJsonObject box = layout.value(QStringLiteral("content")).toObject();
    if (!box.isEmpty()) {
        ktype::ContentBox c = o.layout.content;
        c.x = qBound(0.0, doubleOf(box, "x", c.x), 1.0);
        c.y = qBound(0.0, doubleOf(box, "y", c.y), 1.0);
        c.w = qBound(0.01, doubleOf(box, "w", c.w), 1.0);
        c.h = qBound(0.01, doubleOf(box, "h", c.h), 1.0);
        o.layout.content = c;
    }
    o.layout.autoContent = boolOf(layout, "autoContent", o.layout.autoContent);
    o.layout.autoLeftAlign = boolOf(layout, "autoLeftAlign", o.layout.autoLeftAlign);

    const QJsonValue image = root.value(QStringLiteral("image"));
    if (image.isString())
        o.image = image.toString();

    const QJsonObject timing = root.value(QStringLiteral("timing")).toObject();
    o.timing.charIntervalMs = intOf(timing, "charIntervalMs", o.timing.charIntervalMs);
    o.timing.leadingHoldMs = intOf(timing, "leadingHoldMs", o.timing.leadingHoldMs);
    o.timing.tailHoldMs = intOf(timing, "tailHoldMs", o.timing.tailHoldMs);
    o.timing.punctuationPauseMs = intOf(timing, "punctuationPauseMs", o.timing.punctuationPauseMs);
    o.timing.spacePauseMs = intOf(timing, "spacePauseMs", o.timing.spacePauseMs);
    o.timing.charFadeMs = intOf(timing, "charFadeMs", o.timing.charFadeMs);
    // 逐字间隔存“稀疏对”：[[第几个字, 毫秒], ...]，序号 0 起、空格与换行不占号。
    // 缺键 = 不动现有间隔；写空数组 = 清空。旧预设可能存的是平坦数字数组（charIntervalsMs 或
    // charIntervalRules 里直接放数字），一样当“展开数组”读。
    if (timing.contains(QStringLiteral("charIntervalRules"))
        || timing.contains(QStringLiteral("charIntervalsMs"))) {
        const QJsonArray rules = timing.contains(QStringLiteral("charIntervalRules"))
                                     ? timing.value(QStringLiteral("charIntervalRules")).toArray()
                                     : timing.value(QStringLiteral("charIntervalsMs")).toArray();
        QMap<int, int> byIndex;  // 同一个序号出现两次，后者覆盖前者
        int maxIndex = -1;
        // 序号必须落在正文可见字数之内（空格换行不占号）。越界的那条只丢它自己，
        // 其余规则照旧生效——换了个短句，不至于把整套节奏都作废。
        const int limit = visibleCharCount(presetText && presetText->specified ? presetText->value
                                                                             : fallbackText);
        const auto outOfRange = [&](int at, int ms) {
            if (warnings) {
                *warnings << QStringLiteral("第 %1 个字超出正文长度（共 %2 个可见字），"
                                            "已忽略这条 %3ms 的间隔")
                                 .arg(at + 1)
                                 .arg(limit)
                                 .arg(ms);
            }
        };
        for (int i = 0; i < rules.size(); ++i) {
            const QJsonValue entry = rules.at(i);
            if (entry.isDouble()) {  // 兼容平坦数组：按下标展开，-1 表示跟随统一值
                const int ms = int(entry.toDouble());
                if (ms >= 0) {
                    if (limit > 0 && i >= limit) {
                        outOfRange(i, ms);
                        continue;
                    }
                    byIndex.insert(i, qBound(0, ms, 5000));
                    maxIndex = qMax(maxIndex, i);
                }
                continue;
            }
            const QJsonArray pair = entry.toArray();
            if (pair.size() < 2 || !pair.at(0).isDouble() || !pair.at(1).isDouble())
                continue;  // 第三项（字符注释）只是给人看的，读时忽略
            const int at = int(pair.at(0).toDouble());
            const int ms = int(pair.at(1).toDouble());
            if (at < 0 || ms < 0)
                continue;  // 负数当“没写这条规则”，不拿它当 0ms
            if (limit > 0 && at >= limit) {
                outOfRange(at, ms);
                continue;
            }
            byIndex.insert(at, qBound(0, ms, 5000));
            maxIndex = qMax(maxIndex, at);
        }
        QVector<int> expanded(qMax(0, maxIndex + 1), -1);
        for (auto it = byIndex.cbegin(); it != byIndex.cend(); ++it)
            expanded[it.key()] = it.value();
        o.timing.charIntervalsMs = expanded;
    }

    const QJsonObject timeline = root.value(QStringLiteral("timeline")).toObject();
    o.timeline.enabled = boolOf(timeline, "enabled", o.timeline.enabled);
    o.timeline.scrollFps = intOf(timeline, "scrollFps", o.timeline.scrollFps);
    o.timeline.hSpeedPxPerSec = intOf(timeline, "hSpeedPxPerSec", o.timeline.hSpeedPxPerSec);
    o.timeline.vSpeedPxPerSec = intOf(timeline, "vSpeedPxPerSec", o.timeline.vSpeedPxPerSec);
    o.timeline.scrollEase = doubleOf(timeline, "scrollEase", o.timeline.scrollEase);
    o.timeline.strictTiming = boolOf(timeline, "strictTiming", o.timeline.strictTiming);

    const QJsonObject pop = root.value(QStringLiteral("pop")).toObject();
    o.pop.enabled = boolOf(pop, "enabled", o.pop.enabled);
    o.pop.durationMs = intOf(pop, "durationMs", o.pop.durationMs);
    o.pop.frameMs = intOf(pop, "frameMs", o.pop.frameMs);
    o.pop.startScale = doubleOf(pop, "startScale", o.pop.startScale);
    o.pop.allowOvershoot = boolOf(pop, "allowOvershoot", o.pop.allowOvershoot);
    o.pop.overshoot = doubleOf(pop, "overshoot", o.pop.overshoot);
    o.pop.overshootAt = doubleOf(pop, "overshootAt", o.pop.overshootAt);
    o.pop.origin = ktype::PopOrigin(qBound(0, intOf(pop, "origin", int(o.pop.origin)),
                                           int(ktype::PopOrigin::BubbleTopRight)));

    const QJsonObject output = root.value(QStringLiteral("output")).toObject();
    o.output.loopCount = intOf(output, "loopCount", o.output.loopCount);
    o.output.paletteColors = intOf(output, "paletteColors", o.output.paletteColors);
    o.output.alphaThreshold = intOf(output, "alphaThreshold", o.output.alphaThreshold);
    o.output.diffFrames = boolOf(output, "diffFrames", o.output.diffFrames);
    return o;
}

bool savePresetFile(const QString& path, const ktype::Options& options, QString* error,
                    const QString& text)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QJsonObject root = optionsToJson(options, text, false);  // 风格预设不写底图与排版区
    root.insert(QStringLiteral("kind"), QLatin1String(kPresetKind));  // 预设标记
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("name"), QFileInfo(path).completeBaseName());

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error)
            *error = QStringLiteral("无法写入 %1").arg(QDir::toNativeSeparators(path));
        return false;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        if (error)
            *error = QStringLiteral("写入失败 %1").arg(QDir::toNativeSeparators(path));
        return false;
    }
    return true;
}

// 只把文件读成 JSON 根对象，不做字段校验（枚举下拉框时也要用）
bool readPresetRoot(const QString& path, QJsonObject* root, QString* error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("打不开 %1").arg(QDir::toNativeSeparators(path));
        return false;
    }
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error)
            *error = QStringLiteral("不是合法的预设文件：%1").arg(parseError.errorString());
        return false;
    }
    if (root)
        *root = doc.object();
    return true;
}

bool loadPresetFile(const QString& path, ktype::Options* options, QString* error,
                    PresetText* text, QStringList* warnings,
                    const QString& fallbackText)
{
    QJsonObject root;
    if (!readPresetRoot(path, &root, error))
        return false;
    if (!isPresetRoot(root)) {
        if (error)
            *error = QStringLiteral("这个文件没有预设标记（\"kind\": \"%1\"），不是本程序的预设文件")
                         .arg(QLatin1String(kPresetKind));
        return false;
    }
    // 带预设标记就算合法预设：字段全缺是合法的——那就是一份“全部走默认值”的预设
    if (options)
        *options = patchOptions(*options, root, text, warnings, fallbackText);  // 叠在当前参数上
    return true;
}

// 相对预设目录：当前工作目录先找，没有再按 exe 目录找。
// 于是“从仓库根启动”读到 仓库/presets，“双击 exe”读到 exe 旁边的 presets，两边都对。
QString resolvePresetDirPath(const QString& dir)
{
    if (dir.isEmpty() || QFileInfo(dir).isAbsolute())
        return dir;
    if (QFileInfo::exists(dir))
        return dir;
    const QString besideExe = QDir(QCoreApplication::applicationDirPath()).filePath(dir);
    if (QFileInfo::exists(besideExe))
        return besideExe;
    return dir;
}

// 底图目录的绝对路径：比路径、找同名文件都按它算，免得“images”这种相对写法各处各解一次
QString imageDirectoryAbsolutePath()
{
    return QFileInfo(resolvePresetDirPath(QString::fromLatin1(kImageDirectory))).absoluteFilePath();
}

// 图就躺在 images/ 里时换成裸名再写盘：整包搬到别的目录/别的机器，裸名照样找得到
QString portableImagePath(const QString& image)
{
    if (image.isEmpty() || image.startsWith(QLatin1String(":/")) || !QFileInfo(image).isAbsolute())
        return image;
    if (QFileInfo(image).absolutePath().compare(imageDirectoryAbsolutePath(), Qt::CaseInsensitive) == 0)
        return QFileInfo(image).fileName();
    return image;
}

// 读会话时把历史写法归一化：:/pictures/x.png、…/pictures/x.png、搬过家的绝对路径，
// 只要 images/ 里有同名文件就换成裸名。只改路径写法，绝不去旧目录找图。
QString normalizeImagePath(const QString& image)
{
    if (image.isEmpty())
        return image;
    if (image.startsWith(QLatin1String(":/pictures/")))
        return QFileInfo(image).fileName();
    const QFileInfo info(image);
    if (info.exists() && info.isAbsolute())
        return portableImagePath(image);
    const QString candidate = QDir(imageDirectoryAbsolutePath()).filePath(info.fileName());
    if (QFileInfo::exists(candidate))
        return info.fileName();
    return image;
}

// 预设目录里的 *.json：只认带预设标记的文件。
// 默认预设不是编译进去的资源，就是发布包里 presets/ 目录自带的那几个文件，
// 所以这里只有“扫磁盘”一条来源；删了文件就真的没有，要恢复就从发布包拷回来。
// 同一个显示名出现在两个文件里时两条都列，靠标签里的文件名区分。
QVector<PresetEntry> collectPresetEntries(const QString& dir, int* skipped)
{
    QVector<PresetEntry> list;
    int ignored = 0;
    const QDir folder(dir);
    const QStringList files = folder.entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name);
    for (const QString& file : files) {
        const QString path = folder.filePath(file);
        QJsonObject root;
        QString error;
        if (!readPresetRoot(path, &root, &error) || !isPresetRoot(root)) {
            ++ignored;  // 坏文件 / 没有预设标记：不进下拉框
            continue;
        }
        PresetEntry entry;
        entry.source = path;
        entry.name = root.value(QStringLiteral("name")).toString().trimmed();
        if (entry.name.isEmpty())
            entry.name = QFileInfo(path).completeBaseName();
        entry.order = intOf(root, "order", 9999);
        list.push_back(entry);
    }
    if (skipped)
        *skipped += ignored;

    // 名字撞了就带上文件名区分
    const auto countOf = [&list](const QString& name) {
        int n = 0;
        for (const PresetEntry& entry : list) {
            if (entry.name == name)
                ++n;
        }
        return n;
    };
    for (PresetEntry& entry : list) {
        entry.label = entry.name;
        if (countOf(entry.name) > 1)
            entry.label = QStringLiteral("%1（%2）").arg(entry.name, QFileInfo(entry.source).fileName());
    }

    std::sort(list.begin(), list.end(), [](const PresetEntry& a, const PresetEntry& b) {
        if (a.order != b.order)
            return a.order < b.order;
        if (a.name != b.name)
            return a.name < b.name;
        return a.source < b.source;
    });
    return list;
}

