#pragma once

#include <QMap>
#include <QString>

namespace hefw {

// 新建扩展时填写的内容。默认值对应最小的可用扩展。
struct ProjectSetup
{
    QString name, description, language, theme;
    bool pathfinder = false, saves = true;
    QString sender = "Operator", subject = "Connection established", body = "Your terminal is online.";
    // 留空表示不创建。
    QString nodeId, nodeName, factionId, factionName;
    bool actions = false;
    // 片头文字写入 Intro.txt。
    bool intro = false;
    QString introText;
    // 将要创建的文件，相对路径对应内容，不含 .hefw。
    QMap<QString, QByteArray> files() const;
    // 不能创建的原因，没有问题时为空。
    QString problem() const;
};

struct Project
{
    QString file;
    QString error;
    bool pathfinder = false;
    // 配置完好，但没有写明目标环境。
    bool targetMissing = false;
    static QString changeTarget(const QString &file, bool pathfinder);

    static Project create(const QString &directory, bool pathfinder = false);
    static Project create(const QString &directory, const ProjectSetup &setup);
    static Project importExtension(const QString &directory, bool pathfinder = false);
    static Project open(const QString &file);
};

}
