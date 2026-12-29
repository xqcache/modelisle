#include "models/ModelHealth.h"
#include "engine/ShardView.h"
#include "core/Language.h"
#include "Instances.h"
#include "Telemetry.h"
#include "monitor/Counters.h"
#include "energy/Power.h"
#include "engine/LaunchLog.h"
#include "models/DraftFiles.h"
#include "models/DraftSources.h"
#if defined(Q_OS_MACOS)
#include <libproc.h>
#elif defined(Q_OS_WIN)
#include <qt_windows.h>
#include <psapi.h>
#endif
#include "models/Removal.h"
#include "engine/Registry.h"
#include "LaunchMemory.h"
using namespace Data;
using Ipc::error;

namespace {
// Resident process memory excludes separate device allocations. Do not
// substitute the on-disk weight size when the OS cannot provide this value.
qint64 residentBytes(qint64 pid) {
    if (pid <= 0) return 0;
#if defined(Q_OS_MACOS)
    proc_taskinfo info{};
    if (proc_pidinfo(int(pid),PROC_PIDTASKINFO,0,&info,sizeof info)==sizeof info)
        return qint64(info.pti_resident_size);
#elif defined(Q_OS_WIN)
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ,FALSE,DWORD(pid));
    if (process) {
        PROCESS_MEMORY_COUNTERS counters{};
        const bool ok = GetProcessMemoryInfo(process,&counters,sizeof counters);
        CloseHandle(process);
        if (ok) return qint64(counters.WorkingSetSize);
    }
#elif defined(Q_OS_LINUX)
    QFile status("/proc/"+QString::number(pid)+"/status");
    if (status.open(QIODevice::ReadOnly)) {
        for (const auto &line : status.readAll().split('\n'))
            if (line.startsWith("VmRSS:")) return line.simplified().split(' ').value(1).toLongLong()*1024;
    }
#endif
    return 0;
}
struct Launch {
    QString program;
    QStringList args;
};
Launch llamaServer(const QString &file, const QString &vision, const Map &info, const Map &settings) {
    const auto server = LaunchProfile::llamaServerPath();
    QStringList args{"--host","127.0.0.1","--port",info["port"].toString(),"--model",file,
                     "--alias",info["model"].toString(),"--ctx-size",info["context"].toString(),
                     "--parallel","1","--metrics"};
    if (vision.isEmpty()) args << "--no-mmproj";
    else args << "--mmproj" << vision;
    const QMap<QString,QStringList> options{
        {"gpuLayers",{"--gpu-layers"}},{"flash",{"--flash-attn"}},{"batch",{"--batch-size"}},
        {"threads",{"--threads"}},{"kvType",{"--cache-type-k","--cache-type-v"}}};
    for (auto i=options.begin();i!=options.end();++i) {
        const auto value=settings.value(i.key()).toString();
        if (value.isEmpty() || (i.key()=="threads" && value=="auto")) continue;
        if (!QRegularExpression("^[a-zA-Z0-9_]+$").match(value).hasMatch()) return {};
        for (const auto &flag : i.value()) args << flag << value;
    }
    if (settings.value("ocr").toBool()) args << "--image-min-tokens" << "1024";
    if (!settings.value("draftPath").toString().isEmpty())
        args << "-md" << settings.value("draftPath").toString() << "--spec-type" << "draft-dflash2";
    return {server,args};
}
#ifdef Q_OS_MACOS
Launch splashServer(const QString &first, const QString &vision, const Map &info, Map const &profile) {
    const auto *spec=Registry::find("splash");
    QFile script(":/scripts/splash-control.py");
    if (!script.open(QIODevice::ReadOnly) || !LaunchProfile::installed(spec->id)) return {};
    auto options=profile;
    options["port"]=info["port"];
    options["maxContext"]=QString::number(info["context"].toInt()/1024)+"K";
    Map job{{"settings",Map{{"active",info["modelId"]},{"cache",settings()["cache"]}}},{"profile",options},
            {"firstWeight",first},{"projector",vision}};
    const auto source=QStringLiteral("import sys,os\n__file__=os.path.join(os.getcwd(),'splash-control.py')\nsys.path.insert(0,os.getcwd())\n")+
        QString::fromUtf8(script.readAll());
    return {path(spec->python),{"-I","-B","-c",source,"worker",
        QString::fromUtf8(QJsonDocument::fromVariant(job).toJson(QJsonDocument::Compact))}};
}
#endif
using Adapter = decltype(&llamaServer);
const QMap<QString, Adapter> adapters{
#ifdef Q_OS_MACOS
    {"splash",splashServer},
#endif
    {"llama",llamaServer}};
}

