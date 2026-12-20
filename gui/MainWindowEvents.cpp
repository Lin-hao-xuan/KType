#include "GuiCommon.h"
#include "MainWindow.h"

#include <QKeyEvent>
#include <QScrollBar>

// eventFilter：数值框没焦点时不吃滚轮、编辑渲染区时的方向键/回车/Esc、空格与 ← → 的控制、
// 焦点不在左右两栏时 Ctrl+C 复制当前 GIF。

// ---------------------------------------------------------------- 滚轮守卫
bool MainWindow::eventFilter(QObject* watched, QEvent* event)
{
    // 空格 / ← → 只归预览：按钮、勾选框、单选框、表格拿到焦点时不再被这些键“操作”。
    // 例外是真正在输入文字的地方（正文框、数值框内部的行编辑），那里它们就是普通按键；
    // 编辑渲染区时 ← → 仍然是微调框，交回预览自己处理。
    if (event->type() == QEvent::KeyPress) {
        auto* keyPress = static_cast<QKeyEvent*>(event);
        const int key = keyPress->key();
        // Ctrl+C：焦点不在左右两栏时，复制当前 GIF（两栏里是正文框 / 搜索框 / 数值框，复制文字归它们）。
        // 只按“焦点在哪儿”判断——没被接受的按键会沿父链层层上冒，逐层重新判断会把结论翻过来。
        if (key == Qt::Key_C && keyPress->modifiers() == Qt::ControlModifier) {
            QWidget* focus = QApplication::focusWidget();
            if (focus && focus->window() == this) {
                const bool inImagePanel = m_imagePanel
                    && (focus == m_imagePanel || m_imagePanel->isAncestorOf(focus));
                const bool inSidebar = m_sidebar && (focus == m_sidebar || m_sidebar->isAncestorOf(focus));
                if (!inImagePanel && !inSidebar) {
                    copyGifToClipboard();
                    return true;
                }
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
