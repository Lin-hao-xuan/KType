#include "ImagePresetIO.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonDocument>
#include <QMessageBox>
#include <QSaveFile>
#include <QWidget>

bool isImagePresetRoot(const QJsonObject& root)
{
    return root.value(QStringLiteral("kind")).toString() == QLatin1String(kImagePresetKind);
}

// json 里的 image 一般是裸文件名（图就在同一个 images/ 目录里）：保持裸名往下传，
// 库会自己拿底图目录去拼，会话与预设里记的路径也就跟机器无关。
// 只有“json 与图在别的目录里并排放着”（导入前的临时位置）才换成绝对路径，好让读图立刻可用。
QString resolvePresetImage(const QString& presetPath, const QString& image)
{
    if (image.isEmpty() || image.startsWith(QLatin1String(":/")) || QFileInfo(image).isAbsolute())
        return image;
    const QString beside = QDir(QFileInfo(presetPath).absolutePath()).filePath(image);
    if (!QFileInfo::exists(beside))
        return image;  // 找不到也别改口径：留给库去报“读不到这张图”
    const QString dir = resolvePresetDirPath(QString::fromLatin1(kImageDirectory));
    const bool inImageDir = QFileInfo(beside).absolutePath().compare(QDir(dir).absolutePath(),
                                                                    Qt::CaseInsensitive)
                            == 0;
    return inImageDir ? QFileInfo(beside).fileName() : beside;
}

bool loadImagePresetFile(const QString& path, ImagePreset* out, QString* error)
{
    QJsonObject root;
    if (!readPresetRoot(path, &root, error))
        return false;
    if (!isImagePresetRoot(root)) {
        if (error) {
            *error = QStringLiteral("这个文件不是图片预设（缺 \"kind\": \"%1\"）")
                         .arg(QLatin1String(kImagePresetKind));
        }
        return false;
    }
    ImagePreset preset;
    preset.source = path;
    preset.name = root.value(QStringLiteral("name")).toString().trimmed();
    if (preset.name.isEmpty())
        preset.name = QFileInfo(path).completeBaseName();
    preset.image = resolvePresetImage(path, root.value(QStringLiteral("image")).toString());
    if (preset.image.isEmpty()) {
        if (error)
            *error = QStringLiteral("图片预设里没写 \"image\"");
        return false;
    }
    const QJsonObject box = root.value(QStringLiteral("content")).toObject();
    if (box.isEmpty()) {
        // 没写范围就按自动值填，别让用户面对一块空框
        preset.content = ktype::autoContentBox(preset.image);
    } else {
        preset.content.x = qBound(0.0, doubleOf(box, "x", 0.0), 1.0);
        preset.content.y = qBound(0.0, doubleOf(box, "y", 0.0), 1.0);
        preset.content.w = qBound(0.01, doubleOf(box, "w", 1.0), 1.0);
        preset.content.h = qBound(0.01, doubleOf(box, "h", 1.0), 1.0);
    }
    preset.order = intOf(root, "order", 9999);
    // 可选的 "popOrigin"：写序号也行，写 bottomLeft / topRight 这种名字也行
    if (root.contains(QStringLiteral("popOrigin"))) {
        const QJsonValue origin = root.value(QStringLiteral("popOrigin"));
        int value = -1;
        if (origin.isDouble()) {
            value = qBound(0, int(origin.toDouble(-1.0)), int(ktype::PopOrigin::BubbleTopRight));
        } else {
            static const char* const names[] = {"bottomLeft", "bottomRight", "center",
                                                "topLeft", "topRight"};
            const QString text = origin.toString().trimmed();
            for (int i = 0; i < 5; ++i) {
                if (text.compare(QLatin1String(names[i]), Qt::CaseInsensitive) == 0) {
                    value = i;
                    break;
                }
            }
        }
        preset.popOrigin = value;
    }
    if (out)
        *out = preset;
    return true;
}

QVector<ImagePreset> collectImagePresets(const QString& dir, int* skipped)
{
    QVector<ImagePreset> list;
    int ignored = 0;
    const QDir folder(dir);
    const QStringList files = folder.entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name);
    for (const QString& file : files) {
        ImagePreset preset;
        QString error;
        if (!loadImagePresetFile(folder.filePath(file), &preset, &error)) {
            ++ignored;
            continue;
        }
        // json 还在、图没了（只删了 png）：这一项当无效跳过，别在画廊里留个点不开的空壳
        if (!preset.image.startsWith(QLatin1String(":/")) && !QFileInfo::exists(findImageFile(preset.image))) {
            ++ignored;
            continue;
        }
        list.push_back(preset);
    }
    if (skipped)
        *skipped += ignored;

    const auto countOf = [&list](const QString& name) {
        int n = 0;
        for (const ImagePreset& preset : list) {
            if (preset.name == name)
                ++n;
        }
        return n;
    };
    for (ImagePreset& preset : list) {
        preset.label = preset.name;
        if (countOf(preset.name) > 1)
            preset.label = QStringLiteral("%1（%2）").arg(preset.name, QFileInfo(preset.source).fileName());
    }

    std::sort(list.begin(), list.end(), [](const ImagePreset& a, const ImagePreset& b) {
        if (a.order != b.order)
            return a.order < b.order;
        if (a.name != b.name)
            return a.name < b.name;
        return a.source < b.source;
    });
    return list;
}

