#pragma once

// 主窗口：三栏 —— 左=图片预设画廊、中=预览、右=选项面板。成员按主题分在 MainWindow*.cpp 里实现：
//   MainWindow.cpp            构造、三栏骨架、会话恢复/保存、buildStage、collect/applyOptions、生成与另存
//   MainWindowImagePanel.cpp  buildImagePanel（左栏：搜索 + 画廊 + 新建/导入/导出 + 渲染区）
//   MainWindowSidebar.cpp     buildSidebar（右栏：预设 / 文本排版 / 节奏 / 时间轴 / 弹出 / 输出）
//   MainWindowCommit.cpp      脏标记与 0ms 合并提交
//   MainWindowHistory.cpp     全局撤销/重做栈
//   MainWindowPresets.cpp     两个预设（风格下拉 + 图片画廊）、导入导出、右键菜单、换底图
//   MainWindowContentEdit.cpp 渲染区的可视化编辑与它自己的局部撤销栈
//   MainWindowPreview.cpp     播放/暂停/逐帧/看底图
//   MainWindowRules.cpp       逐字间隔例外表与选色
//   MainWindowEvents.cpp      eventFilter（滚轮守卫、编辑态键盘）

#include "KType.h"
#include "ImagePresetIO.h"
#include "PresetIO.h"
#include "PreviewView.h"
#include "Widgets.h"

#include <QByteArray>
#include <QColor>
#include <QImage>
#include <QMainWindow>
#include <QMovie>
#include <QRectF>
#include <QString>
#include <QVector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFontComboBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QScrollArea;
class QSpinBox;
class QSplitter;
class QTableWidget;
class QTimer;
class ImageGallery;

class MainWindow : public QMainWindow
{
public:
    explicit MainWindow(bool persistSession = true);
    void applyPreset(int index);   // 也给 --preset 自检用
    void applyImagePresetIndex(int index);  // --image 与内部共用
    int imagePresetCount() const { return m_imagePresets.size(); }
    QString imagePresetName(int index) const
    {
        return index >= 0 && index < m_imagePresets.size() ? m_imagePresets.at(index).name : QString();
    }
    void commitPending(bool force);  // 落地挂起的改动（--shot 截图前也要调）
    void nudgeForCustomShot();     // --custom：改一个百分比 + 一个节奏值，专门给截图用
    int selfTestUi();              // --uitest：无头验证提交/撤销/滚轮守卫
    // 画廊当前选中的图片预设名；没选中（或已被手改成自定义）返回“自定义”
    QString currentImagePresetName() const;
    QString presetDirectory() const { return m_presetDir.isEmpty() ? QStringLiteral("presets") : m_presetDir; }
    // 真正去读写的路径：相对路径先按当前工作目录，没有再按 exe 目录
    QString presetDirectoryPath() const { return resolvePresetDirPath(presetDirectory()); }
    // 图片预设目录固定在同一层，不走 UI 配置
    QString imageDirectoryPath() const
    {
        return resolvePresetDirPath(QString::fromLatin1(kImageDirectory));
    }

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    QWidget* buildImagePanel();   // 左栏
    QWidget* buildSidebar();      // 右栏
    QWidget* buildStage();        // 中栏
    ktype::Options collect() const;
    void applyOptions(const ktype::Options& options);
    // imageScope = 改的是渲染区（图片预设相关）；否则算改动文字样式（选项预设相关）
    void markDirty(bool imageScope = false);
    void touchDirty();   // 只打脏标记，不动“自定义”标签（套用预设、撤销回填用）
    void refreshPresetLabels();
    bool matchesPreset(int index) const;
    void scheduleCommit();
    void updateDirtyLabel();
    void flash(const QString& text);
    void regenerate(bool recordHistory);
    void pushHistory();
    UiState stateFromUi() const;
    void applyState(const UiState& state);
    void undo();
    void redo();
    void handleUndo();
    void handleRedo();
    void exportPreset();
    void importPreset();
    void applyOptionsFromPreset(const ktype::Options& options, const PresetText& text = PresetText(),
                                const QStringList& warnings = QStringList());
    void restoreSession();
    void saveSession();
    void rebuildPresetCombo(const QString& selectName = QString());
    void rebuildImageGallery(const QString& selectName = QString());
    void applyImagePreset(int index);
    void pickImageFile();
    void applyImagePath(const QString& path);  // 换底图的唯一入口（按钮选择、拖进来都走它）
    void updateImageStateLabel();              // 画廊上方那行“当前：xxx / 自定义”
    void refreshBaseImage();                   // 看底图时把原图换成当前这张
    void setShowBaseImage(bool on);
    // 三栏折叠：藏起来之前记住宽度，展开时还原
    void setColumnVisible(QWidget* panel, bool show);
    void updateColumnButtons();
    void restoreLayout();
    void saveLayout() const;
    // 右键菜单：删除 / 在资源管理器中显示
    void showPresetMenu(const QPoint& globalPos);
    void showImagePresetMenu(const QPoint& globalPos);
    bool revealInExplorer(const QString& path);
    void deletePresetAt(int index);       // 风格预设
    void deleteImagePresetAt(int index);  // 图片预设（只删 json，图留着）
    void exportImagePreset();
    void importImagePreset();
    // 真正干活的那半：复制进图片预设目录 + 套用。失败返回 false 并写 error（自检直接调它）
    bool importImagePresetFromFile(const QString& path, QString* error);
    void applyContentFromImage(const QString& image);  // 换图时按自动值重算排版区
    void refreshContentOverlay();
    void updateImageInfo();
    void saveAs();
    void copyGifToClipboard();  // Ctrl+C：当前帧位图 + GIF 文件一起放剪贴板
    void pickColor();
    void refreshColorButton();
    void refreshRuleTable();   // 把文档里带自定义间隔的字符列出来
    void addIntervalRule();    // 选字器：选一个字 → 给毫秒
    bool eventFilter(QObject* watched, QEvent* event) override;

