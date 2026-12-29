#include "daemon/ImageQueue.h"
#include "engine/Registry.h"
#include "network/DownloadRoute.h"
#include <QtTest>
using namespace Data;

class ImageStorageTest : public QObject {
    Q_OBJECT
    QTemporaryDir tmp;
    const QString folder="models/images/demo/sdxl/012345abcdef/";
    bool put(const QString &file,const QByteArray &contents="test") {
        QFile dest(file);
        return dest.open(QIODevice::WriteOnly) && dest.write(contents)==contents.size();
    }
    Map entry(const QString &name="sdxl.gguf") const {
        return {{"repo","demo/sdxl"},{"revision",QString("012345abcdef")+QString(28,'a')},
            {"file",name},{"rel",folder+name},{"sha256",digest("test")},{"size",4}};
    }
    Map config(const QString &key) const {
        return {{"id",key},{"name",key},{"model",folder+key+".gguf"},{"kind","checkpoint"},{"engine","sd"}};
    }
  private slots:
    void init() {
        QVERIFY(tmp.isValid());
        const auto root=tmp.filePath(QTest::currentTestFunction());
        qputenv("LLM_STUDIO_HOME",root.toUtf8());
        for (const auto &d:QStringList{"config/profiles","cache/downloads","run",folder})
            QVERIFY(QDir().mkpath(path(d)));
    }
    void simultaneousEdits() {
        for (auto key:{"one","two","three"}) QVERIFY(put(path(folder+key+".gguf")));
        Pictures desktop(nullptr),daemon(nullptr);
        QVERIFY(desktop.saveProfile(config("one")));
        QVERIFY(daemon.saveConfiguration({},List{config("two")},true));
        QCOMPARE(daemon.selectedProfile().value("id").toString(),"one");
        desktop.configure({{"idle",7}});
        QCOMPARE(desktop.profiles.size(),2);
        QVERIFY(daemon.saveConfiguration({},List{config("three")},true));
        QCOMPARE(daemon.settings.value("idle").toInt(),7);
        const auto old=desktop.profileVersion("one");
        auto edit=config("one");
        edit["name"]="Changed";
        QVERIFY(daemon.saveProfile(edit));
        QVERIFY(!desktop.saveProfile(config("one")));
        QVERIFY(!desktop.saveProfile(config("one"),old));
        QCOMPARE(desktop.profile("one").value("name").toString(),"Changed");
        auto remove=edit;
        remove["remove"]=true;
        QVERIFY(daemon.saveProfile(remove));
        QVERIFY(!desktop.saveProfile(edit));
        QVERIFY(desktop.profile("one").isEmpty());
        QCOMPARE(desktop.profiles.size(),2);
        daemon.configure({{"port",8099}});
        desktop.configure({{"idle",9}});
        QCOMPARE(read("config/pictures.json").value("port").toInt(),8099);
        QCOMPARE(read("config/pictures.json").value("idle").toInt(),9);
        QVERIFY(put(path("config/pictures.json"),"{"));
        QVERIFY(!desktop.saveProfile(edit));
        QCOMPARE(QFileInfo(path("config/pictures.json")).size(),1);
    }
    void retryBatch() {
        Pictures p(nullptr);
        auto a=entry(),b=entry("sdxl-beta.gguf");
        const auto first=path("cache/downloads/a.part"),second=path("cache/downloads/b.part");
        a["tmp"]=first;
        b["tmp"]=second;
        QVERIFY(put(first) && put(second));
        const auto finalA=path(a.value("rel").toString()),finalB=path(b.value("rel").toString());
        QVERIFY(put(finalB,"occupied"));
        QVERIFY(!p.publishDownload({a,b},{},{},true).isEmpty());
        QVERIFY(!QFile::exists(finalA) && QFile::exists(first) && QFile::exists(second));
        QVERIFY(QFile::remove(finalB));
        QVERIFY(put(path("config/pictures.json"),"corrupt"));
        QVERIFY(!p.publishDownload({a,b},{},{},true).isEmpty());
        QVERIFY(!QFile::exists(finalA) && !QFile::exists(finalB));
        QVERIFY(QFile::exists(first) && QFile::exists(second));
        QVERIFY(p.profiles.isEmpty());
        QVERIFY(QFile::remove(path("config/pictures.json")));
        QVERIFY(p.publishDownload({a,b},{},{},true).isEmpty());
        QVERIFY(QFile::exists(finalA) && QFile::exists(finalB));
        QCOMPARE(read("config/pictures.json").value("profiles").toList().size(),2);
    }
    void imageRoles() {
        ImageQueue queue;
        queue.create();
        const QString repo="demo/sdxl",rev(40,'b');
        const QString cache="cache/metadata/cli-"+digest(Registry::modelEndpoint+"api/models/"+repo+"?blobs=true")+".json";
        QVERIFY(QDir().mkpath(path("cache/metadata")));
        List files;
        for (const auto &name:QStringList{"sdxl.gguf","text_encoders/example.safetensors","vae/ae.safetensors",
                                          "lora/a.safetensors","mmproj-test.gguf"})
            files<<Map{{"rfilename",name},{"size",4},{"lfs",Map{{"sha256",digest(name)}}}};
        QVERIFY(write(cache,{{"id",repo},{"sha",rev},{"siblings",files}}));
        auto versions=queue.catalog({{"action","versions"},{"repo",repo},{"revision",rev}});
        const auto models=versions.value("items").toList(), components=versions.value("components").toList();
        QCOMPARE(models.size(),1);
        QCOMPARE(models.first().toMap().value("quant").toString(),"sdxl.gguf");
        QCOMPARE(components.size(),3);
        for (const auto &v:components) {
            const auto item=v.toMap();
            const auto plan=queue.catalog({{"action","plan"},{"id",idOf(item)},{"proxy","http://127.0.0.1:9999"}});
            const auto review=queue.catalog({{"action","review"},{"id",idOf(plan)}});
            QCOMPARE(review.value("files").toList().first().toMap().value("role"),item.value("role"));
            QVERIFY(item.value("role")!="model");
        }
        QCOMPARE(queue.catalog({{"action","plan"},{"proxy","http://user:pw@localhost:12"}}).value("code").toInt(),2);
    }
    void restorePinnedTransfer() {
        const auto key=QUuid::createUuid().toString(QUuid::Id128);
        auto f=entry();
        const auto rel=f.take("rel").toString();
        Map record{{"id",key},{"files",List{f}},{"parts",List{}},{"primary",QString()},
                   {"route","direct"},{"complete",true}};
        auto save=[&]{return write("config/image-downloads.json",{{"pending",List{record}}});};
        QVERIFY(save());
        ImageQueue queue;
        queue.create();
        auto &p=*queue.pictures;
        QCOMPARE(p.transfers.size(),1);
        auto *t=p.transfers.first();
        const auto item=t->property("parts").toList().first().toMap();
        QCOMPARE(item.value("rel").toString(),rel);
        QCOMPARE(item.value("revision"),f.value("revision"));
        QCOMPARE(t->property("recovery").toMap().value("route").toString(),"direct");
        QVERIFY(t->resumable() && !queue.busy());
        const auto stage=path("cache/downloads/"+digest("image:"+item.value("url").toString())+".part");
        auto resume=[&]{return queue.catalog({{"id",key},{"action","transfer"},{"verb","resume"}});};
        QVERIFY(put(stage,"oversized"));
        QCOMPARE(resume().value("code").toInt(),3);
        QVERIFY(!queue.busy());
        QVERIFY(put(stage));
        record["route"]="system";
        QVERIFY(save());
        QCOMPARE(resume().value("code").toInt(),3);
        QVERIFY(!queue.busy());
        record["route"]="direct";
        QVERIFY(save());
        // The only required file is fully staged. No HTTP request is necessary.
        QVERIFY(!resume().contains("error"));
        QTRY_VERIFY(!queue.busy());
        QVERIFY(p.transfers.isEmpty());
        QCOMPARE(sha(path(rel)),digest("test"));
        QVERIFY(read("config/image-downloads.json").value("pending").toList().isEmpty());
    }

