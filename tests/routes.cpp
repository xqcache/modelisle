#include "network/Transfer.h"
#include "daemon/Protocol.h"
#include "network/DownloadRoute.h"
#include <cstdio>

using namespace Data;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "Failed at line %d: %s\n", __LINE__, #x); return 1; } } while (false)

// Neither listener forwards requests. Only four synthetic bytes are ever served.
struct Fixture {
    QTcpServer listener;
    QList<QByteArray> requests;
    bool listen() {
        listener.setProxy(QNetworkProxy::NoProxy);
        QObject::connect(&listener,&QTcpServer::newConnection,&listener,[this] {
            auto *s = listener.nextPendingConnection();
            QObject::connect(s,&QTcpSocket::readyRead,s,[this,s] {
                if (!s->peek(8192).contains("\r\n\r\n")) return;
                requests << s->readAll();
                if (requests.last().toLower().contains("range: bytes=2-"))
                    s->write("HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 2-3/4\r\nContent-Length: 2\r\nConnection: close\r\n\r\nst");
                else
                    s->write("HTTP/1.1 200 OK\r\nContent-Length: 4\r\nConnection: close\r\n\r\ntest");
                s->disconnectFromHost();
            });
        });
        return listener.listen(QHostAddress::LocalHost,0);
    }
};

