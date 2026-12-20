#pragma once

#include <QChar>
#include <QColor>
#include <QFont>
#include <QString>
#include <QVector>

#include <functional>

namespace ktype {

// 默认字体：微软雅黑 DemiBold，不设字号（即走自适应）
QFont defaultTextFont();

// 指定底图目录（图与图片预设的 json 就放在同一层，发布包里叫 images/）。
// 不设置时按 程序目录/images -> 工作目录/images 查找。
// 库里**不再内嵌任何图片**：目录里没有图就报“无法加载气泡底图”，所以发布时必须把 images/ 带走。
void setPictureDirectory(const QString& directory);

// 一处矩形，坐标归一化到整张底图（0~1）：x/y 是左上角，w/h 是宽高
struct ContentBox {
    qreal x = 0.0;
    qreal y = 0.0;
    qreal w = 1.0;
    qreal h = 1.0;
};

// 按旧的“不透明包围盒内缩 5.5% 左右、上 10% 下 7%”算法算出的归一化排版区。
// 出厂那几张图的自带数值就是这么来的；换自定义图片时也可以拿它当默认值。
ContentBox autoContentBox(const QString& image);

// 弹出动画的缩放原点。尾巴朝下用 Bottom*、尾巴朝上用 Top*，尾巴在右边就用 *Right
enum class PopOrigin {
    BubbleBottomLeft,   // 气泡轮廓（不透明包围盒）左下角，默认
    BubbleBottomRight,  // 气泡轮廓右下角（自己发的消息那种右对齐气泡）
    CanvasCenter,       // 整张画布中心
    BubbleTopLeft,      // 气泡轮廓左上角（尾巴朝上的气泡从上面弹出来）
    BubbleTopRight      // 气泡轮廓右上角
};

// ---------------------------------------------------------------- 文字与排版

struct TextStyle {
    // 只提供字形：family / 字重 / 斜体 / 字距。字体对象自带的字号（pixelSize / pointSize）一律忽略，
    // 字号只看下面的 fontSize。
    QFont font = defaultTextFont();
    QColor color = QColor(28, 24, 19);

    // true 自动换行；false 只在 '\n' 处分行
    bool autoWrap = true;

    // 行高倍数（相对字体行盒）。1.0 = 行盒紧贴，1.15 = 现在的默认疏密
    qreal lineSpacing = 1.15;

    // 自适应字号的起点公式：min(排版区高 * hFactor, 排版区宽 * wFactor)，再逐像素往下试
    qreal autoFitHeightFactor = 0.62;
    qreal autoFitWidthFactor = 0.30;
    int minFontPixelSize = 12;  // 自适应时允许的最小字号

    // 字号：>0 = 固定像素字号（绝不缩小，放不下的部分按排版区裁掉）；<=0 = 自适应。
    // 放在末尾是为了不破坏 TextStyle{...} 的位置初始化。
    int fontSize = 0;
};

struct LayoutOptions {
    // 排版区。autoContent = true 时忽略 content，改用“底图不透明包围盒内缩”的旧算法，
    // 于是 Options{} 仍然等于早先什么都不传的效果。
    // autoContent = false 时用 content：归一化到整张底图的矩形（0~1）。
    bool autoContent = true;
    ContentBox content;

    // 任意一行超宽时是否全体左对齐。关掉则各行始终各自居中，超宽行左右同时裁切
    bool autoLeftAlign = true;
};

// ---------------------------------------------------------------- 节奏

struct Timing {
    int charIntervalMs = 100;  // 每个字符出现后到下一个字符的间隔
    // 气泡出现后、第一个字之前的静默。不弹窗时直接加长开场那张空白气泡帧；
    // 弹窗时在弹出段结束后单独补一帧空白。0 = 直接用 charIntervalMs
    int leadingHoldMs = 0;
    int tailHoldMs = 1500;     // 最后一个字打完后停留的时长
    int punctuationPauseMs = 0;  // 标点（, . ! ? ; : … 及中文标点）后额外停顿
    int spacePauseMs = 0;        // 空格后额外停顿（挂在空格前那个字的帧上）
    int charFadeMs = 0;          // > 0 时每个字先以半透明出现再转实，渐显总时长

    // 逐字间隔（毫秒），按“可见字符序号”取；越界或负值回落到 charIntervalMs。
    // 0 表示这个字和下一个字同一刻出现（同帧画出两个字）。
    // 注意 GIF 的延迟精度是 1/100 秒，小于 10ms 的间隔会被量化到 10ms。
    QVector<int> charIntervalsMs;

