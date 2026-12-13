#include "Internal.h"

#include <QDebug>

namespace ktype {

void createEmojiGif(const QString& text, const QString& saveFileName, const Options& options)
{
    QString error;
    if (!createEmojiGifChecked(text, saveFileName, options, &error))
        qWarning().noquote() << "[ktype] 生成表情失败：" << error;
}

QFont defaultTextFont()
{
    QFont font;
    font.setFamilies({QStringLiteral("Microsoft YaHei"), QStringLiteral("Microsoft YaHei UI")});
    font.setFamily(QStringLiteral("Microsoft YaHei"));
    font.setWeight(QFont::DemiBold);
    return font;
}

}  // namespace ktype