Instances::Instances() { loopback.setProxy(QNetworkProxy::NoProxy); }
bool Instances::busy() const {
    for (const auto &j : jobs) if (j.child) return true;
    return false;
}
List Instances::list() const {
    List items;
    for (const auto &j : jobs) {
        auto info = j.info;
        if (j.child) {
            const auto rss = residentBytes(j.child->processId());
            info["pid"]=j.child->processId();
            if (rss > 0) info["residentBytes"] = rss;
        }
        items << info;
    }
    return items;
}
void Instances::stop(Instance &job) {
    job.info["state"] = "stopping";
    auto *child = job.child;
    child->terminate();
    QTimer::singleShot(5000,child,[child] {
        if (child->state() != QProcess::NotRunning) child->kill();
    });
}

Map Instances::command(const Map &req) {
    const auto op = req.value("op").toString();
    if (op == "start") return launch(req);
    if (op != "stop" && op != "touch") return error(2,"Unknown operation");
    const auto key = req.value("id").toString();
    auto it = jobs.find(key);
    if (it == jobs.end()) return error(4,"Instance not found");
    if (req.contains("generation") && req.value("generation")!=it->info.value("generation"))
        return error(3,"Instance changed");
    if (op == "touch") {
        if (it->info["state"]!="ready") return error(3,"Instance not ready");
        it->activity.restart();
    }
    else if (it->child) stop(*it);
    else jobs.erase(it);
    return {{"id",key}};
}

