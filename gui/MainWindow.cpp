#include "GuiCommon.h"
#include "MainWindow.h"

#include "ImageGallery.h"

#include "Config.h"
#include "ImagePresetIO.h"
#include "PresetIO.h"

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QSplitter>
#include <QTimer>

// 构造、会话恢复/保存、预览区、参数收集与回填、生成与另存。

MainWindow::MainWindow(bool persistSession)
{
    m_persistSession = persistSession;
    setWindowTitle(QStringLiteral("KType · KARDS 表情 GIF 生成器"));

    // 计时器先建：buildSidebar 里 rebuildPresetCombo 可能就要 flash 一句话
    m_commitTimer = new QTimer(this);
    m_commitTimer->setSingleShot(true);
    m_commitTimer->setInterval(0);
    connect(m_commitTimer, &QTimer::timeout, this, [this] { commitPending(false); });

    m_flashTimer = new QTimer(this);
    m_flashTimer->setSingleShot(true);
    m_flashTimer->setInterval(1600);
    connect(m_flashTimer, &QTimer::timeout, this, [this] {
        m_flashText.clear();
        updateDirtyLabel();
    });

    auto* central = new QWidget(this);
    auto* root = new QVBoxLayout(central);
    root->setContentsMargins(12, 10, 12, 8);
    root->setSpacing(8);

    // 顶部工具条横跨整窗，不参与侧栏滚动：常用三件事 + 脏标记永远在眼皮底下
    auto* topBar = new QWidget(central);
    auto* topRow = new QHBoxLayout(topBar);
    topRow->setContentsMargins(0, 0, 0, 0);
    topRow->setSpacing(8);

    m_autoRefresh = new QCheckBox(QStringLiteral("自动刷新"), topBar);
    m_autoRefresh->setChecked(true);
    connect(m_autoRefresh, &QCheckBox::clicked, this, [this](bool on) {
        if (on)
            scheduleCommit();
        else
            updateDirtyLabel();
    });
    topRow->addWidget(m_autoRefresh);

    m_generateButton = new QPushButton(QStringLiteral("重新生成"), topBar);
    m_generateButton->setToolTip(QStringLiteral("按当前面板重新生成一遍（Ctrl+R）"));
    connect(m_generateButton, &QPushButton::clicked, this, [this] { commitPending(true); });
    topRow->addWidget(m_generateButton);

    m_saveButton = new QPushButton(QStringLiteral("另存为 GIF…"), topBar);
    m_saveButton->setToolTip(QStringLiteral("把当前 GIF 存到磁盘（Ctrl+S）"));
    m_saveButton->setDefault(true);
    connect(m_saveButton, &QPushButton::clicked, this, [this] { saveAs(); });
    topRow->addWidget(m_saveButton);
    topRow->addStretch(1);

    m_dirtyLabel = new QLabel(topBar);
    m_dirtyLabel->setStyleSheet(QStringLiteral("color:#8a8d92;"));
    m_dirtyLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_dirtyLabel->setMinimumWidth(212);  // 别让“已是最新 · 撤销 0 / 重做 0”被裁掉

    // 左右两栏的折叠开关：窄屏（1280）三栏挤不下时用得上，状态会记进 gui-config.json
    m_toggleLeft = new QPushButton(QStringLiteral("◧ 图片预设"), topBar);
    m_toggleLeft->setCheckable(true);
    m_toggleLeft->setChecked(true);
    m_toggleLeft->setAutoDefault(false);
    m_toggleLeft->setToolTip(QStringLiteral("显示 / 隐藏左边的图片预设栏"));
    m_toggleLeft->setFocusPolicy(Qt::NoFocus);
    m_toggleRight = new QPushButton(QStringLiteral("选项 ◨"), topBar);
    m_toggleRight->setCheckable(true);
    m_toggleRight->setChecked(true);
    m_toggleRight->setAutoDefault(false);
    m_toggleRight->setToolTip(QStringLiteral("显示 / 隐藏右边的选项栏"));
    m_toggleRight->setFocusPolicy(Qt::NoFocus);
    // 这两个是“开关”，不是主操作：勾上/取消用灰色描边表示，别跟着系统强调色发蓝光
    const QString toggleStyle = QStringLiteral(
        "QPushButton { padding: 3px 9px; border: 1px solid rgba(255,255,255,0.18);"
        " border-radius: 4px; }"
        "QPushButton:!checked { color: #8a8d92; border-color: rgba(255,255,255,0.10); }"
        "QPushButton:checked { background: rgba(255,255,255,0.08); }");
    m_toggleLeft->setStyleSheet(toggleStyle);
    m_toggleRight->setStyleSheet(toggleStyle);
    topRow->addWidget(m_toggleLeft, 0);
    topRow->addWidget(m_toggleRight, 0);

    topRow->addWidget(m_dirtyLabel, 0);
    root->addWidget(topBar);

    // 三栏：图片预设（左，可拖） / 预览（中，吸收多余宽度） / 选项（右，可拖）
    m_splitter = new QSplitter(Qt::Horizontal, central);
    m_splitter->setChildrenCollapsible(false);
    m_splitter->setHandleWidth(6);
    m_splitter->addWidget(buildImagePanel());
    m_splitter->addWidget(buildStage());
    m_splitter->addWidget(buildSidebar());
    m_splitter->setStretchFactor(0, 0);
    m_splitter->setStretchFactor(1, 1);
    m_splitter->setStretchFactor(2, 0);
    m_splitter->setSizes({m_leftWidth, 660, m_rightWidth});
    root->addWidget(m_splitter, 1);

    connect(m_toggleLeft, &QPushButton::clicked, this, [this](bool on) {
        setColumnVisible(m_imagePanel, on);
        updateColumnButtons();
    });
    connect(m_toggleRight, &QPushButton::clicked, this, [this](bool on) {
        setColumnVisible(m_sidebar, on);
        updateColumnButtons();
    });

    // 底部只有一句话：生成统计 / 提示。按钮全部搬到上面去了
    m_status = new QLabel(QStringLiteral("准备中…"), central);
    m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_status->setStyleSheet(QStringLiteral("color:#c9cacd; padding-top:2px;"));
    root->addWidget(m_status);

    setCentralWidget(central);
    // 三栏至少要 300 + 420(预览下限) + 440，再加外边距；矮于 640 预览就没什么地方了
    setMinimumSize(1180, 700);
    resize(1440, 900);
    restoreLayout();  // 上次关窗时的栏宽与折叠状态（跑批模式跳过，截图尺寸才稳定）

    m_tempPath = QDir::temp().filePath(QStringLiteral("ktype_ui_preview.gif"));

    // 面板初值直接取库的默认值（ktype::Options{}），不再在控件里手抄一份——
    // 以前两处各写一遍，改 KType.h 的默认值界面根本不跟着变。
    // 库不再内嵌底图：先把 images/ 告诉它，后面所有“裸文件名”的读图与自动算范围才找得到图
    ktype::setPictureDirectory(imageDirectoryPath());
    applyOptions(ktype::Options());
    rebuildImageGallery();  // 扫 images/ 里的 *.json，画廊先摆好
    applyPreset(0);  // 预设目录里的“默认”预设再叠一次；目录空着就用上面的库默认值
    if (m_imagePath.isEmpty()) {
        // 开机默认对齐到“通用·下”（单图版的“通用”预设已经删了，找得到就仍然用）
        // 一个都没有就按内置通用图（images/generic.png，没有则 generic_down.png）自动算一块范围
        int generic = -1;
        for (int i = 0; i < m_imagePresets.size(); ++i) {
            if (m_imagePresets.at(i).name == QStringLiteral("通用·下")) {
                generic = i;
                break;
            }
        }
        for (int i = 0; generic < 0 && i < m_imagePresets.size(); ++i) {
            if (m_imagePresets.at(i).name == QStringLiteral("通用"))
                generic = i;
        }
        if (generic >= 0)
            applyImagePresetIndex(generic);
        else
            applyContentFromImage(QString());
    }
    m_family->setCurrentFont(ktype::defaultTextFont());
    restoreSession();  // 上次关窗时的样子（文本、底图、全套参数）盖过预设
    refreshColorButton();
    refreshContentOverlay();
    updateDirtyLabel();

    // 预览上拖框：只写四个百分比框 + 打脏标记，绝不在这里生成
    m_preview->setOnBoxDragged([this](const QRectF& box) {
        if (!m_editMode)
            return;
        pushContentBoxToUi(box);
        markDirty(true);
    });
    m_preview->setOnBoxCommitted([this](const QRectF& box) {
        if (!m_editMode)
            return;
        pushContentBoxToUi(box);
        markDirty(true);
        recordEditStep(box);  // 一次拖动手势到这里结束，记一档
    });
    // 方向键微调：一次按键就是一档（不生成、不进全局历史）
    m_preview->setOnBoxNudged([this](const QRectF& box) {
        if (!m_editMode)
            return;
        markDirty(true);
        recordEditStep(box);
    });
    // 双击框内 = 回到当前底图的自动范围（同样先解析成库能读到的路径）
    m_preview->setAutoBoxProvider([this] {
        const ktype::ContentBox automatic = ktype::autoContentBox(findImageFile(m_imagePath));
        return QRectF(automatic.x, automatic.y, automatic.w, automatic.h);
    });
    // 把 png 拖进预览区 = 点“…”选图：编辑态里不接（那时候底图是锁定的）
    m_preview->setOnImageDropped([this](const QString& path) { applyImagePath(path); });

    // 连续型控件的提交点：失焦 / 回车 / 点到别处 / 窗口失活
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget* old, QWidget*) {
        if (m_applying || !old)
            return;
        if (qobject_cast<QAbstractSpinBox*>(old) || qobject_cast<QPlainTextEdit*>(old)
            || qobject_cast<QLineEdit*>(old))
            scheduleCommit();
    });
    qApp->installEventFilter(this);

    // Ctrl+S 存盘、Ctrl+R 重生成、Ctrl+Z / Ctrl+Y / Ctrl+Shift+Z 撤销重做。
    // 快捷键挂窗口级：焦点在正文框、预览、下拉框里都照样生效（编辑渲染区时 saveAs 自己会挡回去）
    auto* saveShortcut = new QShortcut(QKeySequence::Save, this);
    saveShortcut->setContext(Qt::WindowShortcut);
    connect(saveShortcut, &QShortcut::activated, this, [this] { saveAs(); });
    auto* refreshShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+R")), this);
    connect(refreshShortcut, &QShortcut::activated, this, [this] { commitPending(true); });
    auto* undoShortcut = new QShortcut(QKeySequence::Undo, this);
    connect(undoShortcut, &QShortcut::activated, this, [this] { handleUndo(); });
    auto* redoShortcut = new QShortcut(QKeySequence::Redo, this);
    connect(redoShortcut, &QShortcut::activated, this, [this] { handleRedo(); });
    auto* redoShortcut2 = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+Z")), this);
    connect(redoShortcut2, &QShortcut::activated, this, [this] { handleRedo(); });

    // 开场生成一次：这一档是撤销栈的基线（光标 0），启动过程中那两次自动生成不占档
    m_dirty = true;
    commitPending(true);
    m_booting = false;
    pushHistory();
    updateDirtyLabel();
    if (!m_lostImageNote.isEmpty()) {  // 恢复会话时丢了底图的提示，等开场生成完再挂上去
        m_status->setText(m_status->text() + QStringLiteral(" · ") + m_lostImageNote);
        m_lostImageNote.clear();
    }
}

