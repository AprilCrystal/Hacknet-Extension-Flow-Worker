#include "ui/Language.h"
#include "ui/MainWindow.h"

#include <QApplication>
#include <QSettings>
#include <QTimer>
#include <QDir>
#include <QFileInfo>
#include <QMessageBox>

int main(int argc, char **argv)
{
    if (qEnvironmentVariableIsEmpty("QT_MEDIA_BACKEND"))
        qputenv("QT_MEDIA_BACKEND", "ffmpeg");
    QApplication app(argc, argv);
    app.setOrganizationName("HEFW");
    app.setApplicationName("Hacknet Extension Flow Worker");
    app.setStyle("Fusion");
    QDir base(app.applicationDirPath());
    const bool portable = base.exists("portable.flag");
    if (portable && !base.mkpath("data")) {
        QMessageBox::critical(nullptr, QObject::tr("无法写入个人配置"), QObject::tr("请将便携版解压到可写目录。"));
        return 1;
    }
    QSettings workspace(portable ? base.filePath("data/workspace.ini")
                        : QSettings(QSettings::IniFormat, QSettings::UserScope,
                                    app.organizationName(), "workspace").fileName(),
                        QSettings::IniFormat);
    if (portable && !workspace.isWritable()) {
        QMessageBox::critical(nullptr, QObject::tr("无法保存布局"), QObject::tr("请将便携版解压到可写目录。"));
        return 1;
    }
    hefw::useLanguage(workspace.value("language").toString());
    hefw::MainWindow window(workspace);
    if (app.arguments().contains("--smoke-test")) {
        window.setAttribute(Qt::WA_DontShowOnScreen);
        QTimer::singleShot(0, &app, [] { QCoreApplication::exit(0); });
    }
    window.show();
    for (const auto &path : app.arguments().mid(1))
        if (path != "--smoke-test")
            window.openFile(path);
    return app.exec();
}
