#include "GuiCommon.h"
#include "MainWindow.h"

#include "ImageGallery.h"

#include "Config.h"
#include "ImagePresetIO.h"
#include "PresetIO.h"

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QKeyEvent>
#include <QMimeData>
#include <QShortcut>
#include <QTemporaryDir>
#include <QUrl>

// --uitest：无头验证提交/撤销/滚轮守卫/预设/图片预设/编辑态。

int MainWindow::selfTestUi()
{
    m_selfTest = true;  // 自检是跑批：不许弹模态框把自动化卡住
    int ok = 0;
    int fail = 0;
    int skipped = 0;
    // 焦点相关的用例要求窗口真的是活动窗口，否则 hasFocus() 永远为假
    raise();
    activateWindow();
    QCoreApplication::processEvents();
    const bool active = isActiveWindow();
    printf("window active = %d\n", active ? 1 : 0);
    auto check = [&](bool cond, const char* name, const QString& detail) {
        if (cond) {
            ++ok;
            printf("OK   %s\n", name);
        } else {
            ++fail;
            printf("FAIL %s  (%s)\n", name, qPrintable(detail));
        }
        fflush(stdout);
    };

    // 0) 启动只留一档基线：构造里套预设、套图片预设各生成一次，但都不该进撤销栈，
    //    否则一开软件就是“撤销 1”，按 Ctrl+Z 还会退回到“图还没上”的中间态
    {
        check(m_history.size() == 1 && m_cursor == 0, "startup leaves a single baseline entry",
              QStringLiteral("history=%1 cursor=%2").arg(m_history.size()).arg(m_cursor));
        undo();
        check(m_history.size() == 1 && m_cursor == 0 && m_lastGif.size() > 0,
              "undo at baseline is a no-op",
              QStringLiteral("history=%1 cursor=%2").arg(m_history.size()).arg(m_cursor));
    }

    // 0) 面板初值必须等于库的默认值：以后改 KType.h 的默认值，界面要跟着变
    {
        const ktype::Options defaults;
        const ktype::Options panel = collect();
        check(panel.pop.enabled == defaults.pop.enabled
                  && panel.pop.durationMs == defaults.pop.durationMs
                  && panel.timing.charIntervalMs == defaults.timing.charIntervalMs
                  && qFuzzyCompare(panel.text.lineSpacing, defaults.text.lineSpacing),
              "panel starts at library defaults",
              QStringLiteral("pop=%1/%2ms，库=%3/%4ms")
                  .arg(panel.pop.enabled)
                  .arg(panel.pop.durationMs)
                  .arg(defaults.pop.enabled)
                  .arg(defaults.pop.durationMs));
    }

    // 0) 侧栏不出横向滚动条：策略关掉，而且内容的最小宽度要塞得进视口
    {
        const int bodyMin = m_sidebar->widget()->minimumSizeHint().width();
        const int viewW = m_sidebar->viewport()->width();
        check(m_sidebar->horizontalScrollBarPolicy() == Qt::ScrollBarAlwaysOff && bodyMin <= viewW,
              "sidebar needs no horizontal scrollbar",
              QStringLiteral("min=%1 viewport=%2").arg(bodyMin).arg(viewW));
    }

    // 0) 快捷键都在：Ctrl+S 存盘 / Ctrl+R 重生成 / Ctrl+Z 撤销，且都是窗口级（焦点在哪都生效）
    {
        int saveShortcuts = 0;
        bool saveEnabled = false;
        bool saveWindowContext = false;
        for (QShortcut* shortcut : findChildren<QShortcut*>()) {
            if (shortcut->key() != QKeySequence(QKeySequence::Save))
                continue;
            ++saveShortcuts;
            saveEnabled = saveEnabled || shortcut->isEnabled();
            saveWindowContext = saveWindowContext || shortcut->context() == Qt::WindowShortcut;
        }
        check(saveShortcuts == 1 && saveEnabled && saveWindowContext, "Ctrl+S bound to save once",
              QStringLiteral("count=%1 enabled=%2 window=%3")
                  .arg(saveShortcuts)
                  .arg(saveEnabled)
                  .arg(saveWindowContext));
        check(m_saveButton->toolTip().contains(QStringLiteral("Ctrl+S"))
                  && m_generateButton->toolTip().contains(QStringLiteral("Ctrl+R")),
              "save/regenerate buttons advertise their shortcuts",
              m_saveButton->toolTip() + QStringLiteral(" | ") + m_generateButton->toolTip());
    }

    // 0) Ctrl+C：没有选中文字就复制 GIF（画廊 / 预览 / 正文框里只放光标都算），
    //    真有选中的文字时才交给控件自己复制
    {
        const auto sendCopy = [](QWidget* target) {
            target->setFocus(Qt::OtherFocusReason);  // 判定看的是焦点控件里选没选中，先把焦点真放上去
            QCoreApplication::processEvents();
            QKeyEvent press(QEvent::KeyPress, Qt::Key_C, Qt::ControlModifier);
            QApplication::sendEvent(target, &press);
            QCoreApplication::processEvents();
        };
        const auto sendKeyOnly = [](QWidget* target) {  // 焦点已经摆好，只发这一下按键
            QKeyEvent press(QEvent::KeyPress, Qt::Key_C, Qt::ControlModifier);
            QApplication::sendEvent(target, &press);
            QCoreApplication::processEvents();
        };
        const auto clipboardHasGif = [this, &check](const char* name, const QString& detail) {
            const QMimeData* mime = QApplication::clipboard()->mimeData();
            const QString path = mime && mime->hasUrls() && !mime->urls().isEmpty()
                                     ? mime->urls().first().toLocalFile()
                                     : QString();
            check(mime && mime->hasImage() && !mime->imageData().isNull() && !path.isEmpty()
                      && QFileInfo(path).size() == m_lastGif.size() && !m_preview->toastText().isEmpty(),
                  name, detail);
        };
        // 预览拿焦点：剪贴板里要同时有当前帧位图和那个 GIF 文件，并且顶上浮出提示
        QApplication::clipboard()->clear();
        m_preview->clearToast();
        sendCopy(m_preview);
        clipboardHasGif("Ctrl+C on preview copies frame plus gif file",
                        QStringLiteral("toast=%1").arg(m_preview->toastText()));

        // 正文框里选中一段 → 还是复制文字，不抢
        QApplication::clipboard()->setText(QStringLiteral("SENTINEL"));
        m_preview->clearToast();
        m_text->setFocus(Qt::OtherFocusReason);
        QCoreApplication::processEvents();
        m_text->selectAll();
        sendKeyOnly(m_text);
        check(QApplication::clipboard()->text() == m_text->toPlainText() && m_preview->toastText().isEmpty(),
              "Ctrl+C with a text selection still copies text",
              QStringLiteral("clip=\"%1\" toast=\"%2\"")
                  .arg(QApplication::clipboard()->text(), m_preview->toastText()));
        QTextCursor cursor = m_text->textCursor();  // 撤掉全选：下面要用“只放光标”的状态
        cursor.clearSelection();
        m_text->setTextCursor(cursor);

        // 正文框里没有选中（只是放着光标）→ 默认操作就是复制 GIF
        QApplication::clipboard()->clear();
        m_preview->clearToast();
        sendCopy(m_text);
        clipboardHasGif("Ctrl+C in the text box without a selection copies the gif",
                        QStringLiteral("toast=%1 sel=%2")
                            .arg(m_preview->toastText())
                            .arg(m_text->textCursor().hasSelection()));

        // 左栏画廊（图片预设）：列表里没有“选中文字”这回事 → 同样复制 GIF
        QApplication::clipboard()->clear();
        m_preview->clearToast();
        sendCopy(m_gallery);
        clipboardHasGif("Ctrl+C in the image gallery copies the gif",
                        QStringLiteral("toast=%1").arg(m_preview->toastText()));

        // 搜索框：没选中 → 复制 GIF；选中一段 → 复制那段文字
        QApplication::clipboard()->clear();
        m_preview->clearToast();
        sendCopy(m_imageSearch);
        clipboardHasGif("Ctrl+C in the empty search box copies the gif",
                        QStringLiteral("toast=%1").arg(m_preview->toastText()));
        QApplication::clipboard()->setText(QStringLiteral("SENTINEL"));
        m_preview->clearToast();
        m_imageSearch->setFocus(Qt::OtherFocusReason);
        QCoreApplication::processEvents();
        m_imageSearch->setText(QStringLiteral("通用"));
        m_imageSearch->selectAll();
        sendKeyOnly(m_imageSearch);
        check(QApplication::clipboard()->text() == QStringLiteral("通用") && m_preview->toastText().isEmpty(),
              "Ctrl+C with the search text selected copies the text",
              QStringLiteral("clip=\"%1\" toast=\"%2\"")
                  .arg(QApplication::clipboard()->text(), m_preview->toastText()));
        m_imageSearch->clear();
        m_preview->clearToast();

        // 数值框（QSpinBox / QDoubleSpinBox）：文字住在内部行编辑里，焦点却停在数值框身上，
        // 所以“选中了”这件事要绕过数值框去问那行编辑——这条就是防它又被当“没选中”而跑去复制 GIF
        auto* spin = m_fontSize;
        auto* spinEdit = spin->findChild<QLineEdit*>(QString(), Qt::FindDirectChildrenOnly);
        QApplication::clipboard()->clear();
        m_preview->clearToast();
        spin->setFocus(Qt::OtherFocusReason);  // 点进数值框会全选，先撤掉选中
        QCoreApplication::processEvents();
        if (spinEdit)
            spinEdit->deselect();
        sendKeyOnly(spin);
        clipboardHasGif("Ctrl+C in a spin box without a selection copies the gif",
                        QStringLiteral("toast=%1 sel=%2")
                            .arg(m_preview->toastText())
                            .arg(spinEdit && spinEdit->hasSelectedText()));

        QApplication::clipboard()->setText(QStringLiteral("SENTINEL"));
        m_preview->clearToast();
        spin->selectAll();
        sendKeyOnly(spin);
        check(spinEdit && spinEdit->hasSelectedText() && !spinEdit->text().isEmpty()
                  && QApplication::clipboard()->text() == spinEdit->text() && m_preview->toastText().isEmpty(),
              "Ctrl+C with the spin box text selected copies the text",
              QStringLiteral("clip=\"%1\" expect=\"%2\" toast=\"%3\"")
                  .arg(QApplication::clipboard()->text(), spinEdit ? spinEdit->text() : QString(),
                       m_preview->toastText()));

        // 双精度数值框走同一条路（它的行编辑还带前后缀，复制出来的就是屏幕上那串字）
        auto* dspin = m_lineSpacing;
        auto* dspinEdit = dspin->findChild<QLineEdit*>(QString(), Qt::FindDirectChildrenOnly);
        QApplication::clipboard()->setText(QStringLiteral("SENTINEL"));
        m_preview->clearToast();
        dspin->setFocus(Qt::OtherFocusReason);
        QCoreApplication::processEvents();
        dspin->selectAll();
        sendKeyOnly(dspin);
        check(dspinEdit && dspinEdit->hasSelectedText() && !dspinEdit->text().isEmpty()
                  && QApplication::clipboard()->text() == dspinEdit->text() && m_preview->toastText().isEmpty(),
              "Ctrl+C with the double spin box text selected copies the text",
              QStringLiteral("clip=\"%1\" expect=\"%2\" toast=\"%3\"")
                  .arg(QApplication::clipboard()->text(), dspinEdit ? dspinEdit->text() : QString(),
                       m_preview->toastText()));
        m_preview->clearToast();
    }

    // 1) 编辑只打脏标记，不立刻生成
    const int historyBefore = m_history.size();
    check(m_autoRefresh->isChecked(), "auto refresh on by default",
          QStringLiteral("checked=%1").arg(m_autoRefresh->isChecked()));

    // 1b) 滚轮不许抢焦点：数值框和下拉框都不能带 Qt::WheelFocus
    {
        const auto takesWheelFocus = [](const QWidget* w) {
            return (w->focusPolicy() & Qt::WheelFocus) == Qt::WheelFocus;
        };
        const auto spins = m_sidebar->findChildren<QAbstractSpinBox*>();
        int wheelFocusSpins = 0;
        for (QAbstractSpinBox* spin : spins) {
            if (takesWheelFocus(spin))
                ++wheelFocusSpins;
        }
        const auto combos = m_sidebar->findChildren<QComboBox*>();
        int wheelFocusCombos = 0;
        for (QComboBox* combo : combos) {
            if (takesWheelFocus(combo))
                ++wheelFocusCombos;
        }
        check(!spins.isEmpty() && wheelFocusSpins == 0, "no spin takes focus on wheel",
              QStringLiteral("%1/%2").arg(wheelFocusSpins).arg(spins.size()));
        check(!combos.isEmpty() && wheelFocusCombos == 0, "no combo takes focus on wheel",
              QStringLiteral("%1/%2").arg(wheelFocusCombos).arg(combos.size()));
    }
    m_text->setPlainText(QStringLiteral("SELFTEST"));
    check(m_dirty, "typing marks dirty", QStringLiteral("dirty=%1").arg(m_dirty));
    check(m_history.size() == historyBefore, "typing does not touch history",
          QStringLiteral("%1").arg(m_history.size()));

    // 2) 失焦提交：脏标记落地，并压入一档历史
    commitPending(false);
    check(!m_dirty, "commit clears dirty", QStringLiteral("dirty=%1").arg(m_dirty));
    check(m_history.size() == historyBefore + 1, "commit pushes history",
          QStringLiteral("%1 -> %2").arg(historyBefore).arg(m_history.size()));

    // 3) 撤销回上一档
    undo();
    check(m_text->toPlainText() == QStringLiteral("GG WP"), "undo restores text",
          m_text->toPlainText());
    check(!m_dirty, "undo leaves clean state", QStringLiteral("dirty=%1").arg(m_dirty));

    // 4) 重做回到 SELFTEST
    redo();
    check(m_text->toPlainText() == QStringLiteral("SELFTEST"), "redo replays text",
          m_text->toPlainText());

    // 5) 改一次再提交，重做分支应被截断
    m_text->setPlainText(QStringLiteral("BRANCH"));
    commitPending(false);
    check(m_cursor == m_history.size() - 1, "new commit truncates redo branch",
          QStringLiteral("cursor=%1 size=%2").arg(m_cursor).arg(m_history.size()));

    const auto wheel = [](QWidget* target, int dy) {
        const QPointF local(target->width() / 2.0, target->height() / 2.0);
        QWheelEvent ev(local, QPointF(target->mapToGlobal(local.toPoint())), QPoint(0, -dy),
                       QPoint(0, -dy), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(target, &ev);
    };

    // 6) 下拉：无论有没有焦点，滚轮都不许改选项
    m_preview->setFocus();
    const int originBefore = m_popOrigin->currentIndex();
    wheel(m_popOrigin, 120);
    check(m_popOrigin->currentIndex() == originBefore, "wheel never changes combo",
          QStringLiteral("%1 -> %2").arg(originBefore).arg(m_popOrigin->currentIndex()));

    // 7) 数值框没焦点：滚轮无效，也不打脏标记
    m_dirty = false;
    const int intervalBefore = m_charInterval->value();
    wheel(m_charInterval, 120);
    check(m_charInterval->value() == intervalBefore, "wheel ignored on unfocused spin",
          QStringLiteral("%1 -> %2").arg(intervalBefore).arg(m_charInterval->value()));
    check(!m_dirty, "ignored wheel leaves clean state", QStringLiteral("dirty=%1").arg(m_dirty));

    // 8) 数值框有焦点：滚轮可以改值，但不立刻重新生成（只打脏标记）
    //    焦点相关的用例要求窗口是活动窗口，否则 hasFocus() 永远为假，这时只跳过不判失败
    const int focusedBefore = m_charInterval->value();
    const double ratioBefore = m_contentW->value();
    int beforeFocusOut = m_history.size();
    if (!active) {
        ++skipped;
        printf("SKIP  focus cases: window is not active, hasFocus() would be false\n");
    } else {
        m_charInterval->setFocus();
        check(m_charInterval->hasFocus(), "spin can take focus",
              QStringLiteral("focus=%1").arg(m_charInterval->hasFocus()));
        wheel(m_charInterval, 120);
        check(m_charInterval->value() != focusedBefore, "wheel works on focused spin",
              QStringLiteral("%1 -> %2").arg(focusedBefore).arg(m_charInterval->value()));
        check(m_dirty, "focused wheel marks dirty", QStringLiteral("dirty=%1").arg(m_dirty));
        check(m_history.size() == m_cursor + 1, "focused wheel adds no history",
              QStringLiteral("cursor=%1 size=%2").arg(m_cursor).arg(m_history.size()));
    }

    // 9) 关掉“失焦自动刷新”后提交只清标记
    m_autoRefresh->setChecked(false);
    const QByteArray gifBefore = m_lastGif;  // 只改延迟时字节数不变，只能比内容
    m_charInterval->setValue(m_charInterval->value() + 30);
    commitPending(false);
    check(!m_dirty, "toggle-off commit clears dirty", QStringLiteral("dirty=%1").arg(m_dirty));
    check(m_lastGif == gifBefore, "toggle-off commit skips regeneration",
          QStringLiteral("size=%1").arg(m_lastGif.size()));
    m_autoRefresh->setChecked(true);
    commitPending(true);
    check(m_lastGif != gifBefore, "forced commit regenerates",
          QStringLiteral("size=%1 same=%2").arg(m_lastGif.size()).arg(m_lastGif == gifBefore));

    // 10) 双精度数值框：没焦点时滚轮无效（滚轮还会被 Qt 用来抢焦点，这也一并禁掉了）
    m_preview->setFocus();
    wheel(m_contentW, 120);
    check(qFuzzyCompare(m_contentW->value(), ratioBefore), "wheel ignored on unfocused double spin",
          QStringLiteral("%1 -> %2").arg(ratioBefore).arg(m_contentW->value()));
    check(!m_dirty, "ignored double-spin wheel leaves clean state", QStringLiteral("dirty=%1").arg(m_dirty));

    // 11) 双精度数值框拿到焦点后滚轮可以改值
    // 12) 从数值框失焦 → 提交并压入一档
    if (active) {
        m_contentW->setFocus();
        check(m_contentW->hasFocus(), "double spin can take focus",
              QStringLiteral("focus=%1").arg(m_contentW->hasFocus()));
        wheel(m_contentW, 120);
        check(!qFuzzyCompare(m_contentW->value(), ratioBefore), "wheel works on focused double spin",
              QStringLiteral("%1 -> %2").arg(ratioBefore).arg(m_contentW->value()));
        check(m_dirty, "focused double-spin wheel marks dirty", QStringLiteral("dirty=%1").arg(m_dirty));

        m_preview->setFocus();
        QCoreApplication::processEvents();
        check(!m_dirty, "focus-out commits pending edit", QStringLiteral("dirty=%1").arg(m_dirty));
        check(m_history.size() == beforeFocusOut + 1, "focus-out pushes history",
              QStringLiteral("%1 -> %2").arg(beforeFocusOut).arg(m_history.size()));
    } else {
        ++skipped;
    }

    // 13) 状态没变就不占新档（把同样的值再提交一遍）
    const int beforeSame = m_history.size();
    commitPending(true);
    check(m_history.size() == beforeSame, "identical state adds no history",
          QStringLiteral("%1 -> %2").arg(beforeSame).arg(m_history.size()));

    // 14) 预设导出/导入往返
    {
        const QString tempDir = QDir(QDir::tempPath()).filePath(QStringLiteral("ktype_uitest_presets"));
        QDir(tempDir).removeRecursively();
        m_presetDir = tempDir;

        ktype::Options written = collect();
        written.image = QStringLiteral("japan_down.png");  // 风格预设不管底图，故意设成非默认值来验
        written.text.fontSize = 42;
        written.text.color = QColor(200, 30, 40);
        written.text.autoWrap = false;
        written.text.font = QFont(QStringLiteral("Consolas"));
        written.layout.content = ktype::ContentBox{0.1, 0.2, 0.7, 0.5};
        written.layout.autoContent = false;
        written.layout.autoLeftAlign = false;
        written.timing.charIntervalMs = 65;
        written.timing.charIntervalsMs = QVector<int>{400, -1, 220};  // 正文 "GG WP" 有 4 个可见字
        written.timeline.enabled = true;
        written.timeline.vSpeedPxPerSec = 33;
        written.pop.enabled = true;
        written.pop.overshoot = 1.07;
        written.pop.origin = ktype::PopOrigin::BubbleBottomRight;
        written.output.paletteColors = 200;
        written.output.diffFrames = false;

        const QString presetContent = QStringLiteral("GG WP");
        const QString path = QDir(presetDirectory()).filePath(QStringLiteral("uitest.json"));
        QString error;
        check(savePresetFile(path, written, &error, presetContent), "preset file saved",
              error.isEmpty() ? path : error);

        // 文本在文件里、底图与排版区不在
        QJsonObject savedRoot;
        check(readPresetRoot(path, &savedRoot, &error), "preset file re-read", error);
        check(!savedRoot.contains(QStringLiteral("image")), "preset drops image", "root.image absent");
        check(!savedRoot.value(QStringLiteral("layout")).toObject().contains(QStringLiteral("content")),
              "preset drops content box", "layout.content absent");
        check(savedRoot.value(QStringLiteral("text")).toObject().value(QStringLiteral("content")).toString()
                  == presetContent,
              "preset keeps text content", presetContent);

        ktype::Options read;
        PresetText readText;
        const bool loaded = loadPresetFile(path, &read, &error, &readText);
        check(loaded, "preset file loaded", error.isEmpty() ? path : error);
        check(loaded && readText.specified && readText.value == presetContent,
              "preset returns text", readText.value);
        check(loaded && read.image.isEmpty(),
              "preset leaves image alone", read.image);
        check(loaded && qFuzzyCompare(read.layout.content.w, 1.0),
              "preset leaves content box alone", QString::number(read.layout.content.w));
        check(loaded && read.text.fontSize == 42, "preset keeps fontSize",
              QStringLiteral("%1").arg(read.text.fontSize));
        check(loaded && read.text.color == QColor(200, 30, 40), "preset keeps color",
              read.text.color.name());
        check(loaded && !read.text.autoWrap, "preset keeps autoWrap",
              QStringLiteral("%1").arg(read.text.autoWrap));
        check(loaded && read.text.font.family() == QStringLiteral("Consolas"), "preset keeps family",
              read.text.font.family());
        check(loaded && !read.layout.autoLeftAlign,
              "preset keeps autoLeftAlign", QStringLiteral("%1").arg(read.layout.autoLeftAlign));
        check(loaded && read.timing.charIntervalMs == 65, "preset keeps charIntervalMs",
              QStringLiteral("%1").arg(read.timing.charIntervalMs));
        check(loaded && read.timeline.enabled && read.timeline.vSpeedPxPerSec == 33,
              "preset keeps timeline", QStringLiteral("%1 %2").arg(read.timeline.enabled)
                                            .arg(read.timeline.vSpeedPxPerSec));
        check(loaded && read.pop.enabled && qFuzzyCompare(read.pop.overshoot, 1.07)
                  && read.pop.origin == ktype::PopOrigin::BubbleBottomRight,
              "preset keeps pop", QString::number(read.pop.overshoot));
        check(loaded && read.output.paletteColors == 200 && !read.output.diffFrames,
              "preset keeps output", QStringLiteral("%1").arg(read.output.paletteColors));

        // 坏输入不能崩，也不能悄悄成功
        check(!loadPresetFile(QDir(presetDirectory()).filePath(QStringLiteral("nope.json")),
                              &read, &error),
              "missing preset fails", "expected failure");
        const QString badPath = QDir(presetDirectory()).filePath(QStringLiteral("bad.json"));
        QFile badFile(badPath);
        if (badFile.open(QIODevice::WriteOnly)) {
            badFile.write("{\"hello\":1}");
            badFile.close();
        }
        check(!loadPresetFile(badPath, &read, &error), "json without fields fails",
              "expected failure");

        // 导入后算一次改动：压一档撤销，且能撤销回去。
        // 走真正的导入路径：以默认值为底把文件叠上去（文件里没 image/content，底图与范围应当不变）
        const int beforeImport = m_history.size();
        const QString textBeforeImport = m_text->toPlainText();
        const QString imageBefore = collect().image;
        const ktype::ContentBox boxBefore = collect().layout.content;
        ktype::Options imported;              // 导入是从默认值起叠，不是叠在面板现值上
        PresetText importedText;
        QStringList importWarnings;
        check(loadPresetFile(path, &imported, &error, &importedText, &importWarnings, textBeforeImport),
              "preset loads onto panel", error);
        check(importWarnings.isEmpty(), "no bogus rules in this preset",
              importWarnings.join(QLatin1Char('|')));
        imported.image = imageBefore;  // 底图不在风格预设里，得自己带过来（与 importPreset 同口径）
        imported.layout.content = boxBefore;
        applyOptionsFromPreset(imported, importedText, importWarnings);
        check(m_history.size() == beforeImport + 1, "import pushes one history",
              QStringLiteral("%1 -> %2").arg(beforeImport).arg(m_history.size()));
        check(!m_dirty, "import leaves clean state", QStringLiteral("dirty=%1").arg(m_dirty));
        check(m_text->toPlainText() == presetContent && collect().text.fontSize == 42,
              "import swaps text and params",
              QStringLiteral("text=%1 size=%2").arg(m_text->toPlainText()).arg(collect().text.fontSize));
        check(collect().image == imageBefore, "import leaves image alone",
              collect().image);
        check(qFuzzyCompare(collect().layout.content.w, boxBefore.w),
              "import leaves content box alone", QString::number(collect().layout.content.w));
        undo();
        check(m_text->toPlainText() == textBeforeImport && collect().image == imageBefore,
              "undo restores pre-import state",
              QStringLiteral("text=%1 image=%2").arg(m_text->toPlainText(), collect().image));

        QDir(tempDir).removeRecursively();
        m_presetDir = QStringLiteral("presets");
    }

    // 14b) 逐字间隔序号越界：只丢这一条，其余规则照旧生效，并且要报出来
    {
        ktype::Options base;
        QJsonObject root = optionsToJson(base, QString());
        QJsonObject textObj = root.value(QStringLiteral("text")).toObject();
        textObj.insert(QStringLiteral("content"), QStringLiteral("七转八起"));  // 4 个可见字
        root.insert(QStringLiteral("text"), textObj);
        QJsonObject timing = root.value(QStringLiteral("timing")).toObject();
        QJsonArray rules;
        rules.append(QJsonArray{1, 400});  // 转 → 有效
        rules.append(QJsonArray{9, 220});  // 越界 → 丢
        rules.append(QJsonArray{3, 30});   // 起 → 有效
        timing.insert(QStringLiteral("charIntervalRules"), rules);
        root.insert(QStringLiteral("timing"), timing);

        PresetText content;
        QStringList warnings;
        const ktype::Options patched = patchOptions(base, root, &content, &warnings, QString());
        check(content.specified && content.value == QStringLiteral("七转八起"), "patch reads text content",
              content.value);
        check(warnings.size() == 1 && warnings.first().contains(QStringLiteral("第 10 个字")),
              "out-of-range rule reported", warnings.join(QLatin1Char('|')));
        check(patched.timing.charIntervalsMs.size() == 4 && patched.timing.charIntervalsMs.at(1) == 400
                  && patched.timing.charIntervalsMs.at(3) == 30,
              "in-range rules survive", QStringLiteral("size=%1")
                                            .arg(patched.timing.charIntervalsMs.size()));

        // 文件里没写 content：拿面板上的文字（fallback）来校验
        QJsonObject noContent = root;
        QJsonObject textWithout = noContent.value(QStringLiteral("text")).toObject();
        textWithout.remove(QStringLiteral("content"));
        noContent.insert(QStringLiteral("text"), textWithout);
        PresetText absent;
        QStringList absentWarnings;
        patchOptions(ktype::Options(), noContent, &absent, &absentWarnings, QStringLiteral("GG"));
        check(!absent.specified, "absent content stays unspecified", "specified=1");
        check(absentWarnings.size() == 2, "fallback text used for validation",
              QStringLiteral("%1").arg(absentWarnings.size()));
    }

    // 14c) 会话：关窗时的整套状态写进 gui-config.json，下次读回来（含正文与气泡）
    {
        const QString dir = QDir(QDir::tempPath()).filePath(QStringLiteral("ktype_uitest_config"));
        QDir(dir).removeRecursively();
        QDir().mkpath(dir);
        const QString cfg = QDir(dir).filePath(QStringLiteral("gui-config.json"));

        ktype::Options session = collect();
        session.image = QStringLiteral("japan_down.png");
        session.layout.content = ktype::ContentBox{0.2, 0.1, 0.6, 0.4};
        session.text.fontSize = 33;
        session.timing.charIntervalsMs = QVector<int>{700};

        QString error;
        check(writeSessionToConfig(cfg, session, QStringLiteral("八下转个不"), QStringLiteral("日本·下"), &error),
              "session written", error);
        // 预设目录不再是可配置项，配置里不该再留这个键（老配置里有也无所谓，没人读了）
        check(!readConfigRoot(cfg).contains(QStringLiteral("presetDir")),
              "config no longer stores presetDir", cfg);

        ktype::Options restored;
        PresetText restoredText;
        QString restoredImageName;
        check(readSessionFromConfig(cfg, &restored, &restoredText, &restoredImageName, nullptr),
              "session read back", cfg);
        check(restoredText.value == QStringLiteral("八下转个不") && restored.text.fontSize == 33
                  && restored.image == QStringLiteral("japan_down.png")
                  && restoredImageName == QStringLiteral("日本·下")
                  && qFuzzyCompare(restored.layout.content.x, 0.2)
                  && qFuzzyCompare(restored.layout.content.h, 0.4)
                  && restored.timing.charIntervalsMs.value(0) == 700,
              "session roundtrip", QStringLiteral("text=%1 size=%2 image=%3 preset=%4")
                                       .arg(restoredText.value)
                                       .arg(restored.text.fontSize)
                                       .arg(restored.image, restoredImageName));

        // 第一次运行：没有 session 键，必须老实返回 false，别把默认值当“恢复”
        check(!readSessionFromConfig(QDir(dir).filePath(QStringLiteral("empty.json")), &restored,
                                     &restoredText, nullptr, nullptr),
              "missing session returns false", "expected false");
        // 真会话里若混进越界规则，也只丢那一条
        QJsonObject broken = sessionToJson(session, QStringLiteral("GG"), QString());
        QJsonObject brokenTiming = broken.value(QStringLiteral("timing")).toObject();
        // 注意不能写 QJsonArray{QJsonArray{5,100}}：单元素初始化列表会走拷贝构造，
        // 结果是个平坦数组 [5,100]，测的就不是“序号越界”了
        QJsonArray outsideRule;
        outsideRule.append(5);
        outsideRule.append(100);
        QJsonArray brokenRules;
        brokenRules.append(outsideRule);
        brokenTiming.insert(QStringLiteral("charIntervalRules"), brokenRules);
        broken.insert(QStringLiteral("timing"), brokenTiming);
        QStringList brokenWarnings;
        PresetText brokenText;
        const ktype::Options brokenOptions = patchOptions(ktype::Options(), broken, &brokenText,
                                                          &brokenWarnings, QString());
        check(brokenWarnings.size() == 1 && brokenOptions.timing.charIntervalsMs.isEmpty(),
              "session drops out-of-range rule", QStringLiteral("%1 %2")
                                                    .arg(brokenWarnings.size())
                                                    .arg(brokenOptions.timing.charIntervalsMs.size()));

        // 14c-2) 底图路径的可移植性：images/ 里的绝对路径写进去变裸名，老写法读出来也归一化
        {
            const QString inDir = QDir(imageDirectoryAbsolutePath()).filePath(QStringLiteral("japan_down.png"));
            const QString cfg2 = QDir(dir).filePath(QStringLiteral("gui-config2.json"));
            ktype::Options portable = session;
            portable.image = inDir;
            check(writeSessionToConfig(cfg2, portable, QStringLiteral("GG"), QString(), nullptr),
                  "session written with absolute image", cfg2);
            QJsonObject written = readConfigRoot(cfg2).value(QStringLiteral("session")).toObject();
            check(written.value(QStringLiteral("image")).toString() == QStringLiteral("japan_down.png"),
                  "session stores the bare name for an image inside images/",
                  written.value(QStringLiteral("image")).toString());

            // 老会话：:/pictures/x.png、旧目录写法、搬过家的绝对路径，都应归一化成裸名
            const QString movedDir = QDir(QDir::tempPath()).filePath(QStringLiteral("ktype_gone"));
            const QStringList legacy{QStringLiteral(":/pictures/japan_down.png"), QStringLiteral("pictures/japan_down.png"),
                                     QDir(movedDir).filePath(QStringLiteral("japan_down.png"))};
            for (const QString& old : legacy) {
                QJsonObject root;
                root.insert(QStringLiteral("version"), 1);
                QJsonObject sessionObj = sessionToJson(portable, QStringLiteral("GG"), QString());
                sessionObj.insert(QStringLiteral("image"), old);
                root.insert(QStringLiteral("session"), sessionObj);
                ktype::Options back;
                check(writeConfigRoot(cfg2, root, nullptr) && readSessionFromConfig(cfg2, &back, nullptr, nullptr, nullptr)
                          && back.image == QStringLiteral("japan_down.png"),
                      "legacy image path normalised", QStringLiteral("%1 -> %2").arg(old, back.image));
            }
            // 真找不到的路径原样留着（由 restoreSession 决定退回通用图）
            QJsonObject root;
            QJsonObject sessionObj = sessionToJson(portable, QStringLiteral("GG"), QString());
            sessionObj.insert(QStringLiteral("image"), QStringLiteral("nope.png"));
            root.insert(QStringLiteral("version"), 1);
            root.insert(QStringLiteral("session"), sessionObj);
            writeConfigRoot(cfg2, root, nullptr);
            ktype::Options missing;
            check(readSessionFromConfig(cfg2, &missing, nullptr, nullptr, nullptr)
                      && missing.image == QStringLiteral("nope.png"),
                  "unknown image path is kept as written", missing.image);
            QFile::remove(cfg2);
        }
        QDir(dir).removeRecursively();
    }

    // 14c-3) 三栏的宽度与折叠：跟会话分开存同一份 gui-config.json，缺字段就回默认（两栏都显示）
    {
        const QString dir = QDir(QDir::tempPath()).filePath(QStringLiteral("ktype_uitest_layout"));
        QDir(dir).removeRecursively();
        QDir().mkpath(dir);
        const QString cfg = QDir(dir).filePath(QStringLiteral("gui-config.json"));

        // 先有会话，再写 layout：写栏宽不能把“上次做到哪”冲掉
        check(writeSessionToConfig(cfg, collect(), QStringLiteral("GG"), QStringLiteral("日本·下"), nullptr),
              "session written before layout", cfg);
        check(writeLayoutToConfig(cfg, 312, 468, false, true), "layout written", cfg);
        check(readConfigRoot(cfg).contains(QStringLiteral("session")),
              "layout write keeps session", cfg);

        int leftWidth = 0;
        int rightWidth = 0;
        bool showLeft = false;
        bool showRight = false;
        check(readLayoutFromConfig(cfg, &leftWidth, &rightWidth, &showLeft, &showRight) && leftWidth == 312
                  && rightWidth == 468 && !showLeft && showRight,
              "layout roundtrip", QStringLiteral("%1 %2 %3 %4")
                                      .arg(leftWidth)
                                      .arg(rightWidth)
                                      .arg(showLeft)
                                      .arg(showRight));

        // 全新配置文件没有 layout 键：返回 false，调用方用默认值
        const QString empty = QDir(dir).filePath(QStringLiteral("empty.json"));
        check(!readLayoutFromConfig(empty, &leftWidth, &rightWidth, &showLeft, &showRight),
              "missing layout returns false", empty);
        QDir(dir).removeRecursively();
    }

    // 14d) 图片预设：单独 kind、单独目录；选中即换图换范围，导出的 json 能再读回来
    {
        rebuildImageGallery();
        // 厂图 5 张是基线，国别/通用那 14 条可增减，这里只要求“至少厂图那 5 个都在”
        check(m_imagePresets.size() >= 5, "shipped image presets load",
              QStringLiteral("%1 个 (%2)").arg(m_imagePresets.size()).arg(imageDirectoryPath()));
        bool allHaveImage = true;
        for (const ImagePreset& preset : m_imagePresets)
            allHaveImage = allHaveImage && !preset.image.isEmpty();
        check(allHaveImage, "image presets all carry an image", "empty image");

        int japan = -1;
        for (int i = 0; i < m_imagePresets.size(); ++i) {
            if (m_imagePresets.at(i).name == QStringLiteral("日本·下"))
                japan = i;
        }
        check(japan >= 0, "japan image preset found", QStringLiteral("%1").arg(japan));
        if (japan >= 0) {
            applyImagePresetIndex(japan);
            check(collect().image == QStringLiteral("japan_down.png")
                      && std::abs(collect().layout.content.w - 0.8925) < 1e-6
                      && !collect().layout.autoContent,
                  "image preset swaps image and box",
                  QStringLiteral("image=%1 w=%2").arg(collect().image).arg(collect().layout.content.w));
            check(std::abs(m_contentW->value() - 89.25) < 1e-6, "panel shows the preset box",
                  QStringLiteral("%1").arg(m_contentW->value()));
        }

        // “框出排版区”只是预览辅助线：点它不该重新生成
        m_dirty = false;
        m_showContent->click();
        QCoreApplication::processEvents();
        check(m_showContent->isChecked() && !m_dirty, "content overlay toggle leaves clean state",
              QStringLiteral("checked=%1 dirty=%2").arg(m_showContent->isChecked()).arg(m_dirty));
        m_showContent->click();

        // 尾巴朝上 / 朝右的图要换缩放原点：套预设 = 图、范围、原点一起换
        {
            int upPreset = -1;
            int mirrorUp = -1;
            int mirrorDown = -1;
            for (int i = 0; i < m_imagePresets.size(); ++i) {
                const ImagePreset& preset = m_imagePresets.at(i);
                if (preset.name == QStringLiteral("德国·上"))
                    upPreset = i;
                else if (preset.name == QStringLiteral("通用·上（镜像）"))
                    mirrorUp = i;
                else if (preset.name == QStringLiteral("通用·下（镜像）"))
                    mirrorDown = i;
            }
            if (upPreset >= 0) {
                // 期望值从预设自己读：这几张图的角本来就是调出来的，写死在测试里每次调图都得改代码
                const int want = m_imagePresets.at(upPreset).popOrigin;
                applyImagePresetIndex(upPreset);
                check(want >= 0 && int(collect().pop.origin) == want
                          && m_popOrigin->currentIndex() == want,
                      "top-tail preset applies its pop origin",
                      QStringLiteral("want=%1 origin=%2 combo=%3").arg(want).arg(int(collect().pop.origin)).arg(m_popOrigin->currentIndex()));
            }
            if (mirrorUp >= 0 && mirrorDown >= 0) {
                const int wantUp = m_imagePresets.at(mirrorUp).popOrigin;
                applyImagePresetIndex(mirrorUp);
                check(wantUp >= 0 && int(collect().pop.origin) == wantUp,
                      "mirrored preset applies its pop origin",
                      QStringLiteral("want=%1 origin=%2").arg(wantUp).arg(int(collect().pop.origin)));
                const int wantDown = m_imagePresets.at(mirrorDown).popOrigin;
                applyImagePresetIndex(mirrorDown);
                check(wantDown >= 0 && int(collect().pop.origin) == wantDown,
                      "mirrored bottom-tail preset applies its pop origin",
                      QStringLiteral("want=%1 origin=%2").arg(wantDown).arg(int(collect().pop.origin)));
            }
            // 手改原点 → 标签切成“自定义”（原点也算图片预设的一部分）
            if (upPreset >= 0) {
                applyImagePresetIndex(upPreset);
                check(!m_imagePresetCustom, "origin from preset keeps the label clean", "custom");
                m_popOrigin->setCurrentIndex(int(ktype::PopOrigin::CanvasCenter));
                QCoreApplication::processEvents();
                check(m_imagePresetCustom, "hand-tuned origin shows custom", "still matched");
                applyImagePresetIndex(japan >= 0 ? japan : 0);  // 收回默认（下摆，左下角）
            }
        }

        const QString dir = QDir(QDir::tempPath()).filePath(QStringLiteral("ktype_uitest_images"));
        QDir(dir).removeRecursively();
        const QString path = QDir(dir).filePath(QStringLiteral("我的底图.json"));
        QString error;
        check(saveImagePresetFile(path, QStringLiteral("我的底图"), QStringLiteral("germany_down.png"),
                                  ktype::ContentBox{0.1, 0.2, 0.5, 0.4}, &error),
              "image preset saved", error);
        ImagePreset readBack;
        check(loadImagePresetFile(path, &readBack, &error)
                  && readBack.name == QStringLiteral("我的底图")
                  && readBack.image == QStringLiteral("germany_down.png")
                  && std::abs(readBack.content.h - 0.4) < 1e-9,
              "image preset read back", error);
        // 风格预设不能冒充图片预设
        check(!loadImagePresetFile(QDir(presetDirectoryPath()).filePath(QStringLiteral("default.json")),
                                   &readBack, &error),
              "style preset rejected as image preset", "expected rejection");
        QDir(dir).removeRecursively();
    }

    // 14e) 会话恢复走真路径：关窗存档 → 启动读回（含底图与排版区）。
    //      借用真实的 gui-config.json，测完原样写回去，不留痕。
    {
        const QString cfg = configFilePath();
        QFile backup(cfg);
        QByteArray original;
        const bool hadConfig = backup.exists() && backup.open(QIODevice::ReadOnly);
        if (hadConfig) {
            original = backup.readAll();
            backup.close();
        }

        ktype::Options session;
        session.image = QStringLiteral("japan_down.png");
        session.layout.content = ktype::ContentBox{0.05, 0.07, 0.8, 0.5};
        session.text.fontSize = 29;
        QString error;
        writeSessionToConfig(cfg, session, QStringLiteral("恢复底图ABC"), QStringLiteral("日本·下"), &error);

        m_imagePath.clear();
        m_persistSession = true;
        restoreSession();
        m_persistSession = false;
        check(m_text->toPlainText() == QStringLiteral("恢复底图ABC")
                  && collect().image == QStringLiteral("japan_down.png")
                  && std::abs(collect().layout.content.h - 0.5) < 1e-6
                  && collect().text.fontSize == 29,
              "session restores image and box",
              QStringLiteral("text=%1 image=%2 h=%3")
                  .arg(m_text->toPlainText(), collect().image)
                  .arg(collect().layout.content.h));
        // 会话里的框被手改过（跟“日本”预设的框不一样）→ 标签显示“自定义”，不再顶着预设名
        check(m_gallery->currentPreset() < 0
                  && currentImagePresetName() == QStringLiteral("自定义"),
              "session with a hand-tuned box shows custom",
              QStringLiteral("index=%1 name=%2")
                  .arg(m_gallery->currentPreset())
                  .arg(currentImagePresetName()));

        // 会话指着已经删掉的图（单图版预设 german.png 那种）：退回内置通用图，并留一句说明
        {
            check(!QImage(findImageFile(QString())).isNull(),
                  "empty image falls back to a loadable built-in bubble",
                  findImageFile(QString()));
            ktype::Options gone;
            gone.image = QStringLiteral("germany.png");  // 早就删了
            writeSessionToConfig(cfg, gone, QStringLiteral("缺图ABC"), QString(), &error);
            m_imagePath.clear();
            m_lostImageNote.clear();
            m_persistSession = true;
            restoreSession();
            m_persistSession = false;
            check(collect().image.isEmpty() && !m_lostImageNote.isEmpty()
                      && m_text->toPlainText() == QStringLiteral("缺图ABC"),
                  "session with a deleted image falls back to the built-in bubble",
                  QStringLiteral("image=\"%1\" note=%2")
                      .arg(collect().image, m_lostImageNote));
            m_lostImageNote.clear();
        }

        QFile restore(cfg);
        if (hadConfig && restore.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            restore.write(original);
            restore.close();
        } else {
            QFile::remove(cfg);
        }
    }

    // 14e) “自定义”只是显示：列表里没有这一项，手改哪半就变哪半
    {
        m_presetCustom = false;
        m_imagePresetCustom = false;
        rebuildPresetCombo(QStringLiteral("默认"));
        rebuildImageGallery();
        int japan = -1;
        for (int i = 0; i < m_imagePresets.size(); ++i) {
            if (m_imagePresets.at(i).name == QStringLiteral("日本·下"))
                japan = i;
        }
        const bool haveJapan = japan >= 0;
        if (haveJapan)
            applyImagePresetIndex(japan);
        check(haveJapan && currentImagePresetName() == QStringLiteral("日本·下")
                  && !m_imagePresetCustom && m_gallery->count() == m_imagePresets.size(),
              "image preset starts out named, no extra item",
              QStringLiteral("name=%1 rows=%2 items=%3")
                  .arg(currentImagePresetName())
                  .arg(m_gallery->count())
                  .arg(m_imagePresets.size()));

        // 换图的入口收进“新建…”，和导入/导出排在同一条（这一排在左栏的图片预设组里）
        {
            QStringList rowButtons;
            for (const QPushButton* button : m_imagePanel->findChildren<QPushButton*>()) {
                const QString text = button->text();
                if (text == QStringLiteral("新建…") || text == QStringLiteral("导入…")
                    || text == QStringLiteral("导出…") || text == QStringLiteral("…"))
                    rowButtons << text;
            }
            check(rowButtons.contains(QStringLiteral("新建…"))
                      && !rowButtons.contains(QStringLiteral("…")),
                  "new-image entry moved into the 新建 button", rowButtons.join(QLatin1Char('|')));
        }

        // 图的完整路径现在只挂在提示上：画廊那一项 + 状态行
        const QString infoText = m_gallery->currentItem() ? m_gallery->currentItem()->toolTip()
                                                          : QString();
        check(infoText.contains(QStringLiteral("\\images\\"))
                  && infoText.contains(QStringLiteral("×")),
              "image tooltip shows the full path", infoText);

        // 手改一个百分比框 → 图片预设变自定义；选项预设不受影响
        const int styleBefore = m_preset->currentIndex();
        const bool styleCustomBefore = m_presetCustom;
        m_contentW->setValue(m_contentW->value() - 3.0);
        QCoreApplication::processEvents();
        check(m_imagePresetCustom && m_gallery->currentPreset() < 0
                  && currentImagePresetName() == QStringLiteral("自定义"),
              "hand-tuned box turns the image preset into custom",
              QStringLiteral("index=%1 name=%2")
                  .arg(m_gallery->currentPreset())
                  .arg(currentImagePresetName()));
        check(m_presetCustom == styleCustomBefore && m_preset->currentIndex() == styleBefore,
              "box change leaves the option preset alone",
              QStringLiteral("custom=%1 index=%2").arg(m_presetCustom).arg(m_preset->currentIndex()));

        // 再选一次日本·下 → 名字回来
        if (haveJapan) {
            applyImagePresetIndex(japan);
            check(!m_imagePresetCustom && currentImagePresetName() == QStringLiteral("日本·下"),
                  "re-applying the image preset restores its name",
                  currentImagePresetName());
        }

        // 手改一个节奏参数 → 选项预设变自定义；图片预设不受影响
        m_charInterval->setValue(m_charInterval->value() + 7);
        QCoreApplication::processEvents();
        check(m_presetCustom && m_preset->currentIndex() < 0
                  && m_preset->placeholderText() == QStringLiteral("自定义"),
              "hand-tuned option turns the option preset into custom",
              QStringLiteral("index=%1 text=%2")
                  .arg(m_preset->currentIndex())
                  .arg(m_preset->placeholderText()));
        check(!m_imagePresetCustom && currentImagePresetName() == QStringLiteral("日本·下"),
              "option change leaves the image preset alone", currentImagePresetName());

        // 套回“默认” → 名字回来
        applyPreset(0);
        check(!m_presetCustom && m_preset->currentIndex() == 0
                  && m_preset->currentText() == QStringLiteral("默认"),
              "applying a preset restores its name", m_preset->currentText());
    }

    // 14f) 图片预设导入：复制进目录 + 套用，复制完在列表里能再选到
    {
        const QString srcDir = QDir(QDir::tempPath()).filePath(QStringLiteral("ktype_uitest_import"));
        QDir(srcDir).removeRecursively();
        QDir().mkpath(srcDir);
        const QString src = QDir(srcDir).filePath(QStringLiteral("导入测试.json"));
        QString error;
        check(saveImagePresetFile(src, QStringLiteral("导入测试"), QStringLiteral("germany_down.png"),
                                  ktype::ContentBox{0.12, 0.22, 0.5, 0.33}, &error),
              "import source written", error);

        const QString target = QDir(imageDirectoryPath()).filePath(QStringLiteral("导入测试.json"));
        QFile::remove(target);
        check(importImagePresetFromFile(src, &error) && QFileInfo::exists(target),
              "image preset imported and copied", error.isEmpty() ? target : error);
        const ktype::Options after = collect();
        check(currentImagePresetName() == QStringLiteral("导入测试") && !m_imagePresetCustom
                  && after.image == QStringLiteral("germany_down.png")
                  && std::abs(after.layout.content.w - 0.5) < 1e-6,
              "import applies the imported preset",
              QStringLiteral("name=%1 image=%2 w=%3")
                  .arg(currentImagePresetName(), after.image)
                  .arg(after.layout.content.w));

        // 图要跟着 json 一起进来：源目录里“json + png”并排放着，导入后 json 的 image 要变成裸名，
        // png 要落在 images/ 里（换台机器也能用）
        const QString srcPng = QDir(srcDir).filePath(QStringLiteral("copytest.png"));
        QFile::remove(srcPng);
        const bool pngCopied = QFile::copy(QDir(imageDirectoryPath()).filePath(QStringLiteral("germany_down.png")),
                                           srcPng);
        const QString pairJson = QDir(srcDir).filePath(QStringLiteral("带图测试.json"));
        check(pngCopied
                  && saveImagePresetFile(pairJson, QStringLiteral("带图测试"), QStringLiteral("copytest.png"),
                                         ktype::ContentBox{0.1, 0.1, 0.4, 0.4}, &error)
                  && importImagePresetFromFile(pairJson, &error),
              "import carries the png along", error);
        const QString landedPng = QDir(imageDirectoryPath()).filePath(QStringLiteral("copytest.png"));
        {
            QFile readBack(QDir(imageDirectoryPath()).filePath(QStringLiteral("带图测试.json")));
            QJsonObject root;
            if (readBack.open(QIODevice::ReadOnly))
                root = QJsonDocument::fromJson(readBack.readAll()).object();
            check(QFileInfo::exists(landedPng) && root.value(QStringLiteral("image")).toString() == QStringLiteral("copytest.png"),
                  "imported preset points at the bare png name",
                  QStringLiteral("png=%1 image=%2")
                      .arg(QFileInfo::exists(landedPng))
                      .arg(root.value(QStringLiteral("image")).toString()));
        }
        QFile::remove(landedPng);
        QFile::remove(QDir(imageDirectoryPath()).filePath(QStringLiteral("带图测试.json")));

        // 图真的找不到时要报错，而不是悄悄存个空壳
        const QString missingJson = QDir(srcDir).filePath(QStringLiteral("缺图.json"));
        check(saveImagePresetFile(missingJson, QStringLiteral("缺图"), QStringLiteral("nope.png"),
                                  ktype::ContentBox{0.1, 0.1, 0.4, 0.4}, &error)
                  && !importImagePresetFromFile(missingJson, &error),
              "import refuses a preset whose image is missing", error);

        // 不是图片预设的 json 要被拒
        const QString wrong = QDir(srcDir).filePath(QStringLiteral("wrong.json"));
        QFile bad(wrong);
        if (bad.open(QIODevice::WriteOnly)) {
            bad.write("{\"kind\":\"ktype-emoji-preset\",\"name\":\"x\"}");
            bad.close();
        }
        check(!importImagePresetFromFile(wrong, &error), "import rejects a non image preset", error);

        QFile::remove(target);
        QDir(srcDir).removeRecursively();
        rebuildImageGallery();
    }

    // 14g) 点开下拉框会重扫目录：运行期间丢进目录的 json，展开那一刻就出现
    {
        const QString dir = presetDirectoryPath();
        const QString styleFile = QDir(dir).filePath(QStringLiteral("uitest_rescan.json"));
        const int styleBefore = m_preset->count();
        {
            QFile file(styleFile);
            if (file.open(QIODevice::WriteOnly)) {
                file.write("{\"kind\":\"ktype-emoji-preset\",\"version\":1,\"name\":\"临时风格\"}");
                file.close();
            }
        }
        m_preset->showPopup();
        QCoreApplication::processEvents();
        m_preset->hidePopup();
        bool styleSeen = false;
        for (int i = 0; i < m_presets.size(); ++i)
            styleSeen = styleSeen || m_presets.at(i).name == QStringLiteral("临时风格");
        check(styleSeen && m_preset->count() == styleBefore + 1,
              "opening the preset list rescans the folder",
              QStringLiteral("count %1 -> %2, seen=%3").arg(styleBefore).arg(m_preset->count())
                  .arg(styleSeen));
        QFile::remove(styleFile);

        const QString imageFile = QDir(imageDirectoryPath()).filePath(QStringLiteral("uitest_rescan.json"));
        const int imageBefore = m_gallery->count();
        {
            QFile file(imageFile);
            if (file.open(QIODevice::WriteOnly)) {
                file.write("{\"kind\":\"ktype-emoji-image-preset\",\"version\":1,\"name\":\"临时图\","
                           "\"image\":\"germany_down.png\",\"content\":{\"x\":0.1,\"y\":0.1,\"w\":0.5,\"h\":0.5}}");
                file.close();
            }
        }
        m_galleryRefresh->click();
        check(m_gallery->count() == imageBefore + 1,
              "the gallery refresh button rescans the folder",
              QStringLiteral("count %1 -> %2").arg(imageBefore).arg(m_gallery->count()));

        // json 在、图没了（只删了 png）：整条跳过，别在画廊里留个点开就报错的空壳
        {
            const QString orphanJson =
                QDir(imageDirectoryPath()).filePath(QStringLiteral("uitest_orphan.json"));
            QFile file(orphanJson);
            if (file.open(QIODevice::WriteOnly)) {
                file.write("{\"kind\":\"ktype-emoji-image-preset\",\"version\":1,\"name\":\"孤儿\","
                           "\"image\":\"nope_missing.png\",\"content\":{\"x\":0.1,\"y\":0.1,\"w\":0.5,\"h\":0.5}}");
                file.close();
            }
            m_galleryRefresh->click();
            bool orphanSeen = false;
            for (const ImagePreset& preset : m_imagePresets)
                orphanSeen = orphanSeen || preset.name == QStringLiteral("孤儿");
            check(!orphanSeen && m_gallery->count() == imageBefore + 1,
                  "json whose png is gone is skipped",
                  QStringLiteral("seen=%1 count=%2 expect=%3")
                      .arg(orphanSeen)
                      .arg(m_gallery->count())
                      .arg(imageBefore + 1));
            QFile::remove(orphanJson);
        }

        // 搜索只做显隐：命中 1 项、其余隐藏；清空后全回来，项数一项不差
        m_imageSearch->setText(QStringLiteral("临时图"));
        QCoreApplication::processEvents();
        check(m_gallery->hiddenCount() == m_gallery->count() - 1,
              "search hides the non matching presets",
              QStringLiteral("hidden=%1 total=%2").arg(m_gallery->hiddenCount()).arg(m_gallery->count()));
        m_imageSearch->clear();
        QCoreApplication::processEvents();
        check(m_gallery->hiddenCount() == 0, "clearing the search shows every preset",
              QStringLiteral("hidden=%1").arg(m_gallery->hiddenCount()));
        QFile::remove(imageFile);

        m_presetCustom = true;  // 上面两次重扫后选中项按名字保留，这里顺手恢复成一个确定状态
        rebuildPresetCombo();
        rebuildImageGallery();
    }

    // 15) 出厂只有一个空预设：presets/default.json 只写 kind/name，
    //     套用它等于“一切回到库默认值”——未说明的字段不再保留面板现值
    {
        m_presetDir = QStringLiteral("presets");
        rebuildPresetCombo();
        check(m_presets.size() == 1 && m_presets.at(0).name == QStringLiteral("默认"),
              "shipped preset dir holds one empty preset",
              QStringLiteral("%1 项 (%2)").arg(m_presets.size()).arg(presetDirectoryPath()));

        // 先把面板拧成一套“跟默认全不一样”的样子
        ktype::Options wild = collect();
        wild.pop.enabled = true;
        wild.pop.durationMs = 870;
        wild.text.fontSize = 44;
        wild.text.autoWrap = false;
        wild.timing.charIntervalMs = 33;
        wild.timeline.enabled = true;
        wild.layout.content = ktype::ContentBox{0.15, 0.2, 0.5, 0.3};
        wild.output.paletteColors = 128;
        wild.image = QStringLiteral("soviet.png");
        applyOptionsFromPreset(wild, PresetText{true, QStringLiteral("乱调过的词")});
        check(m_text->toPlainText() == QStringLiteral("乱调过的词") && collect().text.fontSize == 44,
              "wild state applied", m_text->toPlainText());

        applyPreset(0);
        const ktype::Options reset = collect();
        const ktype::Options d;
        check(reset.pop.enabled == d.pop.enabled && reset.pop.durationMs == d.pop.durationMs
                  && reset.text.fontSize == d.text.fontSize && reset.text.autoWrap == d.text.autoWrap
                  && reset.timing.charIntervalMs == d.timing.charIntervalMs
                  && reset.timeline.enabled == d.timeline.enabled
                  && reset.layout.autoLeftAlign
                  && reset.output.paletteColors == d.output.paletteColors,
              "empty preset resets everything to library defaults",
              QStringLiteral("pop=%1/%2ms size=%3 palette=%4")
                  .arg(reset.pop.enabled)
                  .arg(reset.pop.durationMs)
                  .arg(reset.text.fontSize)
                  .arg(reset.output.paletteColors));
        check(m_text->toPlainText() == defaultMessageText(), "empty preset restores default text",
              m_text->toPlainText());
        check(reset.image == QStringLiteral("soviet.png")
                  && qFuzzyCompare(reset.layout.content.w, 0.5),
              "empty preset keeps image and content box",
              QStringLiteral("image=%1 w=%2").arg(reset.image).arg(reset.layout.content.w));
    }

    // 16) 预设目录与预设标记：只认带 kind 的 json，同一个显示名出现在两个文件里时两条都列、标文件名
    {
        const QString tempDir = QDir(QDir::tempPath()).filePath(QStringLiteral("ktype_uitest_presets2"));
        QDir(tempDir).removeRecursively();
        QDir().mkpath(tempDir);
        m_presetDir = tempDir;

        ktype::Options mine = collect();
        mine.timing.charIntervalMs = 321;
        QString error;
        const QString minePath = QDir(tempDir).filePath(QStringLiteral("我的.json"));
        check(savePresetFile(minePath, mine, &error), "preset file saved", error);

        QJsonObject root;
        check(readPresetRoot(minePath, &root, &error) && isPresetRoot(root), "json carries preset marker",
              root.value(QStringLiteral("kind")).toString());

        // 没有标记的 json：扫描跳过，导入拒绝
        const QString strayPath = QDir(tempDir).filePath(QStringLiteral("别的工具.json"));
        QFile stray(strayPath);
        if (stray.open(QIODevice::WriteOnly)) {
            stray.write("{\"timing\":{\"charIntervalMs\":1}}");
            stray.close();
        }
        int ignored = 0;
        const QVector<PresetEntry> scanned = collectPresetEntries(tempDir, &ignored);
        bool strayListed = false;
        for (const PresetEntry& entry : scanned) {
            if (entry.source.endsWith(QStringLiteral("别的工具.json")))
                strayListed = true;
        }
        check(!strayListed, "unmarked json not listed", QStringLiteral("listed=%1").arg(strayListed));
        check(ignored == 1, "unmarked json counted as skipped", QStringLiteral("%1 个").arg(ignored));
        ktype::Options reject = collect();
        check(!loadPresetFile(strayPath, &reject, &error), "unmarked json rejected on import", error);

        // 同一个显示名写进两个文件：两条都列出来，label 里带文件名区分
        const auto writeNamedPreset = [&](const QString& fileName, const QString& displayName) {
            QJsonObject body;
            body.insert(QStringLiteral("kind"), QLatin1String(kPresetKind));
            body.insert(QStringLiteral("version"), 1);
            body.insert(QStringLiteral("name"), displayName);
            body.insert(QStringLiteral("order"), 70);
            QJsonObject timing;
            timing.insert(QStringLiteral("charIntervalMs"), 321);
            body.insert(QStringLiteral("timing"), timing);
            QFile out(QDir(tempDir).filePath(fileName));
            if (!out.open(QIODevice::WriteOnly))
                return false;
            out.write(QJsonDocument(body).toJson());
            return true;
        };
        check(writeNamedPreset(QStringLiteral("甲.json"), QStringLiteral("同名预设"))
                  && writeNamedPreset(QStringLiteral("乙.json"), QStringLiteral("同名预设")),
              "two files with one display name", QStringLiteral("写文件失败"));
        rebuildPresetCombo();
        int sameName = 0;
        QStringList labels;
        for (const PresetEntry& entry : m_presets) {
            if (entry.name == QStringLiteral("同名预设")) {
                ++sameName;
                labels << entry.label;
            }
        }
        check(sameName == 2, "duplicate names both listed", QStringLiteral("%1 条").arg(sameName));
        check(labels.contains(QStringLiteral("同名预设（甲.json）"))
                  && labels.contains(QStringLiteral("同名预设（乙.json）")),
              "ambiguous label carries file name", labels.join(QLatin1Char('|')));

        // “预设目录”整行已删：既没有可编辑的路径框，也没有“…”和“默认”按钮
        bool dirRowFound = false;
        for (const QLabel* label : m_sidebar->findChildren<QLabel*>()) {
            if (label->text().contains(QStringLiteral("预设目录")))
                dirRowFound = true;
        }
        for (const QLineEdit* edit : m_sidebar->findChildren<QLineEdit*>()) {
            if (edit->text().endsWith(QStringLiteral("presets"), Qt::CaseInsensitive))
                dirRowFound = true;
        }
        check(!dirRowFound, "preset dir row removed", QStringLiteral("found=%1").arg(dirRowFound));

        QDir(tempDir).removeRecursively();
        rebuildPresetCombo(QStringLiteral("默认"));
    }

    // 17) 界面上不再有“底图目录”
    {
        bool found = false;
        const auto labels = m_sidebar->findChildren<QLabel*>();
        for (const QLabel* label : labels) {
            if (label->text().contains(QStringLiteral("底图目录")))
                found = true;
        }
        check(!found, "picture dir row removed", QStringLiteral("found=%1").arg(found));
    }

    // 18) 预设目录为空 / 不存在：下拉框置灰，套用空转，不崩（默认预设不再编进 exe，所以这是合法状态）
    {
        const QString emptyDir = QDir(QDir::tempPath()).filePath(QStringLiteral("ktype_uitest_empty"));
        QDir(emptyDir).removeRecursively();
        QDir().mkpath(emptyDir);
        m_presetDir = emptyDir;
        rebuildPresetCombo();
        check(m_presets.isEmpty(), "empty preset dir lists nothing",
              QStringLiteral("%1 项").arg(m_presets.size()));
        check(!m_preset->isEnabled(), "empty preset combo disabled",
              QStringLiteral("enabled=%1").arg(m_preset->isEnabled()));
        const QString keyBefore = stateKey(stateFromUi());
        applyPreset(0);   // 越界
        applyPreset(7);
        check(stateKey(stateFromUi()) == keyBefore, "apply on empty list is a no-op",
              QStringLiteral("changed"));

        const QString goneDir = QDir(QDir::tempPath()).filePath(QStringLiteral("ktype_uitest_gone"));
        QDir(goneDir).removeRecursively();
        m_presetDir = goneDir;
        rebuildPresetCombo();
        check(m_presets.isEmpty(), "missing preset dir lists nothing",
              QStringLiteral("%1 项").arg(m_presets.size()));

        m_presetDir = QStringLiteral("presets");
        rebuildPresetCombo(QStringLiteral("默认（弹窗 600ms）"));
        check(m_preset->isEnabled() && !m_presets.isEmpty(), "preset combo recovers",
              QStringLiteral("%1 项").arg(m_presets.size()));
    }

    // 19) 逐字间隔挂在字符上：写入 / 读出 / 剪尾
    {
        m_text->setPlainText(QStringLiteral("abcde"));
        m_text->setCharIntervals({-1, -1, 250, -1, -1});
        check(m_text->intervalAtVisibleIndex(2) == 250, "interval stored on character",
              QStringLiteral("%1").arg(m_text->intervalAtVisibleIndex(2)));
        const QVector<int> readBack = m_text->charIntervals();
        check(readBack == QVector<int>({-1, -1, 250}), "charIntervals trims trailing defaults",
              QStringLiteral("size=%1").arg(readBack.size()));
        check(m_text->visibleCharacters().size() == 5, "visible characters counted",
              QStringLiteral("%1").arg(m_text->visibleCharacters().size()));

        // 空格与换行不占序号
        m_text->setPlainText(QStringLiteral("a b\nc"));
        check(m_text->visibleCharacters().size() == 3, "spaces do not take an index",
              QStringLiteral("%1").arg(m_text->visibleCharacters().size()));

        // “标出”是黄色高亮，而且是视图装饰（ExtraSelection），不该写进文档
        m_text->setPlainText(QStringLiteral("abc"));
        m_text->setCharIntervals({-1, 200});
        m_text->setMarkersVisible(true);
        const QList<QTextEdit::ExtraSelection> marks = m_text->extraSelections();
        check(marks.size() == 1, "marker highlights only tagged characters",
              QStringLiteral("%1 条").arg(marks.size()));
        if (marks.size() == 1) {
            check(marks.at(0).format.background().color() == QColor(255, 221, 87),
                  "marker colour is yellow", marks.at(0).format.background().color().name());
            check(marks.at(0).cursor.selectionStart() == m_text->visibleCharacters().at(1).position,
                  "marker sits on the tagged character",
                  QStringLiteral("%1").arg(marks.at(0).cursor.selectionStart()));
        }
        QTextCursor probe(m_text->document());
        probe.setPosition(m_text->visibleCharacters().at(1).position + 1);
        check(probe.charFormat().background().style() == Qt::NoBrush,
              "marker leaves the document format untouched",
              QStringLiteral("%1").arg(int(probe.charFormat().background().style())));
        m_text->setMarkersVisible(false);
        check(m_text->extraSelections().isEmpty(), "markers off clears highlights",
              QStringLiteral("%1 条").arg(m_text->extraSelections().size()));
        // 打字后记号要跟着重画
        m_text->setMarkersVisible(true);
        QTextCursor typist(m_text->document());
        typist.setPosition(0);
        typist.insertText(QStringLiteral("x"));
        check(m_text->extraSelections().size() == 1
                  && m_text->extraSelections().at(0).cursor.selectionStart()
                         == m_text->visibleCharacters().at(2).position,
              "marker follows the character while typing",
              QStringLiteral("%1 条").arg(m_text->extraSelections().size()));
    }

    // 20) 编辑文字时，没说删就还在：插入 / 替换都保留
    {
        m_text->setPlainText(QStringLiteral("abc"));
        m_text->setCharIntervals({-1, -1, 250});
        QTextCursor cursor(m_text->document());
        cursor.setPosition(0);
        cursor.insertText(QStringLiteral("xy"));  // 'c' 从第 3 个字变成第 5 个字
        check(m_text->intervalAtVisibleIndex(4) == 250, "interval follows the character when text is inserted",
              QStringLiteral("%1").arg(m_text->intervalAtVisibleIndex(4)));
        // 把 'c' 换成 'd'（同一段 range）：间隔跟着格式走，保留
        QTextCursor replace(m_text->document());
        const int position = m_text->visibleCharacters().at(4).position;
        replace.setPosition(position);
        replace.setPosition(position + 1, QTextCursor::KeepAnchor);
        replace.insertText(QStringLiteral("d"));
        check(m_text->intervalAtVisibleIndex(4) == 250, "interval survives replacing the character",
              QStringLiteral("%1").arg(m_text->intervalAtVisibleIndex(4)));
        // 删掉这个字，规则也就没了
        QTextCursor drop(m_text->document());
        drop.setPosition(position);
        drop.setPosition(position + 1, QTextCursor::KeepAnchor);
        drop.removeSelectedText();
        check(m_text->charIntervals().isEmpty(), "deleting the character drops its rule",
              QStringLiteral("%1 条").arg(m_text->charIntervals().size()));
    }

    // 21) collect() 与表格联动
    {
        m_text->setPlainText(QStringLiteral("一二三"));
        m_text->setCharIntervals({-1, 400, -1});
        refreshRuleTable();
        check(m_ruleTable->rowCount() == 1, "rule table lists one rule",
              QStringLiteral("%1 行").arg(m_ruleTable->rowCount()));
        check(collect().timing.charIntervalsMs == QVector<int>({-1, 400}),
              "collect carries character intervals into Options", QStringLiteral("collect"));
        const QString withRule = stateKey(stateFromUi());
        m_text->setCharIntervals({});
        refreshRuleTable();
        check(m_ruleTable->rowCount() == 0, "clearing rules empties the table",
              QStringLiteral("%1 行").arg(m_ruleTable->rowCount()));
        check(stateKey(stateFromUi()) != withRule, "state key tracks character intervals",
              QStringLiteral("key unchanged"));

        // 上下文标签：方括号标目标字，总长最多 5 个字，切掉的一头用 … 补
        const auto labelOf = [](const QString& text, int index) {
            IntervalTextEdit probe;
            probe.setPlainText(text);
            return ruleContextLabel(probe.visibleCharacters(), index);
        };
        check(labelOf(QStringLiteral("abc"), 1) == QStringLiteral("a[b]c"), "context label keeps neighbours",
              labelOf(QStringLiteral("abc"), 1));
        check(labelOf(QStringLiteral("七上八下转"), 4) == QStringLiteral("七上八下[转]"),
              "context label borrows from the left when the tail is short",
              labelOf(QStringLiteral("七上八下转"), 4));
        check(labelOf(QStringLiteral("一二三四五六七"), 3) == QStringLiteral("…二三[四]五六…"),
              "context label peek", labelOf(QStringLiteral("一二三四五六七"), 3));
        check(labelOf(QStringLiteral("转"), 0) == QStringLiteral("[转]"), "single character context",
              labelOf(QStringLiteral("转"), 0));
    }

    // 22) 预设 JSON：稀疏对 [[字序号, 毫秒, 字符]]，0 起、可空、可夹紧
    {
        const QString dir = QDir(QDir::tempPath()).filePath(QStringLiteral("ktype_uitest_rules"));
        QDir(dir).removeRecursively();
        QDir().mkpath(dir);
        const QString path = QDir(dir).filePath(QStringLiteral("rules.json"));

        ktype::Options mine = collect();
        mine.timing.charIntervalsMs = QVector<int>({-1, -1, 250});
        QString error;
        check(savePresetFile(path, mine, &error, QStringLiteral("a b c")), "preset with rules saved", error);
        QJsonObject root;
        check(readPresetRoot(path, &root, &error), "preset with rules readable", error);
        const QJsonArray rules =
            root.value(QStringLiteral("timing")).toObject().value(QStringLiteral("charIntervalRules")).toArray();
        check(rules.size() == 1 && rules.at(0).toArray().at(0).toInt() == 2
                  && rules.at(0).toArray().at(1).toInt() == 250
                  && rules.at(0).toArray().at(2).toString() == QStringLiteral("c"),
              "rules saved as sparse pair with character note",
              QString::fromUtf8(QJsonDocument(rules).toJson(QJsonDocument::Compact)));

        ktype::Options loaded = collect();
        check(loadPresetFile(path, &loaded, &error), "preset with rules loaded", error);
        check(loaded.timing.charIntervalsMs == QVector<int>({-1, -1, 250}),
              "rules expand back to the array", QStringLiteral("size=%1").arg(loaded.timing.charIntervalsMs.size()));

        // 缺键 → 不动；[] → 清空
        const auto writeBody = [&](const QString& body) {
            QJsonObject json;
            json.insert(QStringLiteral("kind"), QLatin1String(kPresetKind));
            json.insert(QStringLiteral("version"), 1);
            json.insert(QStringLiteral("name"), QStringLiteral("规则用例"));
            json.insert(QStringLiteral("timing"), QJsonDocument::fromJson(body.toUtf8()).object());
            QFile out(path);
            if (!out.open(QIODevice::WriteOnly))
                return false;
            out.write(QJsonDocument(json).toJson());
            return true;
        };
        ktype::Options keep = collect();
        keep.timing.charIntervalsMs = QVector<int>({90});
        ktype::Options missing = keep;
        check(writeBody(QStringLiteral("{\"charIntervalMs\":100}"))
                  && loadPresetFile(path, &missing, &error) && missing.timing.charIntervalsMs == QVector<int>({90}),
              "missing key keeps existing rules", QStringLiteral("size=%1").arg(missing.timing.charIntervalsMs.size()));
        ktype::Options cleared = keep;
        check(writeBody(QStringLiteral("{\"charIntervalRules\":[]}"))
                  && loadPresetFile(path, &cleared, &error) && cleared.timing.charIntervalsMs.isEmpty(),
              "empty array clears rules", QStringLiteral("size=%1").arg(cleared.timing.charIntervalsMs.size()));
        ktype::Options flat = collect();
        check(writeBody(QStringLiteral("{\"charIntervalsMs\":[-1,300,-1]}"))
                  && loadPresetFile(path, &flat, &error) && flat.timing.charIntervalsMs == QVector<int>({-1, 300}),
              "flat legacy array accepted", QStringLiteral("size=%1").arg(flat.timing.charIntervalsMs.size()));
        ktype::Options clamped = collect();
        check(writeBody(QStringLiteral("{\"charIntervalRules\":[[0,99999],[1,-5],[2,120]]}"))
                  && loadPresetFile(path, &clamped, &error) && clamped.timing.charIntervalsMs == QVector<int>({5000, -1, 120}),
              "rules clamp to 0..5000, negatives skipped",
              QStringLiteral("size=%1").arg(clamped.timing.charIntervalsMs.size()));

        QDir(dir).removeRecursively();
        m_text->setPlainText(QStringLiteral("Ура!"));
        m_text->setCharIntervals({});
        refreshRuleTable();
    }

    // 23) 数值框动态步长：量级越大一格越大，但压在 1/2/5×10^n 的上限里
    {
        // 纯函数先验一遍
        check(qFuzzyCompare(niceFloor(1495.0), 1000.0), "niceFloor(1495) = 1000",
              QStringLiteral("%1").arg(niceFloor(1495.0)));
        check(qFuzzyCompare(niceFloor(12.2), 10.0), "niceFloor(12.2) = 10",
              QStringLiteral("%1").arg(niceFloor(12.2)));
        check(qFuzzyCompare(niceFloor(2.75), 2.0), "niceFloor(2.75) = 2",
              QStringLiteral("%1").arg(niceFloor(2.75)));
        check(qFuzzyCompare(niceFloor(0.025), 0.02), "niceFloor(0.025) = 0.02",
              QStringLiteral("%1").arg(niceFloor(0.025)));

        // 长量程：一格 100ms
        m_tailHold->setValue(1500);
        m_tailHold->stepBy(1);
        check(m_tailHold->value() == 1600, "long range steps 100ms at 1500",
              QStringLiteral("%1").arg(m_tailHold->value()));
        m_tailHold->stepBy(-1);
        check(m_tailHold->value() == 1500, "long range steps back", QStringLiteral("%1").arg(m_tailHold->value()));
        m_tailHold->stepBy(10);  // PgUp/PgDn 是 10 步
        check(m_tailHold->value() == 2500, "page step is ten notches",
              QStringLiteral("%1").arg(m_tailHold->value()));

        m_charInterval->setValue(100);
        m_charInterval->stepBy(1);
        check(m_charInterval->value() == 110, "char interval steps 10ms at 100",
              QStringLiteral("%1").arg(m_charInterval->value()));
        m_charInterval->setValue(0);
        m_charInterval->stepBy(-1);
        check(m_charInterval->value() == 0, "step down at the floor stays put",
              QStringLiteral("%1").arg(m_charInterval->value()));

        // 小量程不放大：过冲 1.03 一格只有 0.02
        m_popOvershoot->setValue(1.03);
        m_popOvershoot->stepBy(1);
        check(std::abs(m_popOvershoot->value() - 1.05) < 1e-9, "overshoot keeps fine steps",
              QStringLiteral("%1").arg(m_popOvershoot->value()));

        // 百分比框：量程 0~100，一格上限 niceFloor(5)=5；50% 处按量级放大到 5
        m_contentX->setValue(50.0);
        m_contentX->stepBy(1);
        check(std::abs(m_contentX->value() - 55.0) < 1e-9, "content x steps 5 at 50%",
              QStringLiteral("%1").arg(m_contentX->value()));
        // 宽度框下限是 1%，量程 99 → 上限 niceFloor(4.95)=2，所以 88.89 一格 2
        m_contentW->setValue(88.89);
        m_contentW->stepBy(-1);
        check(std::abs(m_contentW->value() - 86.89) < 1e-9, "content width steps 2 at 88.89%",
              QStringLiteral("%1").arg(m_contentW->value()));

        // fps 量程只有 55：上限 2，所以 40 时也只走 2，不会一格 10
        m_scrollFps->setValue(25);
        m_scrollFps->stepBy(1);
        check(m_scrollFps->value() == 26, "fps steps by 1 at 25", QStringLiteral("%1").arg(m_scrollFps->value()));
        m_scrollFps->setValue(40);
        m_scrollFps->stepBy(1);
        check(m_scrollFps->value() == 42, "fps capped at 2", QStringLiteral("%1").arg(m_scrollFps->value()));

        // 整数字段在小值上必须还能动（老公式会给 0.1，四舍五入回原值）
        m_loopCount->setValue(2);
        m_loopCount->stepBy(1);
        check(m_loopCount->value() == 3, "small int value still steps by 1",
              QStringLiteral("%1").arg(m_loopCount->value()));

        // 调色板 252 一格 10（上限 niceFloor(12.2)=10）
        m_paletteColors->setValue(252);
        m_paletteColors->stepBy(-1);
        check(m_paletteColors->value() == 242, "palette steps 10", QStringLiteral("%1").arg(m_paletteColors->value()));

        // 24) 排版区可视化编辑：按钮进出、拖动只改值不生成、Enter 确认 / Esc 取消
        {
            // 从一个合法起点开始：前面的用例可能把百分比框改成越界的组合、把底图换成临时路径
            m_imagePath = QString();  // 空底图 = 内置通用图（generic.png，没有则 generic_down.png）
            applyContentFromImage(m_imagePath);
            updateImageInfo();
            m_dirty = true;
            commitPending(true);  // 先把预览准备好：没有帧就没有画布矩形
            QCoreApplication::processEvents();

            const QByteArray gifBeforeEdit = m_lastGif;
            const ktype::ContentBox boxBefore = collect().layout.content;
            const int historyBeforeEdit = m_history.size();

            const auto sendMouse = [this](QEvent::Type type, const QPoint& pos, Qt::MouseButton button,
                                          Qt::MouseButtons buttons, Qt::KeyboardModifiers mods) {
                QMouseEvent event(type, QPointF(pos), QPointF(m_preview->mapToGlobal(pos)), button, buttons, mods);
                QApplication::sendEvent(m_preview, &event);
            };
            const auto sendKey = [this](int key) {
                QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier);
                QApplication::sendEvent(m_preview, &event);
            };
            // 画布矩形 + 把归一化框换算成控件坐标
            const auto areaOf = [this](const ktype::ContentBox& box, QRect* canvasOut) {
                const QRect canvas = m_preview->canvasRect();
                if (canvasOut)
                    *canvasOut = canvas;
                return QRectF(canvas.left() + box.x * canvas.width(), canvas.top() + box.y * canvas.height(),
                              box.w * canvas.width(), box.h * canvas.height());
            };

            m_editButton->click();
            check(m_editMode && m_preview->editMode(), "edit button enters edit mode",
                  QStringLiteral("mode=%1 preview=%2").arg(m_editMode).arg(m_preview->editMode()));
            check(!m_gallery->isEnabled() && !m_contentX->isEnabled() && !m_generateButton->isEnabled()
                      && !m_saveButton->isEnabled() && !m_text->isEnabled(),
                  "controls disabled while editing",
                  QStringLiteral("gallery=%1 spin=%2 gen=%3")
                      .arg(m_gallery->isEnabled())
                      .arg(m_contentX->isEnabled())
                      .arg(m_generateButton->isEnabled()));
            check(m_editButton->text() == QStringLiteral("确定") && m_cancelEditButton->isVisible(),
                  "buttons flip to confirm/cancel", m_editButton->text());

            // 编辑期间槽函数一律 return：改值 + 提交都不生成，脏标记留着
            const int intervalBackup = m_charInterval->value();
            m_charInterval->setValue(intervalBackup + 10);
            commitPending(true);
            check(m_lastGif == gifBeforeEdit, "commit suppressed in edit mode",
                  QStringLiteral("size %1 -> %2").arg(gifBeforeEdit.size()).arg(m_lastGif.size()));
            check(m_dirty, "dirty flag kept while editing", QStringLiteral("dirty=%1").arg(m_dirty));
            m_charInterval->setValue(intervalBackup);
            m_dirty = false;

            QRect canvas;
            QRectF area = areaOf(boxBefore, &canvas);
            check(!canvas.isEmpty() && !area.isEmpty(), "canvas rect available",
                  QStringLiteral("canvas=%1x%2").arg(canvas.width()).arg(canvas.height()));

            // 框内拖动 = 平移：只动 x/y，宽高不变，且绝不生成
            const QPoint center = area.center().toPoint();
            const QPoint shift(20, 12);
            sendMouse(QEvent::MouseButtonPress, center, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            sendMouse(QEvent::MouseMove, center + shift, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            sendMouse(QEvent::MouseButtonRelease, center + shift, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            ktype::ContentBox moved = collect().layout.content;
            check(moved.x > boxBefore.x + 1e-6 && moved.y > boxBefore.y + 1e-6
                      && std::abs(moved.w - boxBefore.w) < 1e-6 && std::abs(moved.h - boxBefore.h) < 1e-6,
                  "drag inside moves the box only",
                  QStringLiteral("%1/%2/%3/%4").arg(moved.x).arg(moved.y).arg(moved.w).arg(moved.h));
            check(m_lastGif == gifBeforeEdit, "dragging never regenerates",
                  QStringLiteral("size %1 -> %2").arg(gifBeforeEdit.size()).arg(m_lastGif.size()));

            // Ctrl 吸附：值必须落在 1% 网格上
            area = areaOf(moved, &canvas);
            const QPoint second = area.center().toPoint();
            sendMouse(QEvent::MouseButtonPress, second, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            sendMouse(QEvent::MouseMove, second + QPoint(7, 3), Qt::NoButton, Qt::LeftButton, Qt::ControlModifier);
            sendMouse(QEvent::MouseButtonRelease, second + QPoint(7, 3), Qt::LeftButton, Qt::NoButton,
                      Qt::ControlModifier);
            const ktype::ContentBox snapped = collect().layout.content;
            const auto onGrid = [](double v) { return std::abs(v * 100.0 - std::round(v * 100.0)) < 1e-6; };
            check(onGrid(snapped.x) && onGrid(snapped.y) && onGrid(snapped.w) && onGrid(snapped.h),
                  "ctrl snaps to whole percent",
                  QStringLiteral("%1/%2/%3/%4").arg(snapped.x).arg(snapped.y).arg(snapped.w).arg(snapped.h));

            // 方向键微调：1px 一步、Shift 十像素、Ctrl 吸 1%（同样是只改值、不生成）
            const auto sendKeyMod = [this](int key, Qt::KeyboardModifiers mods) {
                QKeyEvent event(QEvent::KeyPress, key, mods);
                QApplication::sendEvent(m_preview, &event);
            };
            sendKeyMod(Qt::Key_Right, Qt::NoModifier);
            const ktype::ContentBox nudged1 = collect().layout.content;
            const double onePixel = 1.0 / canvas.width();
            check(std::abs(nudged1.x - snapped.x - onePixel) < 2e-4
                      && std::abs(nudged1.w - snapped.w) < 1e-9 && std::abs(nudged1.y - snapped.y) < 1e-9,
                  "arrow key nudges one pixel",
                  QStringLiteral("dx=%1 expect %2").arg(nudged1.x - snapped.x).arg(onePixel));

            sendKeyMod(Qt::Key_Up, Qt::ShiftModifier);
            const ktype::ContentBox nudged10 = collect().layout.content;
            const double tenPixels = 10.0 / canvas.height();
            check(std::abs(snapped.y - nudged10.y - tenPixels) < 2e-4
                      && std::abs(nudged10.x - nudged1.x) < 1e-9,
                  "shift arrow nudges ten pixels",
                  QStringLiteral("dy=%1 expect %2").arg(snapped.y - nudged10.y).arg(tenPixels));

            sendKeyMod(Qt::Key_Left, Qt::ControlModifier);
            const ktype::ContentBox nudgedSnap = collect().layout.content;
            check(onGrid(nudgedSnap.x) && onGrid(nudgedSnap.y), "ctrl arrow snaps to whole percent",
                  QStringLiteral("%1/%2").arg(nudgedSnap.x).arg(nudgedSnap.y));
            check(m_lastGif == gifBeforeEdit, "nudging never regenerates",
                  QStringLiteral("size %1 -> %2").arg(gifBeforeEdit.size()).arg(m_lastGif.size()));

            // 编辑态里 Ctrl+Z / Ctrl+Y 只撤框：走局部栈，全局历史一档都不动
            {
                const int histSize = m_history.size();
                const int histCursor = m_cursor;
                const QRectF startBox = m_preview->contentBox();
                sendKeyMod(Qt::Key_Right, Qt::NoModifier);  // 再推一像素 → 记一档
                const QRectF movedBox = m_preview->contentBox();
                check(!sameBox(startBox, movedBox), "a nudge records an edit step",
                      QStringLiteral("%1 → %2").arg(startBox.x()).arg(movedBox.x()));
                handleUndo();
                check(sameBox(m_preview->contentBox(), startBox), "ctrl+z undoes one edit step",
                      QStringLiteral("%1 vs %2").arg(m_preview->contentBox().x()).arg(startBox.x()));
                handleRedo();
                check(sameBox(m_preview->contentBox(), movedBox), "ctrl+y redoes one edit step",
                      QStringLiteral("%1 vs %2").arg(m_preview->contentBox().x()).arg(movedBox.x()));
                check(m_history.size() == histSize && m_cursor == histCursor,
                      "edit undo leaves the global history alone",
                      QStringLiteral("%1/%2 → %3/%4").arg(histSize).arg(histCursor)
                          .arg(m_history.size()).arg(m_cursor));
                for (int i = 0; i < 40; ++i)
                    handleUndo();  // 撤到底：不崩、不变
                check(m_editUndoBoxes.isEmpty() && sameBox(m_preview->contentBox(), m_editLastBox),
                      "edit undo stack bottoms out at the entry box",
                      QStringLiteral("left=%1").arg(m_editUndoBoxes.size()));
                const QRectF bottom = m_preview->contentBox();
                handleUndo();
                check(sameBox(m_preview->contentBox(), bottom), "undoing past the bottom changes nothing",
                      QStringLiteral("%1 vs %2").arg(m_preview->contentBox().x()).arg(bottom.x()));
                for (int i = 0; i < 40; ++i)
                    handleRedo();  // 再全部重做回来
                check(m_editRedoBoxes.isEmpty(), "edit redo stack drains",
                      QStringLiteral("left=%1").arg(m_editRedoBoxes.size()));
                handleUndo();  // 收尾：把框放回这组测试开始前的样子
                check(sameBox(m_preview->contentBox(), startBox), "edit state restored after the stack test",
                      QStringLiteral("%1 vs %2").arg(m_preview->contentBox().x()).arg(startBox.x()));
            }

            // 拖右边界：只动宽度（左边固定）
            area = areaOf(snapped, &canvas);
            const QPoint rightEdge(int(area.right()) - 1, int(area.center().y()));
            sendMouse(QEvent::MouseButtonPress, rightEdge, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            sendMouse(QEvent::MouseMove, rightEdge + QPoint(-30, 0), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            sendMouse(QEvent::MouseButtonRelease, rightEdge + QPoint(-30, 0), Qt::LeftButton, Qt::NoButton,
                      Qt::NoModifier);
            const ktype::ContentBox narrowed = collect().layout.content;
            check(narrowed.w < snapped.w - 0.01 && std::abs(narrowed.x - snapped.x) < 1e-6
                      && std::abs(narrowed.h - snapped.h) < 1e-6,
                  "drag right edge narrows width only",
                  QStringLiteral("x %1→%2 w %3→%4 h %5→%6").arg(snapped.x).arg(narrowed.x).arg(snapped.w).arg(narrowed.w).arg(snapped.h).arg(narrowed.h));

            // 拖出画布：夹在 [0,1] 内，且不小于 1%
            area = areaOf(narrowed, &canvas);
            const QPoint pull(int(area.center().x()), int(area.center().y()));
            sendMouse(QEvent::MouseButtonPress, pull, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            sendMouse(QEvent::MouseMove, QPoint(canvas.right() + 400, canvas.bottom() + 400), Qt::NoButton,
                      Qt::LeftButton, Qt::NoModifier);
            sendMouse(QEvent::MouseButtonRelease, QPoint(canvas.right() + 400, canvas.bottom() + 400),
                      Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            const ktype::ContentBox clamped = collect().layout.content;
            check(clamped.x >= 0.0 && clamped.y >= 0.0 && clamped.x + clamped.w <= 1.0 + 1e-6
                      && clamped.y + clamped.h <= 1.0 + 1e-6 && clamped.w > 0.01 && clamped.h > 0.01,
                  "drag stays inside canvas",
                  QStringLiteral("%1/%2/%3/%4").arg(clamped.x).arg(clamped.y).arg(clamped.w).arg(clamped.h));

            // Esc 取消：逐值回到进编辑前，且不占撤销档
            sendKey(Qt::Key_Escape);
            QCoreApplication::processEvents();
            const ktype::ContentBox afterCancel = collect().layout.content;
            check(!m_editMode && m_text->isEnabled() && m_contentX->isEnabled() && !m_cancelEditButton->isVisible(),
                  "escape leaves edit mode", QStringLiteral("mode=%1").arg(m_editMode));
            check(qFuzzyCompare(afterCancel.x + 1.0, boxBefore.x + 1.0)
                      && qFuzzyCompare(afterCancel.y + 1.0, boxBefore.y + 1.0)
                      && qFuzzyCompare(afterCancel.w + 1.0, boxBefore.w + 1.0)
                      && qFuzzyCompare(afterCancel.h + 1.0, boxBefore.h + 1.0),
                  "escape restores the box",
                  QStringLiteral("%1/%2/%3/%4").arg(afterCancel.x).arg(afterCancel.y).arg(afterCancel.w).arg(afterCancel.h));
            check(m_lastGif == gifBeforeEdit && m_history.size() == historyBeforeEdit,
                  "escape neither regenerates nor pushes history",
                  QStringLiteral("gif %1 hist %2→%3").arg(m_lastGif.size()).arg(historyBeforeEdit).arg(m_history.size()));

            // Enter 确认：生成一次、占一档，撤销能回到原框
            m_editButton->click();
            area = areaOf(boxBefore, &canvas);
            const QPoint again = area.center().toPoint();
            sendMouse(QEvent::MouseButtonPress, again, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            sendMouse(QEvent::MouseMove, again + QPoint(16, 0), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            sendMouse(QEvent::MouseButtonRelease, again + QPoint(16, 0), Qt::LeftButton, Qt::NoButton,
                      Qt::NoModifier);
            sendKey(Qt::Key_Return);
            QCoreApplication::processEvents();
            const ktype::ContentBox accepted = collect().layout.content;
            check(!m_editMode && accepted.x > boxBefore.x + 1e-6, "enter accepts and leaves edit mode",
                  QStringLiteral("mode=%1 x=%2").arg(m_editMode).arg(accepted.x));
            check(m_history.size() == historyBeforeEdit + 1 && !m_dirty, "confirm pushes exactly one history entry",
                  QStringLiteral("hist %1→%2 dirty=%3").arg(historyBeforeEdit).arg(m_history.size()).arg(m_dirty));
            check(m_lastGif != gifBeforeEdit, "confirm regenerates the gif",
                  QStringLiteral("size %1 -> %2").arg(gifBeforeEdit.size()).arg(m_lastGif.size()));

            undo();
            QCoreApplication::processEvents();
            const ktype::ContentBox undone = collect().layout.content;
            check(qFuzzyCompare(undone.x + 1.0, boxBefore.x + 1.0) && qFuzzyCompare(undone.w + 1.0, boxBefore.w + 1.0),
                  "undo returns the box to the pre-edit value",
                  QStringLiteral("x %1 vs %2").arg(undone.x).arg(boxBefore.x));

            // 双击框内 = 回到自动范围（对当前底图算出来的那块）
            m_editButton->click();
            const ktype::ContentBox autoBox = ktype::autoContentBox(findImageFile(m_imagePath));
            area = areaOf(collect().layout.content, &canvas);
            const QPoint dbl = area.center().toPoint();
            sendMouse(QEvent::MouseButtonPress, dbl, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            sendMouse(QEvent::MouseButtonDblClick, dbl, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            sendMouse(QEvent::MouseButtonRelease, dbl, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            const ktype::ContentBox reset = collect().layout.content;
            check(std::abs(reset.x - autoBox.x) < 1e-3 && std::abs(reset.w - autoBox.w) < 1e-3,
                  "double click resets to the automatic box",
                  QStringLiteral("x %1 vs %2").arg(reset.x).arg(autoBox.x));
            sendKey(Qt::Key_Escape);
            QCoreApplication::processEvents();

            // 播放态：空格暂停、左右逐帧、空格继续
            {
                m_preview->setFocus();
                QKeyEvent space(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
                QApplication::sendEvent(m_preview, &space);
                check(m_movie && m_movie->state() == QMovie::Paused, "space pauses the preview",
                      QStringLiteral("state=%1").arg(m_movie ? int(m_movie->state()) : -1));
                const int frameBefore = m_movie ? m_movie->currentFrameNumber() : -1;
                QKeyEvent right(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
                QApplication::sendEvent(m_preview, &right);
                const int frames = m_movie ? m_movie->frameCount() : 0;
                // 逐帧现在走自己的帧缓存（m_stepIndex），不再动 QMovie 的当前帧
                const int expectedRight = frames > 0 ? (qBound(0, frameBefore, frames - 1) + 1) % frames : -1;
                check(m_stepIndex == expectedRight && m_movie && m_movie->state() == QMovie::Paused,
                      "right arrow steps one frame",
                      QStringLiteral("step=%1 want %2 of %3").arg(m_stepIndex).arg(expectedRight).arg(frames));
                QKeyEvent resume(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
                QApplication::sendEvent(m_preview, &resume);
                check(m_movie && m_movie->state() != QMovie::Paused, "space resumes playback",
                      QStringLiteral("state=%1").arg(m_movie ? int(m_movie->state()) : -1));

                // 空格不再“按按钮 / 勾选复选框”：在 MainWindow 这层被吃掉，改成暂停
                const bool checkBefore = m_showContent->isChecked();
                QKeyEvent spaceOnCheck(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
                const bool eaten = eventFilter(m_showContent, &spaceOnCheck);
                check(eaten && m_showContent->isChecked() == checkBefore && m_movie->state() == QMovie::Paused,
                      "space on a focused checkbox pauses instead of toggling",
                      QStringLiteral("eaten=%1 checked %2→%3")
                          .arg(eaten)
                          .arg(checkBefore)
                          .arg(m_showContent->isChecked()));
                // 文字框里空格照旧是一个空格
                QKeyEvent spaceInText(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
                check(!eventFilter(m_text, &spaceInText), "space still types inside the text box", QString());

                // ← → 也只归预览：焦点在勾选框上时不再挪焦点，而是逐帧
                const int frameCount = m_movie->frameCount();
                const int stepBefore = m_stepIndex;
                // 没在逐帧时以 QMovie 当前帧为起点（跟实现同一个口径）
                const int baseBefore = stepBefore >= 0 ? stepBefore
                                                       : qBound(0, m_movie->currentFrameNumber(), frameCount - 1);
                QKeyEvent leftOnCheck(QEvent::KeyPress, Qt::Key_Left, Qt::NoModifier);
                const bool eatenLeft = eventFilter(m_showContent, &leftOnCheck);
                const int expectedLeft = (baseBefore - 1 + frameCount) % frameCount;
                check(eatenLeft && m_stepIndex == expectedLeft && m_showContent->isChecked() == checkBefore,
                      "left arrow steps the preview instead of moving focus",
                      QStringLiteral("eaten=%1 step %2 → %3 (want %4)")
                          .arg(eatenLeft)
                          .arg(stepBefore)
                          .arg(m_stepIndex)
                          .arg(expectedLeft));
                QKeyEvent leftInText(QEvent::KeyPress, Qt::Key_Left, Qt::NoModifier);
                check(!eventFilter(m_text, &leftInText), "left arrow still moves the caret in the text box",
                      QString());
                // 连续按 20 次左键：每次都真的往回挪一格（以前 QMovie 暂停态跳帧会静默失败）
                {
                    int mismatches = 0;
                    for (int i = 0; i < 20; ++i) {
                        const int before = m_stepIndex;
                        QKeyEvent le(QEvent::KeyPress, Qt::Key_Left, Qt::NoModifier);
                        eventFilter(m_showContent, &le);
                        if (m_stepIndex != (before - 1 + frameCount) % frameCount)
                            ++mismatches;
                    }
                    check(mismatches == 0, "twenty left presses all step back",
                          QStringLiteral("mismatches=%1").arg(mismatches));
                    check(m_gifFrames.size() == frameCount, "frame cache matches the movie",
                          QStringLiteral("cache=%1 movie=%2").arg(m_gifFrames.size()).arg(frameCount));
                    check(m_gifFrames.size() > 1 && m_gifFrames.first() != m_gifFrames.last(),
                          "cached frames really differ", QStringLiteral("n=%1").arg(m_gifFrames.size()));
                }
                m_movie->setPaused(false);  // 收尾：恢复播放
                m_stepIndex = -1;
                m_preview->clearStepFrame();
            }

            // 预览下面那排按钮：暂停 / 上一帧 / 下一帧（跟空格、← → 同一套动作）
            {
                check(m_prevFrameButton && m_playPauseButton && m_nextFrameButton,
                      "playback buttons exist", QString());
                m_movie->setPaused(false);
                QCoreApplication::processEvents();
                check(m_playPauseButton->isEnabled() && m_playPauseButton->text() == QStringLiteral("暂停"),
                      "pause button reads pause while playing", m_playPauseButton->text());

                m_playPauseButton->click();
                check(m_movie->state() == QMovie::Paused && m_playPauseButton->text() == QStringLiteral("继续"),
                      "pause button pauses and flips to resume", m_playPauseButton->text());

                const int total = m_movie->frameCount();
                const int base = m_stepIndex >= 0 ? m_stepIndex : qBound(0, m_movie->currentFrameNumber(), total - 1);
                m_nextFrameButton->click();
                const int afterNext = m_stepIndex;
                check(afterNext == (base + 1) % total, "next frame button steps forward",
                      QStringLiteral("step=%1 want %2").arg(afterNext).arg((base + 1) % total));
                m_prevFrameButton->click();
                check(m_stepIndex == base, "prev frame button steps back",
                      QStringLiteral("step=%1 want %2").arg(m_stepIndex).arg(base));

                m_playPauseButton->click();
                QCoreApplication::processEvents();
                check(m_movie->state() != QMovie::Paused, "pause button resumes playback",
                      QStringLiteral("state=%1").arg(int(m_movie->state())));

                // 编辑渲染区时没有动画可看，按钮跟着锁
                m_editButton->click();
                QCoreApplication::processEvents();
                check(m_editMode && !m_playPauseButton->isEnabled() && !m_nextFrameButton->isEnabled(),
                      "playback buttons disabled while editing the box", QString());
                sendKey(Qt::Key_Escape);
                QCoreApplication::processEvents();
                check(!m_editMode && m_playPauseButton->isEnabled(),
                      "playback buttons come back after editing", QString());
                m_movie->setPaused(false);
                m_stepIndex = -1;
                m_preview->clearStepFrame();
            }

            // 拖一张 png 进预览区 = 点“…”选图：换底图 + 标签转自定义
            const QString germany = imageDirectoryAbsolutePath() + QStringLiteral("/germany_down.png");
            if (QFileInfo::exists(germany)) {
                const QString imageBefore = m_imagePath;
                QMimeData bad;
                bad.setUrls({QUrl::fromLocalFile(QStringLiteral("C:/tmp/not-an-image.txt"))});
                check(!m_preview->handleDropMime(&bad), "a non-image drop is ignored", QString());
                QMimeData mime;
                mime.setUrls({QUrl::fromLocalFile(germany)});
                check(m_preview->handleDropMime(&mime), "the dropped png is recognized", germany);
                QCoreApplication::processEvents();
                check(QFileInfo(m_imagePath).fileName() == QStringLiteral("germany_down.png") && m_imagePresetCustom,
                      "dropping a png swaps the base image",
                      QStringLiteral("path=%1 custom=%2 edit=%3").arg(m_imagePath).arg(m_imagePresetCustom).arg(m_editMode));
                // 注：合成的 QDropEvent 到不了控件（QApplication 只放行真实拖放会话），
                // 所以上面测的是 handleDropMime 这条真路径；拖动本身靠手验。
                m_imagePath = imageBefore;  // 别把后面的用例带歪
                applyContentFromImage(m_imagePath);
                m_imagePresetCustom = false;
                refreshPresetLabels();
                updateImageInfo();
            } else {
                printf("  skip: images/germany_down.png not found for the drop test\n");
            }
            m_dirty = false;
        }

        // 还原到面板默认，别把后面的用例带脏
        applyOptions(ktype::Options());
    }

    printf("UITEST OK=%d FAIL=%d SKIP=%d\n", ok, fail, skipped);
    fflush(stdout);
    return fail;
}
