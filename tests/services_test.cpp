// Real IPC and SQLite, a four-byte placeholder and the loopback echo worker only.
#include "engine/DaemonSession.h"
#include "daemon/LaunchMemory.h"
#include "engine/DesktopDownloads.h"
#include "engine/Registry.h"

class DownloadTest {
  public:
    static void select(Library &library, const Data::Map &model, const QString &route) {
        library.options = {model};
        library.install(0,false,0,false,route);
    }
};
#include "core/History.h"
using namespace Data;

#define CHECK(expr) do { if (!(expr)) { qCritical() << __LINE__ << #expr; return 1; } } while (0)

int main(int argc,char **argv) {
#ifdef Q_OS_MACOS
    QTemporaryDir user("/tmp/isle-login-XXXXXX");
    CHECK(user.isValid());
    CHECK(qputenv("HOME",user.path().toUtf8()) && qputenv("CFFIXED_USER_HOME",user.path().toUtf8()));
#endif
    QCoreApplication app(argc,argv);
    {
        constexpr qint64 GiB=1LL<<30;
        const Match::Device memory{36};
        const qint64 weights=328*GiB/10;
        CHECK(LaunchMemory::check(memory,"first",26*GiB,0,{}).isEmpty());
        const auto warning=LaunchMemory::check(memory,"first",weights,0,{});
        const auto ack=warning.value("memoryConfirmation").toString();
        CHECK(!ack.isEmpty() && warning.value("code")==5);
        CHECK(LaunchMemory::describe(warning,true).contains("建议预算 26.8"));
        CHECK(LaunchMemory::describe(warning,true).contains("权重合计 32.8"));
        CHECK(LaunchMemory::check(memory,"first",weights,0,ack).isEmpty());
        CHECK(LaunchMemory::check(memory,"second",weights,0,ack).value("code")==5);
        CHECK(LaunchMemory::check(memory,"first",weights,GiB,ack).value("code")==5);
        const auto blocked=LaunchMemory::check(memory,"first",weights,4*GiB,ack);
        CHECK(blocked.value("code")==3 && !blocked.contains("memoryConfirmation"));
        CHECK(LaunchMemory::check({},"first",weights,0,{}).value("code")==5);
    }
#ifdef Q_OS_WIN
    QTemporaryDir tmp;
    const auto binary = QStringLiteral("engines/llama.cpp/llama-server.exe");
#else
    QTemporaryDir tmp("/tmp/isle-XXXXXX");
    const auto binary = QStringLiteral("engines/llama.cpp/llama-server");
#endif
    CHECK(tmp.isValid());
    CHECK(qputenv("MODELISLE_HOME",tmp.path().toUtf8()));
    CHECK(initializeHome(true) && home()==tmp.path());
    for (const auto &dir : workspaceDirectories()) CHECK(QDir().mkpath(path(dir)));
    CHECK(QDir().mkpath(path("engines/llama.cpp")));
    CHECK(QFile::copy(app.arguments().at(1),path(binary)));
    QFile f(path("models/sample.gguf"));
    CHECK(f.open(QIODevice::WriteOnly) && f.write("test")==4);
    f.close();
    Map part{{"role","weight"},{"path","sample.gguf"},{"size",4}};
    Map item{{"id","sample"},{"family","Example"},{"alias","fixture"},{"files",List{part}}};
    CHECK(write("config/models.json",{{"models",List{item}}}));
    // Persist a desktop profile and ensure per-launch overrides do not modify it.
    QTcpServer preferred;
    preferred.setProxy(QNetworkProxy::NoProxy);
    CHECK(preferred.listen(QHostAddress::LocalHost,0));
    const int port=preferred.serverPort();
    preferred.close();
#ifdef Q_OS_WIN
    QFile config(home()+"/config/windows-inference.json");
    CHECK(config.open(QIODevice::WriteOnly));
    const Map saved{{"llama-sample",Map{{"context",8192},{"temperature","0.25"},
                      {"apiBase","http://127.0.0.1:"+QString::number(port)+"/v1"}}}};
    CHECK(config.write(QJsonDocument::fromVariant(saved).toJson())>0);
    config.close();
#else
    CHECK(QDir().mkpath(path("config/profiles/llama")));
    CHECK(write("config/profiles/llama/sample.json",{{"maxContext","8K"},{"temperature","0.25"},{"port",port}}));
#endif
    DaemonSession session;
    QObject::connect(&session,&DaemonSession::notice,[](const QString &s){ qWarning()<<s; });
    auto wait = [&](auto done) {
        QDeadlineTimer limit(12500);
        for (int i=0;!limit.hasExpired();++i) {
            app.processEvents();
            if (done()) return true;
            if (i%10==0) session.refresh();
            QThread::msleep(20);
        }
        return false;
    };
    CHECK(session.available());
#ifdef Q_OS_MACOS
    // Exercise registration only when the entire login directory is synthetic.
    CHECK(QFileInfo(QDir::homePath())==QFileInfo(user.path()));
    {
        CHECK(!session.loginEnabled());
        session.setLoginEnabled(true);
        CHECK(session.loginEnabled());
        QFile plist(QDir::homePath()+"/Library/LaunchAgents/app.modelisle.daemon.plist");
        CHECK(plist.open(QIODevice::ReadOnly));
        QXmlStreamReader xml(&plist);
        QStringList strings;
        while (!xml.atEnd()) {
            xml.readNext();
            if (xml.isStartElement() && xml.name()==QStringLiteral("string")) strings<<xml.readElementText();
        }
        CHECK(!xml.hasError() && strings.contains(home()) && strings.join(" ").contains("modelisled"));
        session.setLoginEnabled(false);
        CHECK(!session.loginEnabled());
    }
#endif
    session.refresh();
    CHECK(Ipc::call({{"op","status"}}).value("code").toInt()==4);
    session.serve("sample","llama",4096);
    CHECK(wait([&]{ return session.instances().value(0).toMap().value("state")=="ready"; }));
    auto info=session.instances().first().toMap();
    CHECK(info["modelId"]=="sample" && info["port"].toInt()>0 && info["weightBytes"].toInt()==4);
#ifdef Q_OS_MACOS
    CHECK(info["residentBytes"].toLongLong()>0);
#endif
    CHECK(info["port"].toInt()==port && info["context"].toInt()==4096 && info["temperature"]=="0.25");
    CHECK(wait([&]{return session.instances().value(0).toMap().value("outputTokens").toInt()==24;}));
    const auto other=Ipc::call({{"op","start"},{"engine","llama"},{"modelId","sample"}});
    CHECK(other.value("context").toInt()==8192 && other.value("port").toInt()!=port);
    CHECK(other.value("sessionId")!=info["sessionId"]);
    CHECK(wait([&]{
        if (session.instances().size()!=2) return false;
        for (const auto &row : session.instances())
            if (row.toMap().value("outputTokens").toInt()!=24 || !row.toMap().value("partialEnergy").toBool()) return false;
        return true;
    }));
    Map hours;
    qint64 revision=-1;
    CHECK(History::usage("llama",hours,revision));
    int total=0;
    for (const auto &hour : hours) total+=hour.toList().value(1).toInt();
    CHECK(total==48);
    session.stopInstance(other.value("generation").toString());
    CHECK(wait([&]{return session.instances().size()==1 && idOf(session.instances().first().toMap())==idOf(info);}));
    const auto gen=info["generation"].toString();
    CHECK(!gen.isEmpty() && session.select(gen));
    CHECK(Ipc::call({{"op","start"},{"engine","unknown"},{"modelId","sample"}}).value("code").toInt()==4);
    CHECK(Ipc::call({{"op","start"},{"modelId","missing"}}).value("code").toInt()==4);
    auto missing=item;
    missing["id"]="incomplete";
    missing["files"]=List{Map{{"role","weight"},{"path","absent.gguf"},{"size",4}}};
    CHECK(write("config/models.json",{{"models",List{item,missing}}}));
    CHECK(Ipc::call({{"op","start"},{"modelId","incomplete"}}).value("code").toInt()==4);
    CHECK(write("config/models.json",{{"models",List{item}}}));
    CHECK(!session.select("wrong"));
    CHECK(Ipc::call({{"op","stop"},{"id",idOf(info)},{"generation","stale"}}).value("code").toInt()==3);
    CHECK(session.send("hello",QUrl()));
    CHECK(!session.select(""));
    CHECK(wait([&]{ return !session.generating(); }));
    CHECK(session.property("answer").toString()=="hello");
    CHECK(!History::chats("llama",Ipc::archiveKey(info)).isEmpty());
    session.stopInstance(gen);
    CHECK(wait([&]{ return session.instances().isEmpty() && !session.property("ready").toBool(); }));
    CHECK(!session.send("after stop",QUrl()));
    CHECK(session.select(""));
#ifdef Q_OS_MACOS
    CHECK(QDir().mkpath(path("engines/splash/python/bin")));
    CHECK(QDir().mkpath(path("engines/splash/install")));
    CHECK(QFile::link(QStandardPaths::findExecutable("python3"),path("engines/splash/python/bin/python3")));
    QFile package(path("engines/splash/install/__init__.py"));
    CHECK(package.open(QIODevice::WriteOnly));
    package.close();
    QFile launcher(path("engines/splash/install/launcher.py"));
    CHECK(launcher.open(QIODevice::WriteOnly));
    launcher.write(R"PY(import sys, os, json, http.server
def parse_args(args):
    assert args[args.index("--max-context")+1]=="8K"
    assert args[args.index("--model")+1]=="fixture"
    assert "--offline" in args and "--language-only" in args
if __name__ == "__main__":
    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            assert self.path == "/status"
            body=json.dumps(dict(ready=True,instance=dict(pid=os.getpid()),
                metrics=dict(prefill_input_tokens=5,decode_output_tokens=9))).encode()
            self.send_response(200)
            self.send_header("Content-Type","application/json")
            self.send_header("Content-Length",str(len(body)))
            self.end_headers()
            self.wfile.write(body)
    http.server.HTTPServer(("127.0.0.1",int(sys.argv[sys.argv.index("--port")+1])),Handler).serve_forever()
)PY");
    launcher.close();
    auto options=profile(item);
    // The previous worker just closed its listener. Do not depend on the
    // OS permitting another engine to reclaim a port in TIME_WAIT.
    CHECK(preferred.listen(QHostAddress::LocalHost,0));
    options["port"]=int(preferred.serverPort());
    preferred.close();
    CHECK(write("config/profiles/sample.json",options));
    session.serve("sample","splash",8192);
    if (!wait([&]{return session.instances().value(0).toMap().value("outputTokens").toInt()==9;})) {
        qWarning()<<"Synthetic Splash status"<<session.instances();
        for (const auto &name:QDir(path("run/logs")).entryList({"*.log"},QDir::Files)) {
            QFile log(path("run/logs/"+name));
            if (log.open(QIODevice::ReadOnly)) qWarning()<<log.readAll().right(1500);
        }
        CHECK(false);
    }
    CHECK(profile(item)==options);
    const auto splash=session.instances().first().toMap();
    CHECK(splash["engine"]=="splash" && splash["context"].toInt()==8192);
    CHECK(session.select(splash["generation"].toString()));
    session.stopInstance(splash["generation"].toString());
    CHECK(wait([&]{return session.instances().isEmpty() && session.selection().isEmpty();}));
#endif
    // No external traffic: the loopback fixture accepts CONNECT but never
    // forwards it. Complete the synthetic part ourselves while paused.
    QTcpServer sink;
    sink.setProxy(QNetworkProxy::NoProxy);
    CHECK(sink.listen(QHostAddress::LocalHost,0));
    const auto route = "http://127.0.0.1:"+QString::number(sink.serverPort());
    const QString repo="fixture/example-GGUF", rev(40,'1'), filename="example.Q4_K_M.gguf";
    const auto url = Registry::modelEndpoint+repo+"/resolve/"+rev+"/"+filename;
    const auto sha = digest("test");
    Map blob{{"rfilename",filename},{"size",4},{"lfs",Map{{"sha256",sha}}}};
    auto selected = parse({{"id",repo},{"sha",rev},{"siblings",List{blob}}}).value(0).toMap();
    auto id = idOf(selected);
    CHECK(!id.isEmpty());
    auto command = [&](const QString &action) {
        return Ipc::call({{"op","download"},{"action",action},{"id",id}});
    };
    QLockFile window(path("run/desktop.lock"));
    CHECK(window.tryLock());
    {
        Library catalog(nullptr,true);
        DesktopDownloads client(catalog);
        DownloadTest::select(catalog,selected,route);
        CHECK(catalog.submitting());
        CHECK(wait([&]{return sink.hasPendingConnections() && catalog.transfer.contains(id);}));
        CHECK(command("status").value("phase")=="下载中");
        catalog.transfer.tasks().first().value<Transfer *>()->pause();
        CHECK(wait([&]{return !catalog.submitting() && command("status").value("phase")=="已暂停";}));
        CHECK(command("resume").value("phase")=="下载中");
    }
    CHECK(command("status").value("phase")=="下载中");
    {
        Library reopened(nullptr,true);
        DesktopDownloads client(reopened);
        CHECK(wait([&]{return reopened.transfer.contains(id);}));
        CHECK(command("pause").value("phase")=="已暂停");
        auto *task = reopened.transfer.tasks().first().value<Transfer *>();
        CHECK(wait([&]{return task->status().value("phase")=="已暂停";}));
        QFile partFile(path("cache/downloads/"+digest(url)+".part"));
        CHECK(partFile.open(QIODevice::WriteOnly) && partFile.write("test")==4);
        partFile.close();
        task->resume();
        CHECK(wait([&]{return !reopened.transfer.busy() && !reopened.find(id).isEmpty();}));
        CHECK(command("status").value("phase")=="completed");
        CHECK(reopened.find("sample")==item);
        CHECK(Data::sha(path("models/"+repo+"/"+filename))==sha);
        CHECK(QFile::remove(path("models/"+repo+"/"+filename)));
        CHECK(write("config/models.json",{{"models",List{item}}}));
        CHECK(wait([&]{return reopened.find(id).isEmpty();}));
    }
    // Inverse direction: a CLI-style pull appears in the desktop queue.
    CHECK(!Ipc::call({{"op","download"},{"action","pull"},{"model",selected},{"proxy",route}}).contains("error"));
    {
        Library viewer(nullptr,true);
        DesktopDownloads client(viewer);
        CHECK(wait([&]{return viewer.transfer.contains(id);}));
        viewer.transfer.tasks().first().value<Transfer *>()->cancel();
        CHECK(wait([&]{return !viewer.submitting() && !viewer.transfer.busy();}));
        CHECK(command("list").value("items").toList().isEmpty());
    }
    // A canceled repair must never turn into success just because an
    // installed manifest (or a subsequent successful repair) exists.
    {
        const auto first=repo+"/model-Q4_K_M-00001-of-00002.gguf";
        const auto second=repo+"/model-Q4_K_M-00002-of-00002.gguf";
        auto weight = [&](QString name) -> Map {
            return {{"path",name},{"size",4},{"sha256",sha},{"role","weight"}};
        };
        auto broken=selected;
        broken["files"]=List{weight(first),weight(second)};
        broken["parts"]=2;
        QFile shard(path("models/"+first));
        CHECK(shard.open(QIODevice::WriteOnly) && shard.write("test")==4);
        shard.close();
        CHECK(write("config/models.json",{{"models",List{item,broken}}}));
        auto repair = [&] {
            return Ipc::call({{"op","download"},{"action","repair"},{"id",id},
                              {"model",Map{{"id",id}}},{"paths",QStringList{second}},{"proxy",route}});
        };
        auto observe = [&](QString key) {
            return Ipc::call({{"op","download"},{"action","status"},{"id",id},{"operationId",key}});
        };
        const auto old=repair().value("operationId").toString();
        CHECK(!old.isEmpty() && observe(old).value("phase")=="下载中");
        CHECK(command("pause").value("phase")=="已暂停");
        CHECK(observe(old).value("phase")=="已暂停");
        CHECK(command("cancel").value("phase")=="canceled");
        CHECK(!QFileInfo::exists(path("models/"+second)) && observe(old).value("phase")=="canceled");
        CHECK(command("status").value("phase")=="canceled");
        const auto otherUrl=Registry::modelEndpoint+repo+"/resolve/"+rev+"/"+second.section('/',2);
        QFile staged(path("cache/downloads/"+digest(otherUrl)+".part"));
        CHECK(staged.open(QIODevice::WriteOnly) && staged.write("test")==4);
        staged.close();
        const auto current=repair().value("operationId").toString();
        CHECK(!current.isEmpty() && current!=old);
        CHECK(wait([&]{return observe(current).value("phase")=="completed";}));
        CHECK(observe(old).value("phase")=="canceled");
        CHECK(Data::sha(path("models/"+second))==sha);
    }
    {
        // Make the daemon return several pages, not just accept a large plan.
        const QString repo="fixture/Studio-Images";
        const auto cache="cache/metadata/cli-"+digest(Registry::modelEndpoint+"api/models/"+repo+"?blobs=true")+".json";
        List files;
        for (int i=0;i<512;++i) {
            const auto name=QString("sdxl-%1-Q4_K_M.gguf").arg(i,4,10,QChar('0'));
            files<<Map{{"rfilename",name},{"size",4},{"lfs",Map{{"sha256",sha}}}};
        }
        CHECK(write(cache,{{"id",repo},{"sha",rev},{"siblings",files}}));
        Map query{{"op","image"},{"action","versions"},{"catalog",true},{"repo",repo},{"revision",rev}};
        const auto versions=Ipc::call(query);
        CHECK(versions.value("items").toList().size()==files.size());
        CHECK(Ipc::frame(versions).size()>Ipc::maxFrame);
        CHECK(write(cache,{{"id",repo},{"sha",QString(40,'f')},{"siblings",files}}));
        CHECK(Ipc::call(query).value("code").toInt()==3);
    }
    for (int count:{128,384,512}) {
        const QString largeRepo="fixture/Dense-GGUF";
        List siblings;
        for (int i=1;i<=count;++i) {
            const auto file=QString("Dense-Model-Q4_K_M-%1-of-%2.gguf")
                                .arg(i,5,10,QChar('0')).arg(count,5,10,QChar('0'));
            siblings<<Map{{"rfilename",file},{"size",4},{"lfs",Map{{"sha256",sha}}}};
        }
        const auto model=parse({{"id",largeRepo},{"sha",rev},{"siblings",siblings}}).value(0).toMap();
        CHECK(model.value("parts").toInt()==count);
        const auto job=Ipc::call({{"op","download"},{"action","pull"},{"model",model},{"proxy",route}});
        const auto operation=job.value("operationId").toString();
        CHECK(!operation.isEmpty());
        auto ctrl=[&](QString action) {
            return Ipc::call({{"op","download"},{"action",action},{"id",idOf(model)},{"operationId",operation}});
        };
        CHECK(ctrl("pause").value("phase")=="已暂停");
        CHECK(ctrl("status").value("count").toInt()==count);
        CHECK(ctrl("resume").value("phase")=="下载中");
        CHECK(ctrl("cancel").value("phase")=="canceled");
        CHECK(ctrl("status").value("phase")=="canceled");
        CHECK(QDir(path("cache/metadata")).entryList({"plan-*"},QDir::Files).isEmpty());
    }
    CHECK(!Ipc::call({{"op","shutdown"}}).contains("error"));
    CHECK(wait([&]{ return !QFile::exists(path("run/llmsd.lock")); }));
    History::closeForMove();
    return 0;
}