    // 排版区可视化编辑：预览换成暗化底图，拖框改四个百分比
    void beginContentEdit();
    void endContentEdit(bool accept);
    void pushContentBoxToUi(const QRectF& box);
    void togglePreviewPause();  // 空格：暂停/继续（全局唯一入口）
    // 编辑渲染区期间的独立撤销栈：一次拖动 / 一次按键各一档，Enter 确认后才压一档全局历史
    void recordEditStep(const QRectF& box);  // box = 变完之后的值，栈里存的是变之前那一步
    void applyEditBox(const QRectF& box);
    void undoEditStep();
    void redoEditStep();
    static bool sameBox(const QRectF& a, const QRectF& b);
    bool stepPreviewFrame(int delta);  // ← →：逐帧（会先暂停），没有动画时返回 false 不接管
    void updatePlaybackUi();          // 播放按钮的可用状态与“暂停/继续”文案
    bool ensureGifFrames();           // 当前 GIF 的帧缓存（逐帧用）

    // 底图 / 文本
    ImageGallery* m_gallery = nullptr;   // 左栏的图片预设画廊（原下拉框）
    QLineEdit* m_imageSearch = nullptr;  // 画廊上方的搜索框
    QLabel* m_imageState = nullptr;      // “当前：德国·下 / 当前：自定义”
    QPushButton* m_galleryRefresh = nullptr;
    QWidget* m_imagePanel = nullptr;     // 整根左栏（折叠时藏它）
    QString m_imagePath;            // 当前底图：空 = images/generic.png；绝对路径或裸文件名
    IntervalTextEdit* m_text = nullptr;
    QFontComboBox* m_family = nullptr;
    QComboBox* m_weight = nullptr;
    QCheckBox* m_italic = nullptr;
    QPushButton* m_colorButton = nullptr;
    QColor m_ink = QColor(28, 24, 19);
    QSpinBox* m_fontSize = nullptr;
    QCheckBox* m_autoWrap = nullptr;
    QDoubleSpinBox* m_lineSpacing = nullptr;
    QSpinBox* m_minFontSize = nullptr;
    QDoubleSpinBox* m_fitHeight = nullptr;
    QDoubleSpinBox* m_fitWidth = nullptr;

    // 排版
    QDoubleSpinBox* m_contentX = nullptr;
    QDoubleSpinBox* m_contentY = nullptr;
    QDoubleSpinBox* m_contentW = nullptr;
    QDoubleSpinBox* m_contentH = nullptr;
    QCheckBox* m_autoLeftAlign = nullptr;
    QCheckBox* m_showContent = nullptr;  // 预览里叠一个排版区框

    // 节奏
    QSpinBox* m_charInterval = nullptr;
    QSpinBox* m_leadingHold = nullptr;
    QSpinBox* m_tailHold = nullptr;
    QSpinBox* m_punctPause = nullptr;
    QSpinBox* m_spacePause = nullptr;
    QSpinBox* m_charFade = nullptr;
    QCheckBox* m_strictTiming = nullptr;
    QTableWidget* m_ruleTable = nullptr;   // 逐字间隔的例外列表（字符 / 毫秒 / 删除）
    QCheckBox* m_showMarkers = nullptr;    // 在正文里标出带间隔的字符

    // 时间轴
    QCheckBox* m_timelineOn = nullptr;
    QSpinBox* m_scrollFps = nullptr;
    QSpinBox* m_hSpeed = nullptr;
    QSpinBox* m_vSpeed = nullptr;
    QDoubleSpinBox* m_scrollEase = nullptr;