// 上次关窗时的样子：正文 + 底图/排版区 + 全套参数。
// 读不出来（第一次运行、文件被删、内容不合法）就保持现在的“默认 + 预设”。
void MainWindow::restoreSession()
{
    if (!m_persistSession)
        return;
    ktype::Options options;
    PresetText text;
    QString imageName;
    if (!readSessionFromConfig(configFilePath(), &options, &text, &imageName, nullptr))
        return;
    // 归一化之后还是找不到（图被删了、只拷了 exe）：退回通用图并说一声，
    // 否则面板会停在“每次生成都报读不到这张图”的死状态
    if (!options.image.isEmpty() && QImage(findImageFile(options.image)).isNull()) {
        m_lostImageNote = QStringLiteral("上次的底图找不到了，已退回通用图（%1）")
                              .arg(QFileInfo(options.image).fileName());
        options.image.clear();
    }
    UiState state;
    state.text = text.specified ? text.value : m_text->toPlainText();
    state.options = options;
    state.preset = m_preset ? m_preset->currentIndex() : 0;
    applyState(state);
    // 恢复出来的参数如果跟当前选中的那份预设对不上（通常都对不上），标签显示“自定义”
    const int styleIndex = m_preset ? m_preset->currentIndex() : -1;
    if (styleIndex >= 0 && !matchesPreset(styleIndex)) {
        m_presetCustom = true;
        refreshPresetLabels();
    }
    // 图片预设不用管：applyOptions 已经按“图 + 范围”对好了，对不上自然是 -1（自定义）
}