Map Instances::launch(const Map &req) {
    QLockFile installing(path("run/cli-tools.lock"));
    installing.setStaleLockTime(0);
    if (!installing.tryLock()) return error(3,"Installation in progress");
    Guard guard;
    if (!guard.locked) return error(3,"Workspace busy");
    const auto engine = req.value("engine","llama").toString();
    auto adapter = adapters.value(engine);
    if (!adapter) return error(4,"No daemon adapter for requested engine");
    auto model = req.value("model").toString();
    QString weights, vision, modelId, draftEvidence;
    Map saved, selected;
    QString shared;
    qint64 bytes = 0;
    QStringList rawFiles;
    int count = 0;
    const auto file = req.value("file").toString();
    if (!file.isEmpty()) {
        if (engine=="splash") return error(2,"Splash requires a registered model");
        if (!QDir::isAbsolutePath(file) || !file.endsWith(".gguf",Qt::CaseInsensitive))
            return error(2,"Expected absolute GGUF path");
        QFileInfo info(file);
        weights = info.canonicalFilePath();
        rawFiles=ShardView::rawFiles(weights,bytes);
        if (rawFiles.isEmpty()) return error(4,"Select a readable GGUF file or the first shard of a complete split");
        rawFiles.removeFirst();
        model = QFileInfo(weights).completeBaseName();
    } else {
        const auto entries = read("config/models.json").value("models").toList();
        const auto requestedId = req.value("modelId").toString();
        for (auto &v : entries) {
            auto m = v.toMap();
            if (!requestedId.isEmpty()) {
                if (idOf(m) != requestedId) continue;
            } else if (model.isEmpty() || !QStringList{idOf(m),m["alias"].toString(),m["repo"].toString(),
                       m["family"].toString()}.contains(model, Qt::CaseInsensitive)) continue;
            if (!selected.isEmpty()) return error(3,"Ambiguous model. Specify a local ID");
            selected = m;
        }
        if (selected.isEmpty()) return error(4,"No matching local model");
        modelId = idOf(selected);
        if (!safe(modelId) || modelId.contains('/')) return error(2,"Invalid model ID");
        saved = LaunchProfile::saved(engine,modelId);
        if (engine=="splash") {
            saved = profile(selected);
            if (!validProfile(saved)) return error(2,"Invalid Splash profile");
            const auto draft = selected.value("draft").toString();
            if (!draft.isEmpty() && saved.value("draftEnabled",true).toBool() && !DraftFiles::validFolder(draft))
                return error(4,"Invalid draft component");
        } else if (isXiaomiOcr(selected)) saved["ocr"]=true;
        const auto report=ModelHealth::report(selected,engine,false,saved);
        const auto problem=ModelHealth::blocker(report,Language::chinese(settings().value("language").toString()));
        bytes=report.value("requiredBytes").toLongLong();
        if (!problem.isEmpty()) return error(4,problem);
        saved.remove("draftPath");
        if (engine=="llama" && !DraftFiles::binding(selected,engine).isEmpty()) {
            const auto draft=DraftFiles::ggufPath(selected);
            if (draft.isEmpty()) return error(4,"Missing or invalid DFlash2 GGUF component");
            saved["draftPath"]=draft;
        }
        if (!DraftFiles::binding(selected,engine).isEmpty() && (engine!="splash" || saved.value("draftEnabled",true).toBool()))
            draftEvidence=DraftSources::evidenceKey(selected,engine);
        model = (engine=="splash" ? selected.value("alias") : saved.value("modelId",selected.value("alias"))).toString();
        if (model.isEmpty()) model = idOf(selected);
        for (const auto &part : selected.value("files").toList()) {
            const auto f = part.toMap();
            const auto role = f.value("role").toString();
            if (role != "weight" && role != "vision") continue;
            if (role=="vision" && !saved.value("vision",true).toBool()) continue;
            const auto rel = f.value("path").toString();
            if (!under(path("models"),rel)) return error(2,"Invalid component path");
            QFileInfo item(path("models/"+rel));
            if (!item.isFile() || !item.isReadable() || item.size() != f.value("size").toLongLong())
                return error(4,"Missing or incomplete component: "+rel);
            if (role == "vision") vision = item.absoluteFilePath();
            else if (++count == 1 || item.absoluteFilePath()<weights) weights = item.absoluteFilePath();
        }
        if (count != selected.value("parts",count).toInt()) return error(4,"Missing model shards");
        if (selected.contains("sharedShard")) {
            const auto target=LaunchLog::target(selected,false);
            weights=target.weight;
            shared=target.shared;
        }
    }
    if (model.isEmpty() || model.size()>256 || !QFileInfo(weights).isFile() || bytes <= 0)
        return error(4,"No readable model weights");
    if (vision.isEmpty() && (saved.value("vision").toBool() || saved.value("ocr").toBool()))
        return error(4,"Missing vision projector");
    if (req.value("requireVision").toBool() && vision.isEmpty()) return error(4,"Vision projector required");
    const auto ctx = req.value("context",LaunchProfile::context(saved)).toInt();
    if (engine=="splash" && ctx%1024) return error(2,"Splash context must be a multiple of 1024");
    const int port = req.value("port",0).toInt();
    if (ctx < 512 || ctx > 1048576 || (port && (port < 1024 || port > 65535))) return error(2,"Invalid port or context");
    auto id = LaunchLog::instanceId(engine,weights,vision,ctx,shared);
    const bool temporary = req.value("temporary").toBool();
    if (jobs.contains(id) && jobs[id].child) {
        auto &job = jobs[id];
        if (job.info["state"] == "stopping" || (port && port != job.info["port"].toInt()))
            return error(3,"Conflicting instance");
        job.activity.restart();
        if (!temporary) job.info["temporary"] = false;
        auto info = job.info;
        info["reused"] = true;
        return info;
    }
    // A second client may have launched the model while a confirmation was open.
    // Deliberate multi-context CLI launches remain available.
    if (req.value("singleModel").toBool() && !modelId.isEmpty()) {
        for (const auto &j : jobs)
            if (j.child && j.info.value("modelId")==modelId)
                return error(3,"Model already active. Stop the existing instance first.");
    }
    qint64 activeBytes=0;
    for (const auto &j : jobs) if (j.child) activeBytes+=j.bytes;
    const auto memory=LaunchMemory::check(Match::deviceFor(),id,bytes,activeBytes,
                                          req.value("memoryConfirmation").toString());
    if (!memory.isEmpty()) return memory;
    QTcpServer test;
    test.setProxy(QNetworkProxy::NoProxy);
    int preferred=port ? port : saved.value("port").toInt();
    if (preferred && (preferred<1024 || preferred>65535)) return error(2,"Invalid port");
    for (const auto &j : jobs)
        if (!port && j.child && j.info["port"].toInt()==preferred) preferred=0;
    if (!test.listen(QHostAddress::LocalHost,quint16(preferred))) return error(3,"Requested port unavailable");
    Map info{{"model",model},{"engine",engine},{"port",test.serverPort()},{"id",id},
             {"context",ctx},{"temporary",temporary},{"state","starting"}};
    info["startedMs"] = QDateTime::currentMSecsSinceEpoch();
    info["modelId"] = modelId.isEmpty() ? id : modelId;
    if (adapter==llamaServer) info["metricsFormat"] = "llamacpp";
    if (engine=="splash") {
        info["metricsFormat"]="status";
        info["protected"]=!qgetenv("SPLASH_API_KEY").isEmpty();
    }
    info["ocr"]=saved.value("ocr",false);
    info["vision"]=!vision.isEmpty();
    info["replyLimit"]=saved.value("replyLimit","4096");
    info["temperature"]=saved.value("temperature","auto");
    info["weightBytes"] = bytes;
    info["generation"] = QUuid::createUuid().toString(QUuid::Id128);
    // Direct file launches have per-context IDs. Protect the underlying weight too.
    const auto leaseKey = modelId.isEmpty() ? ModelRemoval::fileLeaseKey(weights) : modelId;
    QSharedPointer<QLockFile> lease;
    for (const auto &j : jobs)
        if (j.child && j.leaseKey==leaseKey) lease=j.lease;
    if (!lease) {
        lease = QSharedPointer<QLockFile>::create(path("run/model-"+digest(leaseKey)+".lock"));
        lease->setStaleLockTime(0);
        if (!lease->tryLock()) return error(3,"Model in use");
    }
    QMap<QString,QSharedPointer<QLockFile>> shardLeases;
    for (const auto &part:rawFiles) {
        const auto key=ModelRemoval::fileLeaseKey(part);
        QSharedPointer<QLockFile> partLease;
        for (const auto &j:jobs)
            if (j.child && j.shardLeases.contains(key)) partLease=j.shardLeases.value(key);
        if (!partLease) {
            partLease=QSharedPointer<QLockFile>::create(path("run/model-"+digest(key)+".lock"));
            partLease->setStaleLockTime(0);
            if (!partLease->tryLock()) return error(3,"Model shard in use");
        }
        shardLeases.insert(key,partLease);
    }
    QSharedPointer<QLockFile> engineLease;
    for (const auto &j : jobs)
        if (j.child && j.info.value("engine")==engine) engineLease=j.engineLease;
    if (!engineLease) {
        engineLease = QSharedPointer<QLockFile>::create(path("run/engine-"+digest(engine)+".lock"));
        engineLease->setStaleLockTime(0);
        if (!engineLease->tryLock()) return error(3,"Engine busy");
    }
    auto *p = new QProcess(this);
    auto first=weights;
    if (!ShardView::prepare(selected,path("models"),*p,first,shared)) {
        delete p;
        return error(4,"Cannot prepare shared GGUF shards. Check file pairing and filesystem link support.");
    }
    const auto launch = adapter(first,vision,info,saved);
    if (launch.program.isEmpty()) { delete p; return error(4,"Engine executable missing"); }
    p->setWorkingDirectory(engine=="splash" ? path(Registry::find(engine)->directory()) : home());
    p->setStandardInputFile(QProcess::nullDevice());
    p->setProcessChannelMode(QProcess::MergedChannels);
    const auto log=LaunchLog::file(id);
    QSaveFile header(log);
    const auto metadata=QJsonDocument::fromVariant(Map{{"modelId",info["modelId"]},{"engine",engine},
        {"weight",weights},{"projector",vision},{"context",ctx},{"startedMs",info["startedMs"]}}).toJson(QJsonDocument::Compact);
    if (log.isEmpty() || !header.open(QIODevice::WriteOnly) ||
        header.write("ModelIsle "+metadata+"\n")<0 || !header.commit()) {
        p->deleteLater();
        return error(1,"Cannot create instance log");
    }
    p->setStandardOutputFile(log,QIODevice::Append);
    test.close();
    p->start(launch.program,launch.args);
    if (!p->waitForStarted(2500)) {
        p->deleteLater();
        return error(1,"Engine failed to start");
    }
    auto &job = jobs[id];
    job = {p,info,{},bytes,false,lease,engineLease,leaseKey,draftEvidence};
    job.shardLeases=shardLeases;
    job.telemetry=QSharedPointer<Telemetry>::create(job.info,p->processId());
    job.activity.start();
    connect(p,&QProcess::finished,this,[this,id,p,vision,log] {
        auto &j = jobs[id];
        if (j.child!=p) return;
        j.telemetry.clear();
        if (j.info["state"] == "stopping") jobs.remove(id);
        else {
            j.child = nullptr;
            j.lease.clear();
            j.shardLeases.clear();
            j.engineLease.clear();
            j.info["state"] = "failed";
            const auto type=LaunchLog::rejectedProjector(j.info.value("engine").toString(),log,vision);
            if (!type.isEmpty()) {
                j.info["projectorType"]=type;
                j.info["projectorFile"]=QFileInfo(vision).fileName();
            }
        }
        p->deleteLater();
    });
    return job.info;
}

