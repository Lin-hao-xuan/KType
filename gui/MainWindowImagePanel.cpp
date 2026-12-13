#include "GuiCommon.h"
#include "MainWindow.h"

#include "ImageGallery.h"

#include <QFormLayout>
#include <QGroupBox>

// 左栏：图片预设画廊（搜索 + 缩略图 + 新建/导入/导出）与它下面的渲染区。
// 图片预设 = “一张底图 + 一块渲染区”，所以两者放同一栏；“调整渲染区”的入口也在这里。

QWidget* MainWindow::buildImagePanel()
{
    auto* area = new GentleScrollArea(this);  // 左栏滚轮一格只走一小段（见 Widgets.h）
    area->setWidgetResizable(true);
    area->setMinimumWidth(300);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_imagePanel = area;

    auto* body = new QWidget(area);
    auto* column = new QVBoxLayout(body);
    column->setContentsMargins(2, 2, 8, 2);
    column->setSpacing(10);

    // ---- 图片预设：搜索 → 缩略图列表 → 新建/导入/导出
    auto* galleryBox = new QGroupBox(QStringLiteral("图片预设"), body);
    auto* galleryLayout = new QVBoxLayout(galleryBox);
    galleryLayout->setContentsMargins(10, 8, 10, 10);
    galleryLayout->setSpacing(6);

    auto* searchRow = new QWidget(galleryBox);
    auto* searchLayout = new QHBoxLayout(searchRow);
    searchLayout->setContentsMargins(0, 0, 0, 0);
    searchLayout->setSpacing(6);
    m_imageSearch = new QLineEdit(searchRow);
    m_imageSearch->setPlaceholderText(QStringLiteral("搜索预设名 / 文件名…"));
    m_imageSearch->setClearButtonEnabled(true);
    m_imageSearch->setToolTip(QStringLiteral("按预设名、文件名过滤；Esc 清空"));
    m_galleryRefresh = new QPushButton(QStringLiteral("刷新"), searchRow);
    m_galleryRefresh->setToolTip(QStringLiteral("重新扫描 images/：运行期间丢进去的 json 马上出现"));
    m_galleryRefresh->setMinimumWidth(56);
    searchLayout->addWidget(m_imageSearch, 1);
    searchLayout->addWidget(m_galleryRefresh, 0);
    galleryLayout->addWidget(searchRow);

    m_gallery = new ImageGallery(galleryBox);
    m_gallery->setMinimumHeight(250);
    galleryLayout->addWidget(m_gallery, 1);

    m_imageState = new QLabel(galleryBox);
    m_imageState->setStyleSheet(QStringLiteral("color:#8a8d92;"));
    m_imageState->setTextInteractionFlags(Qt::TextSelectableByMouse);
    galleryLayout->addWidget(m_imageState);

    auto* fileRow = new QWidget(galleryBox);
    auto* fileLayout = new QHBoxLayout(fileRow);
    fileLayout->setContentsMargins(0, 0, 0, 0);
    fileLayout->setSpacing(6);
    auto* newImage = new QPushButton(QStringLiteral("新建…"), fileRow);
    auto* importImage = new QPushButton(QStringLiteral("导入…"), fileRow);
    auto* exportImage = new QPushButton(QStringLiteral("导出…"), fileRow);
    newImage->setToolTip(QStringLiteral("挑一张图当底图：自动算渲染区，标签转“自定义”，导出后才落盘"));
    importImage->setToolTip(QStringLiteral("读一份图片预设：json 和 png 都收进 images/，然后套用它"));
    exportImage->setToolTip(QStringLiteral("把“当前底图 + 渲染区”存成一份图片预设（png 一起复制进来）"));
    connect(newImage, &QPushButton::clicked, this, [this] { pickImageFile(); });
    connect(importImage, &QPushButton::clicked, this, [this] { importImagePreset(); });
    connect(exportImage, &QPushButton::clicked, this, [this] { exportImagePreset(); });
    fileLayout->addWidget(newImage, 1);
    fileLayout->addWidget(importImage, 1);
    fileLayout->addWidget(exportImage, 1);
    galleryLayout->addWidget(fileRow);

    // 点一项就套用（点已选中的那一项不再重复套）；右键给菜单；拖 png 进来等于“新建”
    m_gallery->onActivated = [this](int index) {
        if (m_applying || index < 0)
            return;
        applyImagePreset(index);
    };
    m_gallery->onContextMenu = [this](int, const QPoint& pos) { showImagePresetMenu(pos); };
    m_gallery->onImageDropped = [this](const QString& path) { applyImagePath(path); };

    connect(m_imageSearch, &QLineEdit::textChanged, this,
            [this](const QString& text) { m_gallery->setFilter(text); });
    connect(m_galleryRefresh, &QPushButton::clicked, this, [this] {
        rebuildImageGallery();
        flash(QStringLiteral("已重扫 images/：%1 个图片预设").arg(m_imagePresets.size()));
    });

    column->addWidget(galleryBox, 3);
    m_lockGroups.push_back(galleryBox);  // 编辑渲染区时整组禁用（“确定/取消”不在这一组）

    // ---- 渲染区：图片预设的另一半，坐标相对整张底图
    auto* rangeBox = new QGroupBox(QStringLiteral("渲染区"), body);
    auto* form = new QFormLayout(rangeBox);
    form->setContentsMargins(10, 8, 10, 10);
    form->setSpacing(6);
    auto addRow = [&](const QString& label, QWidget* field) { form->addRow(label, field); };

    m_contentX = makeDSpin(rangeBox, 0.0, 100.0, 5.56);
    m_contentX->setSuffix(QStringLiteral(" %"));
    m_contentX->setToolTip(QStringLiteral("左边界 x：相对整张底图宽度的百分比"));
    addRow(QStringLiteral("左边界 x"), m_contentX);
    m_contentY = makeDSpin(rangeBox, 0.0, 100.0, 6.95);
    m_contentY->setSuffix(QStringLiteral(" %"));
    m_contentY->setToolTip(QStringLiteral("上边界 y：相对整张底图高度的百分比"));
    addRow(QStringLiteral("上边界 y"), m_contentY);
    m_contentW = makeDSpin(rangeBox, 1.0, 100.0, 88.89);
    m_contentW->setSuffix(QStringLiteral(" %"));
    m_contentW->setToolTip(QStringLiteral("宽度：相对整张底图宽度的百分比"));
    addRow(QStringLiteral("宽度"), m_contentW);
    m_contentH = makeDSpin(rangeBox, 1.0, 100.0, 52.61);
    m_contentH->setSuffix(QStringLiteral(" %"));
    m_contentH->setToolTip(QStringLiteral("高度：相对整张底图高度的百分比"));
    addRow(QStringLiteral("高度"), m_contentH);

    m_showContent = new QCheckBox(QStringLiteral("预览里框出渲染区"), rangeBox);
    m_showContent->setToolTip(QStringLiteral("在预览上叠一个虚线框，只做提示，不参与生成"));
    form->addRow(m_showContent);

    // 可视化编辑的入口：点一下进编辑态，按钮就地变“确定”，右边冒出“取消”
    auto* editRow = new QWidget(rangeBox);
    auto* editLayout = new QHBoxLayout(editRow);
    editLayout->setContentsMargins(0, 2, 0, 0);
    editLayout->setSpacing(6);
    m_editButton = new QPushButton(QStringLiteral("调整渲染区"), editRow);
    m_editButton->setToolTip(QStringLiteral("在预览上拖动框来改渲染区（Enter 确定 / Esc 取消）"));
    m_editButton->setAutoDefault(false);
    connect(m_editButton, &QPushButton::clicked, this, [this] {
        if (m_editMode)
            endContentEdit(true);
        else
            beginContentEdit();
    });
    m_cancelEditButton = new QPushButton(QStringLiteral("取消"), editRow);
    m_cancelEditButton->setVisible(false);
    m_cancelEditButton->setAutoDefault(false);
    connect(m_cancelEditButton, &QPushButton::clicked, this, [this] { endContentEdit(false); });
    // 两个按钮等宽：编辑态是“确定 + 取消”，两个都给 stretch，别一大一小
    editLayout->addWidget(m_editButton, 1);
    editLayout->addWidget(m_cancelEditButton, 1);
    form->addRow(QString(), editRow);

    column->addWidget(rangeBox, 0);
    area->setWidget(body);

    // 这一组不整组禁用，改成逐个禁用：拖框时数值照样在变，但点不动。
    // 搜索框与刷新也禁掉：编辑期间列表不许换选中项。
    m_lockWidgets = {m_gallery, m_imageSearch, m_galleryRefresh, newImage, importImage, exportImage,
                     m_contentX, m_contentY, m_contentW, m_contentH, m_showContent};

    return area;
}