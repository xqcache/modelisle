#pragma once
#include "DraftFiles.h"
#include "DraftSources.h"
#include "Removal.h"
#include "engine/LaunchLog.h"
#include "engine/ShardView.h"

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
        {"conflict",{"Shared file needs a different version","其他模型需要不同版本的共享文件"}},
        {"busy",{"Model file in use","模型文件正在使用"}},
        {"revision",{"Mixed weight revisions","权重分片版本不一致"}},
        {"split",{"Mismatched GGUF shards","GGUF 分片不匹配"}},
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
// Check registered expectations even when the actual file is missing. A repair
// can fix one physical file for several models, but it must satisfy every owner.
inline QString writeBlock(const List &catalog,const Map &file,const QString &owner) {
    const auto rel=file.value("path").toString();
    const auto hash=file.value("sha256").toString();
    for (const auto &row:catalog) {
        const auto m=row.toMap();
        if (idOf(m)==owner) continue;
        for (const auto &item:m.value("files").toList()) {
            const auto ref=item.toMap();
            const auto other=ref.value("path").toString();
            if (other.compare(rel,Qt::CaseInsensitive)) continue;
            if (other!=rel || m.value("managedExternally").toBool() || !DraftFiles::hexHash(hash,64) ||
                ref.value("sha256").toString().compare(hash,Qt::CaseInsensitive) ||
                ref.value("size").toLongLong()!=file.value("size").toLongLong()) return "conflict";
            if (ModelRemoval::restricted(idOf(m))) return "busy";
        }
    }
    return {};
}

inline Map report(const Map &m,QString engine,bool verify=false,Map opts={}) {
    if (m.isEmpty() || m.value("managedExternally").toBool()) return {};
    if (engine.isEmpty()) engine=settings().value("defaultEngine").toString();
    if (opts.isEmpty()) opts=engine=="splash"?profile(m):LaunchProfile::saved(engine,idOf(m));
    List rows;
    int issues=0,blocked=0,weights=0,visions=0;
    QStringList repair;
    const auto catalog=read("config/models.json").value("models").toList();
    QSet<QString> revisions;
    qint64 bytes=0,requiredBytes=0;
    auto add=[&](Map f,bool required) {
        const auto st=f.value("state").toString();
        f["required"]=required;
        if (required && f.value("size").toLongLong()>0)
            requiredBytes+=qMin(f.value("size").toLongLong(),std::numeric_limits<qint64>::max()-requiredBytes);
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
        if (role=="weight" && !rev.isEmpty()) revisions.insert(rev);
        const auto state=f.value("state").toString();
        if ((state=="missing" || state=="size" || state=="hash") &&
            DraftFiles::hexHash(rev,40) && DraftFiles::hexHash(f.value("sha256").toString(),64) &&
            f.value("size").toLongLong()>0 && safeRepo(m.value("repo").toString()) &&
            rel.startsWith(m.value("repo").toString()+"/")) {
            auto reason=writeBlock(catalog,f,idOf(m));
            if (reason.isEmpty() && (ModelRemoval::restricted(idOf(m)) || ModelRemoval::filesInUse(m))) reason="busy";
            if (!reason.isEmpty()) {
                f["integrity"]=state;
                f["state"]=reason;
            } else {
                repair << rel;
                bytes+=f.value("size").toLongLong();
                f["repairable"]=true;
            }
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
    if (revisions.size()>1)
        add({{"role","weight"},{"state","revision"}},true);
    if (m.contains("sharedShard") && !blocked) {
        QStringList paths;
        if (!ShardView::validate(m,path("models"),paths,!verify))
            add({{"role","weight"},{"state","split"},{"path",m.value("sharedShard")}},true);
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
            {"projectorType",projectorType},{"requiredBytes",requiredBytes},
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

// Weight shards are a single revision. Include every *changed* shard in the
// confirmation, and advance identical siblings by hash without downloading.
inline Map selectFiles(const Map &local,Map plan,const QStringList &selection) {
    const auto changed=plan.value("names").toStringList();
    auto model=plan.value("model").toMap();
    auto files=model.value("files").toList();
    const auto old=local.value("files").toList();
    if (files.size()!=old.size() || files.isEmpty()) return {};
    QSet<QString> selected(selection.begin(),selection.end());
    if (selected.size()!=selection.size()) return {};
    for (const auto &name:selection) if (!changed.contains(name)) return {};
    bool weights=selection.isEmpty();
    for (const auto &v:files) {
        const auto f=v.toMap();
        if (f.value("role")=="weight" && selected.contains(f.value("path").toString().section('/',2)))
            weights=true;
    }
    QStringList names;
    qint64 bytes=0,total=0;
    for (int i=0;i<files.size();++i) {
        auto f=files[i].toMap();
        auto prior=old[i].toMap();
        if (f.value("path")!=prior.value("path") || f.value("role")!=prior.value("role")) return {};
        const auto name=f.value("path").toString().section('/',2);
        const bool weight=f.value("role")=="weight";
        if (selection.isEmpty() || selected.contains(name) || (weight && weights)) {
            if (changed.contains(name)) {
                names<<name;
                bytes+=f.value("size").toLongLong();
            } else if (prior.value("sha256")!=f.value("sha256") ||
                       prior.value("size").toLongLong()!=f.value("size").toLongLong()) return {};
        } else {
            if (!prior.contains("revision")) prior["revision"]=local.value("revision");
            files[i]=prior;
        }
        if (weight) total+=files[i].toMap().value("size").toLongLong();
    }
    model["files"]=files;
    // Even an all-files update may only fetch files listed in the plan.
    // Repair and draft attachment have their own confirmation paths.
    if (!names.isEmpty()) model["selectedUpdates"]=names;
    model["bytes"]=total;
    plan["names"]=names;
    plan["size"]=bytes;
    plan["model"]=model;
    return plan;
}

// The sender must already have displayed and confirmed the expanded set.
inline bool confirmed(const Map &plan,const QStringList &selection) {
    const auto names=plan.value("names").toStringList();
    return !names.isEmpty() && (selection.isEmpty() ||
        (names.size()==selection.size() && QSet<QString>(names.begin(),names.end())==QSet<QString>(selection.begin(),selection.end())));
}

inline QString updateBlock(const Map &plan,bool zh) {
    const auto model=plan.value("model").toMap();
    const auto names=plan.value("names").toStringList();
    if (names.isEmpty()) return {};
    const auto catalog=read("config/models.json").value("models").toList();
    for (const auto &v:model.value("files").toList()) {
        auto f=v.toMap();
        auto rel=f.value("path").toString();
        if (!names.contains(rel.section('/',2))) continue;
        const auto why=writeBlock(catalog,f,idOf(model));
        if (!why.isEmpty()) return label(why,zh)+" · "+rel;
    }
    return {};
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
    if (!writeBlock(read("config/models.json").value("models").toList(),file,idOf(model)).isEmpty()) return false;
    return out.commit();
}
}