void Instances::tick(bool imageActive) {
    if (!busy() && !imageActive) { previousMachine={}; systemWatts.clear(); return; }
    int active=imageActive ? 1 : 0;
    for (const auto &j : jobs) if (j.child) ++active;
    for (const auto &tool : Registry::tools)
        if (QFileInfo::exists(path(tool.record()))) ++active;
    const auto watts=Energy::machineWatts();
    systemWatts=watts?QVariant(*watts):QVariant();
    if (!QFileInfo::exists(path("run/desktop.lock")))
        History::machine(QDateTime::currentDateTime(),watts,previousMachine);
    else previousMachine={};
    for (auto it = jobs.begin(); it != jobs.end(); ++it) {
        auto &j = it.value();
        if (!j.child || j.info["state"]=="stopping") continue;
        if (j.info["temporary"].toBool() && j.activity.hasExpired(300000)) {
            stop(j);
            continue;
        }
        if (j.probing) continue;
        const bool status=j.info["metricsFormat"]=="status";
        const bool starting=j.info["state"]=="starting";
        const auto route=status ? "/status" : starting ? "/v1/models" : "/metrics";
        QNetworkRequest req(QUrl("http://127.0.0.1:"+j.info["port"].toString()+route));
        LaunchProfile::authorize(req,j.info);
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
        req.setTransferTimeout(2000);
        auto *reply = loopback.get(req);
        j.probing = true;
        connect(reply,&QNetworkReply::finished,this,[this,reply,status,starting,watts,active,key=it.key(),child=QPointer<QProcess>(j.child)] {
            reply->deleteLater();
            if (!child || !jobs.contains(key) || jobs[key].child!=child) return;
            auto &j = jobs[key];
            j.probing = false;
            if (j.info["state"]=="stopping") return;
            if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()==401) {
                j.info["state"]="unauthorized";
                return;
            }
            const auto body=reply->error() ? QByteArray{} : reply->readAll();
            Map counters;
            if (status) {
                const auto data=QJsonDocument::fromJson(body).object().toVariantMap();
                const auto owner=data.value("instance").toMap().value("pid").toLongLong();
                if (data.value("ready").toBool() && owner==j.child->processId()) {
                    j.info["state"]="ready";
                    const auto metrics=data.value("metrics").toMap();
                    // Send only the counters used by the dashboard. /status may contain request details.
                    for (const auto &name : {"prefill_input_tokens","decode_output_tokens","prefill_wall_ms","decode_wall_ms","draft_acceptance_rate"})
                        if (metrics.contains(name)) counters[name]=metrics[name].toDouble();
                    if (const auto median=metrics.value("ttft_ms").toMap().value("p50");median.isValid())
                        counters["ttft_ms"]=Map{{"p50",median.toDouble()}};
                    Map resources;
                    const QMap<QString,QStringList> fields{
                        {"memory_actual",{"current_bytes"}},{"scheduler",{"decoding","prefilling"}},
                        {"kv",{"active_bytes","pages_active"}},{"cache",{"token_hit_rate","prompt_tokens","reused_tokens","reused_disk_tokens"}},
                        {"disk",{"used_bytes","limit_bytes","written_last_day_bytes","written_last_hour_bytes","write_budget_bytes",
                                  "writes_gated","volume_available_bytes","kv_bytes"}},{"state",{"disk_bytes"}},{"requests",{"completed"}}};
                    for (auto it=fields.begin();it!=fields.end();++it) {
                        const auto values=data.value(it.key()).toMap();
                        Map subset;
                        for (const auto &key : it.value()) if (values.contains(key)) subset[key]=values[key].toDouble();
                        resources[it.key()]=subset;
                    }
                    j.info["resources"]=resources;
                    const auto cache=data.value("cache").toMap();
                    const auto requests=data.value("requests").toMap();
                    if (cache.contains("reused_tokens")) counters["cached"]=cache["reused_tokens"].toLongLong();
                    if (requests.contains("completed")) counters["requests"]=requests["completed"].toLongLong();
                    const auto scheduler=data.value("scheduler").toMap();
                    counters["busy"]=scheduler.value("decoding").toInt()>0 || scheduler.value("prefilling").toInt()>0;
                    if (!counters.contains("decode_output_tokens") || !counters.contains("prefill_input_tokens")) counters.clear();
                }
            } else if (starting) {
                const auto models=QJsonDocument::fromJson(body).object()["data"].toArray();
                for (const auto &v : models)
                    if (v.toObject()["id"].toString()==j.info["model"].toString()) j.info["state"]="ready";
            } else counters=Counters::llama(body);
            if (j.info["state"]=="ready") DraftSources::recordAcceptance(j.draftEvidence,counters);
            j.telemetry->sample(j.info,counters,active==1,watts);
        });
    }
}
