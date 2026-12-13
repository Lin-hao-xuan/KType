#include "GuiCommon.h"
#include "MainWindow.h"

#include "ImageGallery.h"

#include <QTimer>

// 提交机制：编辑只打脏标记，失焦 / 点选 / 窗口失活才真正生成（0ms 合并）。

// ---------------------------------------------------------------- 提交机制
void MainWindow::markDirty(bool imageScope)
{
    if (m_applying)
        return;
    m_dirty = true;
    // 手改之后，选中的那份预设已经不代表面板了：只把标签切成“自定义”，
    // 参数、下拉项一概不动（列表里没有“自定义”这一项，自定义 = 不选中任何项）
    if (imageScope) {
        if (!m_imagePresetCustom) {
            m_imagePresetCustom = true;
            refreshPresetLabels();
        }
    } else if (!m_presetCustom) {
        m_presetCustom = true;
        refreshPresetLabels();
    }
    updateDirtyLabel();
}

void MainWindow::touchDirty()
{
    if (m_applying)
        return;
    m_dirty = true;
    updateDirtyLabel();
}

void MainWindow::refreshPresetLabels()
{
    if (m_preset) {
        const QSignalBlocker blocker(m_preset);
        m_preset->setEnabled(!m_presets.isEmpty());
        m_preset->setPlaceholderText(m_presets.isEmpty()
                                         ? QStringLiteral("（预设目录里没有可用的预设文件）")
                                         : (m_presetCustom ? QStringLiteral("自定义") : QString()));
        if (m_presetCustom)
            m_preset->setCurrentIndex(-1);
    }
    if (m_gallery) {
        // 手改之后画廊里那一项已经不代表面板了：取消选中（列表里没有“自定义”这一项）
        if (m_imagePresetCustom)
            m_gallery->setCurrentPreset(-1);
        updateImageStateLabel();
    }
}

void MainWindow::scheduleCommit()
{
    if (m_applying || !m_dirty || m_editMode)
        return;
    // 0ms 合并：一次点击引起的“失焦 + 点选”两件事只生成一遍 GIF
    m_commitTimer->start();
}

void MainWindow::commitPending(bool force)
{
    m_commitTimer->stop();
    if (m_editMode)
        return;  // 编辑排版区期间一律不生成，脏标记留着（退出时统一处理）
    const bool hadChanges = m_dirty;
    if (!hadChanges && !force)
        return;

    m_dirty = false;
    updateDirtyLabel();
    if (!m_autoRefresh->isChecked() && !force)
        return;  // 关掉“失焦自动刷新”：只清标记，等按钮/Ctrl+R
    regenerate(hadChanges);
}

void MainWindow::nudgeForCustomShot()
{
    // 直接按成员改，而不是在控件树里找“第一个带 % 后缀的箱子”：
    // 以后加入新的百分比框也不会改错对象。改的就是用户手改时走的那两个信号
    if (m_contentX) {
        const double next = qBound(m_contentX->minimum(), m_contentX->value() - 3.0, m_contentX->maximum());
        m_contentX->setValue(next);
    }
    if (m_charInterval)
        m_charInterval->setValue(m_charInterval->value() + 7);
}

void MainWindow::updateDirtyLabel()
{
    if (!m_dirtyLabel)
        return;
    if (m_flashText.isEmpty()) {
        if (m_dirty) {
            const bool autoOn = !m_autoRefresh || m_autoRefresh->isChecked();
            m_dirtyLabel->setText(autoOn ? QStringLiteral("● 有未应用的修改")
                                         : QStringLiteral("● 有未应用的修改（Ctrl+R 刷新）"));
            m_dirtyLabel->setStyleSheet(QStringLiteral("color:#e0a33e;"));
        } else {
            m_dirtyLabel->setText(QStringLiteral("已是最新 · 撤销 %1 / 重做 %2")
                                      .arg(qMax(0, m_cursor))
                                      .arg(qMax(0, m_history.size() - 1 - m_cursor)));
            m_dirtyLabel->setStyleSheet(QStringLiteral("color:#8a8d92;"));
        }
        return;
    }
    m_dirtyLabel->setText(m_flashText);
    m_dirtyLabel->setStyleSheet(QStringLiteral("color:#7fb2e5;"));
}

void MainWindow::flash(const QString& text)
{
    m_flashText = text;
    updateDirtyLabel();
    m_flashTimer->start();
}
