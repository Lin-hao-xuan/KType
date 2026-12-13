#include "GuiCommon.h"
#include "MainWindow.h"

#include "ImageGallery.h"

#include "Config.h"
#include "ImagePresetIO.h"
#include "PresetIO.h"

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QMessageBox>
#include <QProcess>
#include <QUrl>

// 两个预设下拉框、套用/比对、导入导出、右键菜单（删除 / 在资源管理器中显示）、换底图。

void MainWindow::exportPreset()
{
    if (m_editMode)
        return;
    const QString dir = presetDirectoryPath();
    QDir().mkpath(dir);

    bool accepted = false;
    QString name = QInputDialog::getText(this, QStringLiteral("导出预设"),
                                        QStringLiteral("名字（存成 <预设目录>/<名字>.json）"),
                                        QLineEdit::Normal, QStringLiteral("我的预设"), &accepted)
                       .trimmed();
    if (!accepted || name.isEmpty())
        return;
    for (QChar& c : name) {
        if (QStringLiteral("/\\:*?\"<>|").contains(c))
            c = QLatin1Char('_');
    }
    const QString path = QDir(dir).filePath(name + QStringLiteral(".json"));

    if (QFileInfo::exists(path)) {
        const auto answer = QMessageBox::question(
            this, QStringLiteral("覆盖预设"),
            QStringLiteral("%1 已存在，要覆盖吗？").arg(QDir::toNativeSeparators(path)),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes)
            return;
    }

    QString error;
    if (!savePresetFile(path, collect(), &error, m_text->toPlainText())) {
        m_status->setText(QStringLiteral("导出失败：") + error);
        return;
    }
    m_presetCustom = false;    // 刚存的就是面板现在这份，标签跟着换成预设名
    rebuildPresetCombo(name);  // 新文件立刻出现在下拉框里并选中
    flash(QStringLiteral("已导出 → %1").arg(QDir::toNativeSeparators(path)));
}

void MainWindow::importPreset()
{
    if (m_editMode)
        return;
    const QString dir = presetDirectoryPath();
    const QString start = QFileInfo::exists(dir) ? dir : QStringLiteral(".");
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("导入预设"), start,
                                                      QStringLiteral("预设 (*.json)"));
    if (path.isEmpty())
        return;

    ktype::Options loaded;  // 导入也是“没写的回到默认值”，不是叠在当前面板上
    PresetText text;
    QStringList warnings;
    QString error;
    if (!loadPresetFile(path, &loaded, &error, &text, &warnings, defaultMessageText())) {
        m_status->setText(QStringLiteral("导入失败：") + error);
        return;
    }
    // 风格预设不管底图：气泡与排版区保持面板现状
    loaded.image = collect().image;
    loaded.layout.content = collect().layout.content;

    // 导入的文件本来就在预设目录里 → 重扫后把它选中；否则面板跟目录里任何一份都对不上
    m_presetCustom = true;
    const bool inDir = QFileInfo(path).absolutePath().compare(QDir(presetDirectoryPath()).absolutePath(),
                                                              Qt::CaseInsensitive)
                       == 0;
    if (inDir) {
        rebuildPresetCombo();
        for (int i = 0; i < m_presets.size(); ++i) {
            if (QFileInfo(m_presets.at(i).source).absoluteFilePath()
                == QFileInfo(path).absoluteFilePath()) {
                m_presetCustom = false;
                const QSignalBlocker blocker(m_preset);
                m_preset->setCurrentIndex(i);
                break;
            }
        }
    }
    refreshPresetLabels();
    applyOptionsFromPreset(loaded, text, warnings);
    if (warnings.isEmpty()) {
        flash(QStringLiteral("已导入 → %1").arg(QDir::toNativeSeparators(path)));
    } else {
        m_status->setText(QStringLiteral("已导入（%1 条逐字间隔被忽略）→ %2")
                              .arg(warnings.size())
                              .arg(QDir::toNativeSeparators(path)));
    }
}

