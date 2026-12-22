#include "Project.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QXmlStreamWriter>

namespace hefw {
namespace {
constexpr auto kEntry = "ExtensionInfo.xml";
constexpr auto kMission = "Missions/Start.xml";

QString tr(const char *message)
{
    return QCoreApplication::translate("Project", message);
}

template<typename F> QByteArray document(F write)
{
    QByteArray data;
    QXmlStreamWriter xml(&data);
    xml.setAutoFormatting(true);
    xml.writeStartDocument();
    write(xml);
    xml.writeEndDocument();
    return data;
}

// 游戏把 ID 用作文件名和引用，只接受不含分隔符的写法。
bool plainId(const QString &id)
{
    static const QRegularExpression valid(R"(^[\p{L}\p{N}_][\p{L}\p{N}_.-]*$)");
    return valid.match(id).hasMatch() && !id.endsWith('.');
}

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

Project initialize(const QString &directory, bool create, bool pf, ProjectSetup setup = {})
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
    if (setup.name.trimmed().isEmpty()) setup.name = root.dirName();
    if (const auto problem = setup.problem(); !problem.isEmpty())
        return {{}, problem};
    const auto contents = setup.files();
    QStringList paths{"Nodes", "Missions"};
    if (pf)
        paths << "Plugins" << "Plugins/Configs";
    for (const auto &path : contents.keys())
        if (const auto folder = path.section('/', 0, -2); !folder.isEmpty() && !paths.contains(folder)) paths << folder;
    for (const auto &folder : paths) {
        if (!root.mkdir(folder))
            return rollback(tr("无法创建目录 %1").arg(root.filePath(folder)));
        folders.prepend(folder);
    }
    for (const auto &[path, content] : contents.asKeyValueRange()) {
        const auto error = writeNew(root.filePath(path), content);
        if (!error.isEmpty())
            return rollback(error);
        files.append(root.filePath(path));
    }
    const auto error = writeNew(file, data);
    if (!error.isEmpty())
        return rollback(error);
    return {file, {}, pf};
}
}

QString ProjectSetup::problem() const
{
    if (std::none_of(name.cbegin(), name.cend(), [](QChar c) { return c.isLetterOrNumber(); }))
        return tr("扩展名称至少需要一个字母或数字。");
    if (!nodeId.isEmpty() && !plainId(nodeId)) return tr("节点 ID 只能使用字母、数字、下划线、点和短横线。");
    if (!factionId.isEmpty() && !plainId(factionId)) return tr("阵营 ID 只能使用字母、数字、下划线、点和短横线。");
    if (nodeId.compare("playerComp", Qt::CaseInsensitive) == 0) return tr("playerComp 是玩家自己的计算机，请使用其他节点 ID。");
    return {};
}

QMap<QString, QByteArray> ProjectSetup::files() const
{
    QMap<QString, QByteArray> result;
    const auto node = "Nodes/" + nodeId + ".xml", group = "Factions/" + factionId + ".xml";
    constexpr auto start = "Actions/Start.xml";
    // 元素之间必须留有空白。游戏读完一个字段后会跳过紧接着的标签。
    result.insert(kEntry, document([&](QXmlStreamWriter &xml) {
        xml.writeStartElement("ExtensionInfo");
        xml.writeTextElement("Name", name.trimmed());
        if (!language.isEmpty()) xml.writeTextElement("Language", language);
        if (!description.trimmed().isEmpty()) xml.writeTextElement("Description", description.trimmed());
        xml.writeTextElement("AllowSaves", saves ? "true" : "false");
        if (!nodeId.isEmpty()) xml.writeTextElement("StartingVisibleNodes", nodeId);
        xml.writeTextElement("StartingMission", kMission);
        xml.writeTextElement("StartingActions", actions ? start : "NONE");
        if (!factionId.isEmpty()) xml.writeTextElement("Faction", group);
        if (!theme.isEmpty()) xml.writeTextElement("StartingTheme", theme);
        xml.writeTextElement("HasIntroStartup", intro ? "true" : "false");
        xml.writeEndElement();
    }));
    result.insert(kMission, document([&](QXmlStreamWriter &xml) {
        xml.writeStartElement("mission");
        xml.writeAttribute("activeCheck", "false");
        xml.writeStartElement("goals");
        xml.writeEndElement();
        xml.writeTextElement("nextMission", "NONE");
        xml.writeStartElement("email");
        xml.writeTextElement("sender", sender);
        xml.writeTextElement("subject", subject);
        xml.writeTextElement("body", body);
        xml.writeStartElement("attachments");
        if (!nodeId.isEmpty()) {
            xml.writeStartElement("link");
            xml.writeAttribute("comp", nodeId);
            xml.writeEndElement();
        }
        xml.writeEndElement();
        xml.writeEndElement();
        xml.writeEndElement();
    }));
    if (!nodeId.isEmpty())
        result.insert(node, document([&](QXmlStreamWriter &xml) {
            xml.writeStartElement("Computer");
            xml.writeAttribute("id", nodeId);
            xml.writeAttribute("name", nodeName.trimmed().isEmpty() ? nodeId : nodeName.trimmed());
            xml.writeAttribute("security", "1");
            xml.writeAttribute("allowsDefaultBootModule", "true");
            xml.writeTextElement("ports", "22");
            xml.writeStartElement("portsForCrack");
            xml.writeAttribute("val", "1");
            xml.writeEndElement();
            xml.writeEndElement();
        }));
    if (!factionId.isEmpty())
        result.insert(group, document([&](QXmlStreamWriter &xml) {
            xml.writeStartElement("CustomFaction");
            xml.writeAttribute("id", factionId);
            xml.writeAttribute("name", factionName.trimmed().isEmpty() ? factionId : factionName.trimmed());
            xml.writeAttribute("playerVal", "0");
            xml.writeCharacters("\n");
            xml.writeEndElement();
        }));
    if (actions)
        result.insert(start, document([&](QXmlStreamWriter &xml) {
            xml.writeStartElement("ConditionalActions");
            xml.writeStartElement("Instantly");
            xml.writeCharacters("\n");
            xml.writeEndElement();
            xml.writeEndElement();
        }));
    if (intro) result.insert("Intro.txt", introText.trimmed().toUtf8() + "\n");
    return result;
}

Project Project::create(const QString &directory, bool pf)
{
    ProjectSetup setup;
    setup.pathfinder = pf;
    return create(directory, setup);
}

Project Project::create(const QString &directory, const ProjectSetup &setup)
{
    return initialize(directory, true, setup.pathfinder, setup);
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
    if (!pf && doc["target"].toString() != "vanilla") {
        const bool missing = doc["target"].isUndefined() || doc["target"].isNull() || doc["target"].toString("?").isEmpty();
        return {{}, missing ? tr("项目配置没有写明目标环境。")
                            : tr("不支持目标环境 %1，可能由更新版本创建。").arg(doc["target"].toVariant().toString()), false, missing};
    }
    if (!QFileInfo(info.dir().filePath(kEntry)).isFile())
        return {{}, tr("项目目录缺少 ExtensionInfo.xml。")};
    return {info.absoluteFilePath(), {}, pf};
}

QString Project::changeTarget(const QString &file, bool pf)
{
    const auto project = open(file);
    if (!project.targetMissing && (!project.error.isEmpty() || project.pathfinder == pf))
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
