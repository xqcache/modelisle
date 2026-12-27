#include "DraftCompatibility.h"
#include "Registry.h"

namespace DraftCompatibility {
using namespace Data;
namespace {
// Read only the declarative predicate in the installed validator. Do not
// execute vendor Python, import its modules or assume a future code shape.
Map splash(QByteArray src) {
    auto code=QString::fromUtf8(src);
    code.remove(QRegularExpression("#[^\\n]*"));
    code.replace('\'','"');
    code.remove(QRegularExpression("\\s+"));
    if (!code.contains(R"(get("architectures")!=["DFlash2DraftModel"]:raise)") ||
        !code.contains("types=_draft_types(config)") || !code.contains(R"(,"BF16"))")) return {};
    const QString start=R"py(def_draft_types(config):quant=models.read_json(config).get("quantization_config")ifquantisNone:return{}ifnot()py";
    const int pos=code.indexOf(start);
    if (pos<0) return {};
    const auto begin=pos+start.size();
    const auto end=code.indexOf("):raisemodels.ModelError(",begin);
    if (end<begin || end-begin>2048) return {};
    const auto expression=code.mid(begin,end-begin);
    static const QRegularExpression profile(
        R"py(^isinstance\(quant,dict\)andquant.get\("quant_method"\)=="([a-zA-Z0-9_-]{1,48})"andquant.get\("bits"\)==([1-9][0-9]?)andquant.get\("group_size"\)==([1-9][0-9]{0,5})andquant.get\("format"\)in\(None,"([a-zA-Z0-9_-]{1,32})"\)$)py");
    const auto match=profile.match(expression);
    if (!match.hasMatch()) return {};
    const auto method=match.captured(1);
    const Map quant{{"label",method=="fractional_q4"?"INT4":method},{"quant_method",method},
                    {"bits",match.captured(2).toInt()},{"group_size",match.captured(3).toInt()},
                    {"format",match.captured(4)}};
    return {{"format","Safetensors"},{"architectures",QStringList{"DFlash2DraftModel"}},
            {"profiles",List{Map{{"label","BF16"},{"quant_method","none"}},quant}}};
}

Map llama(const QByteArray &data) {
    // Exact enum tokens, not incidental text in release notes or a path.
    if (data.contains(QByteArrayLiteral("\0draft-dflash2\0")) &&
        data.contains(QByteArrayLiteral("\0draft-simple\0"))) return {{"format","GGUF"}};
    return {};
}

struct Result { QString identity; Map rule; };
QMutex mutex;
QHash<QString,Result> results;
}

void invalidate(const QString &engine) {
    QMutexLocker lock(&mutex);
    results.remove(engine);
}

Map probe(const QString &engine,const QString &version) {
    const auto *spec=Registry::find(engine);
    if (!spec) return {};
    const auto dir=spec->directory();
    QStringList files;
    if (engine=="splash") files<<"install/components.py";
    else if (engine=="llama") {
        if (!under(home(),dir)) return {};
        files=QDir(path(dir)).entryList({"libllama-common*.dylib","libllama-common*.so*",
                                        "llama-common*.dll","libllama-common*.dll","common.dll"},
                                       QDir::Files|QDir::NoSymLinks);
#ifdef Q_OS_WIN
        files<<"llama-server.exe";
#else
        files<<"llama-server";
#endif
    } else return {};
    QStringList paths,identity{version,path(dir)};
    for (const auto &file:files) {
        const auto name=dir+"/"+file;
        if (!under(home(),name)) continue;
        QFileInfo f(path(name));
        if (!f.isFile() || f.size()<=0 || f.size()>(engine=="splash"?512*1024:48*1024*1024)) continue;
        paths<<f.absoluteFilePath();
        identity<<file<<QString::number(f.size())<<QString::number(f.lastModified().toMSecsSinceEpoch())
                <<QString::number(f.metadataChangeTime().toMSecsSinceEpoch());
        if (paths.size()>=6) break;
    }
    const auto key=digest(identity.join('\n'));
    QMutexLocker lock(&mutex);
    if (const auto it=results.constFind(engine);it!=results.cend() && it->identity==key) return it->rule;
    Map rule;
    for (const auto &name:paths) {
        QFile f(name);
        if (!f.open(QIODevice::ReadOnly)) continue;
        rule=engine=="splash" ? splash(f.read(512*1024)) : llama(f.read(48*1024*1024));
        if (!rule.isEmpty()) break;
    }
    results[engine]={key,rule};
    return rule;
}
}
