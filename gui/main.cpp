#include "GuiCommon.h"
#include "MainWindow.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("KType"));
    QApplication::setApplicationDisplayName(QStringLiteral("KType"));
    // 窗口/任务栏图标：ico 编在 Qt 资源里（同一份也挂在 exe 资源上，给资源管理器用）
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/ktype.ico")));

    // --shot <png>：生成一次预览、截图、退出。用来在没有人工介入的情况下自检界面
    const QStringList args = QApplication::arguments();
    const int shotIndex = args.indexOf(QStringLiteral("--shot"));
    const QString shotPath = shotIndex > 0 && shotIndex + 1 < args.size() ? args.at(shotIndex + 1) : QString();
    const int presetIndex = args.indexOf(QStringLiteral("--preset"));
    const int preset = presetIndex > 0 && presetIndex + 1 < args.size() ? args.at(presetIndex + 1).toInt() : -1;
    const int imageIndex = args.indexOf(QStringLiteral("--image"));
    const int imagePreset =
        imageIndex > 0 && imageIndex + 1 < args.size() ? args.at(imageIndex + 1).toInt() : -1;

    // 只有人真正在用的那条路径才读写会话：--uitest / --shot / --preset / --image 是跑批，
    // 既不该被上次的状态污染（自检断言默认文本），也不该反过来改掉用户的开关。
    const bool interactive = !args.contains(QStringLiteral("--uitest")) && shotPath.isEmpty()
                             && preset < 0 && imagePreset < 0;

    MainWindow window(interactive);
    window.show();
    if (preset >= 0) {
        window.applyPreset(preset);
        window.commitPending(true);  // 先落地，好让动画从 0 秒开始正常播
    }
    if (imagePreset >= 0)
        window.applyImagePresetIndex(imagePreset);

    if (args.contains(QStringLiteral("--uitest")))
        return window.selfTestUi();

    // --edit：进“调整渲染区”再截图，用来在没有人工介入的情况下看编辑态
    if (args.contains(QStringLiteral("--edit"))) {
        for (QPushButton* button : window.findChildren<QPushButton*>()) {
            if (button->text() == QStringLiteral("调整渲染区")) {
                button->click();
                break;
            }
        }
    }

    // --custom：手改一个渲染区百分比 + 一个节奏值再截图，用来看两个“自定义”标签的样子
    if (args.contains(QStringLiteral("--custom")))
        window.nudgeForCustomShot();

    if (!shotPath.isEmpty()) {
        QTimer::singleShot(2600, &window, [&window, shotPath] {
            window.commitPending(false);  // 还有挂起的改动才落地（落地会重启动画）
            // 落地会新建 QMovie，第 0 帧是弹出动画的 0 缩放（全透明），
            // 立刻 grab 会截到空画布；等半秒让动画走进来再截
            QTimer::singleShot(520, &window, [&window, shotPath] {
                window.grab().save(shotPath);
                QFile log(shotPath + QStringLiteral(".txt"));
                if (log.open(QIODevice::WriteOnly | QIODevice::Text)) {
                    QTextStream out(&log);
                    out << window.size().width() << "x" << window.size().height() << "\n";
                }
                QApplication::quit();
            });
        });
    }
    return QApplication::exec();
}