void MainWindow::saveSession()
{
    if (!m_persistSession)
        return;
    // 还在数值框里打字时先让它失焦，把文字解析成值，否则存下去的是上一次的数
    if (QWidget* focused = QApplication::focusWidget())
        focused->clearFocus();
    const UiState state = stateFromUi();
    // 会话里只记预设名：启动时按“图 + 渲染区”能不能对上它来判定是不是“自定义”
    const QString imageName =
        (!m_imagePresetCustom && m_gallery && m_gallery->currentPreset() >= 0)
            ? m_imagePresets.at(m_gallery->currentPreset()).name
            : QString();
    QString error;
    writeSessionToConfig(configFilePath(), state.options, state.text, imageName, &error);
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    if (m_editMode)
        endContentEdit(false);  // 关窗前按“取消”处理：先还原，再存会话
    saveLayout();   // 栏宽与折叠状态
    saveSession();  // 参数、正文、底图/渲染区
    QMainWindow::closeEvent(event);
}

// ---------------------------------------------------------------- 三栏布局
// 折叠 = 把整根栏藏起来（QSplitter 的 childrenCollapsible 关着，不用它自己的折叠）。
// 藏之前记住当前宽度，展开时按这个宽度还回去。
void MainWindow::setColumnVisible(QWidget* panel, bool show)
{
    if (!panel || !m_splitter)
        return;
    const bool visible = !panel->isHidden();
    if (visible == show)
        return;
    const int index = m_splitter->indexOf(panel);
    if (index < 0)
        return;

    if (!show) {
        const QList<int> sizes = m_splitter->sizes();
        const int width = index < sizes.size() ? sizes.at(index) : 0;
        if (panel == m_imagePanel)
            m_leftWidth = qMax(260, width);
        else if (panel == m_sidebar)
            m_rightWidth = qMax(400, width);
        panel->setVisible(false);
        return;
    }

    panel->setVisible(true);
    QList<int> sizes = m_splitter->sizes();
    if (index < sizes.size())
        sizes[index] = panel == m_imagePanel ? m_leftWidth : m_rightWidth;
    m_splitter->setSizes(sizes);
}

