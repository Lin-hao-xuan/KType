#include "GuiCommon.h"
#include "MainWindow.h"

#include <QKeyEvent>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QTextEdit>

// eventFilter：数值框没焦点时不吃滚轮、编辑渲染区时的方向键/回车/Esc、空格与 ← → 的控制、
// 没有选中文字时 Ctrl+C 复制当前 GIF。

// 焦点控件里有没有“选中的文字”。沿父链找第一个能装文字的控件按类型问它：
// 数值框内部是 QLineEdit（点进去会全选，所以那会儿也算文字），可编辑下拉同理。
static bool hasSelectedInputText(const QWidget* focus, const QWidget* mainWindow)
{
    for (const QWidget* w = focus; w; w = w->parentWidget()) {
        if (w->window() != mainWindow)
            return false;  // 弹窗、对话框里的输入不归主窗口管
        if (const auto* line = qobject_cast<const QLineEdit*>(w))
            return line->hasSelectedText();
        if (const auto* plain = qobject_cast<const QPlainTextEdit*>(w))
            return plain->textCursor().hasSelection();
        if (const auto* rich = qobject_cast<const QTextEdit*>(w))
            return rich->textCursor().hasSelection();
        if (const auto* combo = qobject_cast<const QComboBox*>(w)) {
            const QLineEdit* edit = combo->lineEdit();
            return edit && edit->hasSelectedText();
        }
    }
    return false;
}

// ---------------------------------------------------------------- 滚轮守卫
bool MainWindow::eventFilter(QObject* watched, QEvent* event)
{
    // 空格 / ← → 只归预览：按钮、勾选框、单选框、表格拿到焦点时不再被这些键“操作”。
    // 例外是真正在输入文字的地方（正文框、数值框内部的行编辑），那里它们就是普通按键；
    // 编辑渲染区时 ← → 仍然是微调框，交回预览自己处理。
    if (event->type() == QEvent::KeyPress) {
        auto* keyPress = static_cast<QKeyEvent*>(event);
        const int key = keyPress->key();
        // Ctrl+C：没有选中文字就复制当前 GIF（画廊、预览、按钮、正文框里只放着光标，都算“没选中”）。
        // 有选中文字才让控件自己去复制。判据只看“选没选中”，不看焦点在哪个区域。
        if (key == Qt::Key_C && keyPress->modifiers() == Qt::ControlModifier) {
            QWidget* focus = QApplication::focusWidget();
            if (focus && focus->window() == this && !hasSelectedInputText(focus, this)) {
                copyGifToClipboard();
                return true;
            }
        }
        const bool space = key == Qt::Key_Space && keyPress->modifiers() == Qt::NoModifier;
        const bool arrow = (key == Qt::Key_Left || key == Qt::Key_Right) && keyPress->modifiers() == Qt::NoModifier;
        if (space || arrow) {
            auto* target = qobject_cast<QWidget*>(watched);
            bool typing = false;
            for (QWidget* w = target; w; w = w->parentWidget()) {
                if (qobject_cast<QLineEdit*>(w) || qobject_cast<QPlainTextEdit*>(w)
                    || qobject_cast<QAbstractSpinBox*>(w)) {
                    typing = true;
                    break;
                }
                if (qobject_cast<QComboBox*>(w))
                    break;  // 不可编辑的下拉框：按键归预览；可编辑的那个先撞到内部行编辑，走上面分支
            }
            const bool otherWindow = target && target->window() != this;  // 下拉列表、菜单、对话框：让它们自己处理
            if (!typing && !otherWindow) {
                if (space) {
                    togglePreviewPause();
                    return true;
                }
                if (!m_editMode) {  // 编辑态里 ← → 是微调，别抢
                    if (stepPreviewFrame(key == Qt::Key_Right ? 1 : -1))
                        return true;
                }
            }
        }
    }
    // 编辑排版区：Enter / Esc 是全局的确认与取消，别的按键照常走
    if (m_editMode && event->type() == QEvent::KeyPress) {
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Escape) {
            endContentEdit(false);
            return true;
        }
        if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
            endContentEdit(true);
            return true;
        }
    }
    if (event->type() == QEvent::Wheel) {
        auto* widget = qobject_cast<QWidget*>(watched);
        if (widget && m_sidebar && m_sidebar->isAncestorOf(widget)) {
            // 数值框的文本区是一个内部 QLineEdit、箭头也是子控件，事件目标往往不是 spinbox 本身，
            // 所以要沿父链往上找：命中哪个控件就按哪个控件的规矩办。
            QWidget* combo = nullptr;
            QWidget* spin = nullptr;
            for (QWidget* parent = widget; parent && parent != m_sidebar; parent = parent->parentWidget()) {
                if (!combo && qobject_cast<QComboBox*>(parent))
                    combo = parent;
                if (!spin && qobject_cast<QAbstractSpinBox*>(parent))
                    spin = parent;
            }
            // 下拉：滚轮一律不改选项（跳一格就是整组参数变，太容易误触）
            // 数值：只有焦点在这个数值控件里（含它的内部输入框）时才允许滚轮改值
            QWidget* focus = QApplication::focusWidget();
            const bool spinFocused = spin && (spin->hasFocus() || (focus && spin->isAncestorOf(focus)));
            const bool blockedSpin = spin && !spinFocused;
            if (combo || blockedSpin) {
                QApplication::sendEvent(m_sidebar->viewport(), event);  // 改不了值，但页面要能滚
                return true;
            }
        }
    } else if (event->type() == QEvent::MouseButtonPress) {
        // 点到空白处 / 分组框标题 / 预览区时焦点可能不动，这里兜住“改了但没生成”
        QWidget* focus = QApplication::focusWidget();
        if (m_dirty && focus) {
            auto* target = qobject_cast<QWidget*>(watched);
            const bool insideEditor = target && (target == focus || focus->isAncestorOf(target));
            if (!insideEditor)
                scheduleCommit();
        }
    } else if (event->type() == QEvent::WindowDeactivate && watched == this) {
        scheduleCommit();  // 切走窗口（Alt+Tab）也把改动落地
    }
    return QMainWindow::eventFilter(watched, event);
}