void MainWindow::applyOptionsFromPreset(const ktype::Options& options, const PresetText& text,
                                        const QStringList& warnings)
{
    // 参数与正文一起换成“这份预设决定的样子”：预设没写正文，就回到默认那句
    UiState state = stateFromUi();
    state.options = options;
    state.text = text.specified ? text.value : defaultMessageText();
    applyState(state);
    m_dirty = true;
    updateDirtyLabel();
    commitPending(true);

    if (warnings.isEmpty())
        return;
    const QString detail = warnings.join(QLatin1Char('\n'));
    m_status->setText(QStringLiteral("有 %1 条逐字间隔被忽略：%2")
                          .arg(warnings.size())
                          .arg(warnings.first()));
    if (!m_selfTest) {  // 自检时弹模态框会把自动化卡死
        QMessageBox::warning(this, QStringLiteral("逐字间隔序号越界"),
                             QStringLiteral("正文只有这么长，下面这些规则指向的字不存在，已丢掉：\n\n%1")
                                 .arg(detail));
    }
}

// 面板现在的样子是不是就是这份预设：比文字 + 全部参数。
// 底图与渲染区不参与（那是图片预设的事），两边都换成面板当前值再比指纹。
bool MainWindow::matchesPreset(int index) const
{
    if (index < 0 || index >= m_presets.size())
        return false;
    ktype::Options loaded;
    PresetText text;
    QStringList warnings;
    QString error;
    if (!loadPresetFile(m_presets.at(index).source, &loaded, &error, &text, &warnings, defaultMessageText()))
        return false;

    const UiState mine = stateFromUi();
    UiState theirs;
    theirs.text = text.specified ? text.value : defaultMessageText();
    theirs.options = loaded;
    theirs.options.image = mine.options.image;
    theirs.options.layout.content = mine.options.layout.content;
    theirs.preset = mine.preset;
    return stateKey(mine) == stateKey(theirs);
}

void MainWindow::rebuildPresetCombo(const QString& selectName)
{
    // 重扫要保住“当前是哪一份”：自定义状态下没有选中项，别顺手挑第一个
    const QString wanted = !selectName.isEmpty()
                               ? selectName
                               : (m_presetCustom ? QString() : (m_preset ? m_preset->currentText() : QString()));
    int skipped = 0;
    m_presets = collectPresetEntries(presetDirectoryPath(), &skipped);
    if (skipped > 0)
        flash(QStringLiteral("预设目录里有 %1 个 .json 没有预设标记，已跳过").arg(skipped));
    if (!m_preset)
        return;

    const QSignalBlocker blocker(m_preset);  // 重填列表不该触发 applyPreset
    m_preset->clear();
    for (const PresetEntry& entry : m_presets)
        m_preset->addItem(entry.label);

    int index = -1;
    if (!m_presetCustom) {
        for (int i = 0; i < m_presets.size(); ++i) {
            if (m_presets.at(i).label == wanted || m_presets.at(i).name == wanted) {
                index = i;
                break;
            }
        }
        // 原来选中的那份文件被删/改名了：面板参数没变，但已经不对应任何预设
        if (index < 0 && !wanted.isEmpty())
            m_presetCustom = true;
    }
    m_preset->setCurrentIndex(index);
    // 目录里一个可用预设都没有（空目录 / 目录不存在 / 文件都没标记）→ 置灰 + 提示
    refreshPresetLabels();
    if (m_presets.isEmpty()) {
        flash(QStringLiteral("预设目录里没有可用的预设文件：%1")
                  .arg(QDir::toNativeSeparators(presetDirectoryPath())));
    }
}