void MainWindow::updateColumnButtons()
{
    if (m_toggleLeft && m_imagePanel) {
        const QSignalBlocker blocker(m_toggleLeft);
        m_toggleLeft->setChecked(!m_imagePanel->isHidden());
    }
    if (m_toggleRight && m_sidebar) {
        const QSignalBlocker blocker(m_toggleRight);
        m_toggleRight->setChecked(!m_sidebar->isHidden());
    }
}

void MainWindow::restoreLayout()
{
    if (!m_splitter)
        return;
    int left = m_leftWidth;
    int right = m_rightWidth;
    bool showLeft = true;
    bool showRight = true;
    if (m_persistSession)
        readLayoutFromConfig(configFilePath(), &left, &right, &showLeft, &showRight);
    m_leftWidth = qBound(260, left, 900);
    m_rightWidth = qBound(400, right, 1000);

    m_splitter->setSizes({m_leftWidth, 640, m_rightWidth});
    if (!showLeft)
        setColumnVisible(m_imagePanel, false);
    if (!showRight)
        setColumnVisible(m_sidebar, false);
    updateColumnButtons();

    // 构造时窗口还没 show，splitter 的宽度还是 0：几何定下来之后再按存下来的宽度摆一次
    QTimer::singleShot(0, this, [this] {
        if (!m_splitter)
            return;
        const int total = m_splitter->width();
        if (total <= 0)
            return;
        const bool leftShown = m_imagePanel && !m_imagePanel->isHidden();
        const bool rightShown = m_sidebar && !m_sidebar->isHidden();
        const int left = leftShown ? m_leftWidth : 0;
        const int right = rightShown ? m_rightWidth : 0;
        const int middle = qMax(420, total - left - right);
        m_splitter->setSizes({left, middle, right});
    });
}

