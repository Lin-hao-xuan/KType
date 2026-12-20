#pragma once

#include <QDragEnterEvent>
#include <QDropEvent>
#include <QImage>
#include <QKeyEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QMovie>
#include <QPainter>
#include <QPixmap>
#include <QRectF>
#include <QSize>
#include <QString>
#include <QTimer>
#include <QWidget>

#include <functional>

// 棋盘格背景 + 等比缩放的气泡，透明区域一眼能看出来。
// 第二种形态是“排版区编辑”：静态暗化底图上放一个可拖可缩的框。
// 本工程 AUTOMOC OFF、没有 Q_OBJECT，所以对外的交互一律用 std::function 回调，不用信号。
class PreviewView : public QWidget
{
public:
    enum class Mode { Play, Edit };
    // 命中区：内部平移 + 四边 + 四角
    enum class Handle { None, Move, L, R, T, B, LT, RT, LB, RB };

    explicit PreviewView(QWidget* parent = nullptr) : QWidget(parent)
    {
        setMinimumSize(420, 300);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
        setAcceptDrops(true);  // 拖一张 png 进来就等于“换底图”
    }

    void setMovie(QMovie* movie)
    {
        m_movie = movie;
        if (movie) {
            connect(movie, &QMovie::frameChanged, this, [this](int) {
                if (m_mode == Mode::Play)
                    update();
            });
        }
        update();
    }

    // 播放模式下的只读辅助框
    void setContentOverlay(bool enabled, const QRectF& box = QRectF())
    {
        m_overlayOn = enabled;
        m_overlayBox = box;
        if (m_mode == Mode::Play)
            update();
    }

    void setBaseImage(const QImage& image) { m_base = image; }
    // “看底图”：不播动画，直接把当前底图原图画在棋盘格上（确认图选对了没有）
    void setShowBase(bool on)
    {
        m_showBase = on;
        update();
    }
    bool showingBase() const { return m_showBase; }
    void setOnBoxDragged(std::function<void(const QRectF&)> callback) { m_onDragged = std::move(callback); }
    void setOnBoxCommitted(std::function<void(const QRectF&)> callback) { m_onCommitted = std::move(callback); }
    // 方向键微调：一次按键算一次独立的改动（撤销栈按“一次按键”一档，拖动才按“一次手势”一档）
    void setOnBoxNudged(std::function<void(const QRectF&)> callback) { m_onNudged = std::move(callback); }
    // 撤销/重做时从外面把框放回去（只在编辑态生效）
    void setEditBox(const QRectF& box)
    {
        if (m_mode != Mode::Edit)
            return;
        m_box = clampBox(box);
        update();
    }
    // 双击框内回到“自动范围”：得由外面提供，它才知道当前用的是哪张图
    void setAutoBoxProvider(std::function<QRectF()> provider) { m_autoBox = std::move(provider); }
    // 把一个图片文件拖进预览区：等价于面板上那个“…”按钮
    void setOnImageDropped(std::function<void(const QString&)> callback) { m_onImageDropped = std::move(callback); }

    bool editMode() const { return m_mode == Mode::Edit; }
    QRectF contentBox() const { return m_box; }

    // 顶部提示：一条，后到的顶掉前一条；到时自己消失
    void showToast(const QString& text, int durationMs = 1400)
    {
        m_toast = text;
        if (!m_toastTimer) {
            m_toastTimer = new QTimer(this);
            connect(m_toastTimer, &QTimer::timeout, this, [this] {
                m_toast.clear();
                update();
            });
        }
        m_toastTimer->start(durationMs);
        update();
    }
    void clearToast()
    {
        if (m_toastTimer)
            m_toastTimer->stop();
        if (m_toast.isEmpty())
            return;
        m_toast.clear();
        update();
    }
    QString toastText() const { return m_toast; }

    // 当前显示的那一帧：逐帧时是我们自己解的那帧，否则问 QMovie。
    // 看底图时也照样给 GIF 的帧——Ctrl+C 复制的是那份动图，不是当参考用的模板
    QImage currentFrameImage() const
    {
        if (!m_stepPixmap.isNull())
            return m_stepPixmap.toImage();
        return m_movie ? m_movie->currentImage() : QImage();
    }

