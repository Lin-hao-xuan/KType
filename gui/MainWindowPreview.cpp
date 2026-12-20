#include "GuiCommon.h"
#include "MainWindow.h"

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QBuffer>
#include <QMimeData>
#include <QUrl>

// 预览播放：暂停/继续、逐帧（自己解码，不靠 QMovie::seek）。

// Ctrl+C：把眼下这份 GIF 放进剪贴板。
// 一次给两样：当前显示的那一帧位图（Word / 画图 / 微信取它）+ GIF 文件（聊天窗口、资源管理器取它），
// 各程序自己挑，粘到哪儿都不会落空。文件固定写同一个临时名，内容永远等于“刚复制的那一份”。
void MainWindow::copyGifToClipboard()
{
    if (m_lastGif.isEmpty()) {
        if (m_preview)
            m_preview->showToast(QStringLiteral("还没有可复制的 GIF：先等它生成完"));
        return;
    }
    auto* mime = new QMimeData;
    const QImage frame = m_preview ? m_preview->currentFrameImage() : QImage();
    if (!frame.isNull())
        mime->setImageData(frame);

    QString filePath;
    const QString target = QDir(QDir::tempPath()).filePath(QStringLiteral("ktype_clipboard.gif"));
    QFile file(target);
    if (file.open(QIODevice::WriteOnly)) {
        const bool wrote = file.write(m_lastGif) == m_lastGif.size();
        file.close();
        if (wrote) {
            filePath = target;
            mime->setUrls({QUrl::fromLocalFile(target)});
        }
    }

    QApplication::clipboard()->setMimeData(mime);
    if (m_preview) {
        m_preview->showToast(filePath.isEmpty() ? QStringLiteral("✔ 已复制当前帧图片")
                                                : QStringLiteral("✔ 已复制 GIF 动图（图片 + 文件）"));
    }
}

// 空格统一在这里处理：焦点在按钮/勾选框上时也不会被“按”下去，而是一直控制预览
// 播放按钮跟着动画状态走：没动画/编辑态一律灰掉，暂停时按钮写“继续”
void MainWindow::updatePlaybackUi()
{
    const bool baseMode = m_showBase && m_showBase->isChecked();
    const bool ready = m_movie && m_movie->isValid() && !m_editMode && !baseMode;
    const bool paused = ready && m_movie->state() == QMovie::Paused;
    if (m_playPauseButton) {
        m_playPauseButton->setText(paused ? QStringLiteral("继续") : QStringLiteral("暂停"));
        m_playPauseButton->setEnabled(ready);
    }
    if (m_prevFrameButton)
        m_prevFrameButton->setEnabled(ready);
    if (m_nextFrameButton)
        m_nextFrameButton->setEnabled(ready);
    // 编辑态里预览本来画的就是底图，“看底图”没有意义
    if (m_showBase)
        m_showBase->setEnabled(!m_editMode);
}

// “看底图”：勾上就停在原图上（原图由 refreshBaseImage 提供），取消就交回动画
void MainWindow::setShowBaseImage(bool on)
{
    if (m_editMode)
        return;
    if (m_showBase && m_showBase->isChecked() != on) {
        const QSignalBlocker blocker(m_showBase);
        m_showBase->setChecked(on);
    }
    if (on) {
        refreshBaseImage();
        m_preview->setShowBase(true);
    } else {
        m_preview->setShowBase(false);
        if (m_movie)
            m_preview->update();
    }
    updatePlaybackUi();
}

void MainWindow::refreshBaseImage()
{
    if (!m_preview)
        return;
    if (!m_showBase || !m_showBase->isChecked())
        return;
    m_preview->setBaseImage(QImage(findImageFile(m_imagePath)));
}

void MainWindow::togglePreviewPause()
{
    if (!m_movie || !m_movie->isValid())
        return;
    if (m_editMode)
        return;  // 编辑渲染区时预览是静态暗图，没有可暂停的动画
    if (m_showBase && m_showBase->isChecked())
        return;  // 看底图时也没有动画可暂停
    m_movie->setPaused(m_movie->state() != QMovie::Paused);
    if (m_movie->state() != QMovie::Paused) {
        // 继续播放：撤掉逐帧的静态帧，交回 QMovie
        m_stepIndex = -1;
        m_preview->clearStepFrame();
    }
    m_preview->update();
    updatePlaybackUi();
}

// ← → 逐帧：用自己解码的帧，不靠 QMovie 的 seek（它在暂停态下根本不跳帧）。
// 先暂停动画，再按缓存里的下一帧显示；首尾循环。
bool MainWindow::stepPreviewFrame(int delta)
{
    if (!m_movie || !m_movie->isValid())
        return false;
    if (m_showBase && m_showBase->isChecked())
        return false;  // 看底图时没有帧可翻
    if (!ensureGifFrames())
        return false;
    const int count = m_gifFrames.size();
    const int base = m_stepIndex >= 0 ? m_stepIndex : qBound(0, m_movie->currentFrameNumber(), count - 1);
    const int frame = ((base + delta) % count + count) % count;
    m_movie->setPaused(true);  // 逐帧就是看静态帧，先停
    m_stepIndex = frame;
    m_preview->setStepFrame(frame, count, QPixmap::fromImage(m_gifFrames.at(frame)));
    updatePlaybackUi();
    return true;
}

// 把当前这份 GIF 解成帧缓存（只在第一次逐帧时做，下次生成时作废）
bool MainWindow::ensureGifFrames()
{
    if (m_gifFramesReady)
        return !m_gifFrames.isEmpty();
    m_gifFrames.clear();
    if (m_lastGif.isEmpty())
        return false;
    QBuffer buffer(&m_lastGif);
    if (!buffer.open(QIODevice::ReadOnly))
        return false;
    QImageReader reader(&buffer, "gif");
    while (true) {
        const QImage image = reader.read();
        if (image.isNull())
            break;
        m_gifFrames.push_back(image);
    }
    m_gifFramesReady = true;
    return !m_gifFrames.isEmpty();
}
