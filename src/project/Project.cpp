#include "Project.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QXmlStreamWriter>

namespace hefw {
namespace {
constexpr auto kEntry = "ExtensionInfo.xml";
constexpr auto kMission = "Missions/Start.xml";

QString tr(const char *message)
{
    return QCoreApplication::translate("Project", message);
}

QByteArray entryXml(const QString &name)
{
    QByteArray data;
    QXmlStreamWriter xml(&data);
    xml.setAutoFormatting(true);
    xml.writeStartDocument();
    xml.writeStartElement("ExtensionInfo");
    xml.writeTextElement("Name", name);
    xml.writeTextElement("AllowSaves", "true");
    xml.writeTextElement("StartingMission", kMission);
    xml.writeTextElement("StartingActions", "NONE");
    xml.writeTextElement("HasIntroStartup", "false");
    xml.writeEndElement();
    xml.writeEndDocument();
    return data;
}

constexpr auto kStartXml = R"(<?xml version="1.0" encoding="UTF-8"?>
<mission activeCheck="false">
    <goals></goals>
    <nextMission>NONE</nextMission>
    <email>
        <sender>Operator</sender>
        <subject>Connection established</subject>
        <body>Your terminal is online.</body>
        <attachments></attachments>
    </email>
</mission>
)";

// 只允许创建新文件，失败时不删除同名的既有文件。
QString writeNew(const QString &path, const QByteArray &data)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return tr("无法创建 %1\n%2").arg(path, file.errorString());
    if (file.write(data) != data.size() || !file.flush()) {
        const auto error = tr("写入失败 %1\n%2").arg(path, file.errorString());
        file.remove();
        return error;
    }
    return {};
}

Project initialize(const QString &directory, bool create, bool pf)
{
    QDir root(directory);
    if (directory.isEmpty() || !root.exists() || root.isRoot() || !root.isReadable())
        return {{}, tr("请选择可读取的扩展文件夹。")};
    const auto flags = QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot;
    if (create && !root.isEmpty(flags))
        return {{}, tr("新建项目需要空文件夹。已有扩展请使用“导入扩展”。")};
    if (!create && !QFileInfo(root.filePath(kEntry)).isFile())
        return {{}, tr("所选目录缺少 ExtensionInfo.xml。")};
    if (!root.entryList({"*.hefw"}, QDir::Files | QDir::Hidden | QDir::System).isEmpty())
        return {{}, tr("此目录已有项目，请直接打开 .hefw 文件。")};

    const auto file = root.absoluteFilePath(root.dirName() + ".hefw");
    const QJsonObject config{{"version", 1}, {"target", pf ? "pathfinder" : "vanilla"}};
    const auto data = QJsonDocument(config).toJson();
    if (!create)
        return {file, writeNew(file, data), pf};

    QStringList folders;
    QStringList files;
    auto rollback = [&](const QString &error) {
        for (const auto &path : files)
            QFile::remove(path);
        for (const auto &folder : folders)
            root.rmdir(folder);
        return Project{{}, error};
    };
    QStringList paths{"Nodes", "Missions"};
    if (pf)
        paths << "Plugins" << "Plugins/Configs";
    for (const auto &folder : paths) {
        if (!root.mkdir(folder))
            return rollback(tr("无法创建目录 %1").arg(root.filePath(folder)));
        folders.prepend(folder);
    }
    for (const auto &path : {root.filePath(kMission), root.filePath(kEntry)}) {
        const auto error = writeNew(path, path.endsWith(kEntry) ? entryXml(root.dirName())
                                                                 : QByteArray(kStartXml));
        if (!error.isEmpty())
            return rollback(error);
        files.append(path);
    }
    const auto error = writeNew(file, data);
    if (!error.isEmpty())
        return rollback(error);
    return {file, {}, pf};
}
}

Project Project::create(const QString &directory, bool pf)
{
    return initialize(directory, true, pf);
}

Project Project::importExtension(const QString &directory, bool pf)
{
    return initialize(directory, false, pf);
}

Project Project::open(const QString &file)
{
    const QFileInfo info(file);
    if (!info.isFile() || info.suffix().compare("hefw", Qt::CaseInsensitive) != 0)
        return {{}, tr("请选择 .hefw 项目文件。")};
    QFile input(file);
    if (!input.open(QIODevice::ReadOnly))
        return {{}, input.errorString()};
    const auto doc = QJsonDocument::fromJson(input.readAll());
    if (!doc.isObject() || doc["version"].toInt() != 1)
        return {{}, tr("项目配置损坏或版本不受支持。")};
    const bool pf = doc["target"].toString() == "pathfinder";
    if (!pf && doc["target"].toString() != "vanilla")
        return {{}, tr("目标环境缺失或不受支持。")};
    if (!QFileInfo(info.dir().filePath(kEntry)).isFile())
        return {{}, tr("项目目录缺少 ExtensionInfo.xml。")};
    return {info.absoluteFilePath(), {}, pf};
}

QString Project::changeTarget(const QString &file, bool pf)
{
    const auto project = open(file);
    if (!project.error.isEmpty() || project.pathfinder == pf)
        return project.error;
    QFile input(file);
    if (!input.open(QIODevice::ReadOnly))
        return input.errorString();
    auto doc = QJsonDocument::fromJson(input.readAll()).object();
    input.close();
    if (doc.value("version").toInt() != 1)
        return tr("项目配置已更改，请重新打开。");
    doc["target"] = pf ? "pathfinder" : "vanilla";
    auto data = QJsonDocument(doc).toJson();
    QSaveFile out(file);
    if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size() || !out.commit())
        return out.errorString();
    return {};
}
}