void MainWindow::applyPreset(int index)
{
    if (m_editMode)
        return;
    if (index < 0 || index >= m_presets.size())
        return;
    m_presetCustom = false;  // 套了预设，标签回到预设名字
    if (m_preset && m_preset->currentIndex() != index) {
        const QSignalBlocker blocker(m_preset);  // 别让下拉框反过来再调一次
        m_preset->setCurrentIndex(index);
    }
    refreshPresetLabels();

    // 预设就是一份 JSON：**没写的字段一律回到库默认值**，等于“整套风格换掉”。
    // 所以出厂只要一个空预设（只写 kind/name）就能当“全部默认”。
    // 两样东西不跟着换：气泡国家（预设里根本没有这个字段）和预设目录本身。
    QJsonObject root;
    QString error;
    if (!readPresetRoot(m_presets.at(index).source, &root, &error)) {
        m_status->setText(QStringLiteral("预设读取失败：") + error);
        return;
    }
    PresetText text;
    QStringList warnings;
    ktype::Options patched =
        patchOptions(ktype::Options(), root, &text, &warnings, defaultMessageText());
    // 换风格不动底图；换图片预设也反过来只动底图和排版区
    patched.image = collect().image;
    patched.layout.content = collect().layout.content;
    applyOptionsFromPreset(patched, text, warnings);
}

void MainWindow::rebuildImageGallery(const QString& selectName)
{
    QString keep = selectName;
    if (keep.isEmpty() && !m_imagePresetCustom && m_gallery) {
        const int before = m_gallery->currentPreset();
        if (before >= 0 && before < m_imagePresets.size())
            keep = m_imagePresets.at(before).name;
    }

    int skipped = 0;
    m_imagePresets = collectImagePresets(imageDirectoryPath(), &skipped);
    if (!m_gallery)
        return;
    if (skipped > 0)
        flash(QStringLiteral("图片预设目录里有 %1 个 .json 不可用，已跳过").arg(skipped));

    m_gallery->setPresets(m_imagePresets);  // 内部屏蔽“选中即套用”，重扫不会顺手改面板

    int index = -1;
    if (!m_imagePresetCustom) {
        for (int i = 0; i < m_imagePresets.size(); ++i) {
            if (m_imagePresets.at(i).name == keep || m_imagePresets.at(i).label == keep) {
                index = i;
                break;
            }
        }
        // 选中的那份文件被删/改名了：参数没变，但已经不对应任何图片预设
        if (index < 0 && !keep.isEmpty())
            m_imagePresetCustom = true;
    }
    m_gallery->setCurrentPreset(index);
    refreshPresetLabels();
}

void MainWindow::applyImagePreset(int index)
{
    if (m_editMode)
        return;
    if (index < 0 || index >= m_imagePresets.size())
        return;
    const ImagePreset& preset = m_imagePresets.at(index);
    m_imagePresetCustom = false;  // 图、范围和弹出原点都换成预设里的了，标签回到预设名字
    m_applying = true;
    m_imagePath = preset.image;
    m_contentX->setValue(preset.content.x * 100.0);
    m_contentY->setValue(preset.content.y * 100.0);
    m_contentW->setValue(preset.content.w * 100.0);
    m_contentH->setValue(preset.content.h * 100.0);
    // 尾巴朝上/朝右的图从对应角弹出来，别再用默认的左下角
    if (preset.popOrigin >= 0)
        m_popOrigin->setCurrentIndex(preset.popOrigin);
    m_applying = false;
    refreshPresetLabels();
    updateImageInfo();
    refreshContentOverlay();
    refreshBaseImage();  // 在看底图的话，换成新预设那张
    touchDirty();  // 参数变了要重生成，但这是“套预设”而不是手改，标签已经是对的了
    scheduleCommit();
}

void MainWindow::applyImagePresetIndex(int index)
{
    if (index < 0 || index >= m_imagePresets.size())
        return;
    if (m_gallery)
        m_gallery->setCurrentPreset(index);  // 先让画廊指到它，再真正套用（不触发套用回调）
    applyImagePreset(index);
}