    // 逐帧时直接画我们自己解码的那一帧：QMovie 在暂停态下不能 seek，靠不住
    void setStepFrame(int index, int total, const QPixmap& pixmap)
    {
        m_stepIndex = index;
        m_stepTotal = total;
        m_stepPixmap = pixmap;
        update();
    }

    void clearStepFrame()
    {
        if (m_stepIndex < 0 && m_stepPixmap.isNull())
            return;
        m_stepIndex = -1;
        m_stepTotal = 0;
        m_stepPixmap = QPixmap();
        update();
    }

    void setEditMode(bool on, const QRectF& box)
    {
        m_mode = on ? Mode::Edit : Mode::Play;
        m_box = box;
        m_hover = Handle::None;
        m_active = Handle::None;
        m_dragging = false;
        unsetCursor();
        if (on)
            setFocus(Qt::OtherFocusReason);
        update();
    }

    // 画布（气泡图）在控件里的位置：等比缩放、留 16px 边
    QRect canvasRect() const
    {
        const QSize source = canvasSourceSize();
        if (source.isEmpty())
            return QRect();
        QSize target = source;
        target.scale(size() - QSize(32, 32), Qt::KeepAspectRatio);
        if (target.isEmpty())
            return QRect();
        return QRect(QPoint((width() - target.width()) / 2, (height() - target.height()) / 2), target);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        if (m_mode == Mode::Edit)
            paintEdit(p);
        else
            paintPlay(p);
        paintToast(p);  // 提示画在最上层：编辑态里也照样看得见
    }