    void pausedAndFailedTransfers() {
        QTcpServer server;
        server.setProxy(QNetworkProxy::NoProxy);
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QString key;
        {
            ImageQueue queue;
            queue.create();
            auto item=entry();
            item["url"]=QString("http://127.0.0.1:%1/test").arg(server.serverPort());
            QVERIFY(queue.acquireWriter());
            queue.pictures->queueImages({item},"direct",{},{},true);
            QTRY_VERIFY(server.hasPendingConnections());
            auto *socket=server.nextPendingConnection();
            QTRY_VERIFY(socket->bytesAvailable());
            auto *task=queue.pictures->transfers.first();
            key=task->modelId();
            auto act=[&](QString verb){return queue.catalog({{"id",key},{"action","transfer"},{"verb",verb}});};
            QVERIFY(queue.busy());
            QVERIFY(!act("pause").contains("error"));
            QVERIFY(!queue.busy());
            QLockFile modelWriter(path("run/studio.lock"));
            QVERIFY(modelWriter.tryLock());
            QVERIFY(act("resume").contains("error"));
            QVERIFY(task->resumable());
            modelWriter.unlock();
            QVERIFY(!act("resume").contains("error"));
            QVERIFY(queue.busy());
            QTRY_VERIFY(server.hasPendingConnections());
            auto *retry=server.nextPendingConnection();
            QTRY_VERIFY(retry->bytesAvailable());
            retry->write("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
            retry->disconnectFromHost();
            QTRY_VERIFY(!queue.busy());
            QCOMPARE(task->status().value("phase").toString(),"失败");
            QVERIFY(modelWriter.tryLock());
            modelWriter.unlock();
            const auto pending=read("config/image-downloads.json").value("pending").toList();
            QCOMPARE(pending.size(),1);
            QVERIFY(!QJsonDocument::fromVariant(pending).toJson().contains("http:"));
        }
        ImageQueue restored;
        auto result=restored.command({{"action","watch"},{"transfers",true}});
        const auto rows=result.value("transfers").toList();
        QCOMPARE(rows.size(),1);
        QCOMPARE(idOf(rows.first().toMap()),key);
        QCOMPARE(rows.first().toMap().value("phase").toString(),"已暂停");
        QVERIFY(!restored.busy());
        QVERIFY(!restored.catalog({{"id",key},{"action","transfer"},{"verb","cancel"}}).contains("error"));
        QVERIFY(read("config/image-downloads.json").value("pending").toList().isEmpty());
    }
};
QTEST_GUILESS_MAIN(ImageStorageTest)
#include "image_storage.moc"
