#pragma once

// 图片预设画廊：一列缩略图（底图 + 渲染区虚线框 + 名字），点一个就套用。
// 缩略图按“路径 + mtime + 目标尺寸”缓存，重扫只解码新增或变过的图；
// 搜索只 setHidden，不重建项、不重新解码。
// 本工程 AUTOMOC OFF，所以交互一律 std::function，不用信号槽之外的元对象机制。

#include "ImagePresetIO.h"

#include <QHash>
#include <QListWidget>
#include <QPixmap>
#include <QString>
#include <QVector>

#include <functional>

class QContextMenuEvent;
class QDragEnterEvent;
class QDragMoveEvent;
class QDropEvent;
class QKeyEvent;
class QWheelEvent;

class ImageGallery : public QListWidget
{
public:
    explicit ImageGallery(QWidget* parent = nullptr);

    // 重建列表。缩略图缓存留着，只有文件真的变了才重新解码
    void setPresets(const QVector<ImagePreset>& presets);
    const QVector<ImagePreset>& presets() const { return m_presets; }

    // -1 = 不选中任何一项（“自定义”不是列表项，只是这个状态）
    void setCurrentPreset(int index);
    int currentPreset() const;

    void setFilter(const QString& text);  // 空 = 全显示
    QString filter() const { return m_filter; }
    int hiddenCount() const { return m_hidden; }

    // 用户点了某一项 / 键盘换了一行（程序自己设置选中不会触发）
    std::function<void(int)> onActivated;
    // 右键：index 是鼠标底下那一项（右键会把它选成当前项，但不套用）
    std::function<void(int, const QPoint&)> onContextMenu;
    // 把 png 拖到列表上 = “新建…”那条路（换底图 + 标签转自定义）
    std::function<void(const QString&)> onImageDropped;

protected:
    void contextMenuEvent(QContextMenuEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    // 构造期视口还没尺寸，那时 scrollToItem 不生效；显示出来之后再补滚一次
    void showEvent(QShowEvent* event) override;
    // 滚轮一格只走一小段：默认一格就跳过小半屏，想停在哪张缩略图上很难停准
    void wheelEvent(QWheelEvent* event) override;
    // Ctrl+C：列表里没有“复制项文字”这回事（复制 GIF 是主窗口那一层的活），直接吞掉
    void keyPressEvent(QKeyEvent* event) override;

private:
    void fillItem(int row);              // 只填第 row 项的图标/文字/提示
    bool rowMatches(int row) const;
    void applyRowVisibility();
    QPixmap thumbnail(const ImagePreset& preset) const;  // 带缓存（m_cache 是 mutable）
    static QString imageFromMime(const QMimeData* mime);

    QVector<ImagePreset> m_presets;
    mutable QHash<QString, QPixmap> m_cache;
    QString m_filter;
    int m_hidden = 0;
    bool m_syncing = false;  // 程序改选中时别把 onActivated 又喊一遍
    int m_wheelAccum = 0;    // 细滚（15/30）攒够一格再滚
};