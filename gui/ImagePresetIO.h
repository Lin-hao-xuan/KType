#pragma once

// 图片预设：一张底图 + 一块渲染区（归一化到整张图），单独一个 kind，和风格预设放同目录也不打架。

#include "PresetIO.h"

#include <QJsonObject>
#include <QString>
#include <QVector>

class QWidget;

inline constexpr char kImagePresetKind[] = "ktype-emoji-image-preset";

struct ImagePreset {
    QString name;
    QString label;
    QString source;
    QString image;  // 已解析过的路径（可能就是 json 里那个相对名）
    ktype::ContentBox content;
    // 弹出动画的缩放原点（ktype::PopOrigin 的序号）：跟着气泡尾巴朝哪边走。
    // -1 = 预设没规定，套用时不动用户当前的选择。
    int popOrigin = -1;
    int order = 9999;
};

bool isImagePresetRoot(const QJsonObject& root);
QString resolvePresetImage(const QString& presetPath, const QString& image);
bool loadImagePresetFile(const QString& path, ImagePreset* out, QString* error);
QVector<ImagePreset> collectImagePresets(const QString& dir, int* skipped = nullptr);
bool saveImagePresetFile(const QString& path, const QString& name, const QString& image,
                         const ktype::ContentBox& content, QString* error, int popOrigin = -1);
bool copyImageIntoDirectory(const QString& source, const QString& target, bool selfTest,
                            QWidget* parent, QString* error);

// 底图路径解析：界面显示、自动排版区、编辑模式都要用
QString findImageFile(const QString& image);
