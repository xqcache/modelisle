#include "engine/ChatSession.h"
#include "engine/ChatReasoning.h"
#include <QtTest>
#include <QImage>

class Session : public ChatSession {
  public:
    void enableOcr() {
        chatParameters["ocr"] = true;
        images = true;
    }
    explicit Session(quint16 port) {
        network.setProxy(QNetworkProxy::NoProxy);
        chatRequest.setUrl(QUrl(QString("http://127.0.0.1:%1/v1/chat/completions").arg(port)));
        chatParameters = {{"temperature","auto"},{"replyLimit",512}};
        chatModel = "fixture";
        setArchive("llama","fixture");
        ready = true;
    }
};

class ChatTests : public QObject {
    Q_OBJECT
  private slots:
    void effortCapabilities() {
        auto parse=[](const char *json) { return QJsonDocument::fromJson(json).object(); };
        const auto props=parse(R"({"chat_template_caps":{"reasoning_effort_levels":["low","medium","high","high","bogus"],"reasoning_effort_rejected":["medium"]}})");
        QCOMPARE(ChatReasoning::options("llama","fixture",props),QStringList({"auto","low","high"}));
        QVERIFY(ChatReasoning::options("unknown","fixture",props).isEmpty());
        QVERIFY(ChatReasoning::options("llama","fixture",{}).isEmpty());
        const auto locked=parse(R"({"data":[{"id":"fixture","reasoning":{"thinks":null,"efforts":[]}}]})");
        QVERIFY(ChatReasoning::options("splash","fixture",locked).isEmpty());
        const auto binary=parse(R"({"data":[{"id":"fixture","reasoning":{"thinks":false,"efforts":[]}}]})");
        QCOMPARE(ChatReasoning::options("splash","fixture",binary),QStringList({"auto","none","on"}));
        QVERIFY(ChatReasoning::options("splash","other",binary).isEmpty());
        QJsonObject body;
        ChatReasoning::apply(body,"llama","on");
        QVERIFY(body["chat_template_kwargs"].toObject()["enable_thinking"].toBool());
        ChatReasoning::apply(body,"llama","none");
        QCOMPARE(body["chat_template_kwargs"].toObject()["enable_thinking"],QJsonValue(false));
    }
    void effortRequest() {
        QTemporaryDir home;
        QVERIFY(home.isValid());
        qputenv("LLM_STUDIO_HOME",home.path().toUtf8());
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost,0));
        class Probe : public Session {
          public:
            using Session::Session;
            QJsonObject body;
            void postChat(QNetworkRequest,QByteArray data) override {
                body = QJsonDocument::fromJson(data).object();
                queuedChat=[]{};
            }
            void select(QString engine,QString generation) {
                setArchive(engine,"fixture");
                syncEffort(generation);
            }
        } chat(server.serverPort());
        auto reply=[&](QTcpSocket *peer,QByteArray data) {
            peer->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: "+
                        QByteArray::number(data.size())+"\r\n\r\n"+data);
            peer->disconnectFromHost();
        };
        chat.select("splash","one");
        QTRY_VERIFY(server.hasPendingConnections());
        auto *peer=server.nextPendingConnection();
        QTRY_VERIFY(peer->peek(4096).startsWith("GET /v1/models "));
        reply(peer,R"({"data":[{"id":"other","reasoning":{"thinks":true,"efforts":["medium"]}},{"id":"fixture","reasoning":{"thinks":true,"efforts":["low","high","xhigh"]}}]})");
        QTRY_COMPARE(chat.effortOptions(),QStringList({"auto","none","low","high","xhigh"}));
        chat.setEffort("medium");
        QCOMPARE(chat.effort(),"auto");
        QVERIFY(chat.send("hello",{}));
        QVERIFY(!chat.body.contains("reasoning_effort"));
        QVERIFY(!chat.body.contains("chat_template_kwargs"));
        chat.cancel();
        chat.setEffort("high");
        chat.select("splash","one");
        QVERIFY(chat.send("hello",{}));
        QCOMPARE(chat.body["reasoning_effort"].toString(),"high");
        chat.setEffort("low");
        QCOMPARE(chat.effort(),"high");
        chat.cancel();
        chat.setEffort("none");
        QVERIFY(chat.send("hello",{}));
        QCOMPARE(chat.body["reasoning_effort"].toString(),"none");
        chat.cancel();
        chat.select("llama","two");
        QVERIFY(chat.effortOptions().isEmpty());
        QCOMPARE(chat.effort(),"auto");
        QTRY_VERIFY(server.hasPendingConnections());
        peer=server.nextPendingConnection();
        QTRY_VERIFY(peer->peek(4096).startsWith("GET /props "));
        reply(peer,R"({"chat_template_caps":{"reasoning_effort_levels":["low","medium","high"]}})");
        QTRY_COMPARE(chat.effortOptions().size(),4);
        chat.setEffort("medium");
        QVERIFY(chat.send("hello",{}));
        QCOMPARE(chat.body["reasoning_effort"].toString(),"medium");
        chat.cancel();
        chat.select("llama","three");
        QCOMPARE(chat.effort(),"auto");
        QTRY_VERIFY(server.hasPendingConnections());
        peer=server.nextPendingConnection();
        QTRY_VERIFY(peer->bytesAvailable()>0);
        chat.enableOcr();
        chat.select("llama","three");
        reply(peer,R"({"chat_template_caps":{"reasoning_effort_levels":["low"]}})");
        QTest::qWait(30);
        QVERIFY(chat.effortOptions().isEmpty());
        QVERIFY(chat.send("ocr",{}));
        QVERIFY(!chat.body.contains("reasoning_effort"));
        QCOMPARE(chat.body["chat_template_kwargs"].toObject()["enable_thinking"],QJsonValue(false));
        chat.cancel();
    }
    void pasteRequest() {
        QTemporaryDir home;
        QVERIFY(home.isValid());
        qputenv("LLM_STUDIO_HOME",home.path().toUtf8());
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost,0));
        Session chat(server.serverPort());
        QSignalSpy pasted(&chat,&ChatSession::imagePasted);
        QMimeData data;
        data.setText("sample");
        QVERIFY(!chat.attachMimeImage(data));
        QImage image(8,8,QImage::Format_RGB32);
        image.fill(Qt::red);
        data.setImageData(image);
        QVERIFY(chat.attachMimeImage(data));
        QVERIFY(pasted.isEmpty());
        chat.enableOcr();
        QVERIFY(chat.attachMimeImage(data));
        QCOMPARE(pasted.size(),1);
        auto url = pasted.first().first().toUrl();
        QVERIFY(!server.hasPendingConnections());
        chat.discardPaste();
        QVERIFY(!chat.send("",url));
        QVERIFY(chat.attachMimeImage(data));
        QVERIFY(chat.send("",url));
        QTRY_VERIFY(server.hasPendingConnections());
        auto *peer = server.nextPendingConnection();
        QTRY_VERIFY(peer->peek(65536).contains("data:image/png;base64"));
        const auto body = peer->readAll();
        QVERIFY(body.contains("Markdown"));
        QVERIFY(body.contains("iVBORw0KGgo"));
        chat.cancel();
    }
    void ocrRequest() {
        QTemporaryDir home;
        QVERIFY(home.isValid());
        qputenv("LLM_STUDIO_HOME",home.path().toUtf8());
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost,0));
        Session chat(server.serverPort());
        chat.enableOcr();
        QImage image(8,8,QImage::Format_RGB32);
        image.fill(Qt::white);
        const auto file = home.filePath("page.png");
        QVERIFY(image.save(file));
        QVERIFY(chat.send("", QUrl::fromLocalFile(file)));
        QTRY_VERIFY(server.hasPendingConnections());
        auto *peer = server.nextPendingConnection();
        QTRY_VERIFY(peer->peek(65536).contains("data:image/png;base64"));
        const auto body = peer->readAll();
        QVERIFY(body.contains("Markdown"));
        QVERIFY(body.contains("\"enable_thinking\":false"));
        chat.cancel();
    }
    void unfinished_data() {
        QTest::addColumn<QByteArray>("ending");
        QTest::addColumn<QString>("expected");
        QTest::newRow("limit-and-trailer")
            << QByteArray("data: {\"choices\":[{\"finish_reason\":\"length\"}]}\n\n"
                          "data: {\"usage\":{\"prompt_tokens\":9}}\n\ndata: [DONE]\n\n")
            << QString("已达到输出上限");
        QTest::newRow("in-band-error")
            << QByteArray("data: {\"error\":{\"message\":\"worker failed\"}}\n\ndata: [DONE]\n\n")
            << QString("生成失败 · worker failed");
        QTest::newRow("eof") << QByteArray() << QString("生成中断");
        QTest::newRow("broken-json") << QByteArray("data: {\"choices\":\n\ndata: [DONE]\n\n") << QString("生成失败");
    }
    void unfinished() {
        QFETCH(QByteArray,ending);
        QFETCH(QString,expected);
        QTemporaryDir home;
        QVERIFY(home.isValid());
        qputenv("LLM_STUDIO_HOME",home.path().toUtf8());
        QTcpServer server;
        server.setProxy(QNetworkProxy::NoProxy);
        QVERIFY(server.listen(QHostAddress::LocalHost,0));
        Session chat(server.serverPort());
        QVERIFY(chat.send("test",{}));
        QTRY_VERIFY(server.hasPendingConnections());
        auto *peer=server.nextPendingConnection();
        QTRY_VERIFY(peer->peek(65536).contains("test"));
        peer->readAll();
        const auto body=QByteArray("data: {\"choices\":[{\"delta\":{\"content\":\"partial\"}}]}\n\n")+ending;
        peer->write("HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nConnection: close\r\nContent-Length: "
                    +QByteArray::number(body.size())+"\r\n\r\n"+body);
        peer->disconnectFromHost();
        QTRY_VERIFY(!chat.generating());
        QCOMPARE(chat.property("answer").toString(),QString("partial"));
        QVERIFY2(chat.property("result").toString().startsWith(expected),qPrintable(chat.property("result").toString()));
        QVERIFY(chat.property("archives").toList().isEmpty());
        QVERIFY(chat.send("next",{}));
        QVERIFY(chat.property("pastTurns").toList().isEmpty());
        chat.cancel();
    }
    void stream() {
        QTemporaryDir home;
        QVERIFY(home.isValid());
        qputenv("LLM_STUDIO_HOME",home.path().toUtf8());
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost,0));
        Session chat(server.serverPort());
        QVERIFY(!chat.send("",{}));
        QVERIFY(!chat.send("describe",QUrl::fromLocalFile("unknown.png")));
        QVERIFY(chat.send("hello",{}));
        QTRY_VERIFY(server.hasPendingConnections());
        auto *peer=server.nextPendingConnection();
        QTRY_VERIFY(peer->peek(65536).contains("hello"));
        auto request=peer->readAll();
        QVERIFY(request.startsWith("POST /v1/chat/completions "));
        QVERIFY(!request.contains("temperature"));
        QVERIFY(request.contains("\"max_tokens\":512"));
        peer->write("HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nConnection: close\r\n\r\n"
                    "data: {\"choices\":[{\"delta\":{\"reasoning\":\"thinking\"}}]}\n\n"
                    "data: {\"choices\":[{\"delta\":{\"cont");
        QTRY_COMPARE(chat.property("reasoning").toString(),QString("thinking"));
        peer->write("ent\":\"ok\"}}]}\n\ndata: [DONE]\n\n");
        peer->disconnectFromHost();
        QTRY_VERIFY(!chat.generating());
        QCOMPARE(chat.property("answer").toString(),QString("ok"));
        QVERIFY(chat.send("more",{}));
        const auto turns=chat.property("pastTurns").toList();
        QCOMPARE(turns.size(),1);
        QCOMPARE(turns.first().toMap().value("question").toString(),"hello");
        QCOMPARE(turns.first().toMap().value("reasoning").toString(),"thinking");
        QCOMPARE(turns.first().toMap().value("answer").toString(),"ok");
        QTRY_VERIFY(server.hasPendingConnections());
        peer=server.nextPendingConnection();
        QTRY_VERIFY(peer->peek(65536).contains("more"));
        QVERIFY(peer->readAll().contains("\"role\":\"assistant\""));
        chat.cancel();
        QVERIFY(!chat.generating());
        Session restored(server.serverPort());
        restored.openChat(0);
        QVERIFY(restored.property("transcript").toString().contains("hello"));
        const auto restoredTurns=restored.property("pastTurns").toList();
        QCOMPARE(restoredTurns.size(),1);
        QVERIFY(!restoredTurns.first().toMap().contains("reasoning"));
        QVERIFY(!restored.property("transcript").toString().contains("thinking"));
        QVERIFY(!restored.property("transcript").toString().contains("more"));
        chat.clear();
        Session empty(server.serverPort());
        QVERIFY(empty.property("archives").toList().isEmpty());
        QVERIFY(chat.property("answer").toString().isEmpty());
        QVERIFY(chat.property("transcript").toString().isEmpty());
    }
};
QTEST_GUILESS_MAIN(ChatTests)
#include "chat_tests.moc"
