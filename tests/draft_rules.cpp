#include "engine/DraftCompatibility.h"
#include "engine/DraftRuleFeed.h"
#include "engine/Registry.h"
#include <QtTest>
#include <QtNetwork>

namespace DraftRuleFeed { void refreshFrom(const QUrl &,const QString &); }
using namespace Data;

class DraftRulesTest : public QObject {
    Q_OBJECT
    QTemporaryDir workspace;
    const QString dir=Registry::find("llama")->directory()+"/";
#ifdef Q_OS_WIN
    const QString release=dir+"studio-release.json";
    const QString binary=dir+"llama-server.exe";
#else
    const QString release=dir+"release.json";
    const QString binary=dir+"llama-server";
#endif
    void put(const QString &name,const QByteArray &content) {
        QFile f(path(name));
        QVERIFY(f.open(QIODevice::WriteOnly));
        QCOMPARE(f.write(content),content.size());
    }
  private slots:
    void initTestCase() {
        QVERIFY(workspace.isValid());
        qputenv("LLM_STUDIO_HOME",workspace.path().toUtf8());
        qputenv("MODELISLE_HOME",workspace.path().toUtf8());
        QVERIFY(QDir().mkpath(path(dir)));
        QVERIFY(write(release,{{"version","b13368"}}));
    }
    void signedFeed() {
        const auto source=[] {return DraftCompatibility::installed("llama").source;};
        QCOMPARE(source(),"builtin");
        QFile f(QFINDTESTDATA("../resources/draft-capabilities.signed.json"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const auto signedRules=f.readAll();
        QByteArray body=signedRules;
        int requests=0;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost,0));
        const QUrl url("http://127.0.0.1:"+QString::number(server.serverPort())+"/rules");
        connect(&server,&QTcpServer::newConnection,&server,[&] {
            auto *peer=server.nextPendingConnection();
            connect(peer,&QTcpSocket::readyRead,peer,[&,peer] {
                peer->readAll();
                ++requests;
                peer->write("HTTP/1.1 200 OK\r\nContent-Length: "+QByteArray::number(body.size())+
                            "\r\nConnection: close\r\n\r\n"+body);
                peer->disconnectFromHost();
            });
        });
        const auto fetch=[&] { DraftRuleFeed::refreshFrom(url,"direct"); };
        qputenv("HF_HUB_OFFLINE","1");
        fetch();
        QCOMPARE(requests,0);
        qunsetenv("HF_HUB_OFFLINE");
        fetch();
        QCOMPARE(requests,1);
        QCOMPARE(source(),"signed");
        fetch();
        QCOMPARE(requests,1);
        const auto cache=QString("cache/metadata/draft-capabilities.signed.json");
        const auto stamp=QString("cache/metadata/draft-capabilities.check.json");
        const auto index=body.indexOf("signature")+16;
        body[index]=body.at(index)=='A'?'B':'A'; // well-formed base64, wrong signature
        QVERIFY(QFile::remove(path(stamp)));
        fetch();
        QCOMPARE(requests,2);
        QCOMPARE(source(),"signed");
        put(cache,body);
        QCOMPARE(source(),"builtin");
        put(cache,signedRules);
        QCOMPARE(source(),"signed");
        // A new installation supersedes signed rules and a matching tool declaration wins.
        put(binary,QByteArrayLiteral("\0draft-dflash2\0draft-simple\0"));
        QCOMPARE(source(),"probe");
        const Map manifest{{"engine","llama"},{"version","b13368"},{"format","GGUF"},{"supported",false}};
        QVERIFY(write(release,{{"version","b13368"},{"draftCapabilities",manifest}}));
        QCOMPARE(source(),"manifest");
        QCOMPARE(DraftCompatibility::installed("llama").assess({}).value("compatibility").toString(),"incompatible");
        QVERIFY(write(release,{{"version","b99999"},{"draftCapabilities",manifest}}));
        QCOMPARE(source(),"probe");
        put(binary,"unrecognized tool");
        QCOMPARE(source(),"unknown");
        QVERIFY(write(release,{{"version","b13368"}}));
        QCOMPARE(source(),"signed");
    }
#ifdef Q_OS_MACOS
    void newSplash() {
        const auto name=QString("engines/splash/install/components.py");
        QVERIFY(QDir().mkpath(path("engines/splash/install")));
        QVERIFY(write("engines/splash/release.json",{{"version","9.9.9"}}));
        const QByteArray validator=R"py(
if cfg.get("architectures") != ["DFlash2DraftModel"]: raise ValueError()
def _draft_types(config):
    quant = models.read_json(config).get("quantization_config")
    if quant is None: return {}
    if not (isinstance(quant, dict) and quant.get("quant_method") == "new_format"
        and quant.get("bits") == 5 and quant.get("group_size") == 128
        and quant.get("format") in (None, "packed")):
        raise models.ModelError("unsupported")
types = _draft_types(config)
dtype = types.get(name, "BF16")
)py";
        put(name,validator);
        auto tool=DraftCompatibility::installed("splash");
        QCOMPARE(tool.source,"probe");
        Map quant{{"quant_method","new_format"},{"bits",5},{"group_size",128}};
        auto verdict=[&] {
            const Map config{{"architectures",QStringList{"DFlash2DraftModel"}},{"quantization_config",quant}};
            return tool.assess({{"config",config}}).value("compatibility").toString();
        };
        QCOMPARE(verdict(),"supported");
        quant["group_size"]=256;
        QCOMPARE(verdict(),"incompatible");
        put(name,"# unsupported validator layout");
        QCOMPARE(DraftCompatibility::installed("splash").source,"unknown");
    }
#endif
};
QTEST_GUILESS_MAIN(DraftRulesTest)
#include "draft_rules.moc"
