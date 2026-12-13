#pragma once

// 界面配置：只记“上次关窗时的整套状态”（参数 + 正文 + 底图/渲染区 + 用过的图片预设名）。
// 位置：程序目录/gui-config.json —— 随包可携带，也能直接手改。

#include "PresetIO.h"

#include <QJsonObject>
#include <QString>
#include <QStringList>

QString configFilePath();
QJsonObject readConfigRoot(const QString& path);
bool writeConfigRoot(const QString& path, const QJsonObject& root, QString* error);
bool readSessionFromConfig(const QString& path, ktype::Options* options, PresetText* text,
                           QString* imagePreset, QStringList* warnings);
bool writeSessionToConfig(const QString& path, const ktype::Options& options, const QString& content,
                          const QString& imagePreset, QString* error);

// 三栏的宽度与折叠状态：跟会话分开存（换套参数不该把栏宽也换掉），同一份 gui-config.json
bool readLayoutFromConfig(const QString& path, int* imagePanel, int* optionsPanel,
                          bool* showImagePanel, bool* showOptionsPanel);
bool writeLayoutToConfig(const QString& path, int imagePanel, int optionsPanel,
                         bool showImagePanel, bool showOptionsPanel);
