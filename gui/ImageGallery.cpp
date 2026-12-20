#include "ImageGallery.h"

#include <QContextMenuEvent>
#include <QDir>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QIcon>
#include <QImage>
#include <QKeyEvent>
#include <QMimeData>
#include <QPainter>
#include <QPen>
#include <QScrollBar>
#include <QShowEvent>
#include <QTimer>
#include <QUrl>
#include <QWheelEvent>

namespace {
constexpr int kThumbWidth = 210;
constexpr int kThumbHeight = 113;
constexpr int kCellHintWidth = 232;
constexpr int kCellHintHeight = 168;
constexpr int kGridWidth = 238;
constexpr int kGridHeight = 176;
// 滚轮一格（120）走多远：一整项 176px，一小段刚好能停在自己想看的那张图上
constexpr int kWheelPixelsPerNotch = 48;

QString imageFromUrls(const QMimeData* mime)
{
    if (!mime || !mime->hasUrls())
        return QString();
    for (const QUrl& url : mime->urls()) {
        if (!url.isLocalFile())
            continue;
        const QString path = url.toLocalFile();
        const QString suffix = QFileInfo(path).suffix().toLower();
        if (suffix == QLatin1String("png") || suffix == QLatin1String("jpg")
            || suffix == QLatin1String("jpeg") || suffix == QLatin1String("bmp")
            || suffix == QLatin1String("webp"))
            return path;
    }
    return QString();
}
}  // namespace

ImageGallery::ImageGallery(QWidget* parent) : QListWidget(parent)
{
    setViewMode(QListView::IconMode);
    setFlow(QListView::TopToBottom);
    setWrapping(false);          // 一列到底，不折行
    setResizeMode(QListView::Adjust);
    setMovement(QListView::Static);
    setIconSize(QSize(kThumbWidth, kThumbHeight));
    setGridSize(QSize(kGridWidth, kGridHeight));
    setSpacing(2);
    setUniformItemSizes(true);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    // 不要焦点：有焦点时样式会额外画一圈灰框套在项里（跟蓝色选中框叠成两个框），
    // 而且 ←/→ 是预览逐帧用的，焦点落到列表上会被列表抢走
    setFocusPolicy(Qt::NoFocus);
    setMouseTracking(true);
    setAcceptDrops(true);
    viewport()->setAcceptDrops(true);
    setDragDropMode(QAbstractItemView::DropOnly);
    // 选中 = 蓝框；未选中时留一圈透明占位，免得选中时整行跳一下
    setStyleSheet(QStringLiteral("QListWidget { background: transparent; border: none; }"
                                 "QListWidget::item { border: 2px solid transparent;"
                                 " border-radius: 4px; padding: 2px; color: #c9cacd; }"
                                 "QListWidget::item:selected { border: 2px solid #3d8ef0;"
                                 " background: rgba(61, 142, 240, 0.14); color: #ffffff; }"));

    connect(this, &QListWidget::currentRowChanged, this, [this](int row) {
        if (m_syncing || row < 0)
            return;
        if (onActivated)
            onActivated(row);
    });
}

void ImageGallery::setPresets(const QVector<ImagePreset>& presets)
{
    const int keep = currentPreset();
    m_syncing = true;
    clear();  // 只清项，缩略图缓存留着
    m_presets = presets;
    for (int i = 0; i < m_presets.size(); ++i) {
        auto* item = new QListWidgetItem;
        item->setSizeHint(QSize(kCellHintWidth, kCellHintHeight));
        item->setTextAlignment(Qt::AlignHCenter | Qt::AlignTop);
        addItem(item);
        fillItem(i);
    }
    m_syncing = false;
    applyRowVisibility();
    setCurrentPreset(keep >= 0 && keep < m_presets.size() ? keep : -1);
}

