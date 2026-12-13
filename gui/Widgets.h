#pragma once

// 参数面板里那些带护栏的小控件：数值框（滚轮守卫 + 动态步长）、展开前重扫的预设下拉框、
// 带逐字间隔记号的正文编辑器。都是纯头文件里的内联实现，没有 Q_OBJECT。

#include <QComboBox>
#include <QContextMenuEvent>
#include <QDoubleSpinBox>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QString>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextEdit>
#include <QVector>
#include <QWheelEvent>

#include <functional>

// 一格滚多少：按当前值的量级放大（值越大，一格越大），但夹在两条护栏之间（见 Widgets.cpp）
double niceFloor(double x);
double dynamicStep(double value, double baseStep, double minimum, double maximum);

// 数值框的滚轮守卫：没拿到焦点时不吃滚轮，把事件 ignore 掉让它继续往父级冒泡，
// 于是页面照常滚动、值一点不变。只在控件内部做，不依赖事件被投递到哪一层。
// 步长走 stepBy()：上下箭头、鼠标滚轮（Qt 自己把角度折算成步数）、PgUp/PgDn 都经过它，
// 所以一处重写三处同步，触控板的细滚也仍按 Qt 的累积逻辑走。
class WheelGuardedSpinBox : public QSpinBox
{
public:
    using QSpinBox::QSpinBox;

protected:
    void wheelEvent(QWheelEvent* event) override
    {
        if (!hasFocus()) {
            event->ignore();
            return;
        }
        QSpinBox::wheelEvent(event);
    }

    void stepBy(int steps) override
    {
        if (steps == 0)
            return;
        const double step = dynamicStep(value(), singleStep(), minimum(), maximum());
        const qint64 delta = qMax<qint64>(1, qint64(std::lround(step)));  // 整数字段至少一格 1
        const qint64 lowest = minimum();
        const qint64 highest = maximum();
        const qint64 target = qint64(value()) + qint64(steps) * delta;
        setValue(int(qBound(lowest, target, highest)));
    }
};

class WheelGuardedDoubleSpinBox : public QDoubleSpinBox
{
public:
    using QDoubleSpinBox::QDoubleSpinBox;

protected:
    void wheelEvent(QWheelEvent* event) override
    {
        if (!hasFocus()) {
            event->ignore();
            return;
        }
        QDoubleSpinBox::wheelEvent(event);
    }

    void stepBy(int steps) override
    {
        if (steps == 0)
            return;
        const double step = dynamicStep(value(), singleStep(), minimum(), maximum());
        const double scale = std::pow(10.0, decimals());
        const double next = std::round((value() + steps * step) * scale) / scale;  // 先落到显示精度
        setValue(qBound(minimum(), next, maximum()));
    }
};

// 预设下拉框：点开列表之前先重扫一遍目录。
// 运行期间外部新增/删掉的 json，展开那一刻就反映出来；重填只动列表与选中项，
// 不动面板参数、不进撤销栈（重填整段屏蔽信号，否则一展开就会套一遍预设）。
class RefreshComboBox : public QComboBox
{
public:
    using QComboBox::QComboBox;
    std::function<void()> beforePopup;
    std::function<void(const QPoint&)> onContextMenu;  // 右键：删除、在资源管理器中显示

    void showPopup() override
    {
        if (beforePopup)
            beforePopup();
        QComboBox::showPopup();
    }

protected:
    void contextMenuEvent(QContextMenuEvent* event) override
    {
        if (onContextMenu) {
            onContextMenu(event->globalPos());
            event->accept();
            return;
        }
        QComboBox::contextMenuEvent(event);
    }
};

QSpinBox* makeSpin(QWidget* parent, int lo, int hi, int value, const QString& suffix = QString());
QDoubleSpinBox* makeDSpin(QWidget* parent, double lo, double hi, double value, int decimals = 2);