void MainWindow::saveLayout() const
{
    if (!m_persistSession || !m_splitter)
        return;
    const auto widthOf = [this](QWidget* panel, int fallback) {
        if (!panel || panel->isHidden())
            return fallback;
        const int index = m_splitter->indexOf(panel);
        const int width = m_splitter->sizes().value(index, 0);
        return width > 0 ? width : fallback;
    };
    writeLayoutToConfig(configFilePath(), widthOf(m_imagePanel, m_leftWidth),
                        widthOf(m_sidebar, m_rightWidth), m_imagePanel && !m_imagePanel->isHidden(),
                        m_sidebar && !m_sidebar->isHidden());
}

QWidget* MainWindow::buildStage()
{
    auto* stage = new QWidget(this);
    auto* column = new QVBoxLayout(stage);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(10);

    // 预览独占右侧：按钮与状态都不在这儿了（工具条在顶上，状态栏在底下）
    m_preview = new PreviewView(stage);
    column->addWidget(m_preview, 1);

    // 预览下面一排播放按钮：跟空格 / ← → 走同一条路径（编辑渲染区时一起锁）
    auto* playRow = new QHBoxLayout();
    playRow->setContentsMargins(0, 0, 0, 0);
    playRow->setSpacing(8);
    m_prevFrameButton = new QPushButton(QStringLiteral("◀ 上一帧"), stage);
    m_playPauseButton = new QPushButton(QStringLiteral("暂停"), stage);
    m_nextFrameButton = new QPushButton(QStringLiteral("下一帧 ▶"), stage);
    for (QPushButton* button : {m_prevFrameButton, m_playPauseButton, m_nextFrameButton}) {
        button->setFocusPolicy(Qt::StrongFocus);
        button->setMinimumWidth(96);
        button->setAutoDefault(false);
    }
    connect(m_prevFrameButton, &QPushButton::clicked, this, [this] { stepPreviewFrame(-1); });
    connect(m_nextFrameButton, &QPushButton::clicked, this, [this] { stepPreviewFrame(1); });
    connect(m_playPauseButton, &QPushButton::clicked, this, [this] { togglePreviewPause(); });

    // “看底图”：核对底图选对没有。勾上就不再播动画，直接看原图
    m_showBase = new QCheckBox(QStringLiteral("看底图"), stage);
    m_showBase->setToolTip(QStringLiteral("不播动画，直接看当前底图原图"));
    m_showBase->setFocusPolicy(Qt::NoFocus);
    connect(m_showBase, &QCheckBox::clicked, this, [this](bool on) { setShowBaseImage(on); });

    playRow->addStretch(1);
    playRow->addWidget(m_prevFrameButton);
    playRow->addWidget(m_playPauseButton);
    playRow->addWidget(m_nextFrameButton);
    playRow->addSpacing(12);
    playRow->addWidget(m_showBase);
    playRow->addStretch(1);
    column->addLayout(playRow);
    updatePlaybackUi();

    return stage;
}

