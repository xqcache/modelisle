#pragma once
#include "DraftFiles.h"
#include "DraftSources.h"
#include "Removal.h"
#include "engine/LaunchLog.h"

namespace ModelHealth {
using namespace Data;
inline bool ok(const QString &s) {
    return s=="present" || s=="verified" || s=="installed";
}
inline QString label(const QString &s,bool zh) {
    static const QMap<QString,QStringList> names{
        {"incompatible",{"Unsupported draft for this engine version","当前工具版本不支持该草稿模型"}},
        {"unsupported",{"Unsupported projector","投影不兼容"}},
        {"present",{"Not verified","未校验"}},{"verified",{"Verified","校验通过"}},
        {"installed",{"Installed","已安装"}},{"missing",{"Missing file","文件缺失"}},
        {"unreadable",{"Cannot read","无法读取"}},{"size",{"Wrong size","大小不符"}},
        {"hash",{"Hash mismatch","校验失败"}},{"invalid",{"Invalid path","路径无效"}},
        {"manifest",{"Incomplete manifest","清单不全"}},{"engine",{"Not installed","未安装"}}};
    return names.contains(s)?names.value(s).at(zh?1:0):s;
}
inline QString stamp(const QFileInfo &info) {
    return QString::number(info.size())+"/"+QString::number(info.lastModified().toMSecsSinceEpoch())
        +"/"+QString::number(info.fileTime(QFileDevice::FileMetadataChangeTime).toMSecsSinceEpoch());
}
// Only a full, explicit verification reads the weights. A changed file invalidates the cached result.
inline Map inspect(Map f,bool verify) {
    const auto rel=f.value("path").toString();
    const auto expected=f.value("size").toLongLong();
    const auto sha256=f.value("sha256").toString().toLower();
    const auto blob=f.value("gitBlob").toString();
    const bool git=sha256.isEmpty() && DraftFiles::hexHash(blob,40) && rel.endsWith("/config.json") && expected<=1024*1024;
    const auto hash=git?blob:sha256;
    const auto root=path("models");
    QString state;
    if (!under(home(),"models") || !under(root,rel)) state="invalid";
    else {
        QFileInfo info(root+"/"+rel);
        f["actual"]=info.size();
        if (!info.exists()) state="missing";
        else if (!info.isFile() || !info.isReadable()) state="unreadable";
        else if (info.size()<=0 || (expected>0 && info.size()!=expected)) state="size";
        else if (!git && !DraftFiles::hexHash(hash,64)) state="present";
        else {
            const auto key="cache/metadata/check-"+digest(rel+"|"+hash)+".json";
            const auto before=stamp(info);
            const auto cached=under(home(),key)?read(key):Map{};
            state="present";
            if (verify) {
                QString got;
                if (git) {
                    QFile input(info.absoluteFilePath());
                    if (input.open(QIODevice::ReadOnly) && input.size()<=1024*1024) {
                        auto data=QByteArray("blob ")+QByteArray::number(input.size())+'\0'+input.readAll();
                        got=QString::fromLatin1(QCryptographicHash::hash(data,QCryptographicHash::Sha1).toHex());
                    }
                } else got=sha(info.absoluteFilePath());
                if (got.isEmpty() || stamp(QFileInfo(info.absoluteFilePath()))!=before) state="unreadable";
                else {
                    state=got==hash?"verified":"hash";
                    if (under(home(),key) && QDir().mkpath(path("cache/metadata")))
                        write(key,{{"stamp",before},{"state",state}});
                }
            } else if (cached.value("stamp")==before) {
                const auto status=cached.value("state").toString();
                if (status=="hash" || status=="verified") state=status;
            }
        }
    }
    f["state"]=state;
    return f;
}
inline Map report(const Map &m,QString engine,bool verify=false,Map opts={}) {
    if (m.isEmpty() || m.value("managedExternally").toBool()) return {};
    if (engine.isEmpty()) engine=settings().value("defaultEngine").toString();
    if (opts.isEmpty()) opts=engine=="splash"?profile(m):LaunchProfile::saved(engine,idOf(m));
    List rows;
    int issues=0,blocked=0,weights=0,visions=0;
    QStringList repair;
    qint64 bytes=0;
    auto add=[&](Map f,bool required) {
        const auto st=f.value("state").toString();
        f["required"]=required;
        if (!ok(st)) {
            ++issues;
            if (required) ++blocked;
        }
        rows << f;
    };
    bool vision=opts.value("vision",true).toBool() || opts.value("ocr").toBool() || isXiaomiOcr(m);
    const auto target=LaunchLog::target(m,vision);
    const auto rejected=LaunchLog::incompatibility(target,engine,LaunchProfile::context(opts));
    QString projectorType;
    for (const auto &v:m.value("files").toList()) {
        auto f=inspect(v.toMap(),verify);
        if (f.value("size").toLongLong()<=0 && ok(f.value("state").toString())) f["state"]="manifest";
        const auto role=f.value("role").toString();
        if (role=="weight") ++weights;
        else if (role=="vision") ++visions;
        else continue;
        auto rel=f.value("path").toString();
        auto rev=f.value("revision",m.value("revision")).toString();
        const auto state=f.value("state").toString();
        if ((state=="missing" || state=="size" || state=="hash") &&
            DraftFiles::hexHash(rev,40) && DraftFiles::hexHash(f.value("sha256").toString(),64) &&
            f.value("size").toLongLong()>0 && safeRepo(m.value("repo").toString()) &&
            rel.startsWith(m.value("repo").toString()+"/")) {
            repair << rel;
            bytes+=f.value("size").toLongLong();
            f["repairable"]=true;
        }
        if (role=="vision" && ok(state) && !rejected.isEmpty() &&
            QFileInfo(path("models/"+rel)).absoluteFilePath()==target.vision) {
            projectorType=rejected;
            f["integrity"]=state;
            f["state"]="unsupported";
            f["projectorType"]=rejected;
        }
        add(f,role=="weight" || vision);
    }
    if (!weights || weights!=m.value("parts",weights).toInt())
        add({{"role","weight"},{"state","manifest"}},true);
    if (!visions && (opts.value("vision").toBool() || opts.value("ocr").toBool() || isXiaomiOcr(m)))
        add({{"role","vision"},{"state","manifest"}},true);
    const auto folder=DraftFiles::binding(m,engine);
    bool useDraft=!folder.isEmpty() && (engine!="splash" || opts.value("draftEnabled",true).toBool());
    if (!folder.isEmpty()) {
        auto pkg=DraftFiles::manifest(folder);
        QString state=pkg.value("engine","splash")==engine?"verified":"manifest";
        QStringList bad;
        qint64 total=0;
        for (const auto &name:DraftFiles::payload(pkg)) {
            const auto rel=folder+"/"+name;
            Map f{{"path",rel}};
            for (const auto &v:pkg.value("files").toList())
                if (v.toMap().value("path")==rel) f=v.toMap();
            auto row=inspect(f,verify);
            total+=row.value("actual").toLongLong();
            const auto st=row.value("state").toString();
            if (!ok(st)) {state=st;bad<<rel;}
            else if (ok(state) && st=="present") state=st;
        }
        if (ok(state) && DraftFiles::incompatible(pkg,true)) state="incompatible";
        if (engine=="llama" && ok(state) && DraftFiles::ggufPath(m).isEmpty()) state="manifest";
        add({{"role","draft"},{"path",bad.isEmpty()?pkg.value("repo",folder).toString():bad.join(", ")},
             {"folder",folder},{"state",state},{"size",total}},useDraft);
    }
    const auto tool=Registry::find(engine);
    if (tool && tool->background)
        add({{"role","engine"},{"path",tool->display},{"state",LaunchProfile::installed(engine)?"installed":"engine"}},true);
    return {{"id",idOf(m)},{"engine",engine},{"rows",rows},{"issues",issues},{"blocked",blocked},
            {"projectorType",projectorType},
            {"canDisableVision",!projectorType.isEmpty() && !isXiaomiOcr(m) && !opts.value("ocr").toBool()},
            {"vision",vision && visions>0},{"draft",useDraft},{"repair",repair},{"bytes",bytes}};
}

inline QString blocker(const Map &report,bool zh) {
    QStringList errors;
    for (const auto &v:report.value("rows").toList()) {
        const auto f=v.toMap();
        auto state=f.value("state").toString();
        // A previous rejection is diagnostic, not a permanent ban on a deliberate retry.
        if (state=="unsupported") continue;
        if (!ok(state) && f.value("required").toBool() && f.value("role")!="engine")
            errors<<label(state,zh)+" · "+f.value("path",f.value("role")).toString();
    }
    return errors.join("\n");
}

// A partial update pins the untouched files to their existing revisions.
inline Map selectFiles(const Map &local,Map plan,const QStringList &selection) {
    if (selection.isEmpty()) return plan;
    auto model=plan.value("model").toMap();
    auto files=model.value("files").toList();
    auto old=local.value("files").toList();
    if (files.size()!=old.size()) return {};
    QStringList names;
    qint64 bytes=0;
    for (int i=0;i<files.size();++i) {
        auto f=files[i].toMap();
        QString name=f.value("path").toString().section('/',2);
        if (selection.contains(name) && plan.value("names").toStringList().contains(name)) {
            names<<name;
            bytes+=f.value("size").toLongLong();
        } else {
            auto prior=old[i].toMap();
            if (!prior.contains("revision")) prior["revision"]=local.value("revision");
            files[i]=prior;
        }
    }
    if (names.size()!=selection.size()) return {};
    model["files"]=files;
    model["selectedUpdates"]=names;
    qint64 total=0;
    for (const auto &v:files) if(v.toMap().value("role")=="weight") total+=v.toMap().value("size").toLongLong();
    model["bytes"]=total;
    plan["names"]=names;
    plan["size"]=bytes;
    plan["model"]=model;
    return plan;
}

inline Map modelById(const QString &id) {
    for (const auto &entry:read("config/models.json").value("models").toList())
        if (idOf(entry.toMap())==id) return entry.toMap();
    return {};
}
inline Map boundCompatibility(const Map &model,const QString &engine,const Map &pkg) {
    auto verdict=DraftFiles::compatibility(pkg,true);
    if (!pkg.isEmpty() && verdict.value("compatibility")!="incompatible" && DraftSources::accepted(model,engine)) {
        verdict["compatibility"]="verified";
        verdict["compatibilityReason"]="runtime";
    }
    return verdict;
}
inline List localDrafts(const QString &engine, const Map &model) {
    const auto current=DraftFiles::binding(model,engine);
    const auto root=DraftFiles::modelsRoot();
    if (!under(home(),"models") || !under(root,"_shared/DFlash2")) return {};
    const auto dirs=QDir(root + "/" + DraftFiles::prefix).entryList(QDir::Dirs|QDir::NoDotAndDotDot|QDir::NoSymLinks);
    List rows;
    for (const auto &dir:dirs) {
        const auto folder=DraftFiles::prefix+dir;
        if (!DraftFiles::validFolder(folder)) continue;
        const auto pkg=DraftFiles::manifest(folder);
        if (pkg.value("engine","splash")!=engine) continue;
        qint64 total=0;
        bool ready=true;
        for (const auto &name:DraftFiles::payload(pkg)) {
            const QFileInfo info(root+"/"+folder+"/"+name);
            if (!info.isFile() || !info.isReadable() || info.size()<=0) ready=false;
            total+=info.size();
        }
        if (!ready && current!=folder) continue;
        Map row{{"folder",folder},{"repo",pkg.value("repo",dir)},{"bytes",total},
                {"file",pkg.value("sourceFile",DraftFiles::payload(pkg).last())},
                {"status",current==folder?"linked":"installed"}};
        row.insert(current==folder ? boundCompatibility(model,engine,pkg) : DraftFiles::compatibility(pkg,true));
        if (current==folder) rows.prepend(row);
        else rows.append(row);
    }
    return rows;
}

inline List bindingsFor(const Map &model) {
    List result;
    for (auto v:DraftFiles::engines()) {
        auto tool=v.toMap();
        const auto key=idOf(tool);
        const auto folder=DraftFiles::binding(model,key);
        auto pkg=DraftFiles::manifest(folder);
        if (!folder.isEmpty()) tool.insert(boundCompatibility(model,key,pkg));
        tool["folder"]=folder;
        tool["repo"]=pkg.value("repo",folder);
        tool["file"]=folder.isEmpty()?QVariant():pkg.value("sourceFile",DraftFiles::payload(pkg).last());
        tool["revision"]=pkg.value("revision");
        qint64 total=0;
        if (DraftFiles::validFolder(folder))
            for (const auto &name:DraftFiles::payload(pkg)) total+=QFileInfo(path("models/"+folder+"/"+name)).size();
        tool["bytes"]=total;
        result<<tool;
    }
    return result;
}

inline bool setBinding(const Map &model,const QString &engine,const QString &folder,bool ownWriter=false) {
    const auto id=idOf(model);
    if (id.isEmpty() || model.value("managedExternally").toBool() || !Registry::find(engine) ||
        DraftFiles::format(engine).isEmpty()) return false;
    QLockFile writer(path("run/studio.lock"));
    writer.setStaleLockTime(0);
    if (!ownWriter && (!writer.tryLock() || !read("config/downloads.json").value("pending").toList().isEmpty())) return false;
    Guard guard;
    if (!guard.locked || ModelRemoval::restricted(id)) return false;
    for (const auto &tool:Registry::tools) {
        if (!QFileInfo::exists(path(tool.record()))) continue;
        const auto running=read(tool.record()).value("key").toString();
        if (running.isEmpty() || running==id) return false;
    }
    if (!folder.isEmpty()) {
        const auto pkg=DraftFiles::manifest(folder);
        if (!DraftFiles::validFolder(folder) || pkg.value("engine","splash")!=engine) return false;
        Map probe=model;
        DraftFiles::bindTo(probe,engine,folder);
        for (const auto &v:report(probe,engine).value("rows").toList()) {
            auto f=v.toMap();
            if (f.value("role")=="draft" && !ok(f.value("state").toString())) return false;
        }
    }
    auto catalog=read("config/models.json");
    auto entries=catalog.value("models").toList();
    for (auto &v:entries) {
        auto m=v.toMap();
        if (idOf(m)!=id) continue;
        if (QJsonDocument::fromVariant(m)!=QJsonDocument::fromVariant(model)) return false;
        DraftFiles::bindTo(m,engine,folder);
        v=m;
        catalog["models"]=entries;
        return write("config/models.json",catalog);
    }
    return false;
}

// A local replacement must match the pinned hash; never adopt an arbitrary file as a model.
inline bool restoreLocal(const Map &model,const QString &relative,const QString &source,bool ownWriter=false) {
    Map file;
    for (auto v:model.value("files").toList())
        if (v.toMap().value("path")==relative) file=v.toMap();
    const auto root=path("models");
    if (file.isEmpty() || model.value("managedExternally").toBool() || !under(home(),"models") ||
        !under(root,relative) || !DraftFiles::hexHash(file.value("sha256").toString(),64)) return false;
    QFile input(source);
    const auto dest=root+"/"+relative;
    if (!QFileInfo(source).isFile() || !input.open(QIODevice::ReadOnly) ||
        input.size()!=file.value("size").toLongLong() || !QDir().mkpath(QFileInfo(dest).absolutePath())) return false;
    QSaveFile out(dest);
    if (!out.open(QIODevice::WriteOnly)) return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!input.atEnd()) {
        const auto data=input.read(4*1024*1024);
        if (data.isEmpty() || out.write(data)!=data.size()) return false;
        hash.addData(data);
    }
    if (hash.result().toHex()!=file.value("sha256").toString().toLatin1()) return false;
    QLockFile writer(path("run/studio.lock"));
    writer.setStaleLockTime(0);
    if (!ownWriter && (!writer.tryLock() || !read("config/downloads.json").value("pending").toList().isEmpty())) return false;
    Guard guard;
    if (!guard.locked || !under(root,relative) || ModelRemoval::restricted(idOf(model)) ||
        ModelRemoval::filesInUse(model) || modelById(idOf(model))!=model) return false;
    for (auto v:read("config/models.json").value("models").toList())
        for (auto e:v.toMap().value("files").toList())
            if (!e.toMap().value("path").toString().compare(relative,Qt::CaseInsensitive) &&
                e.toMap().value("sha256")!=file.value("sha256")) return false;
    return out.commit();
}
}
