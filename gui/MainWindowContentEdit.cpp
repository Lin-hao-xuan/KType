#include "GuiCommon.h"
#include "MainWindow.h"

#include "ImagePresetIO.h"

// 渲染区的可视化编辑：预览换成暗化底图 + 一个可拖可缩的框；Enter 确认、Esc 取消。
// 编辑期间有自己的一次性撤销/重做栈（Ctrl+Z / Ctrl+Y），退出即清空。

void MainWindow::refreshContentOverlay()
{
    if (!m_preview || !m_showContent)
        return;
    const QRectF box(m_contentX->value() / 100.0,
                     m_contentY->value() / 100.0,
                     m_contentW->value() / 100.0,
                     m_contentH->value() / 100.0);
    m_preview->setContentOverlay(m_showContent->isChecked(), box);
}

// ---------------------------------------------------------------- 排版区可视化编辑
// 进编辑 = 预览切成“暗化底图 + 一个框”，面板上别的东西一律锁住；
// 出编辑 = 要么把框写回去并立刻重生成（确定），要么还原成进编辑前的值（取消）。
void MainWindow::beginContentEdit()
{
    if (m_editMode)
        return;
    // 数值框里打了半截的字先落地，否则读到的还是上一次的值
    if (QWidget* focused = QApplication::focusWidget())
        focused->clearFocus();

    m_editOriginal = collect().layout.content;
    m_editDirtyBefore = m_dirty;
    m_editStatusBefore = m_status->text();
    m_editCustomBefore = m_imagePresetCustom;  // 取消时把标签也还原回去
    m_editMode = true;
    m_commitTimer->stop();  // 进编辑前可能挂着一个待提交，别在编辑里生成

    // 局部撤销栈从“进来时那个框”起算，空栈意味着第一次 Ctrl+Z 就该提示没有可撤销的
    m_editUndoBoxes.clear();
    m_editRedoBoxes.clear();
    m_editLastBox = QRectF(m_editOriginal.x, m_editOriginal.y, m_editOriginal.w, m_editOriginal.h);

    m_preview->setBaseImage(QImage(findImageFile(m_imagePath)));
    m_preview->setEditMode(true, QRectF(m_editOriginal.x, m_editOriginal.y, m_editOriginal.w, m_editOriginal.h));

    // “确定/取消”就在图片预设区里，所以不能整组禁用侧栏：其他分组整组锁，图片预设区逐个锁
    for (QGroupBox* group : m_lockGroups)
        group->setEnabled(false);
    for (QWidget* widget : m_lockWidgets)
        widget->setEnabled(false);
    m_autoRefresh->setEnabled(false);
    m_generateButton->setEnabled(false);
    m_saveButton->setEnabled(false);
    m_saveButton->setDefault(false);  // 别让 Enter 被当成“另存为”
    // 编辑态里预览画的就是暗化底图：“看底图”与左右栏折叠都没有意义，一起锁掉
    if (m_showBase)
        m_showBase->setEnabled(false);
    if (m_toggleLeft)
        m_toggleLeft->setEnabled(false);
    if (m_toggleRight)
        m_toggleRight->setEnabled(false);
    m_preview->setShowBase(false);
    m_cancelEditButton->setVisible(true);
    m_editButton->setText(QStringLiteral("确定"));
    m_status->setText(QStringLiteral("编辑渲染区：拖动框调整，Ctrl+Z / Ctrl+Y 撤销重做，Enter 或“确定”保存，Esc 或“取消”放弃"));
    m_preview->setFocus();
    updatePlaybackUi();  // 编辑态里预览是静态暗图，播放按钮跟着灰掉
    updateDirtyLabel();
}