ktype::Options MainWindow::collect() const
{
    ktype::Options options;
    options.image = m_imagePath;  // 空 = images/generic.png

    QFont font = m_family->currentFont();
    static const QFont::Weight weights[] = {QFont::Light, QFont::Normal, QFont::Medium,
                                            QFont::DemiBold, QFont::Bold};
    font.setWeight(weights[qBound(0, m_weight->currentIndex(), 4)]);
    font.setItalic(m_italic->isChecked());
    options.text.font = font;              // 只出字形，字号走 fontSize
    options.text.fontSize = m_fontSize->value();
    options.text.color = m_ink;
    options.text.autoWrap = m_autoWrap->isChecked();
    options.text.lineSpacing = m_lineSpacing->value();
    options.text.minFontPixelSize = m_minFontSize->value();
    options.text.autoFitHeightFactor = m_fitHeight->value();
    options.text.autoFitWidthFactor = m_fitWidth->value();

    // 排版区：四个框都是百分数，存进库时换算成 0~1
    options.layout.content.x = m_contentX->value() / 100.0;
    options.layout.content.y = m_contentY->value() / 100.0;
    options.layout.content.w = m_contentW->value() / 100.0;
    options.layout.content.h = m_contentH->value() / 100.0;
    options.layout.autoContent = false;  // GUI 里永远用显式矩形，自动值只在选图时填一次
    options.layout.autoLeftAlign = m_autoLeftAlign->isChecked();

    options.timing.charIntervalMs = m_charInterval->value();
    options.timing.leadingHoldMs = m_leadingHold->value();
    options.timing.tailHoldMs = m_tailHold->value();
    options.timing.punctuationPauseMs = m_punctPause->value();
    options.timing.spacePauseMs = m_spacePause->value();
    options.timing.charFadeMs = m_charFade->value();
    // 逐字间隔不是面板上的控件，而是挂在正文字符上的：从文档里按可见字符顺序导出
    options.timing.charIntervalsMs = m_text->charIntervals();

    options.timeline.enabled = m_timelineOn->isChecked();
    options.timeline.scrollFps = m_scrollFps->value();
    options.timeline.hSpeedPxPerSec = m_hSpeed->value();
    options.timeline.vSpeedPxPerSec = m_vSpeed->value();
    options.timeline.scrollEase = m_scrollEase->value();
    options.timeline.strictTiming = m_strictTiming->isChecked();

    options.pop.enabled = m_popOn->isChecked();
    options.pop.durationMs = m_popDuration->value();
    options.pop.frameMs = m_popFrameMs->value();
    options.pop.startScale = m_popStart->value();
    options.pop.allowOvershoot = m_popOvershootOn->isChecked();
    options.pop.overshoot = m_popOvershoot->value();
    options.pop.overshootAt = m_popOvershootAt->value();
    options.pop.origin = ktype::PopOrigin(m_popOrigin->currentIndex());

    options.output.loopCount = m_loopCount->value();
    options.output.paletteColors = m_paletteColors->value();
    options.output.alphaThreshold = m_alphaThreshold->value();
    options.output.diffFrames = m_diffFrames->isChecked();
    return options;
}

