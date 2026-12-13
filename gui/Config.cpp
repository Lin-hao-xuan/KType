#include "Config.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>

QString configFilePath()
{
    return QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("gui-config.json"));
}

QJsonObject readConfigRoot(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QJsonObject();
    return QJsonDocument::fromJson(file.readAll()).object();
}

bool writeConfigRoot(const QString& path, const QJsonObject& root, QString* error)
{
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

// 上次关窗时的整套状态（参数 + 正文 + 底图/排版区 + 用过的图片预设名），下次启动原样摆回来。
// 只放 gui-config.json，不混进预设文件：这是“我上次做到哪”，不是一套可以分享的风格。
bool readSessionFromConfig(const QString& path, ktype::Options* options, PresetText* text,
                           QString* imagePreset, QStringList* warnings)
{
    const QJsonObject session = readConfigRoot(path).value(QStringLiteral("session")).toObject();
    if (session.isEmpty())
        return false;

    ktype::Options loaded;  // 会话是完整快照，从库默认值起叠，漏字段就是默认值
    loaded = patchOptions(loaded, session, text, warnings, QString());
    loaded.image = normalizeImagePath(loaded.image);  // 老写法/搬过家的路径归一化
    if (imagePreset)
        *imagePreset = session.value(QStringLiteral("imagePreset")).toString();
    if (options)
        *options = loaded;
    return true;
}

bool writeSessionToConfig(const QString& path, const ktype::Options& options, const QString& content,
                          const QString& imagePreset, QString* error)
{
    QJsonObject root = readConfigRoot(path);
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("session"), sessionToJson(options, content, imagePreset));
    return writeConfigRoot(path, root, error);
}

// 三栏宽度：只记左、右两栏的像素宽，中间那栏永远是“剩下的”
bool readLayoutFromConfig(const QString& path, int* imagePanel, int* optionsPanel,
                          bool* showImagePanel, bool* showOptionsPanel)
{
    const QJsonObject layout = readConfigRoot(path).value(QStringLiteral("layout")).toObject();
    if (layout.isEmpty())
        return false;
    if (imagePanel)
        *imagePanel = layout.value(QStringLiteral("imagePanel")).toInt(*imagePanel);
    if (optionsPanel)
        *optionsPanel = layout.value(QStringLiteral("optionsPanel")).toInt(*optionsPanel);
    if (showImagePanel)
        *showImagePanel = layout.value(QStringLiteral("showImagePanel")).toBool(true);
    if (showOptionsPanel)
        *showOptionsPanel = layout.value(QStringLiteral("showOptionsPanel")).toBool(true);
    return true;
}

bool writeLayoutToConfig(const QString& path, int imagePanel, int optionsPanel,
                         bool showImagePanel, bool showOptionsPanel)
{
    QJsonObject root = readConfigRoot(path);
    root.insert(QStringLiteral("version"), 1);
    QJsonObject layout;
    layout.insert(QStringLiteral("imagePanel"), imagePanel);
    layout.insert(QStringLiteral("optionsPanel"), optionsPanel);
    layout.insert(QStringLiteral("showImagePanel"), showImagePanel);
    layout.insert(QStringLiteral("showOptionsPanel"), showOptionsPanel);
    root.insert(QStringLiteral("layout"), layout);
    return writeConfigRoot(path, root, nullptr);
}

// 底图路径解析（定义在下面）：界面显示、自动排版区、编辑模式都要用，先声明
