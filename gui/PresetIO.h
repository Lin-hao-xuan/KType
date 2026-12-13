#pragma once

// 风格预设（选项预设）的读写：一个预设一个 JSON，补丁语义——文件里写了的字段覆盖，没写的保持默认。
// 也放着会话快照用的 UiState / stateKey。

#include "KType.h"

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>

// 底图目录名：图（*.png）和图片预设（*.json）都放在这一层，库里不再内嵌任何图
inline constexpr char kImageDirectory[] = "images";
inline constexpr char kPresetKind[] = "ktype-emoji-preset";

// 面板刚打开时的正文。预设没写 content 就回到这一句——跟“没写的参数用默认值”一个口径
QString defaultMessageText();

// 撤销栈里的一档：Options 本身就是全部参数的快照，另外补上文字、预设索引
// （预设目录不是参数，不进撤销栈）
struct UiState {
    QString text;
    ktype::Options options;
    int preset = 0;
};

// 把一档状态压成一串字，用来判断“这次提交跟栈顶是不是同一个样子”
QString stateKey(const UiState& state);

// 预设里的正文：specified=false 表示“文件没写 content”，那就别动面板上现有的文字
struct PresetText {
    bool specified = false;
    QString value;
};

// 下拉框里的一个预设：显示名 + 文件路径
struct PresetEntry {
    QString name;   // 文件里的 "name"（没写就用文件名主干）
    QString label;  // 下拉框里真正显示的字：重名时带上文件名
    QString source;
    int order = 9999;  // 文件里的 "order"，越小越靠前；导出的文件没写就排在后面
};

bool isPresetRoot(const QJsonObject& root);
QJsonObject optionsToJson(const ktype::Options& o, const QString& sourceText, bool includeImage = true);
QJsonObject sessionToJson(const ktype::Options& o, const QString& content, const QString& imagePreset);
int intOf(const QJsonObject& obj, const char* key, int fallback);
double doubleOf(const QJsonObject& obj, const char* key, double fallback);
bool boolOf(const QJsonObject& obj, const char* key, bool fallback);
int visibleCharCount(const QString& text);
ktype::Options patchOptions(ktype::Options o, const QJsonObject& root,
                            PresetText* presetText = nullptr, QStringList* warnings = nullptr,
                            const QString& fallbackText = QString());
bool savePresetFile(const QString& path, const ktype::Options& options, QString* error,
                    const QString& text = QString());
bool readPresetRoot(const QString& path, QJsonObject* root, QString* error);
bool loadPresetFile(const QString& path, ktype::Options* options, QString* error,
                    PresetText* text = nullptr, QStringList* warnings = nullptr,
                    const QString& fallbackText = QString());
QString resolvePresetDirPath(const QString& dir);
QString imageDirectoryAbsolutePath();
QString portableImagePath(const QString& image);
QString normalizeImagePath(const QString& image);
QVector<PresetEntry> collectPresetEntries(const QString& dir, int* skipped = nullptr);
