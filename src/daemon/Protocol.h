#pragma once
#include "core/Data.h"
#include "DownloadPlan.h"
#include <QLocalSocket>

namespace Ipc {
inline constexpr int version = 1;
inline constexpr int maxFrame = 65536;
// Keep the v1 endpoint and run/llmsd.lock stable across executable renames.
// An older running daemon must remain reachable and retain its exclusive lock.
inline QString endpoint() {
#ifdef Q_OS_WIN
    return "llms-" + Data::digest(Data::home().toCaseFolded()).left(32);
#else
    return Data::path("run/llms.sock");
#endif
}
inline QString archiveKey(const Data::Map &info) {
    auto key = info.value("modelId").toString();
#ifdef Q_OS_WIN
    key = info.value("engine").toString() + "-" + key;
#endif
    return key + "/" + info.value("model").toString();
}
inline QByteArray frame(Data::Map message) {
    message["protocol"] = version;
    return QJsonDocument::fromVariant(message).toJson(QJsonDocument::Compact) + '\n';
}
inline Data::Map error(int code, const QString &message) {
    return {{"code",code},{"error",message}};
}
// Preserve the v1 frame cap. Only peers which explicitly advertise support
// receive multiple pages. Order, total size and checksum are checked before
// any decoded JSON reaches a client.
inline constexpr int pageBytes=45*1024;
inline QByteArray response(const Data::Map &result,bool paged) {
    const auto data=frame(result);
    if (data.size()<=maxFrame) return data;
    if (!paged || data.size()>maxMessage) return frame(error(1,"Response too large"));
    QByteArray out;
    const auto hash=checksum(data);
    for (qsizetype pos=0;pos<data.size();pos+=pageBytes) {
        auto page=frame({{"_page",pos/pageBytes},{"bytes",data.size()},{"checksum",hash},
                         {"data",QString::fromLatin1(data.mid(pos,pageBytes).toBase64())}});
        if (page.size()>maxFrame) return frame(error(1,"Response too large"));
        out+=page;
    }
    return out;
}
struct ResponseReader {
    QByteArray buffer;
    QString digest;
    int size=0;
    Data::Map result;
    bool reject() {result=error(1,"Incomplete or invalid daemon response");return true;}
    bool consume(const QByteArray &line) {
        if (line.size()>maxFrame || !line.endsWith('\n')) return reject();
        auto part=QJsonDocument::fromJson(line).object().toVariantMap();
        if (part.value("protocol").toInt()!=version) return reject();
        if (!part.contains("_page")) {
            if (size) return reject();
            result=part;
            return true;
        }
        if (!size) {
            size=part.value("bytes").toInt();
            digest=part.value("checksum").toString();
        }
        if (size<=maxFrame || size>maxMessage || part.value("bytes").toInt()!=size ||
            digest.size()!=64 || part.value("checksum")!=digest ||
            part.value("_page").toInt()!=buffer.size()/pageBytes) return reject();
        const auto page=QByteArray::fromBase64(part.value("data").toByteArray(),QByteArray::AbortOnBase64DecodingErrors);
        if (page.size()!=qMin<qsizetype>(pageBytes,size-buffer.size())) return reject();
        buffer+=page;
        if (buffer.size()<size) return false;
        if (checksum(buffer)!=digest) return reject();
        result=QJsonDocument::fromJson(buffer).object().toVariantMap();
        if (result.value("protocol").toInt()!=version) return reject();
        return true;
    }
};
inline Data::Map call(const Data::Map &request) {
    auto wire=request;
    wire["pagedReplies"]=true;
    auto bytes=frame(wire);
    DownloadPlan plan;
    if (bytes.size()>maxFrame) {
        if (frame(request).size()<=maxFrame) bytes=frame(request);
        else {
            wire=plan.pin(request);
            if (wire.isEmpty()) return error(2,"Request too large or download plan unavailable");
            wire["pagedReplies"]=true;
            bytes=frame(wire);
            if (bytes.size()>maxFrame) return error(2,"Request exceeds 64 KiB");
        }
    }
    QLocalSocket socket;
    socket.setReadBufferSize(maxFrame+1);
    socket.connectToServer(endpoint());
    if (!socket.waitForConnected(1000)) return error(4,"Daemon unavailable");
    if (socket.write(bytes)!=bytes.size()) return error(1,socket.errorString());
    QDeadlineTimer deadline(5000);
    ResponseReader reader;
    for (;;) {
        while (!socket.canReadLine()) {
            if (deadline.hasExpired() || socket.bytesAvailable()>=maxFrame ||
                !socket.waitForReadyRead(int(deadline.remainingTime()))) return error(1,"No complete daemon response");
        }
        if (reader.consume(socket.readLine(maxFrame+1))) return reader.result;
    }
}
}