void MainWindow::applyOptions(const ktype::Options& options)
{
    // 回填时一律屏蔽信号，否则每个 setValue 都会打脏标记
    auto setSpin = [](QSpinBox* box, int value) {
        const QSignalBlocker blocker(box);
        box->setValue(value);
    };
    auto setDSpin = [](QDoubleSpinBox* box, double value) {
        const QSignalBlocker blocker(box);
        box->setValue(value);
    };
    auto setCheck = [](QCheckBox* box, bool value) {
        const QSignalBlocker blocker(box);
        box->setChecked(value);
    };
    auto setCombo = [](QComboBox* box, int index) {
        const QSignalBlocker blocker(box);
        box->setCurrentIndex(index);
    };

    // 底图：把下拉框对到“图 + 范围都对得上”的预设上；第二个条件是为了区分同图不同范围的预设。
    // 都对不上就是“自定义”：只保留用户手上的图，不再退而求其次挑“同一张图”的那份，
    // 否则拖过框也会顶着预设名，跟“改了就显示自定义”的口径打架
    m_imagePath = options.image;
    int matched = -1;
    for (int i = 0; i < m_imagePresets.size(); ++i) {
        const ImagePreset& preset = m_imagePresets.at(i);
        if (preset.image != m_imagePath)
            continue;
        // 预设规定了弹出原点（尾巴朝上/朝右的那几张）就一起比，改了原点也该显示“自定义”
        if (preset.popOrigin >= 0 && int(options.pop.origin) != preset.popOrigin)
            continue;
        const ktype::ContentBox& a = preset.content;
        const ktype::ContentBox& b = options.layout.content;
        if (qAbs(a.x - b.x) < 1e-4 && qAbs(a.y - b.y) < 1e-4 && qAbs(a.w - b.w) < 1e-4
            && qAbs(a.h - b.h) < 1e-4) {
            matched = i;
            break;
        }
    }
    m_imagePresetCustom = matched < 0;
    if (m_gallery)
        m_gallery->setCurrentPreset(matched);  // 画廊内部屏蔽了“选中即套用”，这里只摆位置
    refreshPresetLabels();
    updateImageInfo();

    QFont font = options.text.font;
    {
        const QSignalBlocker blocker(m_family);
        m_family->setCurrentFont(font);
    }
    const QFont::Weight weight = font.weight();
    int weightIndex = 3;  // DemiBold
    if (weight <= QFont::Light)
        weightIndex = 0;
    else if (weight <= QFont::Normal)
        weightIndex = 1;
    else if (weight <= QFont::Medium)
        weightIndex = 2;
    else if (weight <= QFont::DemiBold)
        weightIndex = 3;
    else
        weightIndex = 4;
    setCombo(m_weight, weightIndex);
    setCheck(m_italic, font.italic());
    m_ink = options.text.color;
    refreshColorButton();
    setSpin(m_fontSize, options.text.fontSize);
    setCheck(m_autoWrap, options.text.autoWrap);
    setDSpin(m_lineSpacing, options.text.lineSpacing);
    setSpin(m_minFontSize, options.text.minFontPixelSize);
    setDSpin(m_fitHeight, options.text.autoFitHeightFactor);
    setDSpin(m_fitWidth, options.text.autoFitWidthFactor);

    setDSpin(m_contentX, options.layout.content.x * 100.0);
    setDSpin(m_contentY, options.layout.content.y * 100.0);
    setDSpin(m_contentW, options.layout.content.w * 100.0);
    setDSpin(m_contentH, options.layout.content.h * 100.0);
    setCheck(m_autoLeftAlign, options.layout.autoLeftAlign);
    refreshContentOverlay();

    setSpin(m_charInterval, options.timing.charIntervalMs);
    setSpin(m_leadingHold, options.timing.leadingHoldMs);
    setSpin(m_tailHold, options.timing.tailHoldMs);
    setSpin(m_punctPause, options.timing.punctuationPauseMs);
    setSpin(m_spacePause, options.timing.spacePauseMs);
    setSpin(m_charFade, options.timing.charFadeMs);
    setCheck(m_strictTiming, options.timeline.strictTiming);

    setCheck(m_timelineOn, options.timeline.enabled);
    setSpin(m_scrollFps, options.timeline.scrollFps);
    setSpin(m_hSpeed, options.timeline.hSpeedPxPerSec);
    setSpin(m_vSpeed, options.timeline.vSpeedPxPerSec);
    setDSpin(m_scrollEase, options.timeline.scrollEase);

    setCheck(m_popOn, options.pop.enabled);
    setSpin(m_popDuration, options.pop.durationMs);
    setSpin(m_popFrameMs, options.pop.frameMs);
    setDSpin(m_popStart, options.pop.startScale);
    setCheck(m_popOvershootOn, options.pop.allowOvershoot);
    setDSpin(m_popOvershoot, options.pop.overshoot);
    setDSpin(m_popOvershootAt, options.pop.overshootAt);
    setCombo(m_popOrigin, int(options.pop.origin));

    setSpin(m_loopCount, options.output.loopCount);
    setSpin(m_paletteColors, options.output.paletteColors);
    setSpin(m_alphaThreshold, options.output.alphaThreshold);
    setCheck(m_diffFrames, options.output.diffFrames);
}