int main(int argc, char **argv) {
    QCoreApplication app(argc,argv);
    QTemporaryDir root;
    CHECK(root.isValid());
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,root.path());
    qunsetenv("MODELISLE_HOME");
    qunsetenv("LLM_STUDIO_HOME");
    QSettings settingsFile(QSettings::IniFormat,QSettings::UserScope,"Local","LLM Studio");
    const auto saved = root.filePath("external");
    CHECK(QDir().mkpath(saved));
    settingsFile.setValue("workspace/root",saved);
    settingsFile.sync();
    CHECK(initializeHome(true) && home()==saved && !homeOverridden());
    CHECK(homeSource()=="preferences");
    qunsetenv("MODELISLE_HOME");
    qunsetenv("LLM_STUDIO_HOME");
    settingsFile.setValue("workspace/root",root.filePath("missing"));
    settingsFile.sync();
    CHECK(!initializeHome(true));
    CHECK(!qEnvironmentVariableIsSet("LLM_STUDIO_HOME"));
    CHECK(qputenv("LLM_STUDIO_HOME",root.path().toUtf8()));
    CHECK(initializeHome(true));
    CHECK(QDir().mkpath(path("cache/downloads")));
    CHECK(QDir().mkpath(QFileInfo(path("config/settings.json")).absolutePath()));
    for (const int count:{128,384,512}) {
        List files;
        for (int n=1;n<=count;++n)
            files<<Map{{"role","weight"},{"sha256",digest(QString::number(n))},{"size",536870912},
                       {"path",QString("demo/Dense-GGUF/Demo-Model-Q4_K_M-%1-of-%2.gguf").arg(n,5,10,QChar('0')).arg(count,5,10,QChar('0'))}};
        Map request{{"op","download"},{"action","pull"},{"model",Map{{"id","test"},{"files",files},{"revision",QString(40,'a')}}}};
        CHECK((Ipc::frame(request).size()>Ipc::maxFrame)==(count>128));
        Ipc::DownloadPlan plan;
        auto pinned=plan.pin(request);
        CHECK(!pinned.isEmpty() && Ipc::frame(pinned).size()<Ipc::maxFrame);
        auto restored=Ipc::DownloadPlan::resolve(pinned);
        restored.remove("protocol");
        CHECK(restored==request);
        auto changed=pinned;
        changed["revision"]=QString(40,'d');
        CHECK(Ipc::DownloadPlan::resolve(changed).isEmpty());
        changed=pinned;
        changed["plan"]="../bad";
        CHECK(Ipc::DownloadPlan::resolve(changed).isEmpty());
        QFile tamper(plan.file.fileName());
        CHECK(tamper.open(QIODevice::WriteOnly|QIODevice::Append) && tamper.write(" ")==1);
        tamper.close();
        CHECK(Ipc::DownloadPlan::resolve(pinned).isEmpty());

        const auto reply=Ipc::response(request,true).trimmed().split('\n');
        Ipc::ResponseReader reader;
        for (int i=0;i<reply.size();++i) {
            CHECK(reply[i].size()<Ipc::maxFrame);
            CHECK(reader.consume(reply[i]+'\n')==(i+1==reply.size()));
        }
        reader.result.remove("protocol");
        CHECK(reader.result==request);
        if (count>128) {
            CHECK(Ipc::response(request,false).contains("Response too large"));
            Ipc::ResponseReader shuffled;
            CHECK(shuffled.consume(reply.last()+'\n') && shuffled.result.contains("error"));
            Ipc::ResponseReader incomplete;
            CHECK(!incomplete.consume(reply.first()+'\n') && incomplete.result.isEmpty());
            CHECK(incomplete.consume(reply.first()+'\n') && incomplete.result.contains("error"));
        }
    }
    Fixture origin, proxy;
    CHECK(origin.listen() && proxy.listen());
    QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::HttpProxy,"127.0.0.1",proxy.listener.serverPort()));
    Transfer model;
    auto fetch = [&](const QString &name, bool viaProxy, QVariant overrideValue = {}, bool resume = false) {
        const auto url = (viaProxy ? QString("http://fixture.invalid/") :
                         QString("http://127.0.0.1:%1/").arg(origin.listener.serverPort())) + name;
        Map job{{"id",name},{"picture",name=="image"}};
        if (overrideValue.isValid()) job["downloadProxyOverride"]=overrideValue;
        const auto part = path("cache/downloads/"+digest(url)+".part");
        if (resume) {
            QFile partial(part);
            if (!partial.open(QIODevice::WriteOnly) || partial.write("te")!=2) return false;
        }
        QEventLoop loop;
        bool validated = false;
        QObject::connect(&model,&Transfer::validated,&loop,[&] { validated=true; loop.quit(); });
        QObject::connect(&model,&Transfer::message,&loop,[&] { loop.quit(); });
        QTimer::singleShot(4000,&loop,&QEventLoop::quit);
        model.begin(job,{Map{{"url",url},{"size",4},{"sha256",digest("test")}}});
        loop.exec();
        if (!validated) {
            qWarning() << model.status();
            return false;
        }
        model.complete(true);
        return true;
    };
    CHECK(fetch("fresh",true));
    CHECK(write("config/settings.json",{{"modelDownloadProxy",false}}));
    CHECK(fetch("direct",false,{},true));
    CHECK(origin.requests.last().toLower().contains("range: bytes=2-"));
    Fixture custom;
    CHECK(custom.listen());
    const auto endpoint = QString("http://127.0.0.1:%1").arg(custom.listener.serverPort());
    CHECK(fetch("model-custom",true,endpoint));
    model.setProperty("tool",true);
    CHECK(fetch("tool-custom",true,endpoint));
    CHECK(fetch("tool-direct",false,QString("direct")));
    model.setProperty("tool",false);
    CHECK(custom.requests.size()==2);
    CHECK(DownloadRoute::resolve("http://example.invalid:0").isEmpty());
    CHECK(DownloadRoute::resolve("https://example.invalid:443").isEmpty());
    CHECK(DownloadRoute::environment(endpoint).value("HTTPS_PROXY")==endpoint);
    CHECK(DownloadRoute::environment("direct").value("NO_PROXY")=="*");
    CHECK(fetch("proxy",true,true));
    CHECK(!modelProxy(settings()));
    CHECK(fetch("image",false));
    CHECK(write("config/settings.json",{{"modelDownloadProxy",true}}));
    CHECK(fetch("saved",true));
    CHECK(fetch("override",false,false));
    CHECK(origin.requests.size()==4 && proxy.requests.size()==3);
    CHECK(proxy.requests.first().startsWith("GET http://fixture.invalid/fresh "));
#ifdef Q_OS_WIN
    QNetworkAccessManager tools;
    ToolNetwork::configure(tools);
    CHECK(tools.proxyFactory());
    CHECK(tools.proxyFactory()->queryProxy(QNetworkProxyQuery(QUrl("http://127.0.0.1/"))).first().type()==QNetworkProxy::NoProxy);
#endif
    return 0;
}
