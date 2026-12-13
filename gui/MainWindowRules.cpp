#include "GuiCommon.h"
#include "MainWindow.h"

#include <QColorDialog>
#include <QInputDialog>
#include <QTableWidget>

// 逐字间隔例外表（列出带自定义间隔的字）、选字器、以及文字颜色按钮。

void MainWindow::pickColor()
{
    const QColor chosen = QColorDialog::getColor(m_ink, this, QStringLiteral("文字颜色"));
    if (!chosen.isValid())
        return;
    m_ink = chosen;
    refreshColorButton();
    markDirty();
    scheduleCommit();  // 选色是离散操作，选完立即生成
}

void MainWindow::refreshColorButton()
{
    m_colorButton->setText(QStringLiteral("字色 ") + m_ink.name().toUpper());
    QPalette palette = m_colorButton->palette();
    palette.setColor(QPalette::Button, m_ink);
    palette.setColor(QPalette::ButtonText,
                     m_ink.lightnessF() > 0.6 ? QColor(30, 30, 30) : QColor(240, 240, 240));
    m_colorButton->setPalette(palette);
    m_colorButton->setAutoFillBackground(true);
}

// 例外列表：只列带自定义间隔的字。正在格子里改值时不要重建（会把焦点和输入吞掉）
void MainWindow::refreshRuleTable()
{
    if (!m_ruleTable)
        return;
    QWidget* focus = QApplication::focusWidget();
    if (focus && (focus == m_ruleTable || m_ruleTable->isAncestorOf(focus)))
        return;

    const QVector<IntervalTextEdit::VisibleChar> chars = m_text->visibleCharacters();
    m_ruleTable->setRowCount(0);
    for (const IntervalTextEdit::VisibleChar& c : chars) {
        const int ms = m_text->intervalAtPosition(c.position);
        if (ms < 0)
            continue;
        const int row = m_ruleTable->rowCount();
        m_ruleTable->insertRow(row);

        auto* name = new QLabel(ruleContextLabel(chars, c.visibleIndex), m_ruleTable);
        name->setToolTip(QStringLiteral("整个上下文：%1").arg(c.context));
        m_ruleTable->setCellWidget(row, 0, name);

        auto* box = makeSpin(m_ruleTable, 0, 5000, ms, QStringLiteral(" ms"));
        const int index = c.visibleIndex;
        connect(box, &QSpinBox::valueChanged, this, [this, index](int value) {
            // 先写回文档，再刷新（刷新会重建这一行，用新值重画）
            m_text->setIntervalAtVisibleIndex(index, value);
            markDirty();
            scheduleCommit();
            QTimer::singleShot(0, this, [this] { refreshRuleTable(); });
        });
        m_ruleTable->setCellWidget(row, 1, box);

        auto* remove = new QPushButton(QStringLiteral("×"), m_ruleTable);
        remove->setFixedSize(22, 22);
        remove->setFlat(true);
        remove->setToolTip(QStringLiteral("取消这个字的单独间隔"));
        connect(remove, &QPushButton::clicked, this, [this, index] {
            m_text->setIntervalAtVisibleIndex(index, -1);
            refreshRuleTable();
            markDirty();
            scheduleCommit();
        });
        m_ruleTable->setCellWidget(row, 2, remove);
    }
    // 表格高度跟着行数走：一两条时紧凑，多了到 6 行封顶再出滚动条，
    // 否则一个 96px 的固定高度装不下三条规则，还得在小格子里滚。
    const int rowHeight = m_ruleTable->verticalHeader()->defaultSectionSize();
    const int headerHeight = m_ruleTable->horizontalHeader()->sizeHint().height();
    const int visibleRows = qBound(1, m_ruleTable->rowCount(), 6);
    m_ruleTable->setFixedHeight(headerHeight + visibleRows * rowHeight + 2 * m_ruleTable->frameWidth());
}

// 选字器：列可见字符（不显示序号），选中一个字再给毫秒
void MainWindow::addIntervalRule()
{
    const QVector<IntervalTextEdit::VisibleChar> chars = m_text->visibleCharacters();
    if (chars.isEmpty()) {
        flash(QStringLiteral("先在「文字」里写点东西，再给某个字单独设间隔"));
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("选字器 · 单独的间隔"));
    dialog.resize(360, 420);
    auto* layout = new QVBoxLayout(&dialog);
    auto* hint = new QLabel(
        QStringLiteral("选中一个字，单独给它一个间隔；没选中的字仍用上面的「逐字间隔」。"),
        &dialog);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    auto* list = new QListWidget(&dialog);
    for (int i = 0; i < chars.size(); ++i) {
        const IntervalTextEdit::VisibleChar& c = chars.at(i);
        const int ms = m_text->intervalAtPosition(c.position);
        QString label = ruleContextLabel(chars, i);
        if (ms >= 0)
            label += QStringLiteral("   已设 %1 ms").arg(ms);
        auto* item = new QListWidgetItem(label, list);
        item->setData(Qt::UserRole, c.visibleIndex);
        if (ms >= 0) {
            QFont font = item->font();
            font.setBold(true);
            item->setFont(font);
        }
    }
    if (list->count() > 0)
        list->setCurrentRow(0);
    layout->addWidget(list, 1);

    auto* valueRow = new QWidget(&dialog);
    auto* valueLayout = new QHBoxLayout(valueRow);
    valueLayout->setContentsMargins(0, 0, 0, 0);
    valueLayout->addWidget(new QLabel(QStringLiteral("这个字等"), valueRow));
    auto* ms = makeSpin(valueRow, 0, 5000, m_charInterval->value(), QStringLiteral(" ms"));
    valueLayout->addWidget(ms, 1);
    valueLayout->addWidget(new QLabel(QStringLiteral("再出下一个字"), valueRow));
    layout->addWidget(valueRow);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(list, &QListWidget::itemDoubleClicked, &dialog, &QDialog::accept);

    if (dialog.exec() != QDialog::Accepted || !list->currentItem())
        return;

    const int index = list->currentItem()->data(Qt::UserRole).toInt();
    const int value = ms->value();
    const int existing = m_text->intervalAtVisibleIndex(index);
    if (existing >= 0) {
        const QChar ch = chars.at(index).ch;
        const auto answer = QMessageBox::question(
            this, QStringLiteral("覆盖逐字间隔"),
            QStringLiteral("「%1」已经有一条 %2 ms 的规则，覆盖成 %3 ms 吗？")
                .arg(ch)
                .arg(existing)
                .arg(value),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes)
            return;
    }

    m_text->setIntervalAtVisibleIndex(index, value);
    refreshRuleTable();
    markDirty();
    scheduleCommit();
}