void MainWindow::applyContentFromImage(const QString& image)
{
    // 先按界面的查找顺序把相对名解析成绝对路径再问库：
    // 库的 autoContentBox 走的是“底图目录 + 裸名”，这里先统一解析一次，两边不会各算一套
    const ktype::ContentBox box = ktype::autoContentBox(findImageFile(image));
    m_applying = true;
    m_contentX->setValue(box.x * 100.0);
    m_contentY->setValue(box.y * 100.0);
    m_contentW->setValue(box.w * 100.0);
    m_contentH->setValue(box.h * 100.0);
    m_applying = false;
}

// 画廊上方那行小字：“当前：德国·下” / “当前：自定义”。
// “自定义”不是列表项，只是“没有哪一项对得上面板”这个状态（跟选项预设一个口径）。
void MainWindow::updateImageStateLabel()
{
    if (!m_imageState)
        return;
    if (m_imagePresets.isEmpty()) {
        m_imageState->setText(QStringLiteral("images/ 里没有图片预设"));
        m_imageState->setStyleSheet(QStringLiteral("color:#c08b3a;"));
        return;
    }
    m_imageState->setStyleSheet(QStringLiteral("color:%1;")
                                   .arg(m_imagePresetCustom ? QStringLiteral("#e0a33e")
                                                            : QStringLiteral("#8a8d92")));
    m_imageState->setText(QStringLiteral("当前：%1").arg(currentImagePresetName()));
}

QString MainWindow::currentImagePresetName() const
{
    if (m_imagePresetCustom || !m_gallery)
        return QStringLiteral("自定义");
    const int index = m_gallery->currentPreset();
    if (index < 0 || index >= m_imagePresets.size())
        return QStringLiteral("自定义");
    return m_imagePresets.at(index).name;
}

// 完整路径只挂在提示上：状态行挂一份，画廊每一项各挂自己那份（见 ImageGallery）
void MainWindow::updateImageInfo()
{
    if (!m_imageState)
        return;
    QString tip;
    if (m_imagePath.isEmpty()) {
        tip = QStringLiteral("通用气泡（%1）").arg(QDir::toNativeSeparators(findImageFile(QString())));
    } else {
        const QString resolved = findImageFile(m_imagePath);
        const QImage image(resolved);
        if (image.isNull()) {
            tip = QStringLiteral("读不到这张图：%1").arg(QDir::toNativeSeparators(m_imagePath));
        } else {
            tip = QStringLiteral("%1  ·  %2×%3")
                      .arg(QDir::toNativeSeparators(resolved))
                      .arg(image.width())
                      .arg(image.height());
        }
    }
    m_imageState->setToolTip(tip);
    if (m_gallery)
        m_gallery->setToolTip(tip);
    updateImageStateLabel();
}

void MainWindow::pickImageFile()
{
    if (m_editMode)
        return;
    // 起始目录就是 images/：图与图片预设都在这里，挑一张通常连目录都不用切
    QString start = imageDirectoryPath();
    if (!QFileInfo::exists(start))
        start = QCoreApplication::applicationDirPath();
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("选一张底图"), start,
        QStringLiteral("图片 (*.png *.jpg *.jpeg *.bmp *.webp)"));
    if (path.isEmpty())
        return;
    applyImagePath(path);
}

// 换底图只有这一条路：按钮选的、从外面拖进来的，都走这里。
// 按自动范围先填一块，再由用户微调；标签立刻转“自定义”（这不是任何预设里的图）。
void MainWindow::applyImagePath(const QString& path)
{
    if (m_editMode || path.isEmpty())
        return;
    const QImage image(path);
    if (image.isNull()) {
        m_status->setText(QStringLiteral("这不是一张能读的图：%1").arg(QDir::toNativeSeparators(path)));
        return;
    }
    m_imagePath = QDir::toNativeSeparators(path);
    applyContentFromImage(m_imagePath);  // 先按自动值填一块，再由用户微调
    m_imagePresetCustom = true;          // 这不是任何预设里的图
    refreshPresetLabels();
    updateImageInfo();
    refreshContentOverlay();
    refreshBaseImage();
    markDirty(true);
    scheduleCommit();
}