void ImageGallery::fillItem(int row)
{
    if (row < 0 || row >= m_presets.size() || row >= count())
        return;
    const ImagePreset& preset = m_presets.at(row);
    QListWidgetItem* entry = item(row);
    entry->setIcon(QIcon(thumbnail(preset)));
    entry->setText(preset.label.isEmpty() ? preset.name : preset.label);

    const QString path = findImageFile(preset.image);
    const QImage image(path);
    QString tip = QDir::toNativeSeparators(path);
    if (image.isNull()) {
        tip += QStringLiteral("\n（读不到这张图）");
    } else {
        tip += QStringLiteral("\n%1 × %2  ·  渲染区 x %3% y %4%  %5% × %6%")
                   .arg(image.width())
                   .arg(image.height())
                   .arg(preset.content.x * 100.0, 0, 'f', 2)
                   .arg(preset.content.y * 100.0, 0, 'f', 2)
                   .arg(preset.content.w * 100.0, 0, 'f', 2)
                   .arg(preset.content.h * 100.0, 0, 'f', 2);
    }
    entry->setToolTip(tip);
}

QPixmap ImageGallery::thumbnail(const ImagePreset& preset) const
{
    const QString path = findImageFile(preset.image);
    const QFileInfo info(path);
    const QString stamp = info.exists() ? QString::number(info.lastModified().toSecsSinceEpoch())
                                        : QStringLiteral("-");
    const QString key = QStringLiteral("%1|%2|%3x%4").arg(path, stamp).arg(kThumbWidth).arg(kThumbHeight);
    const auto hit = m_cache.constFind(key);
    if (hit != m_cache.constEnd())
        return hit.value();

    QPixmap canvas(kThumbWidth, kThumbHeight);
    canvas.fill(Qt::transparent);
    QPainter p(&canvas);
    constexpr int cell = 10;
    for (int y = 0; y < kThumbHeight; y += cell) {
        for (int x = 0; x < kThumbWidth; x += cell) {
            const bool odd = ((x / cell) + (y / cell)) % 2 != 0;
            p.fillRect(QRect(x, y, cell, cell), odd ? QColor(58, 60, 64) : QColor(74, 76, 80));
        }
    }

    const QImage image(path);
    if (image.isNull()) {
        p.setPen(QColor(226, 128, 120));
        p.drawText(canvas.rect(), Qt::AlignCenter, QStringLiteral("读不到图"));
    } else {
        QSize scaled = image.size();
        scaled.scale(QSize(kThumbWidth, kThumbHeight), Qt::KeepAspectRatio);
        const QRect target(QPoint((kThumbWidth - scaled.width()) / 2, (kThumbHeight - scaled.height()) / 2),
                           scaled);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawImage(target, image);

        // 渲染区虚线框：坐标相对整张图，这里按图在缩略图里的实际位置换算
        const ktype::ContentBox& box = preset.content;
        const QRectF area(target.left() + box.x * target.width(), target.top() + box.y * target.height(),
                          box.w * target.width(), box.h * target.height());
        p.fillRect(area, QColor(255, 96, 86, 30));
        QPen pen(QColor(255, 132, 122));
        pen.setStyle(Qt::DashLine);
        pen.setWidth(1);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawRect(area.adjusted(0.5, 0.5, -0.5, -0.5));
    }
    p.end();

    if (m_cache.size() > 160)  // 正常只有十几张，超出说明反复换图，清一次就够
        m_cache.clear();
    m_cache.insert(key, canvas);
    return canvas;
}

void ImageGallery::setCurrentPreset(int index)
{
    m_syncing = true;
    if (index < 0 || index >= count()) {
        setCurrentRow(-1);
    } else {
        setCurrentRow(index);
        if (!isRowHidden(index))
            scrollToItem(item(index), QAbstractItemView::PositionAtCenter);
    }
    m_syncing = false;
}

int ImageGallery::currentPreset() const
{
    const int row = currentRow();
    return row >= 0 && row < m_presets.size() ? row : -1;
}

