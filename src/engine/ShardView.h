#pragma once
#include "core/Data.h"
#include "core/GgufSplit.h"
#include <QCache>
#ifdef Q_OS_WIN
#include <filesystem>
#endif

// Keep the catalog and download URLs identical to the remote manifest. Give
// engines a private, conventional split layout for the lifetime of the worker.
namespace ShardView {
using namespace Data;
// A raw path lacks a registry manifest. GGUF loaders can discover the rest
// of a conventional split on their own, so account for and lease every file.
inline QStringList rawFiles(const QString &first,qint64 &bytes) {
    static const QRegularExpression split(R"(-([0-9]{5})-of-([0-9]{5})\.gguf$)",
                                          QRegularExpression::CaseInsensitiveOption);
    const auto match=split.match(first);
    const int count=match.hasMatch()?match.captured(2).toInt():1;
    if ((match.hasMatch() && match.captured(1)!="00001") || count<1 || count>4096) return {};
    qint64 total=0;
    QStringList files;
    QSet<QString> seen;
    for (int i=1;i<=count;++i) {
        auto part=first;
        if (i>1) part.replace(match.capturedStart(1),5,QString::number(i).rightJustified(5,'0'));
        const QFileInfo info(part);
        const auto resolved=info.canonicalFilePath();
        if (!info.isFile() || !info.isReadable() || resolved.isEmpty() || seen.contains(resolved) ||
            info.size()<=0 || info.size()>std::numeric_limits<qint64>::max()-total) return {};
        total+=info.size();
        files<<resolved;
        seen.insert(resolved);
    }
    bytes=total;
    return files;
}

inline bool validate(const Map &model,const QString &root,QStringList &paths,bool reuseHeaders=false) {
    if (!model.contains("sharedShard")) return true;
    const auto repo=model.value("repo").toString();
    if (!safeRepo(repo)) return false;
    List siblings;
    QSet<QString> revisions;
    QStringList stamps;
    for (const auto &part:model.value("files").toList()) {
        const auto f=part.toMap();
        if (f.value("role")!="weight") continue;
        revisions.insert(f.value("revision",model.value("revision")).toString());
        const auto rel=f.value("path").toString();
        if (!rel.startsWith(repo+"/") || !under(root,rel)) return false;
        const QFileInfo info(QDir(root).filePath(rel));
        if (!info.isFile() || !info.isReadable() || info.size()!=f.value("size").toLongLong()) return false;
        paths << info.absoluteFilePath();
        if (reuseHeaders) {
            const auto modified=info.lastModified();
            const auto changed=info.fileTime(QFileDevice::FileMetadataChangeTime);
            if (!modified.isValid() || !changed.isValid()) reuseHeaders=false;
            else stamps << info.canonicalFilePath() << QString::number(info.size())
                        << QString::number(modified.toMSecsSinceEpoch()) << QString::number(changed.toMSecsSinceEpoch());
        }
        siblings << Map{{"rfilename",rel.section('/',2)},{"size",info.size()}};
    }
    const auto checked=localVariants(repo,siblings);
    if (paths.size()!=2 || checked.size()!=1 || checked.first().toMap().value("sharedShard")!=model.value("sharedShard") ||
        checked.first().toMap().value("files").toList().first().toMap().value("path").toString()!=
            repo+"/"+siblings.first().toMap().value("rfilename").toString()) return false;
    if (revisions.size()!=1) return false;
    // The GUI polls file health every few seconds. Only reuse a successful header
    // scan there. Installation, full verification and worker preparation re-read it.
    static thread_local QCache<QStringList,bool> verified(8);
    if (reuseHeaders && verified.contains(stamps)) return true;
    if (!GgufSplit::compatible(paths.first(),paths.last())) return false;
    if (reuseHeaders) verified.insert(stamps,new bool(true));
    return true;
}

inline bool prepare(const Map &model,const QString &root,QProcess &worker,QString &first,QString &second) {
    if (!model.contains("sharedShard")) return true;
    QStringList paths;
    if (!validate(model,root,paths)) return false;
    const auto folder=QSharedPointer<QTemporaryDir>::create(root+"/.shards-XXXXXX");
    if (!folder->isValid()) return false;
    auto base=QFileInfo(paths.first()).fileName();
    const QString suffix="-00001-of-00002.gguf";
    if (!base.endsWith(suffix,Qt::CaseInsensitive)) return false;
    first=folder->filePath(base);
    base.replace(base.size()-suffix.size()+1,5,"00002");
    second=folder->filePath(base);
    auto link=[](const QString &source,const QString &dest){
#ifdef Q_OS_WIN
        // QFile::link on Windows makes a shortcut, which GGUF loaders cannot read.
        std::error_code ec;
        std::filesystem::create_hard_link(source.toStdWString(),dest.toStdWString(),ec);
        return !ec;
#else
        return QFile::link(source,dest);
#endif
    };
    if (!link(paths.first(),first) || !link(paths.last(),second)) return false;
    QObject::connect(&worker,&QProcess::finished,&worker,[folder]{folder->remove();});
    QObject::connect(&worker,&QProcess::errorOccurred,&worker,[folder](QProcess::ProcessError err){
        if (err==QProcess::FailedToStart) folder->remove();
    });
    return true;
}
}
