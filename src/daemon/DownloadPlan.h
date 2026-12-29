#pragma once
#include "core/Data.h"

namespace Ipc {
inline constexpr int maxMessage=8*1024*1024;
inline QString checksum(const QByteArray &data) {
    return QString::fromLatin1(QCryptographicHash::hash(data,QCryptographicHash::Sha256).toHex());
}

// An oversized download uses an immutable snapshot of the exact selection.
// Pinned bytes live only for this call. The server still reparses the model
// metadata, checks the current catalogue and constructs every destination.
struct DownloadPlan {
    using Map=Data::Map;
    QTemporaryFile file;
    static Map identity(const Map &request) {
        auto record=request.value("record").toMap();
        auto model=request.value("model").toMap();
        const auto metadata=record.value("model",record.value("draftUpdate",
                            record.value("package",request.value("metadata")))).toMap();
        return {{"action",request.value("action")},{"id",record.value("key",model.value("id",request.value("id"))).toString()},
                {"revision",metadata.value("sha",model.value("revision")).toString()}};
    }
    static bool allowed(const Map &request) {
        return request.value("op")=="download" &&
            QStringList{"pull","enqueue","repair","update","updateDraft"}.contains(request.value("action").toString());
    }
    Map pin(const Map &request) {
        if (!allowed(request)) return {};
        const auto bytes=QJsonDocument::fromVariant(request).toJson(QJsonDocument::Compact);
        if (bytes.size()>maxMessage || !Data::under(Data::home(),"cache/metadata") ||
            !QDir().mkpath(Data::path("cache/metadata"))) return {};
        file.setFileTemplate(Data::path("cache/metadata/plan-XXXXXX"));
        if (!file.open() || file.write(bytes)!=bytes.size() || !file.flush()) return {};
        auto message=identity(request);
        message["op"]="downloadPlan";
        message["plan"]=QFileInfo(file.fileName()).fileName();
        message["checksum"]=checksum(bytes);
        file.close();
        return message;
    }
    static Map resolve(const Map &message) {
        const auto id=message.value("plan").toString();
        static const QRegularExpression safeName("\\Aplan-[a-zA-Z0-9]{6,32}\\z");
        const auto rel="cache/metadata/"+id;
        if (!safeName.match(id).hasMatch() || !Data::under(Data::home(),rel)) return {};
        QFile input(Data::path(rel));
        const QFileInfo info(input);
        if (info.isSymLink() || !info.isFile() || info.size()>maxMessage || !input.open(QIODevice::ReadOnly)) return {};
        const auto bytes=input.read(maxMessage+1);
        if (bytes.size()>maxMessage || checksum(bytes)!=message.value("checksum").toString()) return {};
        auto request=QJsonDocument::fromJson(bytes).object().toVariantMap();
        if (!allowed(request)) return {};
        const auto pin=identity(request);
        for (auto i=pin.cbegin();i!=pin.cend();++i)
            if (message.value(i.key())!=i.value()) return {};
        request["protocol"]=message.value("protocol");
        return request;
    }
};
}
