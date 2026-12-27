#include "DraftSources.h"
#include "engine/DraftRuleFeed.h"
#include "ModelHealth.h"
#include "network/DownloadRoute.h"
#include <QtNetwork>
#include <algorithm>

namespace DraftSources {
using namespace DraftFiles;
namespace {
QString stem(QString name) {
    name=name.section('/',-1);
    static const QRegularExpression suffix("[-_.](?:gguf|uncensored|abliterated|instruct|int4|bf16|fp16|nvfp4|ud)(?:[-_.].*)?$",
                                           QRegularExpression::CaseInsensitiveOption);
    return name.remove(suffix);
}
QString targetName(const Map &model) {
    const auto bases=model.value("baseModels").toStringList();
    if (bases.size()==1 && safeRepo(bases.first())) return stem(bases.first());
    return stem(model.value("family").toString().isEmpty()?model.value("repo").toString():model.value("family").toString());
}
QString normalized(QString s) {
    return s.toLower().replace(QRegularExpression("[^a-z0-9]+"),"-");
}
bool matches(const QString &name,const QString &text) {
    return !name.isEmpty() && ("-"+normalized(text)+"-").contains("-"+normalized(name)+"-");
}
bool conflicts(const QString &name,const QString &text) {
    // Use the first total parameter count, not the active count in an MoE name.
    static const QRegularExpression size(R"((?:^|[-_./ ])(\d+(?:\.\d+)?)B(?=$|[-_./ ]))",
                                          QRegularExpression::CaseInsensitiveOption);
    const auto a=size.match(name), b=size.match(text);
    return a.hasMatch() && b.hasMatch() && a.captured(1).toDouble()!=b.captured(1).toDouble();
}
QString quant(const QString &file) {
    static const QRegularExpression q(R"((?:^|[-./_])((?:I?Q\d|B?F(?:16|32)|FP(?:16|32))(?:_[A-Z0-9]+)*)(?=[-./]|$))",
                                      QRegularExpression::CaseInsensitiveOption);
    return q.match(file).captured(1).toUpper();
}

// Fetch metadata in small batches with an absolute deadline. Offline searches
// share CLI cache keys. No user-provided URL is ever requested directly.
struct Reader {
    QNetworkAccessManager net;
    bool offline;
    int errors=0;
    QDeadlineTimer deadline{25000};
    QList<QJsonDocument> readBatch(const QStringList &urls) {
        QList<QJsonDocument> docs(urls.size());
        QEventLoop loop;
        QList<QNetworkReply*> replies;
        int pending=0;
        for (int i=0;i<urls.size();++i) {
            QUrl url(urls[i]);
            const auto file=path("cache/metadata/cli-"+digest(url.toString())+".json");
            if (offline) {
                QFile in(file);
                if (in.open(QIODevice::ReadOnly)) docs[i]=QJsonDocument::fromJson(in.read(16*1024*1024));
                if (docs[i].isNull()) ++errors;
                continue;
            }
            if (deadline.hasExpired()) { ++errors; continue; }
            QNetworkRequest req(url);
            req.setRawHeader("User-Agent","ModelIsle");
            req.setTransferTimeout(10000);
            auto *r=net.get(req);
            replies<<r;
            ++pending;
            QObject::connect(r,&QNetworkReply::readyRead,r,[r]{
                if (r->bytesAvailable()>16*1024*1024) r->abort();
            });
            QObject::connect(r,&QNetworkReply::finished,&loop,[&,i,r,file]{
                if (r->error()==QNetworkReply::NoError) {
                    const auto bytes=r->readAll();
                    docs[i]=QJsonDocument::fromJson(bytes);
                    if (!docs[i].isNull()) {
                        QDir().mkpath(path("cache/metadata"));
                        QSaveFile out(file);
                        if (out.open(QIODevice::WriteOnly) && out.write(bytes)==bytes.size()) out.commit();
                    }
                }
                if (docs[i].isNull()) ++errors;
                if (!--pending) loop.quit();
            });
        }
        if (pending) {
            QTimer::singleShot(int(qMax<qint64>(1,deadline.remainingTime())),&loop,&QEventLoop::quit);
            loop.exec();
        }
        for (auto *r:replies) {
            if (r->isRunning()) r->abort();
            r->deleteLater();
        }
        return docs;
    }
};
}

QString evidenceKey(const Map &model,const QString &engine) {
    const auto folder=binding(model,engine);
    const auto pkg=manifest(folder);
    const auto *tool=Registry::find(engine);
    if (!tool || pkg.isEmpty() || pkg.value("engine","splash")!=engine) return {};
    QStringList identity{idOf(model),engine,DraftCompatibility::installed(engine).version,pkg.value("repo").toString(),pkg.value("revision").toString()};
    auto add=[&](const QString &name) {
        const QFileInfo info(name);
        if (!info.isFile()) return false;
        identity<<info.absoluteFilePath()<<ModelHealth::stamp(info);
        return true;
    };
    const auto binary=engine=="llama" ? LaunchProfile::llamaServerPath() : path(tool->directory()+"/install/launcher.py");
    if (!add(binary)) return {};
    int weights=0;
    for (const auto &v:model.value("files").toList()) {
        const auto f=v.toMap();
        if (f.value("role")!="weight") continue;
        const auto rel=f.value("path").toString();
        if (!under(modelsRoot(),rel) || !add(modelsRoot()+"/"+rel)) return {};
        ++weights;
    }
    if (!weights || !add(modelsRoot()+"/"+folder+"/studio-draft.json")) return {};
    for (const auto &file:payload(pkg))
        if (!add(modelsRoot()+"/"+folder+"/"+file)) return {};
    return "cache/metadata/draft-used-"+digest(identity.join("\n"))+".json";
}
bool accepted(const Map &model,const QString &engine) {
    const auto key=evidenceKey(model,engine);
    return !key.isEmpty() && under(home(),key) && read(key).value("accepted").toBool();
}
void recordAcceptance(QString &key,const Map &counters) {
    if (key.isEmpty() || (counters.value("draft_acceptance_rate").toDouble()<=0 &&
                          counters.value("draft_accepted").toDouble()<=0)) return;
    if (under(home(),key) && QDir().mkpath(path("cache/metadata")))
        write(key,{{"accepted",true}});
    key.clear();
}

Map search(const Map &model,const QString &engine,QString query,const QString &route,bool offline) {
    if (!Registry::find(engine) || format(engine).isEmpty() || idOf(model).isEmpty() ||
        model.value("managedExternally").toBool()) return {{"error","Unsupported draft target"}};
    query=query.trimmed();
    if (query.contains("://")) {
        const QUrl url(query);
        if (url.scheme()!="https" || !QStringList{"huggingface.co","hf-mirror.com"}.contains(url.host()) ||
            !url.userInfo().isEmpty()) return {{"error","Invalid repository URL"}};
        query=url.path().section('/',1,2);
        if (!safeRepo(query)) return {{"error","Invalid repository URL"}};
    }
    const bool direct=query.contains('/');
    if ((direct && !safeRepo(query)) || query.size()>256) return {{"error","Invalid repository"}};
    if (!offline) DraftRuleFeed::refresh(route);
    const auto name=targetName(model);
    const auto folder=binding(model,engine);
    const auto linked=manifest(folder);
    const auto tool=DraftCompatibility::installed(engine);
    const bool verified=!linked.isEmpty() && accepted(model,engine);
    const auto api=Registry::modelEndpoint+"api/models";
    Reader reader;
    reader.offline=offline || qEnvironmentVariableIntValue("HF_HUB_OFFLINE")==1;
    if (!DownloadRoute::apply(reader.net,route)) return {{"error","Invalid proxy"}};
    QStringList repos, otherFormats;
    auto add=[&](QString repo) {
        if (safeRepo(repo) && !repos.contains(repo,Qt::CaseInsensitive)) repos<<repo;
    };
    if (direct) add(query);
    else {
        if (engine=="llama") add(model.value("repo").toString());
        add(linked.value("repo").toString());
        if (!name.isEmpty()) {
            QStringList urls;
            auto byName=api+"?search="+QString::fromLatin1(QUrl::toPercentEncoding(name))+"&full=true&cardData=true&limit=100";
            urls<<byName;
            if (!query.isEmpty()) {
                const auto term=QString::fromLatin1(QUrl::toPercentEncoding(query));
                urls<<api+"?search="+term+"&full=true&cardData=true&limit=100";
                if (safe(query) && !query.contains(' ')) urls<<byName+"&author="+term;
            }
            // A full search card already lists the file formats. Reserve detail
            // requests for potential matches and cards with missing file lists.
            QStringList fallback;
            for (const auto &page:reader.readBatch(urls)) {
                for (const auto &v:page.array()) {
                    const auto card=v.toObject();
                    const auto repo=card.value("id").toString();
                    const bool marked=draftName(repo.section('/',-1)) || card["tags"].toVariant().toStringList().contains("dflash2") ||
                        card["config"].toObject()["architectures"].toVariant().toStringList().contains("DFlash2DraftModel");
                    bool gguf=false, tensors=false;
                    for (const auto &s:card["siblings"].toArray()) {
                        const auto file=s.toObject()["rfilename"].toString();
                        gguf |= ggufName(repo,file);
                        tensors |= file=="model.safetensors";
                    }
                    if ((marked || gguf) && (query.isEmpty() || repo.contains(query,Qt::CaseInsensitive) ||
                                   matches(name,repo) || matches(name,card["cardData"].toObject()["base_model"].toString()))) {
                        if ((engine=="llama" && gguf) || (engine=="splash" && tensors && marked)) add(repo);
                        else if (card["siblings"].toArray().isEmpty()) fallback<<repo;
                        else if (matches(name,repo) && !conflicts(name,repo.section('/',-1))) {
                            if (engine=="llama" && tensors && marked) otherFormats<<"Safetensors";
                            if (engine=="splash" && gguf) otherFormats<<"GGUF";
                        }
                    }
                }
            }
            for (const auto &repo:fallback) add(repo);
        }
    }
    List rows;
    QSet<QString> seen, sources;
    const auto primary=model.value("repo").toString();
    QList<Map> installed;
    const QDir dir(modelsRoot()+"/"+prefix);
    if (under(modelsRoot(),prefix.chopped(1))) {
        for (const auto &d:dir.entryList(QDir::Dirs|QDir::NoDotAndDotDot|QDir::NoSymLinks)) {
            const auto pkg=manifest(prefix+d);
            if (!pkg.isEmpty() && pkg.value("engine","splash")==engine) installed<<pkg;
        }
    }
    auto append=[&](const Map &meta,bool local,QString localDir) {
        const auto repo=meta.value("id").toString();
        if (!safeRepo(repo) || (direct && repo.compare(query,Qt::CaseInsensitive))) return;
        const auto card=meta.value("cardData").toMap();
        const auto base=card.value("base_model");
        const auto bases=base.typeId()==QMetaType::QString ? QStringList{base.toString()} : base.toStringList();
        const auto config=meta.value("config").toMap();
        const bool dflash2=config.value("architectures").toStringList().contains("DFlash2DraftModel") ||
                           meta.value("tags").toStringList().contains("dflash2");
        const bool packed=config.value("quantization_config").toMap().value("format")=="packed";
        for (const auto &v:meta.value("siblings").toList()) {
            const auto file=v.toMap().value("rfilename").toString();
            const bool sameRepo=repo.compare(primary,Qt::CaseInsensitive)==0;
            const bool related=sameRepo || matches(name,repo.section('/',-1)) || matches(name,file) ||
                               matches(name,bases.join(" ")) || repo==linked.value("repo");
            if ((!related && !direct) || conflicts(name,repo.section('/',-1)) || conflicts(name,file)) continue;
            if (!direct && !query.isEmpty() && !QString(repo+" "+file+" DFlash2").contains(query,Qt::CaseInsensitive)) continue;
            const bool safetensors=file=="model.safetensors" && (local || draftName(repo.section('/',-1)) || dflash2);
            if (engine=="splash" && !safetensors) {
                if (ggufName(repo,file)) otherFormats<<"GGUF";
                continue;
            }
            if (engine=="llama" && safetensors) {
                otherFormats<<"Safetensors";
                continue;
            }
            const auto target=selectedPackage(meta,engine,file);
            if (target.isEmpty()) continue;
            const auto identity=repo+"/"+file;
            if (seen.contains(identity)) continue;
            Map choice{{"engine",engine},{"file",file}};
            if (local) choice["local"]=localDir;
            else for (const auto &pkg:installed) {
                if (pkg.value("revision")==target.value("revision") && pkg.value("repo")==repo &&
                    pkg.value("sourceFile")==target.value("sourceFile") &&
                    !changes(pkg,target).value("available",true).toBool()) {
                    choice["local"]=pkg.value("folder");
                    break;
                }
            }
            const auto compact=metadata(target);
            const auto plan=updatePlan(model,compact,choice);
            if (plan.isEmpty()) continue;
            seen.insert(identity);
            sources.insert(repo.toCaseFolded());
            const bool bound=linked.value("repo")==repo &&
                linked.value("sourceFile","model.safetensors")==file;
            const QString state=bound ? (plan.value("available").toBool()?"update":"linked") :
                plan.value("reuse").toBool()?"installed":"new";
            const bool tested=verified && bound && state=="linked" &&
                linked.value("revision")==target.value("revision");
            const bool candidate=related && !packed && (dflash2 || (repo+" "+file).contains("dflash2",Qt::CaseInsensitive));
            auto assessment=tool.assess(plan.value("target").toMap(),plan.value("reuse").toBool());
            if (tested && assessment.value("compatibility")!="incompatible") {
                assessment["compatibility"]="verified";
                assessment["compatibilityReason"]="runtime";
            } else if (candidate && assessment.value("compatibility")=="unknown") {
                assessment["compatibility"]="candidate";
            }
            Map row{{"repo",repo},{"sameRepo",sameRepo},{"engine",engine},{"format",format(engine)},{"file",file},
                      {"quant",assessment.value("draftQuant",quant(file))},{"bytes",target.value("bytes")},{"revision",target.value("revision")},
                      {"status",state},
                      {"metadata",compact},{"choice",choice},{"base",plan.value("base")},
                      {"downloadBytes",plan.value("bytes")},{"previous",linked.value("repo")}};
            row.insert(assessment);
            rows<<row;
        }
    };
    constexpr int limit=100, concurrency=6;
    for (int i=0;i<repos.size() && i<limit;i+=concurrency) {
        const auto batch=repos.mid(i,qMin(concurrency,limit-i));
        QStringList urls;
        for (const auto &r:batch) urls<<api+"/"+r+"?blobs=true";
        const auto docs=reader.readBatch(urls);
        for (int j=0;j<docs.size();++j) {
            auto meta=docs[j].object().toVariantMap();
            if (meta.value("id").toString().compare(batch[j],Qt::CaseInsensitive)==0) append(meta,false,{});
        }
    }
    for (const auto &pkg:installed) append(metadata(pkg),true,pkg.value("folder").toString());
    // Offline manifests can be appended after remote hits.
    std::stable_partition(rows.begin(),rows.end(),[](const QVariant &v){return v.toMap().value("sameRepo").toBool();});
    otherFormats.removeDuplicates();
    return {{"items",rows},{"sourceCount",int(sources.size())},{"versionCount",int(rows.size())},
            {"partial",reader.errors>0 || repos.size()>limit},{"engine",engine},
            {"otherFormats",otherFormats},{"requiredFormat",format(engine)},{"engineVersion",tool.version},{"ruleSource",tool.source}};

}

Map review(const Map &model,const Map &row) {
    const auto remote=row.value("metadata").toMap(), choice=row.value("choice").toMap();
    const auto plan=updatePlan(model,remote,choice);
    if (incompatible(plan.value("target").toMap(),plan.value("reuse").toBool())) return {};
    if (choice.isEmpty() || plan.isEmpty() || plan.value("base")!=row.value("base")) return {};
    return plan;
}
} // namespace DraftSources
