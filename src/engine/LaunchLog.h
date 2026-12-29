#pragma once
#include "LaunchProfile.h"

namespace LaunchLog {
using namespace Data;
inline QString instanceId(const QString &engine,const QString &weight,const QString &vision,int context,const QString &shared={}) {
    return digest(engine+"\n"+weight+"\n"+vision+"\n"+QString::number(context)+(shared.isEmpty()?QString():"\n"+shared)).left(16);
}
inline QString file(const QString &id) {
    const auto rel="run/logs/"+id+".log";
    return QRegularExpression("^[a-f0-9]{16}$").match(id).hasMatch() && under(home(),rel) ? path(rel) : QString();
}

// Also resolves logs created before the daemon began recording launch metadata.
struct Target {
    QString weight, vision, shared;
    QString log(const QString &engine,int ctx) const {
        return weight.isEmpty()?QString():file(instanceId(engine,weight,vision,ctx,shared));
    }
};
inline Target target(const Map &model,bool vision) {
    Target result;
    for (const auto &v:model.value("files").toList()) {
        const auto f=v.toMap();
        const auto name=QFileInfo(path("models/"+f.value("path").toString())).absoluteFilePath();
        if (f.value("role")=="weight") {
            if (model.contains("sharedShard") && !result.weight.isEmpty()) result.shared=name;
            else if (result.weight.isEmpty() || name<result.weight) result.weight=name;
        }
        if (vision && f.value("role")=="vision") result.vision=name;
    }
    return result;
}
inline QString rejectedProjector(const QString &engine,const QString &log,const QString &vision) {
    if (engine!="llama" || vision.isEmpty() || log.isEmpty()) return {};
    QFile input(log);
    if (!input.open(QIODevice::ReadOnly)) return {};
    if (input.size()>16384 && !input.seek(input.size()-16384)) return {};
    const auto tail=QString::fromUtf8(input.read(16384));
    const auto pos=tail.lastIndexOf("failed to load multimodal model, '"+vision+"'");
    if (pos<0 || tail.lastIndexOf("server is listening")>pos) return {};
    static const QRegularExpression type("load_hparams: unknown projector type: ([a-zA-Z0-9_.-]{1,96})");
    return type.match(tail.left(pos)).captured(1);
}
inline QString incompatibility(const Target &t,const QString &engine,int ctx) {
    if (engine!="llama" || t.vision.isEmpty()) return {};
    const auto log=t.log(engine,ctx);
    const QFileInfo info(log);
    if (!info.isFile()) return {};
    const auto server=LaunchProfile::llamaServerPath();
    if (server.isEmpty()) return {};
    // Never carry a rejection across a replacement of the model, projector or engine.
    for (const auto &name:{t.weight,t.vision,server}) {
        const QFileInfo item(name);
        if (!item.isFile() || item.lastModified()>info.lastModified() ||
            item.fileTime(QFileDevice::FileMetadataChangeTime)>info.lastModified()) return {};
    }
    return rejectedProjector(engine,log,t.vision);
}
}