// 在资源管理器里定位一个文件（选中它）。失败就退回打开所在目录
bool MainWindow::revealInExplorer(const QString& path)
{
    const QFileInfo info(path);
    if (!info.exists()) {
        flash(QStringLiteral("文件已经不在：%1").arg(QDir::toNativeSeparators(path)));
        return false;
    }
#ifdef Q_OS_WIN
    const QString native = QDir::toNativeSeparators(info.absoluteFilePath());
    if (QProcess::startDetached(QStringLiteral("explorer.exe"), {QStringLiteral("/select,"), native}))
        return true;
#endif
    return QDesktopServices::openUrl(QUrl::fromLocalFile(info.absolutePath()));
}

void MainWindow::showPresetMenu(const QPoint& globalPos)
{
    if (m_editMode || !m_preset)
        return;
    const int index = m_preset->currentIndex();
    const bool has = !m_presetCustom && index >= 0 && index < m_presets.size();

    QMenu menu(this);
    QAction* reveal = menu.addAction(QStringLiteral("在资源管理器中显示"));
    QAction* remove = menu.addAction(QStringLiteral("删除这个预设…"));
    reveal->setEnabled(has);
    remove->setEnabled(has);
    QAction* chosen = menu.exec(globalPos);
    if (!chosen || !has)
        return;
    if (chosen == reveal)
        revealInExplorer(m_presets.at(index).source);
    else if (chosen == remove)
        deletePresetAt(index);
}

void MainWindow::showImagePresetMenu(const QPoint& globalPos)
{
    if (m_editMode || !m_gallery)
        return;
    const int index = m_gallery->currentPreset();
    const bool has = !m_imagePresetCustom && index >= 0 && index < m_imagePresets.size();

    QMenu menu(this);
    QAction* reveal = menu.addAction(QStringLiteral("在资源管理器中显示"));
    QAction* remove = menu.addAction(QStringLiteral("删除这个图片预设…"));
    reveal->setEnabled(has);
    remove->setEnabled(has);
    QAction* chosen = menu.exec(globalPos);
    if (!chosen || !has)
        return;
    if (chosen == reveal)
        revealInExplorer(m_imagePresets.at(index).source);
    else if (chosen == remove)
        deleteImagePresetAt(index);
}

void MainWindow::deletePresetAt(int index)
{
    if (index < 0 || index >= m_presets.size())
        return;
    const PresetEntry entry = m_presets.at(index);
    const bool wasCurrent = !m_presetCustom && m_preset && m_preset->currentIndex() == index;
    const auto answer = QMessageBox::question(
        this, QStringLiteral("删除预设"),
        QStringLiteral("删掉预设“%1”？\n\n文件：%2")
            .arg(entry.label, QDir::toNativeSeparators(entry.source)),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes)
        return;
    if (!QFile::remove(entry.source)) {
        QMessageBox::warning(this, QStringLiteral("删除预设"),
                             QStringLiteral("删不掉这个文件（可能被占用或没有权限）：\n%1")
                                 .arg(QDir::toNativeSeparators(entry.source)));
        return;
    }
    if (wasCurrent)
        m_presetCustom = true;  // 参数没动，但已经不对应任何预设了
    rebuildPresetCombo();
    flash(QStringLiteral("已删除预设“%1”").arg(entry.label));
}

void MainWindow::deleteImagePresetAt(int index)
{
    if (index < 0 || index >= m_imagePresets.size())
        return;
    const ImagePreset entry = m_imagePresets.at(index);
    const bool wasCurrent =
        !m_imagePresetCustom && m_gallery && m_gallery->currentPreset() == index;
    const auto answer = QMessageBox::question(
        this, QStringLiteral("删除图片预设"),
        QStringLiteral("删掉图片预设“%1”？\n\n文件：%2\n（图 %3 会留着，别的预设可能还在用它）")
            .arg(entry.label, QDir::toNativeSeparators(entry.source),
                 QDir::toNativeSeparators(QFileInfo(entry.image).fileName())),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes)
        return;
    if (!QFile::remove(entry.source)) {
        QMessageBox::warning(this, QStringLiteral("删除图片预设"),
                             QStringLiteral("删不掉这个文件（可能被占用或没有权限）：\n%1")
                                 .arg(QDir::toNativeSeparators(entry.source)));
        return;
    }
    if (wasCurrent)
        m_imagePresetCustom = true;
    rebuildImageGallery();
    flash(QStringLiteral("已删除图片预设“%1”（图还在 images/ 里）").arg(entry.label));
}

