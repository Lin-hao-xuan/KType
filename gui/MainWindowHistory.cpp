#include "GuiCommon.h"
#include "MainWindow.h"

// 全局撤销/重做：快照式（UiState），上限 100 档，指纹去重。

// ---------------------------------------------------------------- 撤销栈
UiState MainWindow::stateFromUi() const
{
    UiState state;
    state.text = m_text->toPlainText();
    state.options = collect();
    state.preset = m_preset->currentIndex();
    return state;
}

void MainWindow::pushHistory()
{
    if (m_booting)
        return;  // 启动阶段的几次自动生成不算“可以撤销的步骤”
    UiState now = stateFromUi();
    if (m_cursor >= 0 && stateKey(m_history.at(m_cursor)) == stateKey(now)) {
        updateDirtyLabel();  // 跟栈顶一样，别白占一档
        return;
    }
    m_history.resize(m_cursor + 1);  // 在旧档位上改了东西 → 截断后面的重做分支
    m_history.push_back(now);
    if (m_history.size() > kMaxHistory)
        m_history.removeFirst();
    m_cursor = m_history.size() - 1;
    updateDirtyLabel();
}

void MainWindow::applyState(const UiState& state)
{
    m_applying = true;
    {
        const QSignalBlocker blocker(m_text);
        m_text->setPlainText(state.text);  // 整体换文本会清掉所有字符格式，下面必须重套
        m_text->setCharIntervals(state.options.timing.charIntervalsMs);
    }
    applyOptions(state.options);
    refreshRuleTable();
    {
        const QSignalBlocker blocker(m_preset);
        m_preset->setCurrentIndex(state.preset);  // -1 = 自定义
    }
    m_presetCustom = state.preset < 0;
    refreshPresetLabels();  // 图片预设的“自定义”由 applyOptions 按“图 + 范围”算过了
    m_applying = false;
    m_dirty = false;
}

void MainWindow::undo()
{
    if (m_editMode)
        return;  // 编辑中的拖动还没有进栈，撤销只能是“取消”
    if (m_cursor <= 0) {
        flash(QStringLiteral("没有可撤销的步骤"));
        return;
    }
    --m_cursor;
    applyState(m_history.at(m_cursor));
    regenerate(false);
    flash(QStringLiteral("已撤销 · 撤销 %1 / 重做 %2")
              .arg(m_cursor)
              .arg(m_history.size() - 1 - m_cursor));
}

void MainWindow::redo()
{
    if (m_editMode)
        return;
    if (m_cursor + 1 >= m_history.size()) {
        flash(QStringLiteral("没有可重做的步骤"));
        return;
    }
    ++m_cursor;
    applyState(m_history.at(m_cursor));
    regenerate(false);
    flash(QStringLiteral("已重做 · 撤销 %1 / 重做 %2")
              .arg(m_cursor)
              .arg(m_history.size() - 1 - m_cursor));
}

void MainWindow::handleUndo()
{
    // 编辑渲染区时 Ctrl+Z 只撤框：走上一次调整的局部栈，不碰全局历史
    if (m_editMode) {
        undoEditStep();
        return;
    }
    QWidget* focus = QApplication::focusWidget();
    // 文字框里 Ctrl+Z 走文本自己的撤销（逐字）
    if (m_text && focus && (focus == m_text || m_text->isAncestorOf(focus))) {
        m_text->undo();
        return;
    }
    // spinbox / 单行输入内部：只撤当前那串输入
    if (auto* edit = qobject_cast<QLineEdit*>(focus)) {
        if (edit->isUndoAvailable()) {
            edit->undo();
            return;
        }
    }
    if (auto* spin = qobject_cast<QAbstractSpinBox*>(focus)) {
        if (auto* edit = spin->findChild<QLineEdit*>()) {
            if (edit->isUndoAvailable()) {
                edit->undo();
                return;
            }
        }
    }
    undo();
}

void MainWindow::handleRedo()
{
    if (m_editMode) {  // 编辑渲染区：重做的是框，不是全局状态
        redoEditStep();
        return;
    }
    QWidget* focus = QApplication::focusWidget();
    if (m_text && focus && (focus == m_text || m_text->isAncestorOf(focus))) {
        m_text->redo();
        return;
    }
    if (auto* edit = qobject_cast<QLineEdit*>(focus)) {
        if (edit->isRedoAvailable()) {
            edit->redo();
            return;
        }
    }
    if (auto* spin = qobject_cast<QAbstractSpinBox*>(focus)) {
        if (auto* edit = spin->findChild<QLineEdit*>()) {
            if (edit->isRedoAvailable()) {
                edit->redo();
                return;
            }
        }
    }
    redo();
}
