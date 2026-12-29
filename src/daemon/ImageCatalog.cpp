#include "ImageQueue.h"
#include "Protocol.h"
#include "engine/Registry.h"
#include "models/Match.h"
#include "network/DownloadRoute.h"

using namespace Data;
using Ipc::error;

// Only accept selectors into the daemon's verified catalogue. Clients cannot
// provide URLs, installation paths or unchecked dependency records.
Map ImageQueue::catalog(const Map &req) {
    auto &p=*pictures;
    const auto action=req.value("action").toString();
    const auto route=DownloadRoute::resolve(req.value("proxy"),action=="installTool" || action=="checkTools");
    if (route.isEmpty()) return error(2,"Invalid route");
    const auto key=idOf(req);
    if (action=="transfer") {
        for (auto *t : p.transfers) {
            if (t->modelId()!=key) continue;
            const auto verb=req.value("verb").toString();
            if (verb!="pause" && verb!="resume" && verb!="cancel") return error(2,"Unknown transfer action");
            if (verb=="resume" && !t->resumable()) return error(3,"Transfer is already active");
            if (t->resumable() && verb!="pause") {
                if (!acquireWriter()) return error(3,"Workspace busy");
                if (verb=="resume") {
                    const auto recovery=t->property("recovery").toMap();
                    const auto pending=read("config/image-downloads.json").value("pending").toList();
                    bool valid=under(home(),"cache/downloads") && QDir(path("cache/downloads")).exists() &&
                               (recovery.isEmpty() || pending.contains(recovery));
                    for (const auto &v:recovery.value("parts").toList()) {
                        const auto part=v.toMap();
                        const auto rel=part.value("local").toString();
                        if (part.contains("local") && (!under(home(),rel) ||
                            !p.usableComponent(rel,part.value("role").toString()))) valid=false;
                    }
                    for (const auto &entry:t->property("parts").toList()) {
                        const auto f=entry.toMap();
                        if (t->property("tool").toBool()) {
                            bool same=false;
                            for (const auto &candidate:p.engines()) {
                                const auto info=candidate.toMap();
                                if (idOf(info)!=f.value("toolEngine")) continue;
                                const auto current=info.value("installed").toBool()?info.value("version").toString():QString();
                                same=f.contains("toolBase") && current==f.value("toolBase").toString();
                            }
                            valid=valid && same && p.jobs.isEmpty() && !p.loaded();
                        }
                        const auto rel=f.value("rel").toString();
                        const auto temp=path("cache/downloads/"+digest("image:"+f.value("url").toString())+".part");
                        const QFileInfo staged(temp);
                        if ((!rel.isEmpty() && (!under(home(),rel) || QFileInfo::exists(path(rel)))) ||
                            staged.isSymLink() || (staged.exists() && (!staged.isFile() || staged.size()>f.value("size").toLongLong())))
                            valid=false;
                    }
                    if (!valid) { writer.reset(); return error(3,"Image files or plan changed. Review versions again."); }
                }
            }
            if (verb=="cancel") t->cancel();
            else if (verb=="pause") t->pause();
            else t->resume();
            releaseWriter();
            return {{"id",key}};
        }
        return error(4,"Transfer not found");
    }
    if (action=="toolStatus" || action=="checkTools") {
        List rows;
        for (auto v : p.engines()) {
            auto m=v.toMap();
            const auto tool=idOf(m);
            if (action=="checkTools") p.checkTool(tool,route);
            auto asset=p.releases.value(tool).toMap();
            Map row{{"id",tool},{"name",m.value("name")},{"imageTool",true},
                    {"current",m.value("installed").toBool()?m.value("version").toString():QString()},
                    {"backup",m.value("backup")},{"directory",path("engines/images/"+tool)},
                    {"choices",QStringList{QSysInfo::currentCpuArchitecture()}}};
            for (auto field : {"checking","version","error"}) if (asset.contains(field)) row[field]=asset.value(field);
            row["available"]=asset.contains("version") && asset.value("version")!=row.value("current");
            rows<<row;
        }
        return {{"items",rows}};
    }
    if (action=="versions") {
        const auto repo=req.value("repo").toString();
        if (!safeRepo(repo)) return error(2,"Invalid repository");
        QUrl url(Registry::modelEndpoint+"api/models/"+repo+"?blobs=true");
        auto meta=read("cache/metadata/cli-"+digest(url.toString())+".json");
        if (meta.value("id")!=repo || meta.value("sha")!=req.value("revision"))
            return error(3,"Repository changed. Reload versions.");
        planId.clear();
        waiting=false;
        p.cancelDependencies();
        p.candidates=Pictures::versionFiles(QJsonObject::fromVariantMap(meta));
        p.discovery.versions.configure(&Pictures::versionFiles);
        auto device=Match::deviceFor();
        for (const auto &tool : p.engines()) device.directories|=tool.toMap().value("directory").toBool();
        auto match=Match::picture(device,p.candidates);
        const auto recommended=match.value("files").toList().value(0).toMap().value("rel");
        choices.clear();
        List rows,components;
        int best=-1;
        auto add=[&](List files,QString label,bool selected,QString role="model"){
            qint64 total=0;
            for (auto v : files) total+=v.toMap().value("size").toLongLong();
            auto id=digest(files.first().toMap().value("rel").toString()+label).left(20);
            choices[id]=files;
            if (selected) best=rows.size();
            auto &bucket=role=="model"?rows:components;
            bucket<<Map{{"id",id},{"repo",repo},{"quant",label},{"bytes",total},{"parts",files.size()},{"role",role}};
        };
        if (match.value("directory").toBool()) add(p.candidates,match.value("label").toString(),true);
        static const QRegularExpression weights(R"(\.(gguf|safetensors|sft)$)",QRegularExpression::CaseInsensitiveOption);
        for (auto v : p.candidates) {
            const auto name=v.toMap().value("file").toString();
            if (!weights.match(name).hasMatch() || name.contains("-of-") || name.startsWith("transformer/")) continue;
            const auto rel=v.toMap().value("rel").toString();
            const auto role=Pictures::componentRole(rel);
            if (!role.isEmpty()) add({v},name,false,role);
            else if (p.selectable(rel,"model")) add({v},name,rel==recommended);
        }
        if (rows.isEmpty() && components.isEmpty()) return error(4,"No supported complete weights");
        return {{"items",rows},{"components",components},{"index",best},{"reason",match.value("reason")}};
    }
    if (action=="plan") {
        if (!choices.contains(key)) return error(3,"Reload image versions");
        plan=choices.value(key);
        planId=QUuid::createUuid().toString(QUuid::Id128);
        planError.clear();
        p.cancelDependencies();
        waiting=false;
        if (plan.size()==1 && p.selectable(plan.first().toMap().value("rel").toString(),"model")) {
            p.scan();
            waiting=p.prepareDependencies(plan.first().toMap())!=0;
        }
        return {{"id",planId}};
    }
    if (action=="review") {
        if (key.isEmpty() || key!=planId) return error(3,"Plan changed");
        if (waiting) return {{"waiting",true}};
        if (!planError.isEmpty()) return error(4,planError);
        List files;
        qint64 total=0;
        for (auto v : plan) {
            auto entry=v.toMap();
            total+=entry.value("size").toLongLong();
            auto role=Pictures::componentRole(entry.value("rel").toString());
            if (role.isEmpty()) role=p.selectable(entry.value("rel").toString(),"model")?"model":"asset";
            files<<Map{{"path",entry.value("file")},{"size",entry.value("size")},{"role",role},{"repo",entry.value("repo")}};
        }
        return {{"id",key},{"files",files},{"bytes",total}};
    }
    if (action!="installTool" && action!="rollbackTool" && action!="pull") return error(2,"Unknown catalog action");
    if (writer || !p.installation.isEmpty()) return error(3,"Image transfer in progress");
    if (!acquireWriter()) return error(3,"Workspace busy");
    if (action=="pull") {
        if (waiting || !planError.isEmpty() || key.isEmpty() || key!=planId || plan.isEmpty()) {
            writer.reset();
            return error(3,"Review image files again");
        }
        p.settings=read("config/pictures.json");
        p.profiles=p.settings.take("profiles").toList();
        p.download(plan,route);
        planId.clear();
    } else {
        const bool rollback=action=="rollbackTool";
        bool matched=false;
        for (auto v : p.engines()) {
            auto m=v.toMap();
            if (idOf(m)!=key) continue;
            auto target=rollback?m.value("backup"):p.releases.value(key).toMap().value("version");
            auto current=m.value("installed").toBool()?m.value("version").toString():QString();
            matched=!target.toString().isEmpty() && target==req.value("version") && current==req.value("current");
        }
        if (!matched) {writer.reset();return error(3,"Reload image engine versions");}
        if (rollback) p.manage(key,false);
        else p.install(key,route);
    }
    releaseWriter();
    if (!problem.isEmpty()) return error(3,problem);
    return {{"accepted",true}};
}
