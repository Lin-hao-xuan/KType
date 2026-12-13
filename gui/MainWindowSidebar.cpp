#include "GuiCommon.h"
#include "MainWindow.h"

#include <QFormLayout>
#include <QGroupBox>

// 右栏：预设 / 文本排版区 / 出字节奏 / 滚动时间轴 / 弹出动画 / 输出。
// 图片预设（底图 + 渲染区）在左栏，见 MainWindowImagePanel.cpp。

QWidget* MainWindow::buildSidebar()
{
    auto* area = new QScrollArea(this);
    area->setWidgetResizable(true);
    // 三栏里最窄也要 440：长标签 + 数值框 + 单位才摆得下，侧栏不出横向滚动条
    area->setMinimumWidth(440);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_sidebar = area;
    auto* body = new QWidget(area);
    auto* column = new QVBoxLayout(body);
    column->setContentsMargins(2, 2, 8, 2);
    column->setSpacing(10);

    auto addGroup = [&](const QString& title, QWidget* inner) {
        auto* box = new QGroupBox(title, body);
        auto* layout = new QVBoxLayout(box);
        layout->setContentsMargins(10, 8, 10, 10);
        layout->addWidget(inner);
        column->addWidget(box);
        // 编辑渲染区期间整组禁用
        m_lockGroups.push_back(box);
        return box;
    };
    auto addRow = [&](QFormLayout* form, const QString& label, QWidget* field) { form->addRow(label, field); };

    // ---- 预设
    {
        auto* holder = new QWidget(body);
        auto* form = new QFormLayout(holder);
        form->setContentsMargins(0, 0, 0, 0);
        m_preset = new RefreshComboBox(holder);
        // 选项就是预设目录里的 *.json，默认预设是随发布包带的那几个文件（rebuildPresetCombo 里扫）
        // 每次点开列表前重扫一次：运行期间往目录里丢的 json 立刻能看到
        m_preset->beforePopup = [this] { rebuildPresetCombo(); };
        // 右键：删除这一份 / 在资源管理器里找到它
        m_preset->onContextMenu = [this](const QPoint& pos) { showPresetMenu(pos); };
        rebuildPresetCombo();
        form->addRow(QStringLiteral("预设"), m_preset);
        // 预设是“一次性套用一组值”：选完就提交（下拉框的滚轮已经被守卫挡住，不会误触）
        connect(m_preset, &QComboBox::currentIndexChanged, this,
                [this](int index) { applyPreset(index); });
        connect(m_preset, &QComboBox::activated, this, [this](int) { scheduleCommit(); });

        // 自定义预设：一个文件一个预设，存成 <预设目录>/<名字>.json
        auto* fileRow = new QWidget(holder);
        auto* fileLayout = new QHBoxLayout(fileRow);
        fileLayout->setContentsMargins(0, 0, 0, 0);
        fileLayout->setSpacing(6);
        auto* importButton = new QPushButton(QStringLiteral("导入…"), fileRow);
        auto* exportButton = new QPushButton(QStringLiteral("导出…"), fileRow);
        connect(importButton, &QPushButton::clicked, this, [this] { importPreset(); });
        connect(exportButton, &QPushButton::clicked, this, [this] { exportPreset(); });
        fileLayout->addWidget(importButton, 1);
        fileLayout->addWidget(exportButton, 1);
        form->addRow(QString(), fileRow);

        addGroup(QStringLiteral("预设"), holder);
    }

    // ---- 文本排版区：文字本身 + 字号与字形
    {
        auto* holder = new QWidget(body);
        auto* form = new QFormLayout(holder);
        form->setContentsMargins(0, 0, 0, 0);
        form->setSpacing(6);

        m_text = new IntervalTextEdit(holder);
        m_text->setPlainText(defaultMessageText());
        m_text->setMinimumHeight(78);
        m_text->setMaximumHeight(120);
        addRow(form, QStringLiteral("文字"), m_text);

        m_family = new QFontComboBox(holder);
        addRow(form, QStringLiteral("字体"), m_family);

        m_weight = new QComboBox(holder);
        m_weight->addItems({QStringLiteral("细体"), QStringLiteral("常规"), QStringLiteral("中等"),
                            QStringLiteral("半粗"), QStringLiteral("粗体")});
        m_weight->setCurrentIndex(3);
        addRow(form, QStringLiteral("字重"), m_weight);

        auto* styleRow = new QWidget(holder);
        auto* styleLayout = new QHBoxLayout(styleRow);
        styleLayout->setContentsMargins(0, 0, 0, 0);
        styleLayout->setSpacing(8);
        m_italic = new QCheckBox(QStringLiteral("斜体"), styleRow);
        m_colorButton = new QPushButton(styleRow);
        m_colorButton->setMinimumWidth(96);
        connect(m_colorButton, &QPushButton::clicked, this, [this] { pickColor(); });
        styleLayout->addWidget(m_italic);
        styleLayout->addWidget(m_colorButton, 1);
        addRow(form, QStringLiteral("样式"), styleRow);

        m_fontSize = makeSpin(holder, 0, 2000, 0, QStringLiteral(" px"));
        m_fontSize->setSpecialValueText(QStringLiteral("自适应"));
        addRow(form, QStringLiteral("字号"), m_fontSize);

        m_autoWrap = new QCheckBox(QStringLiteral("自动换行（关掉只按回车分行）"), holder);
        m_autoWrap->setChecked(true);
        form->addRow(m_autoWrap);

        m_lineSpacing = makeDSpin(holder, 0.8, 3.0, 1.15);
        addRow(form, QStringLiteral("行距"), m_lineSpacing);
        m_minFontSize = makeSpin(holder, 1, 512, 12, QStringLiteral(" px"));
        addRow(form, QStringLiteral("最小字号"), m_minFontSize);
        m_fitHeight = makeDSpin(holder, 0.05, 1.0, 0.62);
        addRow(form, QStringLiteral("自适应高度系数"), m_fitHeight);
        m_fitWidth = makeDSpin(holder, 0.05, 1.0, 0.30);
        addRow(form, QStringLiteral("自适应宽度系数"), m_fitWidth);

        m_autoLeftAlign = new QCheckBox(QStringLiteral("超宽行时全体左对齐"), holder);
        m_autoLeftAlign->setChecked(true);
        form->addRow(m_autoLeftAlign);

        addGroup(QStringLiteral("文本排版区"), holder);
    }

    // ---- 出字节奏
    {
        auto* holder = new QWidget(body);
        auto* form = new QFormLayout(holder);
        form->setContentsMargins(0, 0, 0, 0);
        form->setSpacing(6);

        m_charInterval = makeSpin(holder, 0, 5000, 100, QStringLiteral(" ms"));
        addRow(form, QStringLiteral("逐字间隔"), m_charInterval);
        m_leadingHold = makeSpin(holder, 0, 30000, 0, QStringLiteral(" ms"));
        addRow(form, QStringLiteral("首字静默"), m_leadingHold);
        m_tailHold = makeSpin(holder, 100, 30000, 1500, QStringLiteral(" ms"));
        addRow(form, QStringLiteral("末尾停留"), m_tailHold);
        m_punctPause = makeSpin(holder, 0, 5000, 0, QStringLiteral(" ms"));
        addRow(form, QStringLiteral("标点停顿"), m_punctPause);
        m_spacePause = makeSpin(holder, 0, 5000, 0, QStringLiteral(" ms"));
        addRow(form, QStringLiteral("空格停顿"), m_spacePause);
        m_charFade = makeSpin(holder, 0, 5000, 0, QStringLiteral(" ms"));
        addRow(form, QStringLiteral("逐字渐显"), m_charFade);
        m_strictTiming = new QCheckBox(QStringLiteral("严格计时（允许 10ms 帧）"), holder);
        form->addRow(m_strictTiming);

        // 逐字间隔：只列“例外”，正文字符上挂着数据（插入/删除文字时自己跟着走）
        auto* ruleBar = new QWidget(holder);
        auto* ruleBarLayout = new QHBoxLayout(ruleBar);
        ruleBarLayout->setContentsMargins(0, 0, 0, 0);
        ruleBarLayout->setSpacing(6);
        auto* addRule = new QPushButton(QStringLiteral("+ 添加"), ruleBar);
        auto* clearRules = new QPushButton(QStringLiteral("清空"), ruleBar);
        m_showMarkers = new QCheckBox(QStringLiteral("标出"), ruleBar);
        m_showMarkers->setChecked(true);
        m_showMarkers->setToolTip(QStringLiteral("在正文里用黄色高亮标出带间隔的字符"));
        ruleBarLayout->addWidget(addRule);
        ruleBarLayout->addWidget(clearRules);
        ruleBarLayout->addWidget(m_showMarkers, 1);
        form->addRow(ruleBar);

        m_ruleTable = new QTableWidget(0, 3, holder);
        m_ruleTable->setHorizontalHeaderLabels(
            {QStringLiteral("上下文"), QStringLiteral("间隔"), QString()});
        m_ruleTable->verticalHeader()->setVisible(false);
        m_ruleTable->setShowGrid(false);
        m_ruleTable->setSelectionMode(QAbstractItemView::NoSelection);
        m_ruleTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
        m_ruleTable->setFocusPolicy(Qt::NoFocus);
        m_ruleTable->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        // 三列占满表格宽度：上下文吃剩下的、间隔与“×”按内容固定
        m_ruleTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
        m_ruleTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
        m_ruleTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
        m_ruleTable->horizontalHeader()->setStretchLastSection(false);
        m_ruleTable->setColumnWidth(1, 124);  // “1000 ms” + 上下箭头，不能挤
        m_ruleTable->setColumnWidth(2, 26);
        // 表格横向跟着面板走，不再按三列之和锁死宽度（右边那条空白就是这么来的）
        m_ruleTable->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        m_ruleTable->setFixedHeight(96);
        form->addRow(m_ruleTable);

        connect(addRule, &QPushButton::clicked, this, [this] { addIntervalRule(); });
        connect(clearRules, &QPushButton::clicked, this, [this] {
            if (m_text->charIntervals().isEmpty())
                return;
            m_text->setCharIntervals({});
            refreshRuleTable();
            markDirty();
            scheduleCommit();
        });
        connect(m_showMarkers, &QCheckBox::toggled, this,
                [this](bool on) { m_text->setMarkersVisible(on); });

        addGroup(QStringLiteral("出字节奏"), holder);
    }

    // ---- 滚动时间轴
    {
        auto* holder = new QWidget(body);
        auto* form = new QFormLayout(holder);
        form->setContentsMargins(0, 0, 0, 0);
        form->setSpacing(6);

        m_timelineOn = new QCheckBox(QStringLiteral("按绝对时刻出帧（滚动补帧）"), holder);
        form->addRow(m_timelineOn);
        m_scrollFps = makeSpin(holder, 5, 60, 25, QStringLiteral(" fps"));
        addRow(form, QStringLiteral("补帧帧率"), m_scrollFps);
        m_hSpeed = makeSpin(holder, 0, 20000, 0, QStringLiteral(" px/s"));
        m_hSpeed->setSpecialValueText(QStringLiteral("瞬时跟随"));
        addRow(form, QStringLiteral("横向速度上限"), m_hSpeed);
        m_vSpeed = makeSpin(holder, 0, 20000, 0, QStringLiteral(" px/s"));
        m_vSpeed->setSpecialValueText(QStringLiteral("剩余时间摊完"));
        addRow(form, QStringLiteral("纵向滚动速度"), m_vSpeed);
        m_scrollEase = makeDSpin(holder, 0.0, 1.0, 0.0);
        addRow(form, QStringLiteral("缓动"), m_scrollEase);

        addGroup(QStringLiteral("滚动时间轴"), holder);
    }

    // ---- 弹出动画
    {
        auto* holder = new QWidget(body);
        auto* form = new QFormLayout(holder);
        form->setContentsMargins(0, 0, 0, 0);
        form->setSpacing(6);

        m_popOn = new QCheckBox(QStringLiteral("气泡弹出动画"), holder);
        form->addRow(m_popOn);
        m_popDuration = makeSpin(holder, 100, 5000, 1000, QStringLiteral(" ms"));
        addRow(form, QStringLiteral("总时长"), m_popDuration);
        m_popFrameMs = makeSpin(holder, 10, 500, 50, QStringLiteral(" ms"));
        addRow(form, QStringLiteral("每帧时长"), m_popFrameMs);
        m_popStart = makeDSpin(holder, 0.0, 0.9, 0.0);
        addRow(form, QStringLiteral("起始缩放"), m_popStart);
        m_popOvershootOn = new QCheckBox(QStringLiteral("允许回冲"), holder);
        m_popOvershootOn->setChecked(true);
        form->addRow(m_popOvershootOn);
        m_popOvershoot = makeDSpin(holder, 1.0, 1.5, 1.03);
        addRow(form, QStringLiteral("过冲倍数"), m_popOvershoot);
        m_popOvershootAt = makeDSpin(holder, 0.05, 0.95, 0.60);
        addRow(form, QStringLiteral("冲顶时刻"), m_popOvershootAt);
        m_popOrigin = new QComboBox(holder);
        // 顺序必须和 ktype::PopOrigin 的枚举值一一对应（老预设里存的是序号）
        m_popOrigin->addItems({QStringLiteral("气泡左下角"), QStringLiteral("气泡右下角"),
                               QStringLiteral("画布中心"), QStringLiteral("气泡左上角"),
                               QStringLiteral("气泡右上角")});
        addRow(form, QStringLiteral("缩放原点"), m_popOrigin);

        addGroup(QStringLiteral("弹出动画"), holder);
    }

    // ---- 输出
    {
        auto* holder = new QWidget(body);
        auto* form = new QFormLayout(holder);
        form->setContentsMargins(0, 0, 0, 0);
        form->setSpacing(6);

        m_loopCount = makeSpin(holder, 0, 100, 0, QStringLiteral(" 次"));
        m_loopCount->setSpecialValueText(QStringLiteral("无限循环"));
        addRow(form, QStringLiteral("循环"), m_loopCount);
        m_paletteColors = makeSpin(holder, 8, 252, 252, QStringLiteral(" 色"));
        addRow(form, QStringLiteral("调色板"), m_paletteColors);
        m_alphaThreshold = makeSpin(holder, 0, 255, 128);
        addRow(form, QStringLiteral("透明阈值"), m_alphaThreshold);
        m_diffFrames = new QCheckBox(QStringLiteral("差分帧（体积小）"), holder);
        m_diffFrames->setChecked(true);
        form->addRow(m_diffFrames);

        addGroup(QStringLiteral("输出"), holder);
    }

    column->addStretch(1);
    area->setWidget(body);

    // 统一挂上“改了先打标记”；什么时候真正生成由 markDirty/scheduleCommit 决定。
    // 勾选框是离散动作（点完就结束）→ 立刻提交；其余连续型控件等失焦。
    const auto widgets = std::initializer_list<QObject*>{
        m_text, m_family, m_weight, m_italic, m_fontSize, m_autoWrap,
        m_lineSpacing, m_minFontSize, m_fitHeight, m_fitWidth, m_contentX, m_contentY,
        m_contentW, m_contentH, m_autoLeftAlign, m_charInterval, m_leadingHold, m_tailHold, m_punctPause,
        m_spacePause, m_charFade, m_strictTiming, m_timelineOn, m_scrollFps, m_hSpeed, m_vSpeed,
        m_scrollEase, m_popOn, m_popDuration, m_popFrameMs, m_popStart, m_popOvershootOn,
        m_popOvershoot, m_popOvershootAt, m_popOrigin, m_loopCount, m_paletteColors,
        m_alphaThreshold, m_diffFrames};
    for (QObject* widget : widgets) {
        // 渲染区那四个百分比框和“缩放原点”改的都是“图片预设”的内容（原点跟着气泡尾巴走），
        // 其余都是“选项预设”的内容
        const bool imageScope = widget == m_contentX || widget == m_contentY
                                || widget == m_contentW || widget == m_contentH
                                || widget == m_popOrigin;
        if (auto* box = qobject_cast<QSpinBox*>(widget))
            connect(box, &QSpinBox::valueChanged, this, [this, imageScope](int) { markDirty(imageScope); });
        else if (auto* dbox = qobject_cast<QDoubleSpinBox*>(widget))
            connect(dbox, &QDoubleSpinBox::valueChanged, this, [this, imageScope](double) { markDirty(imageScope); });
        else if (auto* check = qobject_cast<QCheckBox*>(widget))
            connect(check, &QCheckBox::clicked, this, [this, imageScope](bool) {
                markDirty(imageScope);
                scheduleCommit();
            });
        else if (auto* edit = qobject_cast<QLineEdit*>(widget)) {
            connect(edit, &QLineEdit::textChanged, this, [this, imageScope](const QString&) { markDirty(imageScope); });
            connect(edit, &QLineEdit::editingFinished, this, [this] { scheduleCommit(); });
        } else if (auto* plain = qobject_cast<QPlainTextEdit*>(widget)) {
            connect(plain, &QPlainTextEdit::textChanged, this, [this, imageScope] {
                markDirty(imageScope);
                refreshRuleTable();  // 文字变了，例外列表里的字符和位置都要重排
            });
        } else if (auto* fontBox = qobject_cast<QFontComboBox*>(widget)) {
            connect(fontBox, &QFontComboBox::currentFontChanged, this, [this, imageScope](const QFont&) { markDirty(imageScope); });
            connect(fontBox, &QFontComboBox::activated, this, [this](int) { scheduleCommit(); });
        } else if (auto* combo = qobject_cast<QComboBox*>(widget)) {
            connect(combo, &QComboBox::currentIndexChanged, this, [this, imageScope](int) { markDirty(imageScope); });
            connect(combo, &QComboBox::activated, this, [this](int) { scheduleCommit(); });
        }
    }

    // “框出排版区”只是预览上的辅助线，不参与生成，所以不进上面那张表
    connect(m_showContent, &QCheckBox::clicked, this, [this](bool) { refreshContentOverlay(); });
    // 四个百分比框拖动时，框子跟着动；不重新生成 GIF（生成走失焦/回车）
    for (QDoubleSpinBox* box : {m_contentX, m_contentY, m_contentW, m_contentH})
        connect(box, &QDoubleSpinBox::valueChanged, this, [this](double) { refreshContentOverlay(); });

    // 下拉框的默认焦点策略同样是 Qt::WheelFocus，统一改成“Tab + 点击”才给焦点，
    // 否则滚轮扫过预设/字体/字重时会先把焦点吸过去，再顺手改选项
    const auto combos = area->findChildren<QComboBox*>();
    for (QComboBox* combo : combos)
        combo->setFocusPolicy(Qt::StrongFocus);

    return area;
}