void MainWindow::exportImagePreset()
{
    if (m_editMode)
        return;
    const QString dir = imageDirectoryPath();
    QDir().mkpath(dir);

    bool accepted = false;
    QString name = QInputDialog::getText(this, QStringLiteral("导出图片预设"),
                                         QStringLiteral("名字（存成 <图片预设目录>/<名字>.json）"),
                                         QLineEdit::Normal, QStringLiteral("我的底图"), &accepted)
                       .trimmed();
    if (!accepted || name.isEmpty())
        return;
    for (QChar& c : name) {
        if (QStringLiteral("/\\:*?\"<>|").contains(c))
            c = QLatin1Char('_');
    }
    const QString path = QDir(dir).filePath(name + QStringLiteral(".json"));

    if (QFileInfo::exists(path)) {
        const auto answer = QMessageBox::question(
            this, QStringLiteral("覆盖图片预设"),
            QStringLiteral("%1 已存在，要覆盖吗？").arg(QDir::toNativeSeparators(path)),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes)
            return;
    }

    QString error;
    const ktype::Options options = collect();

    // 图也要跟着走：导出 = “这张图 + 这块范围”成一份可分享的预设，
    // 只写 json 的话对方拿到手是个指向他机器上不存在文件的空壳。
    const QString source = findImageFile(m_imagePath);
    const QString imageFile = QFileInfo(source).fileName();
    const QString imageTarget = QDir(dir).filePath(imageFile);
    if (!copyImageIntoDirectory(source, imageTarget, m_selfTest, this, &error)) {
        m_status->setText(QStringLiteral("导出失败：") + error);
        return;
    }
    // 图已经在 images/ 里了，面板上的底图改记裸名：会话、预设、下拉匹配都按同一套口径
    m_imagePath = imageFile;

    if (!saveImagePresetFile(path, name, imageFile, options.layout.content, &error,
                             int(options.pop.origin))) {
        m_status->setText(QStringLiteral("导出失败：") + error);
        return;
    }
    updateImageInfo();
    refreshContentOverlay();
    m_imagePresetCustom = false;  // 刚存的就是面板现在这份
    rebuildImageGallery(name);
    flash(QStringLiteral("已导出图片预设 → %1").arg(QDir::toNativeSeparators(path)));
}

