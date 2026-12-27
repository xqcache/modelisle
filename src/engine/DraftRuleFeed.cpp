#include "DraftRuleFeed.h"
#include "network/DownloadRoute.h"

namespace DraftRuleFeed {
using namespace Data;
namespace {
const QString cache="cache/metadata/draft-capabilities.signed.json";
const QString stamp="cache/metadata/draft-capabilities.check.json";
const QUrl endpoint("https://raw.githubusercontent.com/xqcache/modelisle/main/resources/draft-capabilities.signed.json");
struct Snapshot {
    qint64 serial=0;
    List rules;
};

Snapshot decode(const QByteArray &raw) {
    if (raw.isEmpty() || raw.size()>maxBytes) return {};
    const auto doc=QJsonDocument::fromJson(raw).object();
    auto field=[&](const char *k) {
        return QByteArray::fromBase64(doc.value(k).toString().toLatin1(),QByteArray::AbortOnBase64DecodingErrors);
    };
    const auto payload=field("payload");
    if (!verify(payload,field("signature"))) return {};
    const auto body=QJsonDocument::fromJson(payload).object();
    const auto serial=body["serial"].toInteger();
    const auto rules=body["rules"].toArray();
    if (body["schema"].toInt()!=1 || serial<=0 || rules.isEmpty() || rules.size()>512) return {};
    for (auto entry:rules) {
        const auto rule=entry.toObject();
        if (rule["engine"].toString().isEmpty() || rule["format"].toString().isEmpty() ||
            (rule["versions"].toArray().isEmpty() && rule["builds"].toArray().size()!=2)) return {};
        if (rule["format"]=="Safetensors" && rule["supported"].toBool(true) &&
            (rule["architectures"].toArray().isEmpty() || rule["profiles"].toArray().isEmpty())) return {};
    }
    return {serial,rules.toVariantList()};
}

Snapshot load(const QString &root) {
    if (!under(root,cache)) return {};
    QFile file(root+"/"+cache);
    if (!file.open(QIODevice::ReadOnly) || file.size()>maxBytes) return {};
    const auto raw=file.read(maxBytes+1);
    static QMutex mutex;
    static QByteArray last;
    static Snapshot snapshot;
    QMutexLocker lock(&mutex);
    if (last!=raw) {
        last=raw;
        snapshot=decode(raw);
    }
    return snapshot;
}
}

List cached() { return load(home()).rules; }

// The URL is fixed in production. Tests use a loopback server and the same
// pinned public key, without a runtime setting to redirect the feed.
void refreshFrom(const QUrl &url,const QString &route) {
    if (qEnvironmentVariableIntValue("HF_HUB_OFFLINE")==1) return;
    const auto root=home();
    if (!under(root,cache) || !under(root,stamp) || !QDir().mkpath(root+"/cache/metadata")) return;
    QLockFile lock(root+"/"+stamp+".lock");
    if (!lock.tryLock()) return;
    const auto now=QDateTime::currentSecsSinceEpoch();
    QFile file(root+"/"+stamp);
    const auto previous=file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.read(1024)).object() : QJsonObject{};
    const auto last=previous["checked"].toInteger();
    if (now>=last && now-last<86400) return;
    QNetworkAccessManager net;
    if (!DownloadRoute::apply(net,route,true)) return;
    QSaveFile checked(root+"/"+stamp);
    const auto bytes=QJsonDocument(QJsonObject{{"checked",now}}).toJson();
    file.close();
    if (!checked.open(QIODevice::WriteOnly) || checked.write(bytes)!=bytes.size() || !checked.commit()) return;
    QNetworkRequest req(url);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
    req.setRawHeader("Accept-Encoding","identity");
    req.setRawHeader("User-Agent","ModelIsle-DraftRules/1");
    QEventLoop loop;
    auto *reply=net.get(req);
    reply->setReadBufferSize(maxBytes+1);
    QObject::connect(reply,&QNetworkReply::readyRead,reply,[reply] {
        if (reply->bytesAvailable()>maxBytes) reply->abort();
    });
    QObject::connect(reply,&QNetworkReply::finished,&loop,&QEventLoop::quit);
    QTimer::singleShot(3000,&loop,&QEventLoop::quit);
    if (!reply->isFinished()) loop.exec();
    if (!reply->isFinished()) { reply->abort(); return; }
    if (reply->error() || reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()!=200) return;
    const auto raw=reply->read(maxBytes+1);
    const auto incoming=decode(raw);
    if (!incoming.serial || incoming.serial<=load(root).serial || !under(root,cache)) return;
    QSaveFile out(root+"/"+cache);
    if (out.open(QIODevice::WriteOnly) && out.write(raw)==raw.size()) out.commit();
}

void refresh(const QString &route) { refreshFrom(endpoint,route); }
}