// 导出图片预设：写“图 + 范围 + 弹出原点”，不写文字/节奏那些（那是风格预设的事）
bool saveImagePresetFile(const QString& path, const QString& name, const QString& image,
                         const ktype::ContentBox& content, QString* error, int popOrigin)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QJsonObject box;
    box.insert(QStringLiteral("x"), content.x);
    box.insert(QStringLiteral("y"), content.y);
    box.insert(QStringLiteral("w"), content.w);
    box.insert(QStringLiteral("h"), content.h);

    QJsonObject root;
    root.insert(QStringLiteral("kind"), QLatin1String(kImagePresetKind));
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("name"), name.isEmpty() ? QFileInfo(path).completeBaseName() : name);
    root.insert(QStringLiteral("image"), image);
    root.insert(QStringLiteral("content"), box);
    if (popOrigin >= 0)
        root.insert(QStringLiteral("popOrigin"), popOrigin);

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error)
            *error = QStringLiteral("无法写入 %1").arg(QDir::toNativeSeparators(path));
        return false;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        if (error)
            *error = QStringLiteral("写入失败 %1").arg(QDir::toNativeSeparators(path));
        return false;
    }
    return true;
}

// 把一张底图复制进 images/：同名先问（自检不弹框），源就是目标时什么都不做。
// 出去（导出图片预设）和进来（导入图片预设）都走这一个，行为一致。
// 先拷成 .tmp 再替换正式文件：拷贝中途失败（杀软占用、磁盘满）最坏只留一个 .tmp，
// 原来那张 png 不会被“先删后拷”坑掉——别的图片预设还指着它呢。
bool copyImageIntoDirectory(const QString& source, const QString& target, bool selfTest, QWidget* parent,
                            QString* error)
{
    if (source.isEmpty() || !QFileInfo::exists(source)) {
        if (error)
            *error = QStringLiteral("图读不到：%1").arg(QDir::toNativeSeparators(source));
        return false;
    }
    if (QFileInfo(source).absoluteFilePath() == QFileInfo(target).absoluteFilePath())
        return true;

    QDir().mkpath(QFileInfo(target).absolutePath());
    if (QFileInfo::exists(target)) {
        bool overwrite = true;
        if (!selfTest) {
            const auto answer = QMessageBox::question(
                parent, QStringLiteral("覆盖底图"),
                QStringLiteral("%1 已存在，要覆盖吗？").arg(QDir::toNativeSeparators(target)),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            overwrite = answer == QMessageBox::Yes;
        }
        if (!overwrite) {
            if (error)
                *error = QStringLiteral("已取消（没有覆盖底图）");
            return false;
        }
    }

    const QString temp = target + QStringLiteral(".tmp");
    QFile::remove(temp);
    if (!QFile::copy(source, temp)) {
        QFile::remove(temp);
        if (error)
            *error = QStringLiteral("复制不进 %1").arg(QDir::toNativeSeparators(target));
        return false;
    }
    if (QFileInfo::exists(target) && !QFile::remove(target)) {
        QFile::remove(temp);
        if (error)
            *error = QStringLiteral("替换不掉旧文件 %1").arg(QDir::toNativeSeparators(target));
        return false;
    }
    if (!QFile::rename(temp, target)) {
        QFile::remove(temp);
        if (error)
            *error = QStringLiteral("改名为 %1 失败").arg(QDir::toNativeSeparators(target));
        return false;
    }
    return true;
}

// ---------------------------------------------------------------- 界面配置
// 只记“预设目录”这一类界面状态（不是生成参数，所以不放进预设文件）。
// 位置：程序目录/gui-config.json —— 随包可携带，也能直接手改。

// 面板上显示尺寸用：图就在 images/ 里（工作目录 → exe 目录，跟图片预设目录同一套顺序）。
// 返回绝对路径——库的 resolveImagePath 会给任何相对路径再拼一次底图目录，这里给相对的会拼成 images/images/
// 空名字 = 内置通用图：先找 generic.png，没有就退到 generic_down.png（删掉单图预设之后仍然开箱可用）
QString findImageFile(const QString& image)
{
    const QString dir = QFileInfo(resolvePresetDirPath(QString::fromLatin1(kImageDirectory)))
                            .absoluteFilePath();
    if (image.isEmpty()) {
        const QDir folder(dir);
        const QString plain = folder.filePath(QStringLiteral("generic.png"));
        if (QFileInfo::exists(plain))
            return plain;
        const QString down = folder.filePath(QStringLiteral("generic_down.png"));
        if (QFileInfo::exists(down))
            return down;
        return plain;
    }
    if (image.startsWith(QLatin1String(":/")) || QFileInfo(image).isAbsolute())
        return image;
    return QDir(dir).filePath(image);
}

