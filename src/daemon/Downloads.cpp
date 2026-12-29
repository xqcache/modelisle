#include "Downloads.h"
#include "Protocol.h"
using namespace Data;

void Downloads::settle(Map row) {
    const auto key = row.value("operationId").toString();
    if (key.isEmpty() || outcomes.contains(key)) return;
    outcomes.insert(key,row);
    latest[idOf(row)] = key;
    recent.enqueue(key);
    while (recent.size()>128) {
        const auto old=recent.dequeue();
        const auto id=idOf(outcomes.take(old));
        if (latest.value(id)==old) latest.remove(id);
    }
}

int Downloads::active() const {
    int count = 0;
    if (library) for (auto &v : library->transfer.tasks()) {
        const auto phase = v.value<Transfer *>()->status()["phase"].toString();
        if (phase != "已暂停" && phase != "失败") ++count;
    }
    return count;
}
List Downloads::statuses() const {
    List rows;
    if (library) for (const auto &v : library->transfer.tasks()) {
        auto *task = v.value<Transfer *>();
        auto state=task->status();
        rows << outcomes.value(state.value("operationId").toString(),state);
    }
    return rows;
}
Map Downloads::snapshot() {
    // Observers must not repeatedly acquire the writer lock and reconstruct
    // paused transfers, or keep an otherwise idle automatic daemon alive.
    if (library) return {{"items",statuses()}};
    const auto modified = QFileInfo(path("config/downloads.json")).lastModified();
    if (!modified.isValid()) return {{"items",List{}}};
    if (savedAt==modified) return {{"items",inactive}};
    const auto result = command({{"action","list"}});
    release();
    return result;
}
void Downloads::release() {
    if (library && !active()) {
        inactive = statuses();
        savedAt = QFileInfo(path("config/downloads.json")).lastModified();
        library.reset();
        lock.reset();
    }
}
Map Downloads::command(const Map &req) {
    const auto action = req.value("action").toString();
    const auto requested = req.value("operationId").toString();
    const auto modelId = req.value("id").toString();
    if (action=="status" && !requested.isEmpty() && outcomes.contains(requested)) {
        const auto row = outcomes.value(requested);
        if (modelId==idOf(row)) return row;
        return Ipc::error(4,"Download not found");
    }
    if (!library) {
        if (!QDir().mkpath(path("config/profiles")) || !QDir().mkpath(path("models")) ||
            !QDir().mkpath(path("cache/downloads")) || !QDir().mkpath(path("run/studio-windows")))
            return Ipc::error(1,"Cannot create workspace");
        // Exclusive catalog writer, independent of the desktop window lifetime.
        lock = std::make_unique<QLockFile>(path("run/studio.lock"));
        lock->setStaleLockTime(0);
        if (!lock->tryLock()) return Ipc::error(3,"Workspace in use by desktop");
        for (const auto &file : {"config/models.json","config/downloads.json","config/settings.json"}) {
            QFile f(path(file));
            if (f.exists() && (!f.open(QIODevice::ReadOnly) || !QJsonDocument::fromJson(f.readAll()).isObject())) {
                lock.reset();
                return Ipc::error(1,"Invalid workspace metadata");
            }
        }
        library = std::make_unique<Library>();
        QObject::connect(&library->transfer,&Transfer::settled,library.get(),[this](const Map &row){ settle(row); });
        QObject::connect(library.get(),&Library::message,library.get(),[this](QString message) { lastError=message; });
    }
    const bool draft = action=="updateDraft";
    const bool selection = action=="enqueue";
    if (action=="repair" || action=="pull" || action=="update" || draft || selection) {
        if (active() >= 3) return Ipc::error(3,"Three active transfers; retry later");
        const auto model = req.value("model").toMap();
        const auto record = req.value("record").toMap();
        const auto id = selection ? record.value("key").toString() : idOf(model);
        const auto base = req.value("base").toString();
        const auto proxy = req.value("proxy");
        lastError.clear();
        const bool update = action=="update" || draft;
        const auto previous = latest.value(id);
        bool queued;
        if (action=="repair") queued=library->repair(id,req.value("paths").toStringList(),proxy.toString());
        else if (selection) queued = library->enqueueRecord(record);
        else if (draft)
            queued = library->enqueueDraftUpdate(id,req.value("metadata").toMap(),base,proxy,req.value("choice").toMap());
        else if (update) queued = library->enqueueUpdate(model,base,proxy);
        else queued = library->enqueueVerified(model,proxy);
        if (!queued) {
            if (!lastError.isEmpty()) return Ipc::error(3,lastError);
            return Ipc::error(3,update ? "Model changed or busy. Check again." : "Invalid, existing or conflicting model");
        }
        QString operation;
        for (const auto &v : library->transfer.tasks()) {
            auto *task=v.value<Transfer *>();
            if (task->modelId()==id) operation=task->status().value("operationId").toString();
        }
        // Pure local reuse can finish synchronously inside enqueue().
        if (operation.isEmpty() && latest.value(id)!=previous) operation=latest.value(id);
        if (operation.isEmpty()) return Ipc::error(3,"Download was not registered");
        Map result{{"id",id},{"operationId",operation}};
        if (draft || record.contains("draftUpdate")) {
            result["kind"]="draft";
            result["revision"]=(selection?record.value("draftUpdate"):req.value("metadata")).toMap().value("sha");
        }
        return result;
    }
    auto id = req.value("id").toString();
    if (action=="list") return {{"items",statuses()}};
    for (const auto &v : library->transfer.tasks()) {
        auto *task = v.value<Transfer *>();
        if (id!=task->modelId()) continue;
        const auto state = task->status();
        auto operation = state.value("operationId").toString();
        if (!requested.isEmpty() && requested!=operation) return Ipc::error(4,"Download not found");
        if (action=="pause") task->pause();
        else if (action=="resume" || action=="retry") {
            if (active()>=3) return Ipc::error(3,"Three active transfers");
            if (task->resumable() && outcomes.contains(operation)) {
                task->renewOperation();
                operation=task->status().value("operationId").toString();
            }
            task->resume();
        } else if (action=="cancel") {
            // A failed transfer has a recorded terminal outcome. Canceling
            // its saved retry must still remove the paused job.
            if (task->resumable() && outcomes.contains(operation)) {
                task->renewOperation();
                operation=task->status().value("operationId").toString();
            }
            task->cancel();
            if (library->transfer.contains(id)) return Ipc::error(3,"Transfer cannot be canceled during verification");
        } else if (action!="status") return Ipc::error(2,"Invalid download operation");
        return outcomes.value(operation,task->status());
    }
    if (action=="status" && requested.isEmpty() && latest.contains(id)) return outcomes.value(latest.value(id));
    return Ipc::error(4,"Download not found");
}