    // 播放 / 看底图那一套（编辑态走 paintEdit）
    void paintPlay(QPainter& p)
    {
        p.fillRect(rect(), QColor(32, 33, 36));

        // “看底图”：停在静态原图上，动画那套（帧、暂停角标）一概不画
        if (m_showBase) {
            if (m_base.isNull()) {
                p.setPen(QColor(150, 154, 160));
                p.drawText(rect(), Qt::AlignCenter, QStringLiteral("读不到底图：先选一张能读到的图"));
                return;
            }
            const QRect box = canvasRect();
            if (box.isEmpty())
                return;
            paintChecker(p, box);
            p.setRenderHint(QPainter::SmoothPixmapTransform, true);
            p.drawImage(box, m_base);
            p.setPen(QColor(96, 98, 102));
            p.drawRect(box.adjusted(0, 0, -1, -1));
            const QString hint = QStringLiteral("底图 %1 × %2").arg(m_base.width()).arg(m_base.height());
            const QFontMetrics metrics(font());
            const QSize textSize = metrics.boundingRect(hint).adjusted(-8, -4, 8, 4).size();
            const QRect badge(box.topLeft() + QPoint(10, 10), textSize);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0, 0, 0, 150));
            p.drawRoundedRect(badge, 4, 4);
            p.setPen(QColor(240, 240, 240));
            p.drawText(badge, Qt::AlignLeft | Qt::AlignVCenter, hint);
            return;
        }

        if (!m_movie)
            return;
        const QPixmap frame = m_stepPixmap.isNull() ? m_movie->currentPixmap() : m_stepPixmap;
        if (frame.isNull())
            return;
        m_frameSize = frame.size();

        const QRect box = canvasRect();
        paintChecker(p, box);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawPixmap(box, frame);
        p.setPen(QColor(96, 98, 102));
        p.drawRect(box.adjusted(0, 0, -1, -1));

        if (m_overlayOn) {
            const QRectF area = boxToView(m_overlayBox, box);
            p.setClipRect(box);
            p.fillRect(area, QColor(80, 160, 255, 40));
            QPen pen(QColor(90, 170, 255));
            pen.setStyle(Qt::DashLine);
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            p.drawRect(area.adjusted(0.5, 0.5, -0.5, -0.5));
            p.setClipRect(rect());
        }

        // 暂停时才提示：不看这一帧就可以随手空格继续，不用去找按钮
        if (m_movie && m_movie->state() == QMovie::Paused) {
            const int shown = m_stepIndex >= 0 ? m_stepIndex : m_movie->currentFrameNumber();
            const int total = m_stepPixmap.isNull() ? m_movie->frameCount() : m_stepTotal;
            const QString hint = QStringLiteral("⏸ 已暂停 · 空格继续 · ←→ 逐帧（第 %1 / %2 帧）")
                                     .arg(shown + 1)
                                     .arg(total);
            p.setClipping(false);
            const QFontMetrics metrics(font());
            const QSize textSize = metrics.boundingRect(hint).adjusted(-8, -4, 8, 4).size();
            const QRect badge(box.topLeft() + QPoint(10, 10), textSize);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0, 0, 0, 150));
            p.drawRoundedRect(badge, 4, 4);
            p.setPen(QColor(240, 240, 240));
            p.drawText(badge, Qt::AlignLeft | Qt::AlignVCenter, hint);
        }
    }

    // 顶部浮一条提示（复制成功之类）：明亮底、深色字，1 秒多自己消失，不打断操作
    void paintToast(QPainter& p)
    {
        if (m_toast.isEmpty())
            return;
        const QFontMetrics metrics(font());
        const QSize textSize = metrics.boundingRect(m_toast).adjusted(-20, -10, 20, 10).size();
        QRect box(QPoint((width() - textSize.width()) / 2, 12), textSize);
        if (box.width() > width() - 24) {  // 太长就压回控件宽度内
            box.setWidth(qMax(24, width() - 24));
            box.moveLeft(12);
        }
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(QPen(QColor(255, 255, 255, 210), 1));
        p.setBrush(QColor(0, 214, 143, 245));  // 亮薄荷绿：黑底棋盘格上最跳的一档
        p.drawRoundedRect(QRectF(box).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
        p.setPen(QColor(12, 34, 26));
        p.drawText(box, Qt::AlignCenter, m_toast);
    }

    // 键盘：编辑态用方向键微调（1px / Shift 10px / Ctrl 吸 1%）；播放态空格暂停、左右逐帧
    void keyPressEvent(QKeyEvent* event) override
    {
        if (m_mode == Mode::Edit && handleNudgeKey(event))
            return;
        QWidget::keyPressEvent(event);
    }

    void dragEnterEvent(QDragEnterEvent* event) override
    {
        if (imageFromMime(event->mimeData()).isEmpty())
            event->ignore();
        else
            event->acceptProposedAction();
    }

    void dragMoveEvent(QDragMoveEvent* event) override
    {
        if (imageFromMime(event->mimeData()).isEmpty())
            event->ignore();
        else
            event->acceptProposedAction();
    }

    // 拖放：直接在这里接 Drop，不绕 QWidget 内部那层门。
    // （合成的 QDropEvent 走 QWidget::event 时会被判成"非本窗口拖放"而丢掉，这里一并避开）
    bool event(QEvent* e) override
    {
        if (e->type() == QEvent::Drop) {
            auto* drop = static_cast<QDropEvent*>(e);
            if (handleDropMime(drop->mimeData())) {
                drop->acceptProposedAction();
                return true;
            }
            drop->ignore();
            return true;
        }
        return QWidget::event(e);
    }

    void dropEvent(QDropEvent* event) override
    {
        if (handleDropMime(event->mimeData()))
            event->acceptProposedAction();
        else
            event->ignore();
    }

    public:
    // 真正处理落下来的东西（拖动与自检都走这里）：挑出图、交给回调
    bool handleDropMime(const QMimeData* mime)
    {
        const QString path = imageFromMime(mime);
        if (path.isEmpty())
            return false;
        if (m_onImageDropped)
            m_onImageDropped(path);
        return true;
    }

protected:
    void mousePressEvent(QMouseEvent* event) override
    {
        if (m_mode != Mode::Edit || event->button() != Qt::LeftButton) {
            // 播放态点一下也把焦点拿过来，空格/左右键才有地方落
            if (m_mode == Mode::Play && event->button() == Qt::LeftButton)
                setFocus(Qt::MouseFocusReason);
            QWidget::mousePressEvent(event);
            return;
        }
        setFocus(Qt::MouseFocusReason);  // 按一下框就回来，方向键随时能微调
        const Handle handle = handleAt(event->pos());
        if (handle == Handle::None) {
            event->ignore();
            return;
        }
        m_active = handle;
        m_dragOrigin = event->pos();
        m_dragStart = m_box;
        m_dragging = false;
        setCursor(cursorFor(handle));
        update();
        event->accept();
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (m_mode != Mode::Edit) {
            QWidget::mouseMoveEvent(event);
            return;
        }
        if (m_active == Handle::None) {
            const Handle handle = handleAt(event->pos());
            if (handle != m_hover) {
                m_hover = handle;
                if (handle == Handle::None)
                    unsetCursor();
                else
                    setCursor(cursorFor(handle));
                update();
            }
            return;
        }

        const QRect canvas = canvasRect();
        if (canvas.isEmpty())
            return;
        const QPointF delta(qreal(event->pos().x() - m_dragOrigin.x()) / canvas.width(),
                            qreal(event->pos().y() - m_dragOrigin.y()) / canvas.height());
        const bool keepRatio = (event->modifiers() & Qt::ShiftModifier) != 0;
        const bool snap = (event->modifiers() & Qt::ControlModifier) != 0;

        m_box = applyDrag(delta, keepRatio);
        if (snap) {  // 吸附到 1% 网格，方便抄成整数
            m_box = clampBox(QRectF(std::round(m_box.x() * 100.0) / 100.0, std::round(m_box.y() * 100.0) / 100.0,
                                    std::round(m_box.width() * 100.0) / 100.0,
                                    std::round(m_box.height() * 100.0) / 100.0));
        }
        m_dragging = true;
        if (m_onDragged)
            m_onDragged(m_box);
        update();
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (m_mode != Mode::Edit || m_active == Handle::None) {
            QWidget::mouseReleaseEvent(event);
            return;
        }
        m_active = Handle::None;
        m_hover = handleAt(event->pos());
        if (m_hover == Handle::None)
            unsetCursor();
        else
            setCursor(cursorFor(m_hover));
        update();
        if (m_dragging && m_onCommitted)
            m_onCommitted(m_box);
        m_dragging = false;
    }

    void mouseDoubleClickEvent(QMouseEvent* event) override
    {
        if (m_mode != Mode::Edit || event->button() != Qt::LeftButton || handleAt(event->pos()) != Handle::Move) {
            QWidget::mouseDoubleClickEvent(event);
            return;
        }
        if (!m_autoBox)
            return;
        m_box = clampBox(m_autoBox());
        update();
        if (m_onDragged)
            m_onDragged(m_box);
        if (m_onCommitted)
            m_onCommitted(m_box);
    }

    void leaveEvent(QEvent* event) override
    {
        QWidget::leaveEvent(event);
        if (m_active == Handle::None && m_hover != Handle::None) {
            m_hover = Handle::None;
            unsetCursor();
            update();
        }
    }

private:
    // 拖进来的文件里挑第一张能当底图的；不是图片就返回空
    static QString imageFromMime(const QMimeData* mime)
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

    // 方向键：1px 起步，Shift 十像素，Ctrl 落到 1% 网格（跟鼠标拖的规则一致）
    bool handleNudgeKey(QKeyEvent* event)
    {
        int dx = 0;
        int dy = 0;
        switch (event->key()) {
        case Qt::Key_Left:
            dx = -1;
            break;
        case Qt::Key_Right:
            dx = 1;
            break;
        case Qt::Key_Up:
            dy = -1;
            break;
        case Qt::Key_Down:
            dy = 1;
            break;
        default:
            return false;
        }
        const QRect canvas = canvasRect();
        if (canvas.isEmpty() || canvas.width() <= 0 || canvas.height() <= 0)
            return false;
        const qreal pixels = (event->modifiers() & Qt::ShiftModifier) ? 10.0 : 1.0;
        m_box.translate(dx * pixels / canvas.width(), dy * pixels / canvas.height());
        m_box = clampBox(m_box);
        if (event->modifiers() & Qt::ControlModifier) {
            // 先夹、再四舍五入到整百分比、最后再夹一次：舍入可能把右边/下边推出画布
            m_box = clampBox(QRectF(std::round(m_box.x() * 100.0) / 100.0, std::round(m_box.y() * 100.0) / 100.0,
                                    std::round(m_box.width() * 100.0) / 100.0,
                                    std::round(m_box.height() * 100.0) / 100.0));
        }
        update();
        if (m_onDragged)  // 跟拖动同一条路：只改值、不生成、不压撤销档
            m_onDragged(m_box);
        if (m_onNudged)   // 再来一次“独立一步”的通知，供编辑态自己的撤销栈记账
            m_onNudged(m_box);
        event->accept();
        return true;
    }

    // 播放态的按键（空格、← →）由 MainWindow 统一接走：那里才有帧缓存，
    // 也不受 QMovie 暂停时不能跳帧的限制。这里不再重复实现。

    // 棋盘格：透明区域一眼能看出来（预览与“看底图”共用）
    static void paintChecker(QPainter& p, const QRect& box)
    {
        if (box.isEmpty())
            return;
        p.save();
        p.setClipRect(box);
        constexpr int cell = 14;
        for (int y = box.top(); y <= box.bottom(); y += cell) {
            for (int x = box.left(); x <= box.right(); x += cell) {
                const bool odd = (((x - box.left()) / cell) + ((y - box.top()) / cell)) % 2 != 0;
                p.fillRect(QRect(x, y, cell, cell), odd ? QColor(58, 60, 64) : QColor(74, 76, 80));
            }
        }
        p.restore();
    }

    QSize canvasSourceSize() const
    {
        if (m_showBase && !m_base.isNull())
            return m_base.size();
        if (m_mode == Mode::Edit && !m_base.isNull())
            return m_base.size();
        if (m_frameSize.isValid() && !m_frameSize.isEmpty())
            return m_frameSize;
        if (m_movie) {
            const QPixmap frame = m_movie->currentPixmap();
            if (!frame.isNull())
                return frame.size();
        }
        return m_base.size();
    }

    static QRectF boxToView(const QRectF& box, const QRect& canvas)
    {
        return QRectF(canvas.left() + box.x() * canvas.width(), canvas.top() + box.y() * canvas.height(),
                      box.width() * canvas.width(), box.height() * canvas.height());
    }

    // 框不许出画布、不许小于 1%（跟 UI 上四个百分比框的量程一致）
    static QRectF clampBox(QRectF box)
    {
        constexpr qreal kMin = 0.01;
        box.setWidth(qBound(kMin, box.width(), 1.0));
        box.setHeight(qBound(kMin, box.height(), 1.0));
        if (box.left() < 0.0)
            box.moveLeft(0.0);
        if (box.top() < 0.0)
            box.moveTop(0.0);
        if (box.right() > 1.0)
            box.moveRight(1.0);
        if (box.bottom() > 1.0)
            box.moveBottom(1.0);
        return box;
    }

    Handle handleAt(const QPoint& pos) const
    {
        const QRect canvas = canvasRect();
        if (canvas.isEmpty())
            return Handle::None;
        const QRectF area = boxToView(m_box, canvas);
        // 框很小时把手会互相压住：半径跟着收
        const qreal r = qBound(3.0, qMin(area.width(), area.height()) / 3.0, 7.0);
        const bool left = qAbs(pos.x() - area.left()) <= r;
        const bool right = qAbs(pos.x() - area.right()) <= r;
        const bool top = qAbs(pos.y() - area.top()) <= r;
        const bool bottom = qAbs(pos.y() - area.bottom()) <= r;
        const bool innerX = pos.x() > area.left() + r && pos.x() < area.right() - r;
        const bool innerY = pos.y() > area.top() + r && pos.y() < area.bottom() - r;

        if (left && top)
            return Handle::LT;
        if (left && bottom)
            return Handle::LB;
        if (right && top)
            return Handle::RT;
        if (right && bottom)
            return Handle::RB;
        if (left && innerY)
            return Handle::L;
        if (right && innerY)
            return Handle::R;
        if (top && innerX)
            return Handle::T;
        if (bottom && innerX)
            return Handle::B;
        if (area.contains(pos))
            return Handle::Move;
        return Handle::None;
    }

    static QCursor cursorFor(Handle handle)
    {
        switch (handle) {
        case Handle::Move:
            return QCursor(Qt::SizeAllCursor);
        case Handle::L:
        case Handle::R:
            return QCursor(Qt::SizeHorCursor);
        case Handle::T:
        case Handle::B:
            return QCursor(Qt::SizeVerCursor);
        case Handle::LT:
        case Handle::RB:
            return QCursor(Qt::SizeFDiagCursor);
        case Handle::RT:
        case Handle::LB:
            return QCursor(Qt::SizeBDiagCursor);
        default:
            break;
        }
        return QCursor(Qt::ArrowCursor);
    }

    // 拖动的几何计算：边只动一条边，角固定对角（Shift 时锁定原宽高比）
    QRectF applyDrag(const QPointF& delta, bool keepRatio) const
    {
        constexpr qreal kMin = 0.01;
        const QRectF start = m_dragStart;
        QRectF box = start;
        switch (m_active) {
        case Handle::Move:
            box.translate(delta);
            break;
        case Handle::L:
            box.setLeft(qBound(0.0, start.left() + delta.x(), start.right() - kMin));
            break;
        case Handle::R:
            box.setRight(qBound(start.left() + kMin, start.right() + delta.x(), 1.0));
            break;
        case Handle::T:
            box.setTop(qBound(0.0, start.top() + delta.y(), start.bottom() - kMin));
            break;
        case Handle::B:
            box.setBottom(qBound(start.top() + kMin, start.bottom() + delta.y(), 1.0));
            break;
        default: {
            const bool leftward = (m_active == Handle::LT || m_active == Handle::LB);
            const bool upward = (m_active == Handle::LT || m_active == Handle::RT);
            const qreal anchorX = leftward ? start.right() : start.left();
            const qreal anchorY = upward ? start.bottom() : start.top();
            const qreal pointerX = (leftward ? start.left() : start.right()) + delta.x();
            const qreal pointerY = (upward ? start.top() : start.bottom()) + delta.y();
            const qreal maxW = leftward ? anchorX : 1.0 - anchorX;
            const qreal maxH = upward ? anchorY : 1.0 - anchorY;
            const qreal aspect = start.height() > 0.0 ? start.width() / start.height() : 1.0;

            qreal w = qAbs(pointerX - anchorX);
            qreal h = qAbs(pointerY - anchorY);
            if (keepRatio && aspect > 0.0) {
                if (w / aspect <= h)
                    h = w / aspect;
                else
                    w = h * aspect;
            }
            w = qBound(kMin, w, qMax(kMin, maxW));
            h = qBound(kMin, h, qMax(kMin, maxH));
            if (keepRatio && aspect > 0.0) {  // 被画布夹过之后按比例再收一次
                if (w / aspect > h)
                    w = h * aspect;
                else
                    h = w / aspect;
                w = qMax(kMin, w);
                h = qMax(kMin, h);
            }
            box = QRectF(leftward ? anchorX - w : anchorX, upward ? anchorY - h : anchorY, w, h);
            break;
        }
        }
        return clampBox(box);
    }

    void paintEdit(QPainter& p)
    {
        p.fillRect(rect(), QColor(26, 27, 30));
        const QRect canvas = canvasRect();
        if (canvas.isEmpty()) {
            p.setPen(QColor(150, 154, 160));
            p.drawText(rect().adjusted(24, 0, -24, 0), Qt::AlignCenter,
                       QStringLiteral("还没有可显示的底图：先选一张能读到的图"));
            return;
        }

        if (!m_base.isNull()) {
            p.setRenderHint(QPainter::SmoothPixmapTransform, true);
            p.drawImage(canvas, m_base);
            p.fillRect(canvas, QColor(0, 0, 0, 150));  // 压暗：拖动时只看框
        } else {
            p.fillRect(canvas, QColor(54, 56, 60));
        }

        const QRectF area = boxToView(m_box, canvas);
        p.fillRect(area, QColor(90, 170, 255, 26));  // 这块钱更亮：文字就排这儿

        const bool hot = m_active != Handle::None || m_hover != Handle::None;
        QPen pen(hot ? QColor(150, 205, 255) : QColor(90, 170, 255));
        pen.setWidth(2);
        pen.setJoinStyle(Qt::MiterJoin);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawRect(area.adjusted(1, 1, -1, -1));

        // 八个把手
        const qreal s = 8.0;
        p.setBrush(QColor(245, 248, 252));
        p.setPen(QPen(QColor(60, 120, 200)));
        const QPointF handles[8] = {
            area.topLeft(), area.topRight(), area.bottomLeft(), area.bottomRight(),
            QPointF(area.center().x(), area.top()), QPointF(area.center().x(), area.bottom()),
            QPointF(area.left(), area.center().y()), QPointF(area.right(), area.center().y())};
        for (const QPointF& point : handles)
            p.drawRect(QRectF(point.x() - s / 2, point.y() - s / 2, s, s));

        // 数值标签：贴顶时翻到框内侧
        const QString text = QStringLiteral("x %1%  y %2%  %3% × %4%")
                                 .arg(m_box.x() * 100, 0, 'f', 2)
                                 .arg(m_box.y() * 100, 0, 'f', 2)
                                 .arg(m_box.width() * 100, 0, 'f', 2)
                                 .arg(m_box.height() * 100, 0, 'f', 2);
        const QFontMetrics fm(p.font());
        const int labelW = fm.horizontalAdvance(text) + 14;
        const int labelH = fm.height() + 6;
        QRectF label(area.left(), area.top() - labelH - 6, labelW, labelH);
        if (label.top() < canvas.top() + 2)
            label.moveTop(area.top() + 6);
        label.moveLeft(qBound(qreal(canvas.left() + 2), label.left(), qreal(canvas.right() - labelW - 2)));
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(18, 19, 22, 210));
        p.drawRoundedRect(label, 4, 4);
        p.setPen(QColor(222, 228, 236));
        p.drawText(label, Qt::AlignCenter, text);

        p.setPen(QColor(160, 165, 172));
        p.drawText(QRect(8, 6, width() - 16, 18), Qt::AlignLeft | Qt::AlignVCenter,
                   QStringLiteral("拖动框调整渲染区 · 方向键微调（Shift 10px / Ctrl 吸 1%）· Ctrl+Z / Ctrl+Y 撤销重做 · Shift 拖角保比例 · Enter 确定 · Esc 取消"));
    }

    QMovie* m_movie = nullptr;
    bool m_overlayOn = false;
    QRectF m_overlayBox = QRectF(0, 0, 1, 1);

    Mode m_mode = Mode::Play;
    bool m_showBase = false;       // “看底图”：静态原图模式
    QImage m_base;                 // 编辑模式 / 看底图 用的静态底图
    QSize m_frameSize;             // 播放模式下最近一帧的尺寸（画布矩形、拖动都用它）
    QRectF m_box = QRectF(0, 0, 1, 1);
    Handle m_hover = Handle::None;
    Handle m_active = Handle::None;
    QPoint m_dragOrigin;
    QRectF m_dragStart;
    bool m_dragging = false;
    std::function<void(const QRectF&)> m_onDragged;
    std::function<void(const QRectF&)> m_onCommitted;
    std::function<void(const QRectF&)> m_onNudged;
    std::function<QRectF()> m_autoBox;
    std::function<void(const QString&)> m_onImageDropped;
    int m_stepIndex = -1;    // 逐帧态：正在显示第几帧（-1 = 跟着 QMovie 走）
    int m_stepTotal = 0;
    QPixmap m_stepPixmap;    // 逐帧态画的那一帧
    QString m_toast;         // 顶部那条提示（空 = 不显示）
    QTimer* m_toastTimer = nullptr;
};