void ImageGallery::setFilter(const QString& text)
{
    const QString next = text.trimmed();
    if (next == m_filter)
        return;
    m_filter = next;
    applyRowVisibility();
}

bool ImageGallery::rowMatches(int row) const
{
    if (m_filter.isEmpty())
        return true;
    if (row < 0 || row >= m_presets.size())
        return false;
    const ImagePreset& preset = m_presets.at(row);
    const QString needle = m_filter;
    return preset.name.contains(needle, Qt::CaseInsensitive)
           || preset.label.contains(needle, Qt::CaseInsensitive)
           || QFileInfo(preset.image).fileName().contains(needle, Qt::CaseInsensitive);
}

void ImageGallery::applyRowVisibility()
{
    int hidden = 0;
    for (int i = 0; i < count(); ++i) {
        const bool show = rowMatches(i);
        setRowHidden(i, !show);
        if (!show)
            ++hidden;
    }
    m_hidden = hidden;
}

void ImageGallery::contextMenuEvent(QContextMenuEvent* event)
{
    const QModelIndex index = indexAt(event->pos());
    const int row = index.isValid() ? index.row() : -1;
    if (row >= 0)
        setCurrentPreset(row);  // 右键只改选中，不套用
    if (onContextMenu) {
        onContextMenu(row, event->globalPos());
        event->accept();
        return;
    }
    QListWidget::contextMenuEvent(event);
}

void ImageGallery::dragEnterEvent(QDragEnterEvent* event)
{
    if (imageFromMime(event->mimeData()).isEmpty())
        event->ignore();
    else
        event->acceptProposedAction();
}

void ImageGallery::dragMoveEvent(QDragMoveEvent* event)
{
    if (imageFromMime(event->mimeData()).isEmpty())
        event->ignore();
    else
        event->acceptProposedAction();
}

void ImageGallery::dropEvent(QDropEvent* event)
{
    const QString path = imageFromMime(event->mimeData());
    if (path.isEmpty() || !onImageDropped) {
        event->ignore();
        return;
    }
    onImageDropped(path);
    event->acceptProposedAction();
}

QString ImageGallery::imageFromMime(const QMimeData* mime)
{
    return imageFromUrls(mime);
}

void ImageGallery::wheelEvent(QWheelEvent* event)
{
    QScrollBar* bar = verticalScrollBar();
    // 触控板的 pixelDelta 已经足够细，交给基类；这里只管一格一格的滚轮
    const int delta = event->angleDelta().y();
    if (!bar || delta == 0 || bar->maximum() <= 0) {
        QListWidget::wheelEvent(event);
        return;
    }
    // 高分辨率滚轮/触控板一次可能只报 15、30：先攒够一格再动，免得半格被吃掉
    m_wheelAccum += delta;
    const int notches = m_wheelAccum / 120;
    if (notches == 0) {
        event->accept();
        return;
    }
    m_wheelAccum -= notches * 120;
    bar->setValue(bar->value() - notches * kWheelPixelsPerNotch);
    event->accept();
}

// Ctrl+C 在画廊里没有意义：Qt 会把当前项的名字当文字放进剪贴板，看着像“复制了预设”。
// 这里直接吞掉、不往下传（主窗口那边按焦点判断，焦点在左栏本来就轮不到它）。
void ImageGallery::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_C && event->modifiers() == Qt::ControlModifier) {
        event->accept();
        return;
    }
    QListWidget::keyPressEvent(event);
}

void ImageGallery::showEvent(QShowEvent* event)
{
    QListWidget::showEvent(event);
    // 构造期与 show 之前视口高度都是 0，scrollToItem 没法把选中项滚进视野；
    // 等第一次布局跑完（下一轮事件循环）再补一次
    QTimer::singleShot(0, this, [this] {
        const int row = currentRow();
        if (row >= 0 && !isRowHidden(row))
            scrollToItem(item(row), QAbstractItemView::PositionAtCenter);
    });
}