    // 弹出
    QCheckBox* m_popOn = nullptr;
    QSpinBox* m_popDuration = nullptr;
    QSpinBox* m_popFrameMs = nullptr;
    QDoubleSpinBox* m_popStart = nullptr;
    QCheckBox* m_popOvershootOn = nullptr;
    QDoubleSpinBox* m_popOvershoot = nullptr;
    QDoubleSpinBox* m_popOvershootAt = nullptr;
    QComboBox* m_popOrigin = nullptr;

    // 输出
    QSpinBox* m_loopCount = nullptr;
    QSpinBox* m_paletteColors = nullptr;
    QSpinBox* m_alphaThreshold = nullptr;
    QCheckBox* m_diffFrames = nullptr;

    RefreshComboBox* m_preset = nullptr;
    QCheckBox* m_autoRefresh = nullptr;
    QPushButton* m_generateButton = nullptr;
    QPushButton* m_saveButton = nullptr;
    QPushButton* m_editButton = nullptr;        // “调整排版区” ⇄ “确定”
    QPushButton* m_cancelEditButton = nullptr;  // 只在编辑时可见
    PreviewView* m_preview = nullptr;
    // 预览下面那排播放按钮（与空格 / ← → 同一套动作）
    QPushButton* m_prevFrameButton = nullptr;
    QPushButton* m_playPauseButton = nullptr;
    QPushButton* m_nextFrameButton = nullptr;
    QCheckBox* m_showBase = nullptr;  // “看底图”：不播动画，直接看原图
    QLabel* m_status = nullptr;
    QLabel* m_dirtyLabel = nullptr;
    QScrollArea* m_sidebar = nullptr;  // 右栏（选项面板）
    QSplitter* m_splitter = nullptr;   // 三栏：图片预设 / 预览 / 选项
    QPushButton* m_toggleLeft = nullptr;
    QPushButton* m_toggleRight = nullptr;
    int m_leftWidth = 300;   // 折叠前的宽度，展开时还原
    int m_rightWidth = 440;

    QMovie* m_movie = nullptr;
    QString m_tempPath;
    QByteArray m_lastGif;
    QVector<QImage> m_gifFrames;   // 逐帧用的帧缓存（懒解码，生成一次作废一次）
    bool m_gifFramesReady = false;
    int m_stepIndex = -1;          // 逐帧态正停在第几帧（-1 = 没在逐帧）
    bool m_busy = false;

    // 编辑渲染区期间的局部撤销/重做栈（只装渲染框，跟全局历史互不干扰，退出即清空）
    QVector<QRectF> m_editUndoBoxes;
    QVector<QRectF> m_editRedoBoxes;
    QRectF m_editLastBox;  // 上一次记账时的框，拖动途中不改它（一次手势只算一档）

    // 提交机制：编辑只打脏标记，失焦 / 点选 / 窗口失活才真正生成
    bool m_dirty = false;
    bool m_applying = false;       // 撤销回填期间，别把回填当成用户编辑
    QTimer* m_commitTimer = nullptr;  // 0ms 合并：一次点击引起的多处变化只生成一遍
    QTimer* m_flashTimer = nullptr;
    QString m_flashText;
    QString m_lostImageNote;  // 恢复会话时底图丢了：开场生成完再挂到状态栏上
    QString m_presetDir = QStringLiteral("presets");  // 启动时从 gui-config.json 里读回来；自检时改到临时目录
    QVector<PresetEntry> m_presets;                   // 下拉框里当前的预设，顺序与下拉框一致
    // “自定义”只是显示状态：下拉项里永远只有真实文件，自定义 = 不选中任何一项 + 占位文字
    bool m_presetCustom = false;       // 选项预设：参数已被手改，跟选中的那份对不上了
    bool m_imagePresetCustom = false;  // 图片预设：底图或渲染区被手改过
    QVector<ImagePreset> m_imagePresets;
    bool m_persistSession = true;  // 关窗存会话、启动恢复；--uitest/--shot/--preset 这类跑批时关掉
    bool m_selfTest = false;       // 自检期间不弹模态框，免得卡住自动化

    // 排版区编辑：进入时记下原值，退出时决定提交还是还原
    bool m_editMode = false;
    ktype::ContentBox m_editOriginal;
    bool m_editDirtyBefore = false;
    bool m_editCustomBefore = false;
    QString m_editStatusBefore;
    // 编辑渲染区时要锁住的控件：分组整组禁用，图片预设区里逐个禁用（它里面还有确定/取消）
    QVector<QGroupBox*> m_lockGroups;
    QVector<QWidget*> m_lockWidgets;

    // 撤销栈（快照式，上限 100 档）
    // 构造期间为 true：那时套预设 + 套图片预设会各生成一次，但都不是用户的操作，
    // 一律不压档；构造末尾单独压一档“基线”，于是开机就是 撤销 0 / 重做 0
    bool m_booting = true;
    QVector<UiState> m_history;
    int m_cursor = -1;
    static constexpr int kMaxHistory = 100;
};
