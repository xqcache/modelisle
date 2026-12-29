#include "Data.h"
#include "ComponentScope.h"
#include "engine/Registry.h"
#ifdef Q_OS_WIN
#include <cstdlib>
#else
#include <sys/file.h>
#endif
namespace Data {
namespace {
bool externalHome = false;
bool modelIsleHome = false;
bool fallbackHome = false;
QSettings locations() {
    // Preserve the stored workspace pointer across the ModelIsle rename.
    return QSettings(QSettings::IniFormat, QSettings::UserScope, "Local", "LLM Studio");
}
}
QString defaultHome() { return QDir::homePath() + "/LLM"; }
QString savedHome() { return locations().value("workspace/root").toString(); }
bool homeOverridden() { return externalHome; }

QStringList workspaceDirectories() {
    return {"models","engines","runtimes","data","run/logs","cache/downloads",
            "cache/metadata","config/profiles","run/studio-windows"};
}
QString homeSource() {
    if (externalHome) return modelIsleHome ? "MODELISLE_HOME" : "LLM_STUDIO_HOME";
    if (fallbackHome) return "fallback";
    if (!savedHome().isEmpty()) return "preferences";
    return home()==defaultHome() ? "default" : "portable";
}

bool modelProxy(const Map &prefs, const QVariant &overrideValue) {
    if (!overrideValue.isValid() && fallbackHome) return false;
    const auto value = overrideValue.isValid() ? overrideValue : prefs.value("modelDownloadProxy",true);
    return value.typeId() == QMetaType::Bool && value.toBool();
}

// Resolve once before locking. Child processes inherit the same absolute path.
bool initializeHome(bool requireSaved) {
    QString root = qEnvironmentVariable("MODELISLE_HOME");
    modelIsleHome = !root.isEmpty();
    if (!modelIsleHome) root = qEnvironmentVariable("LLM_STUDIO_HOME");
    fallbackHome = false;
    externalHome = !root.isEmpty();
    if (externalHome) {
        root = QDir::cleanPath(QDir::fromNativeSeparators(root));
        // A relative path would resolve differently in a shortcut and a terminal.
        if (!QFileInfo(root).isAbsolute() || QDir(root).isRoot() ||
            QFileInfo(root)==QFileInfo(QDir::homePath())) return false;
        const QFileInfo target(root);
        if ((target.exists() || target.isSymLink()) && (!target.isDir() || !target.isWritable())) return false;
    } else {
        root = savedHome();
        if (root.isEmpty()) root = home();
        else if (root != defaultHome() && (!QFileInfo(root).isDir() || !QFileInfo(root).isWritable())) {
            if (requireSaved) return false;
            fallbackHome = true;
            root = defaultHome();
        }
    }
    root = QDir::cleanPath(QDir(root).absolutePath());
#ifdef Q_OS_WIN
    return _wputenv_s(L"MODELISLE_HOME",qUtf16Printable(root)) == 0 &&
           _wputenv_s(L"LLM_STUDIO_HOME",qUtf16Printable(root)) == 0;
#else
    return qputenv("MODELISLE_HOME",root.toUtf8()) && qputenv("LLM_STUDIO_HOME",root.toUtf8());
#endif
}

bool saveHome(const QString &folder) {
    if (externalHome || !QDir::isAbsolutePath(folder)) return false;
    const auto root = QDir::cleanPath(folder);
    if (root == defaultHome() && !QDir().mkpath(root)) return false;
    if (!QFileInfo(root).isDir() || QDir(root).isRoot() || QFileInfo(root)==QFileInfo(QDir::homePath())) return false;
    QTemporaryFile probe(QDir(root).filePath(".studio-write-XXXXXX"));
    if (!probe.open()) return false;
    auto prefs = locations();
    prefs.setValue("workspace/root",root);
    prefs.sync();
    return prefs.status() == QSettings::NoError;
}

#ifdef Q_OS_WIN
QString home() {
    if (const auto dir = qEnvironmentVariable("LLM_STUDIO_HOME"); !dir.isEmpty())
        return QDir(dir).absolutePath();
    auto dir = QDir(QCoreApplication::applicationDirPath());
    do {
        if (dir.exists("models") && (dir.exists("config") || dir.exists("llm-studio")))
            return dir.absolutePath();
    } while (dir.cdUp());
    return QDir::homePath() + "/LLM";
}
QString path(const QString &r) {
    return r.startsWith("config/") ? home() + "/config/windows/" + r.mid(7) : home() + "/" + r;
}
#else
QString home() {
    const auto root = qEnvironmentVariable("LLM_STUDIO_HOME");
    return root.isEmpty() ? defaultHome() : root;
}
QString path(const QString &r) { return home() + "/" + r; }
#endif
Map read(const QString &name) {
    QFile f(path(name));
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(f.readAll()).object().toVariantMap();
}
bool write(const QString &name, const Map &m) {
    QSaveFile f(path(name));
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    auto b = QJsonDocument(QJsonObject::fromVariantMap(m)).toJson();
    return f.write(b) == b.size() && f.commit();
}
QString sha(const QString &path) {
    QFile f(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!f.open(QIODevice::ReadOnly) || !hash.addData(&f))
        return {};
    return QString::fromLatin1(hash.result().toHex());
}
QString digest(const QString &s) {
    return QString::fromLatin1(QCryptographicHash::hash(s.toUtf8(), QCryptographicHash::Sha256).toHex());
}
bool safe(const QString &r) {
    static const QRegularExpression rx("^[A-Za-z0-9_][A-Za-z0-9._+ -]*$");
    for (const auto &s : r.split('/'))
        if (!rx.match(s).hasMatch() || s.endsWith(' ') || s.endsWith('.'))
            return false;
    return true;
}
bool safeRepo(const QString &repo) {
    return repo.count('/') == 1 && !repo.startsWith('_') && !repo.contains(' ') && safe(repo);
}
bool under(const QString &dir, const QString &part) {
    if (!QDir::isAbsolutePath(dir) || !safe(part))
        return false;
    QString test = dir;
    for (const auto &c : part.split('/')) {
        test += "/" + c;
        const QFileInfo info(test);
        if (info.isSymLink() || info.isJunction())
            return false;
    }
    return true;
}
Map settings() {
    auto prefs = read("config/settings.json");
    if (fallbackHome) prefs["modelDownloadProxy"] = false;
    prefs["models"] = path("models");
    if (!prefs.contains("cache"))
        prefs["cache"] = path("cache");
    for (auto key : {"modelRepositoryProxy", "inferenceToolProxy", "hfProxy", "githubProxy"})
        prefs.remove(key);
    if (!prefs.contains("defaultEngine"))
        prefs["defaultEngine"] = Registry::defaultTool().id;
    return prefs;
}
Map profile(const Map &m) {
    const QString id = m.value("id").toString();
    if (!safe(id) || id.contains('/'))
        return {};
    auto p = read("config/profiles/" + id + ".json");
    if (!p.isEmpty()) {
        if (!p.contains("replyLimit")) p["replyLimit"] = "4096";
        if (!p.contains("temperature")) p["temperature"] = "auto";
        if (!p.contains("maxCacheDisk"))
            p["maxCacheDisk"] = "auto";
        if (!p.contains("maxCacheDiskWrites"))
            p["maxCacheDiskWrites"] = "0";
        return p;
    }
    bool q4 = m.value("family") == "Qwen4-35B-A3B", vision = false;
    for (auto v : m.value("files").toList())
        vision |= v.toMap().value("role") == "vision";
    return {{"engine", Registry::defaultTool().id},{"replyLimit","4096"},{"temperature","auto"},
            {"maxContext", q4 ? "512K" : "128K"},
            {"maxMemory", "27G"},
            {"expertMemory", "auto"},
            {"pleMemory", "auto"},
            {"kvFormat", q4 ? "nvfp4" : "int8"},
            {"sparseKvMemory", "auto"},
            {"persistentCache", true},
            {"maxCacheDisk", "auto"},
            {"maxCacheDiskWrites", "0"},
            {"idleRelease", "30m"},
            {"maxConcurrentRequests", 1},
            {"verifyRows", "auto"},
            {"vision", vision},
            {"offline", true},
            {"host", "127.0.0.1"},
            {"port", 8000}};
}
bool validProfile(const Map &p) {
    auto in = [&p](QString k, QStringList choices) { return choices.contains(p.value(k).toString()); };
    auto number = [&p](QString k, QChar suffix) {
        auto s = p.value(k).toString();
        return s.endsWith(suffix) ? s.chopped(1).toInt() : 0;
    };
    auto quota = [&p](QString key, QString fallback) {
        static const QRegularExpression pattern("^[1-9][0-9]{0,5}G$");
        auto value = p.value(key, fallback).toString();
        return value == fallback || pattern.match(value).hasMatch();
    };
    return quota("maxCacheDisk", "auto") && quota("maxCacheDiskWrites", "0") &&
           p.value("host") == "127.0.0.1" && p.value("port").toInt() >= 1024 &&
           p.value("port").toInt() <= 65535 && number("maxMemory", 'G') >= 8 &&
           number("maxMemory", 'G') <= 28 && number("maxContext", 'K') > 0 &&
           number("maxContext", 'K') <= 1024 && in("kvFormat", {"nvfp4", "int8", "bf16"}) &&
           in("verifyRows", {"auto", "all"}) && in("idleRelease", {"5m", "10m", "30m", "1h", "off"}) &&
           in("sparseKvMemory", {"auto", "384M", "512M", "768M", "1024M", "1536M"}) &&
           in("expertMemory", {"auto", "12G", "16G", "18G", "off"}) &&
           in("pleMemory", {"auto", "256M", "512M", "1G"}) && p.value("maxConcurrentRequests").toInt() > 0 &&
           p.value("maxConcurrentRequests").toInt() <= 8;
}
#ifdef Q_OS_WIN
Guard::Guard() : lock(path("run/studio-windows/library.lock")) {
    lock.setStaleLockTime(0);
    locked = under(home(),"run/studio-windows") && QDir().mkpath(path("run/studio-windows")) && lock.tryLock();
}
Guard::~Guard() = default;
#else
Guard::Guard() : f(path("run/" + Registry::defaultTool().id + ".lock")) {
    locked = f.open(QIODevice::ReadWrite) && !flock(f.handle(), LOCK_EX | LOCK_NB);
}
Guard::~Guard() {
    if (locked)
        flock(f.handle(), LOCK_UN);
}
#endif
QString parameterScale(const QString &repo) {
    // Only use a standalone parameter count in the model name. In particular,
    // 35B-A3B is a 35B model, not 3B, and 0.8B must never match 8B.
    static const QRegularExpression count(
        R"((?:^|[-_ ]|(?<!\d)\.)(\d{1,4}(?:\.\d+)?)\s*([BM])(?=$|[-_. ]))",
        QRegularExpression::CaseInsensitiveOption);
    const auto match = count.match(repo.section('/', -1));
    if (!match.hasMatch()) return {};
    const auto billions = match.captured(1).toDouble() / (match.captured(2).toUpper() == "M" ? 1000. : 1.);
    return billions > 0 ? QString::number(billions, 'g', 10) + "B" : QString();
}

QString family(const QString &r) {
    for (auto f : {"Xiaomi-OCR-0", "Qwen4-35B-A3B", "Qwen3.8-Flash-Next", "Qwen3.8-27B", "Qwen3.6-35B-A3B",
                   "Qwen3.5-122B-A10B", "Inkling-2-Mini", "Flint"})
        if (r.contains(f, Qt::CaseInsensitive))
            return f;
    return {};
}
QString idOf(const Map &m) { return m.value("id").toString(); }
// Infer edition markers only from the weight path, never the repository title.
// The same repo can contain both ordinary and MTP weights at every quantization.
static void describeEditions(List &result, const QStringList &keys) {
    static const QRegularExpression marker(
        R"((?:^|[-_./ ])(plusiq|tools|mtp|regular|standard)(?=$|[-_./ ]))",
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression negative(
        R"((?:^|[-_./ ])(?:no|non|without)[-_ ]?(?:mtp|tools|plusiq)(?=$|[-_./ ]))",
        QRegularExpression::CaseInsensitiveOption);
    QMap<QString, QList<int>> groups;
    QSet<QString> editions;
    QStringList stems;
    for (int i = 0; i < result.size(); ++i) {
        auto m = result.at(i).toMap();
        const auto quant = m.value("quant").toString();
        const auto key = keys.at(i);
        groups[quant.toLower()].append(i);
        auto clean = key.toLower();
        clean.remove(negative);
        auto matches = marker.globalMatch(clean);
        QStringList flags;
        while (matches.hasNext()) {
            auto token = matches.next().captured(1);
            if (token == "standard") token = "regular";
            if (!flags.contains(token)) flags.append(token);
        }
        if (flags.size() > 1) flags.removeAll("regular");
        clean.remove(marker);
        stems << clean;
        if (!flags.isEmpty() && !flags.contains("regular")) editions.insert(clean);
        m["editionFlags"] = flags;
        result[i] = m;
    }
    for (const auto &indices : std::as_const(groups)) {
        auto prefix = keys.at(indices.first());
        for (int i : indices) {
            const auto &key = keys.at(i);
            qsizetype n = 0;
            while (n < prefix.size() && n < key.size() && prefix.at(n) == key.at(n)) ++n;
            prefix.truncate(n);
        }
        static const QRegularExpression separator("[-_./ ]");
        const auto offset = prefix.lastIndexOf(separator) + 1;
        for (int i : indices) {
            auto m = result.at(i).toMap();
            if (m.value("editionFlags").toStringList().isEmpty() && editions.contains(stems.at(i)))
                m["editionFlags"] = QStringList{"regular"};
            if (indices.size() > 1 && (prefix!=keys.at(i) || !m.contains("sharedShard"))) {
                auto label = keys.at(i).mid(offset);
                const auto quant = m.value("quant").toString();
                if (label.size() > quant.size() + 1 && label.endsWith(quant, Qt::CaseInsensitive))
                    label.chop(quant.size() + 1);
                if (label.compare(quant, Qt::CaseInsensitive) == 0 && m.value("editionFlags").toStringList().contains("regular"))
                    label = "常规版";
                m["editionLabel"] = label;
            }
            result[i] = m;
        }
    }
}

// Bare MTP heads and component directories are not independent weights.
// MTP, no-MTP and IMATRIX between a model name and a quantization are edition tags.
bool weightAccessory(const QString &relative) {
    static const QRegularExpression auxiliary(
        R"((?:^|[/_. -])(?:lora[s]?|lycoris|adapter|controlnet|mmproj|draft|dflash2?|projector|vae|tokenizer|text[-_ ]?encoders?(_\d+)?|clip(_[lg])?|ae|t5xxl|encoder|embedding[s]?)(?:[/_. -]|$)|(?:^|/)(?:mtp|imatrix)(?:[/_. -]|$)|(?:^|[._ -])mtp[-_. ](?:head|module|predictor|only|weights?)(?:[._ -]|$)|(?:^|[-_. ])(?:mtp|imatrix)\.gguf$)",
        QRegularExpression::CaseInsensitiveOption);
    return auxiliary.match(relative).hasMatch();
}

static List variants(const QString &repo, const QString &rev, const List &siblings) {
    if (!safeRepo(repo))
        return {};
    static const QRegularExpression split(R"(-(\d{5})-of-(\d{5})\.gguf$)",
                                          QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression q(R"((?:^|[-/.])((?:UD-|AD-)?(?:I?Q\d[\w]*|BF16|F16|F32|MXFP4|NVFP4))$)",
                                      QRegularExpression::CaseInsensitiveOption);
    QMap<QString, QMap<int, Map>> groups;
    QMap<QString, int> counts;
    // Some split GGUF layouts share a separately named lookup table across
    // quantizations. Only accept explicit component names with a matching stem.
    static const QRegularExpression tableName(
        R"(^(.+)[-_.](n[-_]?gram|ple)[-_.]((?:I?Q\d[\w]*|BF16|F16|F32))\.gguf$)",
        QRegularExpression::CaseInsensitiveOption);
    struct Table { QString stem, label; Map file; QString folder; };
    QList<Table> tables;
    QSet<QString> listed;
    List projectors;
    for (const auto &v : siblings) {
        auto file = v.toMap();
        const QString name = file.value("rfilename").toString();
        listed.insert(name.toLower());
        auto lfs = file.value("lfs").toMap();
        auto hash = lfs.value("sha256").toString();
        auto size = file.value("size", lfs.value("size")).toLongLong();
        if (!safe(name) || !name.endsWith(".gguf", Qt::CaseInsensitive) || size <= 0 ||
            (!rev.isEmpty() && !QRegularExpression("^[a-f0-9]{64}$").match(hash).hasMatch()))
            continue;
        Map item{{"role", "weight"}, {"path", repo + "/" + name}, {"size", size}, {"sha256", hash}};
        auto base = name.section('/', -1);
        static const QRegularExpression projection(R"((?:^|[-_.])mmproj(?:[-_.]|$))",
                                                   QRegularExpression::CaseInsensitiveOption);
        if (projection.match(base).hasMatch() || base.startsWith("mmproj", Qt::CaseInsensitive)) {
            item["role"] = "vision";
            if (base.contains("BF16", Qt::CaseInsensitive))
                projectors.prepend(item);
            else
                projectors.append(item);
            continue;
        }
        const auto table = tableName.match(base);
        if (table.hasMatch()) {
            const auto role = table.captured(2).startsWith('n',Qt::CaseInsensitive) ? QString("N-gram") : QString("PLE");
            tables.append(Table{table.captured(1),role+" "+table.captured(3).toUpper(),item,ComponentScope::tableFolder(name)});
            continue;
        }
        if (weightAccessory(name) || base.contains("dflash", Qt::CaseInsensitive) ||
            base.contains("ngram", Qt::CaseInsensitive))
            continue;
        auto match = split.match(name);
        auto key = match.hasMatch() ? name.left(match.capturedStart()) : name.chopped(5);
        if (base.contains("imatrix", Qt::CaseInsensitive) && !q.match(key).hasMatch()) continue;
        int index = match.hasMatch() ? match.captured(1).toInt() : 1;
        int total = match.hasMatch() ? match.captured(2).toInt() : 1;
        if (total < 1 || index < 1 || index > total || groups[key].contains(index) ||
            counts.value(key, total) != total) {
            counts[key] = -1;
            continue;
        }
        counts[key] = total;
        groups[key][index] = item;
    }
    List result;
    QStringList keys;
    QList<ComponentScope::Scope> identities;
    for (auto it=groups.cbegin();it!=groups.cend();++it)
        identities<<ComponentScope::identity(it.key());
    for (auto it = groups.cbegin(); it != groups.cend(); ++it) {
        auto match = q.match(it.key());
        const bool complete = counts.value(it.key()) == it.value().size();
        QList<Table> choices;
        if (complete) {
            choices.append(Table{});
        } else if (counts.value(it.key())==2 && it.value().size()==1 && it.value().contains(1) &&
                   match.hasMatch() && !listed.contains(it.key().toLower()+"-00002-of-00002.gguf")) {
            // A listed but unverifiable second shard must never be substituted.
            const auto stem = it.key().left(match.capturedStart()).section('/',-1);
            const auto target=ComponentScope::identity(it.key());
            QPair<bool,qsizetype> best{};
            for (const auto &t:tables) {
                const auto score=qMakePair(t.folder==target.folder,t.stem.size());
                if (score<best || !ComponentScope::tableMatches(t.stem,stem,identities,t.folder,target)) continue;
                if (score>best) { choices.clear(); best=score; }
                choices.append(t);
            }
            QHash<QString,int> seen;
            for (const auto &t:choices) ++seen[t.label];
            choices.removeIf([&](const Table &t){return seen.value(t.label)>1;});
        }
        if (choices.isEmpty()) continue;
        QString quant = match.hasMatch() ? match.captured(1) : it.key().section('/', -1).right(32);
        auto familyName = family(repo + " " + it.key());
        List files;
        qint64 bytes = 0;
        for (auto &f : it.value()) {
            files << f;
            bytes += f.value("size").toLongLong();
        }
        const auto projection=ComponentScope::projectors(ComponentScope::identity(it.key()),identities,projectors);
        const auto &compatible=projection.choices;
        for (const auto &choice:choices) {
            auto parts=files;
            const auto extra=choice.file.value("path").toString();
            const auto id="hf-"+digest(repo+"/"+it.key()+(extra.isEmpty()?QString():"\n"+extra)).left(20);
            if (!extra.isEmpty()) parts << choice.file;
            if (!compatible.isEmpty() && !projection.manual)
                parts << compatible.first();
            Map m{{"repo", repo},
                  {"family", familyName},
                  {"quant", quant},
                  {"id", id},
                  {"alias", "local/" + id},
                  {"files", parts},
                  {"revision", rev},
                  {"bytes", bytes+choice.file.value("size").toLongLong()},
                  {"image", !compatible.isEmpty() && !projection.manual},
                  {"parts", counts.value(it.key())}};
            if (!extra.isEmpty()) m["sharedShard"]=choice.label;
            if (!rev.isEmpty() && !compatible.isEmpty()) {
                m["projectors"] = compatible;
                if (projection.manual) m["confirmProjector"] = true;
            }
            if (!familyName.isEmpty() && !isXiaomiOcr(m))
                m["draft"] = "_shared/DFlash2/" + familyName;
            keys << it.key();
            result << m;
        }
    }
    describeEditions(result, keys);
    for (auto &entry:result) {
        auto model=entry.toMap();
        if (!model.contains("sharedShard")) continue;
        auto label=model.value("editionLabel").toString();
        if (label==model.value("quant").toString()) label.clear();
        model["editionLabel"]=(label.isEmpty()?QString():label+" · ")+model.value("sharedShard").toString();
        entry=model;
    }
    std::stable_sort(result.begin(), result.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("bytes").toLongLong() < b.toMap().value("bytes").toLongLong();
    });
    return result;
}
List parse(const Map &d) {
    const auto rev = d.value("sha").toString();
    if (!QRegularExpression("^[a-f0-9]{40}$").match(rev).hasMatch())
        return {};
    auto result = variants(d.value("id").toString(), rev, d.value("siblings").toList());
    const auto base = d.value("cardData").toMap().value("base_model");
    const QStringList sources = base.typeId() == QMetaType::QString ? QStringList{base.toString()} : base.toStringList();
    const int limit = d.value("gguf").toMap().value("context_length").toInt();
    if (!sources.isEmpty() || limit > 0) {
        for (auto &v : result) {
            auto m = v.toMap();
            if (!sources.isEmpty()) m["baseModels"] = QVariant(sources).toList();
            if (limit > 0) m["contextLimit"] = limit;
            v = m;
        }
    }
    return result;
}
// An update keeps the installed file set, including the exact optional projector.
// A new repository revision on its own does not imply new weights.
Map modelUpdate(const Map &local, const List &variants) {
    const auto repo = local.value("repo").toString();
    const auto id = idOf(local);
    if (local.value("managedExternally").toBool() || !safeRepo(repo) || !safe(id) ||
        id.contains('/') || !under(home(),"models")) return {};
    QMap<QString,Map> installed;
    int weights = 0;
    for (const auto &entry : local.value("files").toList()) {
        const auto file = entry.toMap();
        const auto rel = file.value("path").toString();
        if (!rel.startsWith(repo+"/") || !under(path("models"),rel) || installed.contains(rel)) return {};
        if (file.value("role")=="weight") ++weights;
        else if (file.value("role")!="vision") return {};
        installed.insert(rel,file);
    }
    if (!weights) return {};
    Map result;
    for (const auto &v : variants) {
        const auto candidate = v.toMap();
        if (candidate.value("repo")!=repo || candidate.value("parts").toInt()!=weights) continue;
        QMap<QString,Map> matched;
        for (const auto &entry : candidate.value("files").toList() + candidate.value("projectors").toList()) {
            const auto file = entry.toMap();
            const auto rel = file.value("path").toString();
            if (installed.contains(rel) && installed.value(rel).value("role")==file.value("role")) {
                if (matched.contains(rel) && matched.value(rel)!=file) return {};
                matched.insert(rel,file);
            }
        }
        if (matched.size()!=installed.size()) continue;
        if (!result.isEmpty()) return {};
        auto updated = local;
        List files;
        QStringList names;
        qint64 bytes = 0;
        for (const auto &entry : local.value("files").toList()) {
            const auto old = entry.toMap();
            const auto rel = old.value("path").toString();
            const auto current = matched.value(rel);
            files << current;
            const auto size = current.value("size").toLongLong();
            // Missing or damaged local files are repaired against the pinned revision.
            // Only differences in the upstream payload count as updates.
            if (old.value("sha256")!=current.value("sha256") || old.value("size").toLongLong()!=size) {
                names << rel.section('/',2);
                bytes += size;
            }
        }
        updated["files"] = files;
        updated["revision"] = candidate.value("revision");
        updated["bytes"] = candidate.value("bytes");
        const auto snapshot = QJsonDocument::fromVariant(List{local,names,bytes}).toJson(QJsonDocument::Compact);
        result = {{"model",updated},{"size",bytes},{"names",names},{"base",digest(QString::fromUtf8(snapshot))}};
    }
    return result;
}

List localVariants(const QString &repo, const List &files) {
    return variants(repo, {}, files);
}
} // namespace Data