// 导入图片预设 = 读文件 → 把 json 和图都收进 images/（同名先问）→ 重扫并套用。
// 收进来而不是“只套一次”，以后在列表里也能再选到；图跟着走，换台机器也能用。
bool MainWindow::importImagePresetFromFile(const QString& path, QString* error)
{
    QJsonObject root;
    if (!readPresetRoot(path, &root, error))
        return false;
    if (!isImagePresetRoot(root)) {
        if (error)
            *error = QStringLiteral("这个文件不是图片预设（缺 \"kind\": \"%1\"）")
                         .arg(QLatin1String(kImagePresetKind));
        return false;
    }
    ImagePreset preset;
    QString why;
    if (!loadImagePresetFile(path, &preset, &why)) {
        if (error)
            *error = why;
        return false;
    }

    const QString dir = imageDirectoryPath();
    QDir().mkpath(dir);
    const bool inDir = QFileInfo(path).absolutePath().compare(QDir(dir).absolutePath(),
                                                              Qt::CaseInsensitive)
                       == 0;

    // 图：json 里指的那张（可能在 json 旁边，也可能是绝对路径）收进 images/，统一成裸名
    const QString imageFile = QFileInfo(preset.image).fileName();
    const QString imageTarget = QDir(dir).filePath(imageFile);
    const bool imageWasNew = !QFileInfo::exists(imageTarget);  // 这张图是不是这次才拷进来的
    if (QFileInfo::exists(preset.image)) {
        if (!copyImageIntoDirectory(preset.image, imageTarget, m_selfTest, this, error))
            return false;
    } else if (!QFileInfo::exists(imageTarget)) {
        if (error)
            *error = QStringLiteral("图找不到（既不在 %1 旁边，也不在 %2 里）：%3")
                         .arg(QDir::toNativeSeparators(QFileInfo(path).absolutePath()),
                              QDir::toNativeSeparators(dir),
                              QDir::toNativeSeparators(preset.image));
        return false;
    }
    // json 是这一对的主角：它没落下来，这次才拷进来的图就别留着当孤儿（原来就有的绝不动）
    const auto dropNewImage = [imageWasNew, &imageTarget] {
        if (imageWasNew)
            QFile::remove(imageTarget);
    };

    const QString target = inDir ? path : QDir(dir).filePath(QFileInfo(path).fileName());
    const bool imageFieldOk = root.value(QStringLiteral("image")).toString() == imageFile;
    if (!inDir || !imageFieldOk) {
        if (!inDir && QFileInfo::exists(target)) {
            bool overwrite = true;
            if (!m_selfTest) {  // 自检跑批时不能弹模态框
                const auto answer = QMessageBox::question(
                    this, QStringLiteral("覆盖图片预设"),
                    QStringLiteral("%1 已存在，要覆盖吗？").arg(QDir::toNativeSeparators(target)),
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
                overwrite = answer == QMessageBox::Yes;
            }
            if (!overwrite) {
                dropNewImage();
                if (error)
                    *error = QStringLiteral("已取消（没有覆盖）");
                return false;
            }
            QFile::remove(target);
        }
        // 就地改写 image 成裸名再落盘：原文件的其它字段（order 之类）原样保留
        root.insert(QStringLiteral("image"), imageFile);
        QSaveFile file(target);
        if (!file.open(QIODevice::WriteOnly)) {
            dropNewImage();
            if (error)
                *error = QStringLiteral("无法写入 %1").arg(QDir::toNativeSeparators(target));
            return false;
        }
        file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
        if (!file.commit()) {
            dropNewImage();
            if (error)
                *error = QStringLiteral("写入失败 %1").arg(QDir::toNativeSeparators(target));
            return false;
        }
    }

    m_imagePresetCustom = false;
    rebuildImageGallery(preset.name);
    int index = -1;
    for (int i = 0; i < m_imagePresets.size(); ++i) {
        if (QFileInfo(m_imagePresets.at(i).source).absoluteFilePath()
            == QFileInfo(target).absoluteFilePath()) {
            index = i;
            break;
        }
    }
    if (index < 0) {  // 名字撞了之类，退一步按名字找
        for (int i = 0; i < m_imagePresets.size(); ++i) {
            if (m_imagePresets.at(i).name == preset.name) {
                index = i;
                break;
            }
        }
    }
    if (index < 0) {
        if (error)
            *error = QStringLiteral("复制进去了，但重扫时没读到它");
        return false;
    }
    applyImagePresetIndex(index);
    return true;
}

void MainWindow::importImagePreset()
{
    if (m_editMode)
        return;
    const QString dir = imageDirectoryPath();
    const QString start = QFileInfo::exists(dir) ? dir : QCoreApplication::applicationDirPath();
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("导入图片预设"), start,
                                                      QStringLiteral("图片预设 (*.json)"));
    if (path.isEmpty())
        return;

    QString error;
    if (!importImagePresetFromFile(path, &error)) {
        m_status->setText(QStringLiteral("导入失败：") + error);
        return;
    }
    flash(QStringLiteral("已导入图片预设 → %1").arg(QDir::toNativeSeparators(path)));
}