void MainWindow::endContentEdit(bool accept)
{
    if (!m_editMode)
        return;
    const QRectF box = m_preview->contentBox();
    m_editMode = false;
    m_preview->setEditMode(false, QRectF());
    m_preview->setBaseImage(QImage());

    for (QGroupBox* group : m_lockGroups)
        group->setEnabled(true);
    for (QWidget* widget : m_lockWidgets)
        widget->setEnabled(true);
    m_autoRefresh->setEnabled(true);
    m_generateButton->setEnabled(true);
    m_saveButton->setEnabled(true);
    m_saveButton->setDefault(true);
    if (m_showBase)
        m_showBase->setEnabled(true);
    if (m_toggleLeft)
        m_toggleLeft->setEnabled(true);
    if (m_toggleRight)
        m_toggleRight->setEnabled(true);
    m_cancelEditButton->setVisible(false);
    m_editButton->setText(QStringLiteral("调整渲染区"));

    if (accept) {
        pushContentBoxToUi(box);
        markDirty(true);      // 渲染区变了 → 图片预设不再是原来那份
        commitPending(true);  // 值没变的话 pushHistory 会按指纹跳过，白占一档是不可能的
    } else {
        pushContentBoxToUi(QRectF(m_editOriginal.x, m_editOriginal.y, m_editOriginal.w, m_editOriginal.h));
        m_dirty = m_editDirtyBefore;
        m_imagePresetCustom = m_editCustomBefore;
        refreshPresetLabels();
        m_status->setText(m_editStatusBefore);
        updateDirtyLabel();
    }
    if (m_movie)
        m_movie->start();  // 从第 0 帧重播，动画和框对得上
    if (m_showBase && m_showBase->isChecked()) {  // 进编辑前在看底图：出来接着看
        refreshBaseImage();
        m_preview->setShowBase(true);
    }
    updatePlaybackUi();
    m_editUndoBoxes.clear();  // 局部栈只在编辑期有效，出去就作废
    m_editRedoBoxes.clear();
}

// ------------------------------------------------ 编辑渲染区的局部撤销栈
bool MainWindow::sameBox(const QRectF& a, const QRectF& b)
{
    return std::abs(a.x() - b.x()) < 1e-6 && std::abs(a.y() - b.y()) < 1e-6
           && std::abs(a.width() - b.width()) < 1e-6 && std::abs(a.height() - b.height()) < 1e-6;
}

// box 是“变完之后”的框；栈里压进去的是变之前那一步，于是 Ctrl+Z 正好退回上一步
void MainWindow::recordEditStep(const QRectF& box)
{
    if (!m_editMode || sameBox(m_editLastBox, box))
        return;
    m_editUndoBoxes.push_back(m_editLastBox);
    m_editRedoBoxes.clear();  // 有新改动 → 重做分支作废
    m_editLastBox = box;
}

void MainWindow::applyEditBox(const QRectF& box)
{
    m_preview->setEditBox(box);
    pushContentBoxToUi(box);
    markDirty(true);
    m_editLastBox = box;
}

void MainWindow::undoEditStep()
{
    if (!m_editMode)
        return;
    if (m_editUndoBoxes.isEmpty()) {
        flash(QStringLiteral("渲染区没有可撤销的调整"));
        return;
    }
    const QRectF prev = m_editUndoBoxes.takeLast();
    m_editRedoBoxes.push_back(m_preview->contentBox());
    applyEditBox(prev);
    flash(QStringLiteral("已撤销一次调整 · 可撤销 %1 / 可重做 %2")
              .arg(m_editUndoBoxes.size())
              .arg(m_editRedoBoxes.size()));
}

void MainWindow::redoEditStep()
{
    if (!m_editMode)
        return;
    if (m_editRedoBoxes.isEmpty()) {
        flash(QStringLiteral("渲染区没有可重做的调整"));
        return;
    }
    const QRectF next = m_editRedoBoxes.takeLast();
    m_editUndoBoxes.push_back(m_preview->contentBox());
    applyEditBox(next);
    flash(QStringLiteral("已重做一次调整 · 可撤销 %1 / 可重做 %2")
              .arg(m_editUndoBoxes.size())
              .arg(m_editRedoBoxes.size()));
}

void MainWindow::pushContentBoxToUi(const QRectF& box)
{
    const QSignalBlocker blockX(m_contentX);
    const QSignalBlocker blockY(m_contentY);
    const QSignalBlocker blockW(m_contentW);
    const QSignalBlocker blockH(m_contentH);
    m_contentX->setValue(box.x() * 100.0);
    m_contentY->setValue(box.y() * 100.0);
    m_contentW->setValue(box.width() * 100.0);
    m_contentH->setValue(box.height() * 100.0);
    refreshContentOverlay();  // 只读叠加框（如果开着）也跟着走
}