// 滚轮减速的滚动区（只给左栏用）：一格（120）只滚 48px。默认一格是大半屏，
// 滚两下就不知道滚到哪了。触控板的 pixelDelta 仍交给基类，保持细腻；
// 高分辨率滚轮一次只报 15/30 时先攒够一格再动，免得半格被吃掉。
class GentleScrollArea : public QScrollArea
{
public:
    explicit GentleScrollArea(QWidget* parent = nullptr) : QScrollArea(parent) {}

protected:
    void wheelEvent(QWheelEvent* event) override
    {
        QScrollBar* bar = verticalScrollBar();
        const int delta = event->angleDelta().y();
        if (!bar || delta == 0 || bar->maximum() <= 0) {
            QScrollArea::wheelEvent(event);
            return;
        }
        m_accum += delta;
        const int notches = m_accum / 120;
        if (notches == 0) {
            event->accept();
            return;
        }
        m_accum -= notches * 120;
        bar->setValue(bar->value() - notches * 48);
        event->accept();
    }

private:
    int m_accum = 0;
};

// 逐字间隔的编辑载体：每个可见字符在 QTextCharFormat 上挂一个自定义属性，
// Qt 在插入/删除文字时会自己把格式搬过去，所以“只要没删掉这个字，它的间隔就还在”，
// 不需要另外维护位置映射。读写顺序与库一致：按 UTF-16 code unit 顺序、跳过 QChar::isSpace()
// （空格与换行不占序号），所以这里产出的数组可以直接喂给 ktype::Timing::charIntervalsMs。
class IntervalTextEdit : public QPlainTextEdit
{
public:
    static constexpr int kIntervalProperty = QTextFormat::UserProperty + 0x4B01;

    struct VisibleChar {
        int visibleIndex = 0;
        int position = 0;  // QTextDocument 里的 UTF-16 位置
        QChar ch;
        QString context;  // 前后各两个字，用来在选字器里区分同一个字
    };

    explicit IntervalTextEdit(QWidget* parent = nullptr) : QPlainTextEdit(parent)
    {
        // 文字一变（打字、粘贴、删字），哪些字带间隔也会变，记号跟着重画
        connect(this, &QPlainTextEdit::textChanged, this, [this] { refreshMarkers(); });
    }

