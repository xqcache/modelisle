#include "DraftCompatibility.h"
#include "DraftRules.h"
#include "DraftRuleFeed.h"
#include "models/DraftFiles.h"

namespace DraftCompatibility {
using namespace Data;

Tool installed(const QString &engine) {
    const auto *spec=Registry::find(engine);
    if (!spec) return {};
#ifdef Q_OS_WIN
    const auto release=read(spec->directory()+"/studio-release.json");
#else
    const auto release=read(spec->directory()+"/release.json");
#endif
    const auto version=release.value("version").toString().trimmed().section(' ',0,0);
    if (DraftFiles::format(engine).isEmpty()) return {};
    // An installer can supply capabilities scoped to this exact release.
    const auto supplied=release.value("draftCapabilities").toMap();
    const auto format=DraftFiles::format(engine);
    if (!version.isEmpty() && supplied.value("engine")==engine && supplied.value("version")==version &&
        supplied.value("format")==format) return {version,supplied,"manifest"};
    if (auto local=probe(engine,version);!local.isEmpty()) return {version,local,"probe"};
    if (version.isEmpty()) return {};
    static const auto rules=QJsonDocument::fromJson(draftRules).array().toVariantList();
    static const QRegularExpression tag("^b([0-9]+)$");
    const int build=tag.match(version).captured(1).toInt();
    auto matching=[&](const List &list) -> Map {
        for (const auto &v:list) {
            const auto rule=v.toMap();
            if (rule.value("engine")!=engine || rule.value("format")!=format) continue;
            const auto range=rule.value("builds").toList();
            if (rule.value("versions").toStringList().contains(version) ||
                (build && range.size()==2 && build>=range.first().toInt() && build<=range.last().toInt()))
                return rule;
        }
        return {};
    };
    if (const auto remote=matching(DraftRuleFeed::cached());!remote.isEmpty()) return {version,remote,"signed"};
    const auto builtin=matching(rules);
    return {version,builtin,builtin.isEmpty()?"unknown":"builtin"};
}

// Preserve only the fields used by the adapter across the daemon boundary.
Map facts(const Map &config,const QString &library,const QStringList &tags) {
    Map result;
    for (auto k:{"architectures","dtype","torch_dtype"})
        if (config.contains(k)) result[k]=config.value(k);
    // MLX publishes quantization separately. Hub summaries may omit it
    // entirely, so don't interpret a quantized conversion as plain BF16.
    const bool mlx=library=="mlx" || tags.contains("mlx");
    const bool quantized=tags.contains("quantized") ||
        tags.indexOf(QRegularExpression("^[0-9]+-bit$"))>=0 ||
        tags.join(" ").contains("base_model:quantized:");
    const auto quant=config.value("quantization_config",config.value("quantization"));
    if (!quant.isNull() || quantized) {
        const auto q=quant.toMap();
        Map fields;
        for (auto k:{"quant_method","bits","group_size","format"})
            if (q.contains(k)) fields[k]=q.value(k);
        if (fields.value("quant_method").toString().isEmpty() && (mlx ||
            (config.contains("quantization") && q.contains("bits") && q.contains("group_size"))))
            fields["quant_method"]="mlx";
        result["quantization_config"]=fields;
    }
    return result;
}

Map Tool::assess(const Map &package,bool local) const {
    Map out{{"engineVersion",version},{"ruleSource",source},{"compatibility","unknown"}};
    const auto verdict=[&](QString state,QString reason) {
        out["compatibility"]=state;
        out["compatibilityReason"]=reason;
        return out;
    };
    if (rule.isEmpty()) return verdict("unknown",version.isEmpty()?"missing-version":"unknown-version");
    if (!rule.value("supported",true).toBool()) return verdict("incompatible","engine");
    if (rule.value("format")=="GGUF") {
        if (package.value("dflash2").toBool() ||
            package.value("sourceFile").toString().contains("dflash2",Qt::CaseInsensitive)) return verdict("supported","gguf-dflash2");
        return verdict("unknown","unknown-architecture");
    }
    auto config=package.value("config").toMap();
    if (local) {
        const auto folder=package.value("folder").toString();
        if (!DraftFiles::validFolder(folder)) return verdict("unknown","missing-config");
        QFile file(DraftFiles::modelsRoot()+"/"+folder+"/config.json");
        if (!file.open(QIODevice::ReadOnly) || file.size()>1024*1024) return verdict("unknown","missing-config");
        const auto complete=facts(QJsonDocument::fromJson(file.readAll()).object().toVariantMap());
        if (complete.isEmpty()) return verdict("unknown","missing-config");
        config=complete;
    }
    const auto allowed=rule.value("architectures").toStringList();
    const auto arch=config.value("architectures").toStringList();
    const auto profiles=rule.value("profiles").toList();
    if (allowed.isEmpty() || profiles.isEmpty()) return verdict("unknown","unknown-profile");
    if (!arch.isEmpty() && (arch.size()!=1 || !allowed.contains(arch.first())))
        return verdict("incompatible","architecture");
    const auto q=config.value("quantization_config").toMap();
    const auto method=config.contains("quantization_config") ? q.value("quant_method").toString() : QString("none");
    if (method.isEmpty()) return verdict(local?"incompatible":"unknown","missing-quantization");
    out["draftQuant"]=method;
    const auto dtype=config.value("dtype",config.value("torch_dtype")).toString().toLower();
    bool missing=false;
    for (const auto &v:profiles) {
        const auto profile=v.toMap();
        if (profile.value("quant_method")!=method) continue;
        if (method=="none" && !dtype.isEmpty() && dtype!="bfloat16" && dtype!="bf16") continue;
        bool match=true, incomplete=false;
        for (auto k:{"bits","group_size","format"}) {
            if (!profile.contains(k)) continue;
            if (q.value(k).isNull()) {
                // Hub summaries can omit group_size. The full local config is authoritative.
                if (QString(k)=="format" || (!local && QString(k)=="group_size")) continue;
                incomplete=true;
            } else if (q.value(k)!=profile.value(k)) match=false;
        }
        if (!match) continue;
        if (incomplete) { missing=!local; continue; }
        out["draftQuant"]=profile.value("label");
        if (arch.isEmpty()) return verdict("unknown","unknown-architecture");
        return verdict("supported",!local && profile.contains("group_size") && !q.contains("group_size") ?
                       "check-local-group-size" : "profile");
    }
    return missing ? verdict("unknown","missing-quantization") : verdict("incompatible","quantization");
}
}