    // 最后覆盖：返回第 visibleIndex 个可见字到下一个字的毫秒数。
    // baseMs 是前面算出来的值（默认值或数组值），可以直接改也可以原样返回。
    std::function<int(int visibleIndex, QChar c, int baseMs)> charIntervalProvider;
};

// ---------------------------------------------------------------- 时间轴

struct TimelineOptions {
    // 关：帧只跟着字符事件走（滚动被字数绑住，和早先行为一致）
    // 开：滚动进行中按 scrollFps 补采样帧，滚动速度改用“每秒像素”表达
    bool enabled = false;
    int scrollFps = 25;         // 滚动补帧频率（5~60），只在竖向滚动真正发生时生效
    int hSpeedPxPerSec = 0;     // 横向窗口移动限速，0 = 瞬时跟随光标（默认）
    int vSpeedPxPerSec = 0;     // 竖向滚动速度，0 = 在剩余时间里摊完（默认）
    qreal scrollEase = 0.0;     // 0 线性 → 1 完全 smoothstep，只作用于竖向滚动
    bool strictTiming = false;  // true 允许单帧延迟低到 10ms；false 一律夹到 ≥20ms
};

// ---------------------------------------------------------------- 弹出动画

struct PopAnimation {
    bool enabled = true;
    int durationMs = 600;  // 整段弹出动画的总时长；GIF 精度 1 厘秒，时长太短会自动减帧数以免被撑长

    // 起始缩放：0 = 首帧全透明，0.02 之类可以让首帧就有一点墨点
    qreal startScale = 0.0;

    // 是否允许“冲过头再回落”。true：startScale → overshoot → 1.0（默认，带回冲）；
    // false：整段时长不变，startScale → 1.0 单调缓出，没有回冲（也就不会裁边）
    bool allowOvershoot = true;

    // 缩放曲线：startScale → overshoot（前 overshootAt 段缓出冲出）→ 1.0（剩下部分回落）
    // 默认 1.03 是“轻回冲”：气泡底图本身就已经满幅（不透明像素贴到画布边缘），
    // 冲过 1 的部分会被裁掉，幅度再大在成片上也看不出区别，反而把内部图案拉得变形
    qreal overshoot = 1.03;
    qreal overshootAt = 0.6;

    // 每帧时长；段数 ≈ durationMs / frameMs（夹 3~24 段，另加一帧起点），
    // 且每段至少 1 厘秒——时长很小时段数会自动变少
    int frameMs = 50;

    PopOrigin origin = PopOrigin::BubbleBottomLeft;

    // 过冲那几帧超出画布的部分会被裁掉，这是刻意的
};

// ---------------------------------------------------------------- 输出

struct OutputOptions {
    int loopCount = 0;          // NETSCAPE 循环次数，0 = 无限
    int paletteColors = 252;    // 纸面可用色数（8~252），越小体积越小、噪点越硬
    int alphaThreshold = 128;   // alpha 二值化阈值（0~255），影响气泡边缘软硬
    bool diffFrames = true;     // true 帧间差分只发变化区域；false 每帧整图（兼容/调试用）
};

// 全部可调项。默认值等于早先“什么都不传”的效果。
struct Options {
    // 气泡底图。空 = 底图目录里的通用图（先找 generic.png，没有就用 generic_down.png）；
    // 相对名（如 "germany_down.png"）按底图目录查
    // （见 setPictureDirectory，默认 程序目录/images -> 工作目录/images）；
    // 绝对路径与 ":/..." 直接读，想用自己画的图就填路径。
    QString image;
    TextStyle text;
    LayoutOptions layout;
    Timing timing;
    TimelineOptions timeline;
    PopAnimation pop;
    OutputOptions output;
};

// 生成 KARDS 风格“打字机”表情 GIF（原尺寸 + 透明背景，逐字显示，末帧停留后循环）。
//
// 排版与滚动规则：
//   - 文本里的 '\n' 永远强制换行，'\r\n' / '\r' 与 '\n' 等价；行尾空格在自动换行时被吞掉，
//     空行占一个行高；末尾的换行不额外产生空行（autoWrap 开/关同一口径）。
//   - 任意一行宽于排版区（且 layout.autoLeftAlign 为真）-> 整段文字左对齐；否则每行各自居中。
//   - 超宽的那一行水平滚动：填满排版区之前不动，之后逐字跟随（光标推着窗口走），
//     超出排版区的部分水平裁掉。左对齐时窗口从左边开始退；居中对齐时文字中心不动、两边同时裁。
//   - 行数 >= 2 且整块高度超过排版区 -> 竖直滚动：先按顶部对齐排版，打到“不需要滚动
//     就能完整显示的最后一行”时开始上移；timeline.enabled 关时按字符帧摊开，开时按时间和
//     vSpeedPxPerSec 走，末字落帧时刚好滚到底部。
//     单行本身就比排版区高时（超大字号）不滚动，仍按排版区上下居中裁切。
void createEmojiGif(const QString& text, const QString& saveFileName,
                    const Options& options = Options());

// 同上，失败时返回 false 并给出原因
bool createEmojiGifChecked(const QString& text, const QString& saveFileName,
                           const Options& options = Options(),
                           QString* errorMessage = nullptr);

}  // namespace ktype