    QVector<VisibleChar> visibleCharacters() const
    {
        QVector<VisibleChar> out;
        const QTextDocument* doc = document();
        for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
            const QString line = block.text();
            for (int i = 0; i < line.size(); ++i) {
                const QChar c = line.at(i);
                if (c.isSpace())
                    continue;
                VisibleChar entry;
                entry.visibleIndex = out.size();
                entry.position = block.position() + i;
                entry.ch = c;
                const int from = qMax(0, i - 2);
                const int to = qMin(line.size(), i + 3);
                entry.context = line.mid(from, to - from);
                out.push_back(entry);
            }
        }
        return out;
    }

    // 该位置的字符带的自定义间隔；没有属性 = -1（跟随“逐字间隔”）
    int intervalAtPosition(int position) const
    {
        if (position < 0 || position >= document()->characterCount())
            return -1;
        QTextCursor cursor(document());
        cursor.setPosition(position + 1);  // charFormat() 取的是光标前那个字符的格式
        const QTextCharFormat fmt = cursor.charFormat();
        if (!fmt.hasProperty(kIntervalProperty))
            return -1;
        return fmt.property(kIntervalProperty).toInt();
    }

    int intervalAtVisibleIndex(int visibleIndex) const
    {
        const QVector<VisibleChar> chars = visibleCharacters();
        if (visibleIndex < 0 || visibleIndex >= chars.size())
            return -1;
        return intervalAtPosition(chars.at(visibleIndex).position);
    }

    void setIntervalAtVisibleIndex(int visibleIndex, int ms)
    {
        const QVector<VisibleChar> chars = visibleCharacters();
        if (visibleIndex < 0 || visibleIndex >= chars.size())
            return;
        QTextCursor cursor(document());
        cursor.beginEditBlock();
        applyFormat(chars.at(visibleIndex).position, ms);
        cursor.endEditBlock();
        refreshMarkers();
    }

    // 按可见字符顺序导出；尾部连续的“跟随统一值”会被剪掉，保证指纹与 JSON 稳定
    QVector<int> charIntervals() const
    {
        QVector<int> out;
        for (const VisibleChar& c : visibleCharacters())
            out.push_back(intervalAtPosition(c.position));
        while (!out.isEmpty() && out.last() < 0)
            out.removeLast();
        return out;
    }

    void setCharIntervals(const QVector<int>& values)
    {
        const QVector<VisibleChar> chars = visibleCharacters();
        QTextCursor cursor(document());
        cursor.beginEditBlock();
        for (int i = 0; i < chars.size(); ++i)
            applyFormat(chars.at(i).position, i < values.size() ? values.at(i) : -1);
        cursor.endEditBlock();
        refreshMarkers();
    }

    // 记号是“视图装饰”，不写进文档：用 ExtraSelection 画黄底黑字，
    // 这样既不会因为勾/不勾提示框而改写正文格式，也不会被复制粘贴带走。
    void setMarkersVisible(bool on)
    {
        if (m_markers == on)
            return;
        m_markers = on;
        refreshMarkers();
    }

    bool markersVisible() const { return m_markers; }

    int visibleIndexOfPosition(int position) const
    {
        const QVector<VisibleChar> chars = visibleCharacters();
        for (const VisibleChar& c : chars) {
            if (c.position == position)
                return c.visibleIndex;
        }
        return -1;
    }

    void revealVisibleIndex(int visibleIndex)
    {
        const QVector<VisibleChar> chars = visibleCharacters();
        if (visibleIndex < 0 || visibleIndex >= chars.size())
            return;
        QTextCursor cursor(document());
        cursor.setPosition(chars.at(visibleIndex).position);
        cursor.setPosition(chars.at(visibleIndex).position + 1, QTextCursor::KeepAnchor);
        setTextCursor(cursor);
        ensureCursorVisible();
    }

private:
    // ms < 0：清掉属性（回到跟随统一值）；否则写属性。
    // 这里只碰自定义属性，不碰下划线/背景——记号由 refreshMarkers() 用 ExtraSelection 画，
    // 文档里保持干净，复制粘贴不会把记号带出去。
    void applyFormat(int position, int ms)
    {
        if (position < 0 || position >= document()->characterCount())
            return;
        QTextCursor cursor(document());
        cursor.setPosition(position);
        cursor.setPosition(position + 1, QTextCursor::KeepAnchor);
        QTextCharFormat fmt = cursor.charFormat();
        if (ms >= 0)
            fmt.setProperty(kIntervalProperty, ms);
        else
            fmt.clearProperty(kIntervalProperty);
        cursor.setCharFormat(fmt);
    }

    void refreshMarkers()
    {
        QList<QTextEdit::ExtraSelection> selections;
        if (m_markers) {
            QTextCharFormat fmt;
            fmt.setBackground(QColor(255, 221, 87));  // 黄底
            fmt.setForeground(QColor(40, 28, 0));     // 深色字，黄底上才看得清
            for (const VisibleChar& c : visibleCharacters()) {
                if (intervalAtPosition(c.position) < 0)
                    continue;
                QTextEdit::ExtraSelection selection;
                selection.format = fmt;
                QTextCursor cursor(document());
                cursor.setPosition(c.position);
                cursor.setPosition(c.position + 1, QTextCursor::KeepAnchor);
                selection.cursor = cursor;
                selections.append(selection);
            }
        }
        setExtraSelections(selections);
    }

    bool m_markers = true;
};

// “七[转]八起”：目标字用方括号框住，连它自己最多显示 5 个字，两头被切掉的地方用 … 表示
QString ruleContextLabel(const QVector<IntervalTextEdit::VisibleChar>& chars, int index);
