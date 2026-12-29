#pragma once
#include "Data.h"

// Work on repository-relative paths. A quantization folder is not an
// ownership boundary. A named model subdirectory is.
namespace ComponentScope {
using namespace Data;
inline QString owner(QString name) {
    static const QRegularExpression edition(
        R"((^|[-_. ])(?:(?:no|non|without)[-_ ]?)?(?:mtp|tools|regular|standard|plusiq|mmproj|fp16|bf16|f16|f32|fp32|fp8|(?:ud-|ad-)?i?q\d[\w]*|gguf)(?=$|[-_. ]))");
    static const QRegularExpression separators("[-_. ]+");
    name=name.section('/',-1).toLower();
    name.remove(edition);
    return name.split(separators,Qt::SkipEmptyParts).join('-');
}
inline QString folder(QString file) {
    auto names=file.toLower().split('/');
    names.removeLast();
    while (!names.isEmpty() && (owner(names.last()).isEmpty() ||
           names.last()=="projectors" || names.last()=="vision")) names.removeLast();
    return names.join('/');
}

// For a queued selection the single listed projector was explicitly chosen
// by the caller. Never infer that choice during repository discovery.
inline List selectedVariants(const Map &metadata) {
    auto rows=parse(metadata);
    if (rows.size()!=1) return rows;
    auto m=rows.first().toMap();
    const auto projections=m.value("projectors").toList();
    if (m.take("confirmProjector").toBool()) {
        if (projections.size()!=1) return {};
        auto files=m.value("files").toList();
        files.append(projections.first());
        m["files"]=files;
        m["image"]=true;
        rows[0]=m;
    }
    return rows;
}

struct Scope { QString folder, name; };
inline Scope identity(const QString &key) { return {folder(key),owner(key)}; }

struct Projection { List choices; bool manual=false; };
inline Projection projectors(const Scope &target, const QList<Scope> &models, const List &files) {
    List direct, shared, uncertain;
    for (const auto &v:files) {
        const auto rel=v.toMap().value("path").toString().section('/',2);
        const auto p=identity(rel);
        const bool common=p.folder=="shared" || p.folder=="common";
        if (!common && !p.folder.isEmpty() && p.folder!=target.folder) continue;
        const auto matches=[&](const Scope &s) {
            return p.name.isEmpty() || p.name==s.name || p.name==s.folder.section('/',-1);
        };
        bool other=false, namedElsewhere=false;
        for (const auto &s:models) {
            if (s.name==target.name && s.folder==target.folder) continue;
            if (!p.folder.isEmpty() && !common && p.folder!=s.folder) continue;
            if (!matches(s)) continue;
            if (!p.name.isEmpty()) namedElsewhere=true;
            // The same basename under two version directories does not prove
            // that a root-level projector is interchangeable between them.
            other=true;
        }
        if (!matches(target)) {
            if (!namedElsewhere) uncertain.append(v);
            continue;
        }
        if (other && !common) uncertain.append(v);
        else if (common || (p.folder.isEmpty() && !target.folder.isEmpty())) shared.append(v);
        else direct.append(v);
    }
    if (!direct.isEmpty()) return {direct};
    if (!shared.isEmpty()) return {shared};
    return {uncertain,!uncertain.isEmpty()};
}

// A generic table may serve many quantizations of one model. Never infer a
// cross-version binding from just a common name or a parameter count.
inline QString tableFolder(const QString &file) {
    auto dir=folder(file);
    const auto name=dir.section('/',-1);
    if (name=="ngram" || name=="n-gram" || name=="n_gram" || name=="ple")
        dir=dir.section('/',0,-2);
    return dir;
}
inline bool tableMatches(const QString &table,const QString &stem,const QList<Scope> &models,
                         const QString &dir,const Scope &model) {
    const bool common=dir=="shared" || dir=="common";
    if (!dir.isEmpty() && !common && dir!=model.folder) return false;
    // A root table is ambiguous across independently versioned subdirectories.
    if (dir.isEmpty()) for (const auto &s:models)
        if (s.name==model.name && s.folder!=model.folder) return false;
    if (table.compare(stem,Qt::CaseInsensitive)==0) return true;
    if (!stem.startsWith(table,Qt::CaseInsensitive)) return false;
    const auto suffix=stem.mid(table.size());
    static const QRegularExpression scale(R"((?:^|[-_.])\d+(?:\.\d+)?[bmt](?:$|[-_.]))",
                                           QRegularExpression::CaseInsensitiveOption);
    if (suffix.isEmpty() || !QString("-_.").contains(suffix.front()) || scale.match(suffix).hasMatch()) return false;
    static const QRegularExpression version(R"((?:^|[-_])v?\d+(?:\.\d+)*(?:$|[-_]))",
                                             QRegularExpression::CaseInsensitiveOption);
    if (version.match(table).hasMatch() && (suffix.startsWith('.') || version.match(suffix).hasMatch())) return false;
    const auto prefix=owner(table), target=owner(stem);
    for (const auto &s:models)
        if ((dir.isEmpty() || common || s.folder==model.folder) && s.name!=target &&
            (s.name==prefix || s.name.startsWith(prefix+"-"))) return false;
    return true;
}
}