void MainWindow::regenerate(bool recordHistory)
{
    if (m_busy || m_editMode)
        return;
    // 底图目录固定是本程序的 images/；库里不再有内嵌图，这里必须显式给，否则裸文件名读不到
    ktype::setPictureDirectory(imageDirectoryPath());

    if (m_movie) {
        m_preview->setMovie(nullptr);  // 先摘掉指针，免得 QMovie 析构后预览还在画上一帧
        m_movie->stop();
        delete m_movie;
        m_movie = nullptr;
    }
    m_preview->clearStepFrame();  // 旧帧缓存跟着作废
    m_gifFrames.clear();
    m_gifFramesReady = false;
    updatePlaybackUi();  // 这会儿没动画，按钮先灰着

    m_busy = true;
    const ktype::Options options = collect();
    QString error;
    QElapsedTimer timer;
    timer.start();
    const bool ok = ktype::createEmojiGifChecked(m_text->toPlainText(), m_tempPath, options, &error);
    const qint64 elapsed = timer.elapsed();
    m_busy = false;

    if (!ok) {
        m_status->setText(QStringLiteral("生成失败：") + error);
        updatePlaybackUi();
        return;
    }

    QFile file(m_tempPath);
    if (!file.open(QIODevice::ReadOnly)) {
        m_status->setText(QStringLiteral("生成成功但读不回预览文件"));
        updatePlaybackUi();
        return;
    }
    m_lastGif = file.readAll();
    file.close();

    // 统计：画布尺寸、帧数、总时长
    int frames = 0;
    int totalCs = 0;
    QSize canvas;
    {
        QImageReader reader(m_tempPath);
        canvas = reader.size();
        while (!reader.read().isNull()) {
            ++frames;
            totalCs += reader.nextImageDelay() / 10;
        }
    }

    m_movie = new QMovie(m_tempPath, QByteArray(), this);
    m_preview->setMovie(m_movie);
    m_movie->start();
    refreshBaseImage();  // 看底图模式：新生成之后底图也换过来
    // 暂停/继续可能来自空格、按钮或自动生成，按钮文案统一由这一个信号刷新
    connect(m_movie, &QMovie::stateChanged, this, [this](QMovie::MovieState) { updatePlaybackUi(); });
    updatePlaybackUi();

    m_status->setText(QStringLiteral("%1 × %2 · %3 帧 · %4 秒 · %5 · 生成 %6 ms")
                          .arg(canvas.width())
                          .arg(canvas.height())
                          .arg(frames)
                          .arg(QString::number(totalCs / 100.0, 'f', 2))
                          .arg(QLocale().formattedDataSize(m_lastGif.size()))
                          .arg(elapsed));

    if (recordHistory)
        pushHistory();
}

void MainWindow::saveAs()
{
    if (m_editMode) {
        // 编辑渲染区时“另存为”是停用的：给句话，别让人以为 Ctrl+S 没反应
        flash(QStringLiteral("正在编辑渲染区：先按 Enter 或“确定”，再另存为 GIF"));
        return;
    }
    commitPending(true);  // 存之前先把挂起的改动落地，保证存下来的就是面板上看到的
    if (m_lastGif.isEmpty())
        regenerate(false);
    if (m_lastGif.isEmpty())
        return;

    QString suggested = m_text->toPlainText().simplified().left(12);
    for (QChar& c : suggested) {
        if (QStringLiteral("/\\:*?\"<>|").contains(c))
            c = QLatin1Char('_');
    }
    if (suggested.isEmpty())
        suggested = QStringLiteral("ktype");

    QDir().mkpath(QStringLiteral("output"));
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("保存 GIF"),
        QDir(QStringLiteral("output")).filePath(suggested + QStringLiteral(".gif")),
        QStringLiteral("GIF 动图 (*.gif)"));
    if (path.isEmpty())
        return;
    const QString normalized = path.endsWith(QStringLiteral(".gif"), Qt::CaseInsensitive)
                                   ? path
                                   : path + QStringLiteral(".gif");
    QFile out(normalized);
    if (!out.open(QIODevice::WriteOnly)) {
        m_status->setText(QStringLiteral("写入失败：") + normalized);
        return;
    }
    out.write(m_lastGif);
    out.close();
    m_status->setText(QStringLiteral("已保存 → ") + QDir::toNativeSeparators(normalized));
}
