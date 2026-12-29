#include "backend.h"
#include "mpris.h"
#include "mpvview.h"
#include "theme.h"
#include "translator.h"
#include <QFile>
#include <QElapsedTimer>
#include <QFontMetricsF>
#include <QAbstractItemModelTester>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QImage>
#include <QLocalServer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QtTest>
#include <QScopeGuard>
#include <csignal>
#include <functional>
// Stands in for the desktop's file picker.
class FakePortal : public QObject {
  Q_OBJECT
  Q_CLASSINFO("D-Bus Interface", "org.freedesktop.portal.FileChooser")
public:
  QDBusConnection bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, "portal");
  QStringList asked;
  QString request;
  QVariantMap options;
  void answer(const QStringList &files, uint response = 0) {
    QStringList uris;
    for (const auto &file : files)
      uris << QUrl::fromLocalFile(file).toString(QUrl::FullyEncoded);
    auto signal = QDBusMessage::createSignal(request, "org.freedesktop.portal.Request", "Response");
    signal << response << QVariantMap{{"uris", uris}};
    bus.send(signal);
  }
public slots:
  QDBusObjectPath OpenFile(const QString &, const QString &, const QVariantMap &o, const QDBusMessage &m) { return take("open", o, m); }
  QDBusObjectPath SaveFile(const QString &, const QString &, const QVariantMap &o, const QDBusMessage &m) { return take("save", o, m); }

private:
  QDBusObjectPath take(const QString &what, const QVariantMap &o, const QDBusMessage &message) {
    asked << what;
    options = o;
    request = "/org/freedesktop/portal/desktop/request/" + message.service().mid(1).replace('.', '_') + "/" +
              o["handle_token"].toString();
    return QDBusObjectPath(request);
  }
};
// A Chromecast that is simulated, a cache of its own, and an ffmpeg held to a
// known speed: long enough to look at a video that plays while it is converted.
struct StreamFixture {
  static constexpr int kLength = 48;
  const QTemporaryDir &dir;
  QTemporaryDir work;
  QHash<QByteArray, QByteArray> before;
  explicit StreamFixture(const QTemporaryDir &d) : dir(d) {
    QFile ffmpeg(work.filePath("ffmpeg"));
    if (ffmpeg.open(QIODevice::WriteOnly))
      ffmpeg.write("#!/bin/sh\nexec " +
                   QStandardPaths::findExecutable("ffmpeg").toUtf8() +
                   " -readrate 8 \"$@\"\n");
    ffmpeg.setPermissions(ffmpeg.permissions() | QFile::ExeOwner);
    set("PATH", work.path().toUtf8() + ":" + qgetenv("PATH"));
    set("BEAM_CAST_PYTHON", QFINDTESTDATA("fake_cast.py").toUtf8());
    set("BEAM_CAST_CACHE", work.filePath("cache").toUtf8());
    set("BEAM_CAST_ENCODER", "software");
  }
  ~StreamFixture() {
    for (auto i = before.cbegin(); i != before.cend(); ++i) {
      if (i.value().isNull()) qunsetenv(i.key());
      else qputenv(i.key(), i.value());
    }
  }
  void set(const QByteArray &name, const QByteArray &value) {
    before.insert(name, qgetenv(name));
    qputenv(name, value);
  }
  // 4:4:4, which a Chromecast cannot decode.
  bool make(const QString &name) const {
    QProcess ff;
    ff.start("/usr/bin/env", {"PATH=" + QString::fromUtf8(before["PATH"]), "ffmpeg", "-v", "error",
                              "-f", "lavfi", "-i", "testsrc2=size=320x180:rate=24", "-f", "lavfi",
                              "-i", "sine", "-t", QString::number(kLength), "-c:v", "libx264",
                              "-preset", "ultrafast", "-pix_fmt", "yuv444p", "-c:a", "aac", "-y",
                              dir.filePath(name)});
    return ff.waitForFinished(20000) && ff.exitCode() == 0;
  }
  static QByteArray read(const QString &path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
  }
  static QString sent(const QSignalSpy &remote) {
    for (const auto &s : remote)
      if (const auto o = s[0].value<QJsonObject>(); o.contains("path"))
        return o["path"].toString();
    return {};
  }
  QStringList leftovers() const {
    return QDir(work.filePath("cache")).entryList({"*.part", "*.stream"}, QDir::Files | QDir::Dirs);
  }
};
class BeamTests : public QObject {
  Q_OBJECT
  QTemporaryDir dir;
  QString video, multi, castVideo;
  QQuickItem *findItem(QQuickItem *parent, const QString &name) {
    if (parent->objectName() == name)
      return parent;
    for (auto *item : parent->childItems())
      if (auto *found = findItem(item, name))
        return found;
    return nullptr;
  }
  // The controller's window on a backend, ready for clicks and keys.
  struct Ui {
    Theme theme;
    Translator translator;
    QQmlApplicationEngine engine;
    QQuickWindow *window = nullptr;
    Ui(Backend &b, const QString &dir) : theme(dir), translator(dir + "/nonexistent") {
      qmlRegisterType<MpvView>("Beam", 1, 0, "MpvView");
      engine.rootContext()->setContextProperty("backend", &b);
      engine.rootContext()->setContextProperty("theme", &theme);
      engine.rootContext()->setContextProperty("translator", &translator);
      engine.load(QUrl("qrc:/Main.qml"));
      window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
      if (!window)
        return;
      QTest::qWait(150);
      window->requestActivate();
      QTest::qWait(50);
    }
  };
  static QPoint centre(QQuickItem *item) {
    return item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint();
  }
  static QByteArray contents(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
  }
  static bool write(const QString &path, const QByteArray &data) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
  }
  QJsonValue property(Backend &b, const QString &name) {
    b.m_socket.flush();
    QCoreApplication::processEvents();
    QLocalSocket client;
    client.connectToServer(b.m_runtime.path() + "/mpv.sock");
    if (!client.waitForConnected(1000))
      return {};
    client.write(QJsonDocument(
                     QJsonObject{{"command", QJsonArray{"get_property", name}},
                                 {"request_id", 1}})
                     .toJson(QJsonDocument::Compact) +
                 '\n');
    client.flush();
    QByteArray response;
    QElapsedTimer deadline;
    deadline.start();
    while (deadline.elapsed() < 1000) {
      response += client.readAll();
      while (response.contains('\n')) {
        const int end = response.indexOf('\n');
        const auto message = QJsonDocument::fromJson(response.left(end)).object();
        response.remove(0, end + 1);
        // mpv events can arrive before the reply on a newly connected socket.
        if (message["request_id"].toInt() == 1)
          return message["data"];
      }
      client.waitForReadyRead(qMax(1, 1000 - int(deadline.elapsed())));
    }
    return {};
  }
private slots:
  void chromecastHelperFailures_data() {
    QTest::addColumn<QString>("receiver");
    QTest::addColumn<bool>("missingPython");
    QTest::addColumn<QString>("message");
    QTest::newRow("receiver-error") << QString("error") << false
                                    << QString("Synthetic connection failure");
    QTest::newRow("helper-exit") << QString("crash") << false
                                << QString("Chromecast support stopped.");
    QTest::newRow("missing-interpreter") << QString("test-receiver") << true
                                        << QString("Cannot start Chromecast support.");
  }
  void chromecastHelperFailures() {
    QFETCH(QString, receiver);
    QFETCH(bool, missingPython);
    QFETCH(QString, message);
    const QByteArray original = qgetenv("BEAM_CAST_PYTHON");
    const auto restore = qScopeGuard([original] {
      if (original.isNull()) qunsetenv("BEAM_CAST_PYTHON");
      else qputenv("BEAM_CAST_PYTHON", original);
    });
    const QString fixture = QFINDTESTDATA("fake_cast.py");
    QVERIFY(!fixture.isEmpty());
    qputenv("BEAM_CAST_PYTHON", missingPython
                ? dir.filePath("nonexistent-python").toUtf8() : fixture.toUtf8());
    CastOutput output;
    QSignalSpy errors(&output, &OutputDriver::failed);
    output.open(receiver);
    QTRY_COMPARE_WITH_TIMEOUT(errors.size(), 1, 3000);
    QTRY_VERIFY(!output.active() && !output.ready() && !output.discovering());
    QVERIFY(errors.first().first().toString().contains(message));
    // A reported helper error must not be followed by a duplicate exit error.
    output.close();
    QCOMPARE(errors.size(), 1);
    qputenv("BEAM_CAST_PYTHON", fixture.toUtf8());
    output.open("test-receiver");
    QTRY_VERIFY_WITH_TIMEOUT(output.ready(), 3000);
    QVERIFY(output.active());
    output.close();
    QCOMPARE(errors.size(), 1);
  }
  void chromecastHelperProtocolAndReconnect() {
    const QByteArray original = qgetenv("BEAM_CAST_PYTHON");
    const auto restore = qScopeGuard([original] {
      if (original.isNull()) qunsetenv("BEAM_CAST_PYTHON");
      else qputenv("BEAM_CAST_PYTHON", original);
    });
    const QString fixture = QFINDTESTDATA("fake_cast.py");
    QVERIFY(!fixture.isEmpty());
    qputenv("BEAM_CAST_PYTHON", fixture.toUtf8());
    CastOutput output;
    QSignalSpy devices(&output, &OutputDriver::devicesFound);
    QSignalSpy statuses(&output, &OutputDriver::status);
    QSignalSpy errors(&output, &OutputDriver::failed);
    output.open("");
    QVERIFY(!output.active());
    output.discover();
    QVERIFY(output.discovering());
    output.discover();
    output.open("test-receiver");
    QVERIFY(!output.active());
    QTRY_COMPARE_WITH_TIMEOUT(devices.size(), 1, 3000);
    QVERIFY(!output.discovering());
    QCOMPARE(devices.first().first().toList().first().toMap()["id"].toString(),
             QString("test-receiver"));
    output.open("test-receiver");
    QTRY_VERIFY_WITH_TIMEOUT(output.ready(), 3000);
    output.discover();
    QVERIFY(!output.discovering());
    output.send({{"op", "fragmented_status"}});
    QTRY_COMPARE_WITH_TIMEOUT(statuses.size(), 2, 3000);
    QCOMPARE(statuses[0][0].value<QJsonObject>()["id"].toString(), QString("fragment"));
    QCOMPARE(statuses[1][0].value<QJsonObject>()["state"].toString(), QString("PLAYING"));
    output.send({{"op", "drop"}});
    QTRY_VERIFY(!output.active() && !output.ready());
    output.close();
    output.open("test-receiver");
    QTRY_VERIFY_WITH_TIMEOUT(output.ready(), 3000);
    output.close();
    QVERIFY(!output.active() && !output.ready());
    QVERIFY(errors.isEmpty());
  }
  void chromecastPreparation() {
    const QByteArray python = qgetenv("BEAM_CAST_PYTHON"),
                     cache = qgetenv("BEAM_CAST_CACHE"),
                     encoder = qgetenv("BEAM_CAST_ENCODER");
    const auto restore = qScopeGuard([=] {
      for (const auto &[name, value] :
           {std::pair{"BEAM_CAST_PYTHON", python}, {"BEAM_CAST_CACHE", cache},
            {"BEAM_CAST_ENCODER", encoder}}) {
        if (value.isNull()) qunsetenv(name);
        else qputenv(name, value);
      }
    });
    const QString fixture = QFINDTESTDATA("fake_cast.py");
    QVERIFY(!fixture.isEmpty());
    qputenv("BEAM_CAST_PYTHON", fixture.toUtf8());
    const QString cacheDir = dir.filePath("cast-cache");
    qputenv("BEAM_CAST_CACHE", cacheDir.toUtf8());
    // Software encoding keeps the result independent of the test machine's GPU.
    qputenv("BEAM_CAST_ENCODER", "software");
    const auto make = [&](const QString &name, const QStringList &codec) {
      const QString path = dir.filePath(name);
      QProcess ff;
      ff.start("ffmpeg", QStringList{"-v", "error", "-f", "lavfi", "-i",
                                     "testsrc2=size=320x180:rate=24", "-f",
                                     "lavfi", "-i", "sine=frequency=440", "-t",
                                     "2"} + codec + QStringList{"-y", path});
      ff.waitForFinished(15000);
      return ff.exitCode() == 0 ? path : QString();
    };
    const auto probe = [](const QString &path, const QString &entry) {
      QProcess p;
      p.start("ffprobe", {"-v", "error", "-select_streams", "v:0",
                          "-show_entries", "stream=" + entry, "-of",
                          "default=nw=1:nk=1", path});
      p.waitForFinished(5000);
      return QString::fromUtf8(p.readAllStandardOutput()).trimmed();
    };
    // Like a screen recording in 4:4:4: the video must be re-encoded.
    const QString full = make("Full chroma.mp4", {"-c:v", "libx264", "-pix_fmt",
                                                  "yuv444p", "-c:a", "aac"});
    // Compatible streams in the wrong container: copied into MP4.
    const QString wrapped = make("Wrapped.mkv", {"-c:v", "libx264", "-pix_fmt",
                                                 "yuv420p", "-c:a", "aac"});
    QVERIFY(!full.isEmpty() && !wrapped.isEmpty());

    Backend b(dir.filePath("cast-prep.json"), true);
    b.addFiles({QUrl::fromLocalFile(castVideo), QUrl::fromLocalFile(full),
                QUrl::fromLocalFile(wrapped)});
    const auto status = [&](int i) {
      return b.playlist()[i].toMap()["castStatus"].toString();
    };
    QTRY_VERIFY_WITH_TIMEOUT(status(0) != "unknown" && status(1) != "unknown" &&
                                 status(2) != "unknown",
                             10000);
    QCOMPARE(status(0), QString("ok"));
    QCOMPARE(status(1), QString("needed"));
    QCOMPARE(status(2), QString("needed"));
    QVERIFY(!b.m_queue.items[1].castVideoOk && b.m_queue.items[1].castAudioOk);
    QVERIFY(b.m_queue.items[2].castVideoOk && b.m_queue.items[2].castAudioOk &&
            !b.m_queue.items[2].castContainerOk);

    // Cancelling leaves no partial file and returns to "needed".
    b.prepareForCast(1);
    QVERIFY(status(1) == "preparing" || status(1) == "queued");
    b.cancelCastPrep(1);
    QTRY_COMPARE_WITH_TIMEOUT(status(1), QString("needed"), 5000);
    QVERIFY(QDir(cacheDir).entryList({"*.part"}, QDir::Files).isEmpty());

    b.setOutputMode("chromecast");
    b.discoverReceivers();
    QTRY_VERIFY_WITH_TIMEOUT(!b.discovering(), 3000);
    b.setReceiver("test-receiver");
    QSignalSpy remote(&b.m_cast, &OutputDriver::status);
    // Started later than its beginning, an unprepared file needs its copy first.
    b.m_queue.items[1].start = 1;
    b.play(1);
    QVERIFY(!b.error().isEmpty());
    QVERIFY(!b.mediaActive());
    QVERIFY(status(1) == "preparing" || status(1) == "queued");
    b.m_queue.items[1].start = 0;
    b.prepareAllForCast();
    QTRY_VERIFY_WITH_TIMEOUT(status(1) == "ready" && status(2) == "ready", 60000);
    QCOMPARE(status(0), QString("ok"));
    const QString preparedFull = b.m_prep.output(b.m_queue.items[1]);
    const QString preparedWrapped = b.m_prep.output(b.m_queue.items[2]);
    QCOMPARE(probe(preparedFull, "pix_fmt"), QString("yuv420p"));
    QCOMPARE(probe(preparedFull, "codec_name"), QString("h264"));
    QCOMPARE(probe(preparedWrapped, "codec_name"), QString("h264"));
    QVERIFY(QFileInfo(full).exists() && QFileInfo(wrapped).exists());

    const auto sentPath = [&] {
      for (const auto &s : remote) {
        const auto o = s[0].value<QJsonObject>();
        if (o.contains("path"))
          return o["path"].toString();
      }
      return QString();
    };
    b.dismissError();
    b.play(1);
    QTRY_VERIFY_WITH_TIMEOUT(b.ready() && b.mediaActive(), 5000);
    QTRY_COMPARE_WITH_TIMEOUT(sentPath(), preparedFull, 3000);
    b.stop();
    remote.clear();
    b.play(0);
    QTRY_COMPARE_WITH_TIMEOUT(sentPath(), castVideo, 3000);
    QVERIFY(b.error().isEmpty());
  }
  void chromecastPlaysWhileConverting() {
    StreamFixture f(dir);
    QVERIFY(f.make("First.mkv") && f.make("Second.mkv"));
    Backend b(dir.filePath("cast-stream.json"), true);
    b.addFiles({QUrl::fromLocalFile(dir.filePath("First.mkv")),
                QUrl::fromLocalFile(dir.filePath("Second.mkv"))});
    const auto status = [&](int i) {
      return b.playlist()[i].toMap()["castStatus"].toString();
    };
    QTRY_VERIFY_WITH_TIMEOUT(status(0) == "needed" && status(1) == "needed", 10000);
    b.setOutputMode("chromecast");
    b.discoverReceivers();
    QTRY_VERIFY_WITH_TIMEOUT(!b.discovering(), 3000);
    b.setReceiver("test-receiver");
    QSignalSpy remote(&b.m_cast, &OutputDriver::status);

    // A copy already being made gives way, and starts over afterwards.
    b.prepareForCast(1);
    QTRY_COMPARE(status(1), QString("preparing"));
    b.play(0);
    QTRY_VERIFY_WITH_TIMEOUT(b.ready(), 5000);
    QVERIFY(!b.mediaActive());
    QCOMPARE(b.outputState(), QString("Loading video…"));
    QTRY_VERIFY_WITH_TIMEOUT(b.mediaActive(), 8000);
    QVERIFY(b.error().isEmpty());
    QCOMPARE(status(0), QString("streaming"));
    QCOMPARE(status(1), QString("queued"));
    QTRY_VERIFY(!f.sent(remote).isEmpty());
    const QString playlist = f.sent(remote);
    QVERIFY(playlist.endsWith(".stream/index.m3u8"));
    QVERIFY(!f.read(playlist).contains("ENDLIST"));
    // The whole video's length, not what the receiver has seen of it.
    QTRY_VERIFY(qAbs(b.duration() - StreamFixture::kLength) < 1);

    // No seeking, and no cancelling, while the audience watches it.
    QVERIFY(!b.seekable());
    const double before = b.position();
    b.seek(30);
    QCOMPARE(b.position(), before);
    b.cancelCastPrep(0);
    QCOMPARE(status(0), QString("streaming"));

    // Stopped and started again, it goes on at once.
    b.stop();
    QCOMPARE(status(0), QString("preparing"));
    b.play(0);
    QVERIFY(b.mediaActive());
    QCOMPARE(status(0), QString("streaming"));

    // Converted: it can be sought, and the copy is there for the next time.
    QTRY_COMPARE_WITH_TIMEOUT(status(0), QString("ready"), 15000);
    QVERIFY(b.mediaActive() && b.seekable());
    QVERIFY(f.read(playlist).contains("ENDLIST"));
    QTRY_COMPARE(b.m_remoteState, QString("PLAYING"));
    // The receiver cannot be trusted to seek in a stream: it gets the copy.
    const QString copy = b.m_prep.output(b.m_queue.items[0]);
    remote.clear();
    b.seek(30);
    QCOMPARE(b.position(), 30.);
    QTRY_COMPARE(f.sent(remote), copy);
    QCOMPARE(remote.last()[0].value<QJsonObject>()["position"].toDouble(), 30.);
    QTRY_COMPARE(b.m_remoteState, QString("PLAYING"));
    QCOMPARE(b.position(), 30.);
    QVERIFY(!QFileInfo::exists(QFileInfo(playlist).path()));
    remote.clear();
    b.seek(40); // An ordinary seek from now on.
    QTRY_COMPARE(remote.size(), 1);
    QCOMPARE(remote[0][0].value<QJsonObject>()["position"].toDouble(), 40.);
    QVERIFY(f.sent(remote).isEmpty());
    b.stop();
    remote.clear();
    b.play(0);
    QVERIFY(b.mediaActive());
    QTRY_COMPARE(f.sent(remote), copy);
    QTRY_COMPARE_WITH_TIMEOUT(status(1), QString("ready"), 15000);
    QVERIFY(b.error().isEmpty());
    QCOMPARE(f.leftovers(), QStringList());
  }
  void chromecastStreamInterrupted() {
    StreamFixture f(dir);
    QVERIFY(f.make("Third.mkv"));
    Backend b(dir.filePath("cast-cut.json"), true);
    b.addFiles({QUrl::fromLocalFile(dir.filePath("Third.mkv")),
                QUrl::fromLocalFile(castVideo)});
    const auto status = [&] {
      return b.playlist()[0].toMap()["castStatus"].toString();
    };
    QTRY_VERIFY_WITH_TIMEOUT(status() == "needed" &&
                                 b.playlist()[1].toMap()["castStatus"] == "ok",
                             10000);
    b.setOutputMode("chromecast");
    b.discoverReceivers();
    QTRY_VERIFY_WITH_TIMEOUT(!b.discovering(), 3000);
    b.setReceiver("test-receiver");
    b.project();
    QTRY_VERIFY_WITH_TIMEOUT(b.ready(), 5000);
    QSignalSpy remote(&b.m_cast, &OutputDriver::status);

    // Stopped, or cancelled, before it began: it does not begin by itself.
    b.play(0);
    b.stop();
    QVERIFY(b.m_awaitedId.isEmpty());
    b.play(0);
    b.cancelCastPrep(0);
    QTRY_VERIFY(b.m_awaitedId.isEmpty());
    QTRY_VERIFY(!b.m_prep.busy());
    QCOMPARE(status(), QString("needed"));
    QCOMPARE(f.leftovers(), QStringList());

    // What is on stays on until the stream is ready; another choice replaces it.
    b.play(1);
    b.play(0);
    QVERIFY(b.mediaActive() && b.m_current == 1);
    b.play(1);
    QTRY_VERIFY_WITH_TIMEOUT(b.m_prep.progress() > 0.4, 10000);
    QCOMPARE(b.m_current, 1);
    QCOMPARE(status(), QString("preparing"));
    b.cancelCastPrep(0);
    QTRY_COMPARE(status(), QString("needed"));
    b.stop();

    // Its start is moved while it is on its way: it needs the whole copy now.
    b.play(0);
    b.m_queue.items[0].start = 20;
    QTRY_VERIFY_WITH_TIMEOUT(!b.error().isEmpty(), 8000);
    QVERIFY(!b.mediaActive() && b.m_awaitedId.isEmpty());
    QCOMPARE(status(), QString("preparing"));
    b.m_queue.items[0].start = 0;
    b.dismissError();
    b.cancelCastPrep(0);
    QTRY_COMPARE(status(), QString("needed"));

    // Too slow to play meanwhile: the operator is told, and the copy is made.
    b.m_prep.m_streamDeadline.setInterval(50);
    b.play(0);
    QTRY_VERIFY_WITH_TIMEOUT(!b.error().isEmpty(), 3000);
    QVERIFY(!b.mediaActive() && b.m_awaitedId.isEmpty());
    QCOMPARE(status(), QString("preparing"));
    b.dismissError();
    b.play(0); // Asking again changes nothing.
    QVERIFY(!b.error().isEmpty() && b.m_awaitedId.isEmpty());
    b.dismissError();
    b.cancelCastPrep(0);
    QTRY_COMPARE(status(), QString("needed"));
    b.m_prep.m_streamDeadline.setInterval(8000);

    // The conversion dies while on air: the stream gets an end, not a stall.
    remote.clear();
    b.play(0);
    QTRY_VERIFY_WITH_TIMEOUT(b.mediaActive(), 8000);
    QTRY_VERIFY(!f.sent(remote).isEmpty());
    const QString playlist = f.sent(remote);
    b.m_prep.m_ffmpeg.kill();
    QTRY_COMPARE(status(), QString("failed"));
    QVERIFY(b.mediaActive() && !b.seekable()); // There is no whole copy.
    QVERIFY(f.read(playlist).contains("ENDLIST"));
    // Played again, it is converted again.
    b.dismissError();
    b.play(0);
    QVERIFY(!b.mediaActive());
    QTRY_VERIFY_WITH_TIMEOUT(b.mediaActive(), 8000);
    QCOMPARE(status(), QString("streaming"));
    // Ending projection leaves the copy to be finished and nothing else.
    b.endProjection();
    QTRY_COMPARE_WITH_TIMEOUT(status(), QString("ready"), 15000);
    QCOMPARE(f.leftovers(), QStringList());
  }
  void chromecastFixedVolumeSendsNothing() {
    const QByteArray original = qgetenv("BEAM_CAST_PYTHON");
    const auto restore = qScopeGuard([original] {
      if (original.isNull()) qunsetenv("BEAM_CAST_PYTHON");
      else qputenv("BEAM_CAST_PYTHON", original);
    });
    const QString fixture = QFINDTESTDATA("fake_cast.py");
    QVERIFY(!fixture.isEmpty());
    qputenv("BEAM_CAST_PYTHON", fixture.toUtf8());
    for (const bool fixed : {false, true}) {
      CastOutput output;
      QSignalSpy statuses(&output, &OutputDriver::status);
      output.open(fixed ? "fixed-volume" : "test-receiver");
      QTRY_VERIFY_WITH_TIMEOUT(output.ready(), 3000);
      QCOMPARE(output.fixedVolume(), fixed);
      output.close();
      QVERIFY(!output.fixedVolume());
    }
    qputenv("BEAM_FAKE_FIXED_VOLUME", "1");
    const auto unsetFixed = qScopeGuard([] { qunsetenv("BEAM_FAKE_FIXED_VOLUME"); });
    Backend b(dir.filePath("fixed-volume.json"), true);
    b.addFiles({QUrl::fromLocalFile(castVideo)});
    b.setOutputMode("chromecast");
    b.discoverReceivers();
    QTRY_VERIFY_WITH_TIMEOUT(!b.discovering(), 3000);
    b.setReceiver("test-receiver");
    QSignalSpy remote(&b.m_cast, &OutputDriver::status);
    b.play(0, false);
    QTRY_VERIFY_WITH_TIMEOUT(b.ready() && b.mediaActive(), 5000);
    QVERIFY(b.volumeFixed());
    b.setVolume(40);
    b.setMuted(true);
    QTest::qWait(200);
    for (const auto &s : remote)
      QVERIFY(s[0].value<QJsonObject>()["id"].toString() != "volume-sent");
  }
  void dlnaIsAProtocolOfItsOwn() {
    StreamFixture f(dir);
    QVERIFY(f.make("Fourth.mkv"));
    const QString state = dir.filePath("dlna-session.json");
    const auto sentVolumes = [](const QSignalSpy &spy) {
      QList<int> sent;
      for (const auto &s : spy)
        if (const auto o = s[0].value<QJsonObject>(); o["id"] == "volume-sent")
          sent << o["volume"].toInt();
      return sent;
    };
    {
      Backend b(state, true);
      b.addFiles({QUrl::fromLocalFile(castVideo),
                  QUrl::fromLocalFile(dir.filePath("Fourth.mkv"))});
      b.setVolume(70);
      b.setOutputMode("chromecast");
      b.discoverReceivers();
      QTRY_VERIFY_WITH_TIMEOUT(!b.discovering(), 3000);
      b.setReceiver("test-receiver");
      // The other protocol's receivers are not offered, but each is remembered.
      b.setOutputMode("dlna");
      QVERIFY(b.receivers().isEmpty() && b.receiver().isEmpty());
      b.play(0);
      QVERIFY(b.error().contains("choose a receiver"));
      b.discoverReceivers();
      QTRY_COMPARE_WITH_TIMEOUT(b.receivers().size(), 1, 5000);
      b.setReceiver("test-receiver");
      QVERIFY(b.receiver().isEmpty());
      b.setReceiver("test-tv");
      b.setOutputMode("local");
      b.setOutputMode("chromecast");
      QCOMPARE(b.receiver(), QString("test-receiver"));
      b.setOutputMode("dlna");
      QCOMPARE(b.receiver(), QString("test-tv"));

      // The TV's own volume is shown and kept; Beam's 70 would be loud on it.
      QSignalSpy remote(&b.m_cast, &OutputDriver::status);
      b.play(0);
      QTRY_VERIFY_WITH_TIMEOUT(b.ready() && b.playing(), 5000);
      QCOMPARE(b.volume(), 12);
      QTRY_VERIFY(!sentVolumes(remote).isEmpty());
      for (const int sent : sentVolumes(remote))
        QCOMPARE(sent, 12);
      b.setVolume(20);
      QTRY_COMPARE(sentVolumes(remote).last(), 20);

      // This TV plays nothing that is still being converted.
      QTRY_COMPARE_WITH_TIMEOUT(b.playlist()[1].toMap()["castStatus"].toString(),
                                QString("needed"), 10000);
      const QString onAir = b.m_remoteId;
      b.play(1);
      QCOMPARE(b.m_remoteId, onAir);
      QVERIFY(b.mediaActive() && b.error().contains("preparing a copy"));
      QTRY_COMPARE_WITH_TIMEOUT(b.playlist()[1].toMap()["castStatus"].toString(),
                                QString("ready"), 15000);
      b.play(1);
      QVERIFY(b.m_remoteId != onAir);
      QTRY_VERIFY(b.playing());
      b.flushSession();
      b.endProjection();
      QCOMPARE(b.volume(), 70);
    }
    Backend restored(state, true);
    QCOMPARE(restored.outputMode(), QString("dlna"));
    QCOMPARE(restored.receiver(), QString("test-tv"));
    QCOMPARE(restored.volume(), 70);
    restored.discoverReceivers();
    QTRY_COMPARE_WITH_TIMEOUT(restored.receivers().size(), 1, 5000);
  }
  void dlnaPlaysWhileConverting() {
    StreamFixture f(dir);
    QVERIFY(f.make("Fifth.mkv"));
    qputenv("BEAM_FAKE_STREAMS", "1");
    const auto unset = qScopeGuard([] { qunsetenv("BEAM_FAKE_STREAMS"); });
    Backend b(dir.filePath("dlna-stream.json"), true);
    b.addFiles({QUrl::fromLocalFile(dir.filePath("Fifth.mkv"))});
    QTRY_COMPARE_WITH_TIMEOUT(b.playlist()[0].toMap()["castStatus"].toString(),
                              QString("needed"), 10000);
    b.setOutputMode("dlna");
    b.discoverReceivers();
    QTRY_VERIFY_WITH_TIMEOUT(!b.discovering(), 3000);
    b.setReceiver("test-tv");
    QSignalSpy remote(&b.m_cast, &OutputDriver::status);
    b.play(0);
    QTRY_VERIFY_WITH_TIMEOUT(b.mediaActive(), 13000);
    QVERIFY(b.error().isEmpty());
    QTRY_VERIFY(f.sent(remote).endsWith(".stream/index.m3u8"));
  }
  // A receiver that loads is neither playing nor paused. The keys go by what
  // the operator last asked for.
  void mediaKeysWhileTheReceiverLoads() {
    const QByteArray original = qgetenv("BEAM_CAST_PYTHON");
    const auto restore = qScopeGuard([original] {
      if (original.isNull()) qunsetenv("BEAM_CAST_PYTHON");
      else qputenv("BEAM_CAST_PYTHON", original);
    });
    qputenv("BEAM_CAST_PYTHON", QFINDTESTDATA("fake_cast.py").toUtf8());
    Backend b(dir.filePath("loading-keys.json"), true);
    b.addFiles({QUrl::fromLocalFile(castVideo), QUrl::fromLocalFile(castVideo)});
    Mpris mpris(&b, "org.mpris.MediaPlayer2.beamloading");
    auto *player = mpris.findChild<MprisPlayer *>();
    QVERIFY(player);
    b.setOutputMode("chromecast");
    b.discoverReceivers();
    QTRY_VERIFY_WITH_TIMEOUT(!b.discovering(), 3000);
    b.setReceiver("test-receiver");
    b.play(0);
    QTRY_COMPARE_WITH_TIMEOUT(b.m_remoteState, QString("PLAYING"), 13000);
    const auto load = [&b] {
      emit b.m_cast.status({{"id", b.m_remoteId}, {"state", "BUFFERING"}, {"position", 3}, {"duration", 60}});
      return !b.playing();
    };
    QVERIFY(load());
    player->Play(); // It is what it does already.
    QVERIFY(!b.m_desiredPaused);
    player->Pause();
    QTRY_COMPARE(b.m_remoteState, QString("PAUSED"));
    player->Play();
    QTRY_COMPARE(b.m_remoteState, QString("PLAYING"));
    QVERIFY(load());
    player->Next();
    QTRY_VERIFY(b.current() == 1 && b.playing());
    player->Pause();
    QTRY_COMPARE(b.m_remoteState, QString("PAUSED"));
    player->Previous(); // Next and Previous still keep a pause.
    QTRY_VERIFY(b.current() == 0 && b.m_remoteState == "PAUSED");
  }
  void chromecastPrivateCueAndLifecycle() {
    const QByteArray original = qgetenv("BEAM_CAST_PYTHON");
    const auto restore = qScopeGuard([original] {
      if (original.isNull()) qunsetenv("BEAM_CAST_PYTHON");
      else qputenv("BEAM_CAST_PYTHON", original);
    });
    const QString fixture = QFINDTESTDATA("fake_cast.py");
    QVERIFY(!fixture.isEmpty());
    qputenv("BEAM_CAST_PYTHON", fixture.toUtf8());
    const QString state = dir.filePath("cast-session.json");
    Backend b(state, true);
    b.addFiles({QUrl::fromLocalFile(castVideo), QUrl::fromLocalFile(castVideo)});
    b.setOutputMode("chromecast");
    b.discoverReceivers();
    QTRY_VERIFY_WITH_TIMEOUT(!b.discovering(), 3000);
    QCOMPARE(b.receivers().size(), 1);
    b.setReceiver("test-receiver");
    b.cue(0);
    b.setCueSetting("start", 1.0);
    b.playCue();
    QTRY_VERIFY_WITH_TIMEOUT(b.ready() && b.playing(), 3000);
    QCOMPARE(b.position(), 1.0);
    QCOMPARE(b.current(), 0);
    QVERIFY(b.m_process.state() == QProcess::NotRunning);
    const QString firstLoad = b.m_remoteId;
    b.setOutputMode("local");
    QCOMPARE(b.outputMode(), QString("chromecast"));
    b.setBlackout(true);
    b.setPreviewEnabled(true);
    b.identifyDisplays();
    b.testPattern();
    QVERIFY(!b.blackout() && !b.previewEnabled() && !b.testing());
    QVERIFY(b.m_identify.isEmpty());
    b.cue(1);
    b.setCueSetting("start", 2.0);
    QTest::qWait(50);
    QCOMPARE(b.current(), 0);
    QCOMPARE(b.position(), 1.0);
    b.playCue();
    QTRY_COMPARE(b.current(), 1);
    QTRY_COMPARE(b.position(), 2.0);
    // A delayed completion of the previous load cannot advance the new one.
    emit b.m_cast.status({{"id", firstLoad}, {"state", "finished"}});
    QVERIFY(b.mediaActive());
    b.pause();
    QTRY_VERIFY(!b.playing());
    b.seek(10);
    QTRY_COMPARE(b.position(), 10.0);
    b.updateScreens({}, {});
    QVERIFY(b.projecting());
    emit b.m_cast.status({{"id", b.m_remoteId}, {"state", "finished"}});
    QVERIFY(!b.mediaActive());
    QVERIFY(b.projecting());
    b.play(0);
    QTRY_VERIFY(b.playing());
    b.m_cast.send({{"op", "drop"}});
    QTRY_VERIFY(!b.projecting());
    QVERIFY(!b.mediaActive());
    QCOMPARE(b.receiver(), QString("test-receiver"));
    Backend restored(state, true);
    QCOMPARE(restored.outputMode(), QString("chromecast"));
    QCOMPARE(restored.receiver(), QString("test-receiver"));
    QVERIFY(!restored.projecting());
    b.setOutputMode("local");
    QCOMPARE(b.outputMode(), QString("local"));
  }
  void preparationResumesAfterRestart() {
    const QByteArray cache = qgetenv("BEAM_CAST_CACHE"),
                     encoder = qgetenv("BEAM_CAST_ENCODER");
    const auto restore = qScopeGuard([=] {
      for (const auto &[name, value] :
           {std::pair{"BEAM_CAST_CACHE", cache}, {"BEAM_CAST_ENCODER", encoder}}) {
        if (value.isNull()) qunsetenv(name);
        else qputenv(name, value);
      }
    });
    const QString cacheDir = dir.filePath("resume-cache");
    qputenv("BEAM_CAST_CACHE", cacheDir.toUtf8());
    qputenv("BEAM_CAST_ENCODER", "software");
    // Partial files: one from a process that is gone, one in the old unowned
    // form, and one owned by a process that is still running (pid 1).
    QVERIFY(QDir().mkpath(cacheDir));
    for (const auto &name : {"gone.mp4.999999999.part", "old.mp4.part", "live.mp4.1.part"}) {
      QFile f(cacheDir + "/" + name);
      QVERIFY(f.open(QIODevice::WriteOnly));
    }
    const QString state = dir.filePath("resume.json");
    const auto status = [](const Backend &b) {
      return b.playlist().value(0).toMap()["castStatus"].toString();
    };
    QString id;
    {
      Backend b(state, true);
      b.setOutputMode("chromecast");
      QVERIFY(!QFile::exists(cacheDir + "/gone.mp4.999999999.part"));
      QVERIFY(!QFile::exists(cacheDir + "/old.mp4.part"));
      QVERIFY(QFile::exists(cacheDir + "/live.mp4.1.part"));
      b.addFiles({QUrl::fromLocalFile(video)});
      QTRY_COMPARE_WITH_TIMEOUT(status(b), QString("needed"), 5000);
      id = b.playlist().value(0).toMap()["id"].toString();
      b.prepareForCast(0);
      QVERIFY(QStringList({"queued", "preparing"}).contains(status(b)));
    } // Closed mid-conversion: the copy is unfinished.
    QFile saved(state);
    QVERIFY(saved.open(QIODevice::ReadOnly));
    const auto ids = QJsonDocument::fromJson(saved.readAll()).object()["castPrepIds"].toArray();
    QCOMPARE(ids.size(), 1);
    QCOMPARE(ids[0].toString(), id);
    // On a connected display it waits, and stays on the list.
    {
      QJsonObject session = QJsonDocument::fromJson([&] { saved.seek(0); return saved.readAll(); }()).object();
      session["outputMode"] = "local";
      const QString localState = dir.filePath("resume-local.json");
      QFile f(localState);
      QVERIFY(f.open(QIODevice::WriteOnly));
      f.write(QJsonDocument(session).toJson());
      f.close();
      Backend local(localState, true);
      QTRY_COMPARE_WITH_TIMEOUT(status(local), QString("needed"), 5000);
      QTest::qWait(100);
      QVERIFY(!local.m_prep.busy());
      local.save();
      QVERIFY(f.open(QIODevice::ReadOnly));
      QCOMPARE(QJsonDocument::fromJson(f.readAll()).object()["castPrepIds"].toArray(), ids);
      // Choosing wireless output picks it up, in one playlist update.
      QSignalSpy updates(&local, &Backend::playlistChanged);
      local.setOutputMode("chromecast");
      QVERIFY(local.m_prep.busy());
      QCOMPARE(updates.count(), 1);
    }
    // The files are already known, so nothing but the restart itself resumes it.
    Backend reopened(state, true);
    QTRY_COMPARE_WITH_TIMEOUT(status(reopened), QString("ready"), 20000);
  }
  void wirelessQmlControls() {
    Backend b(dir.filePath("wireless-ui.json"), true);
    Theme theme(dir.path());
    Translator translator(dir.filePath("nonexistent"));
    b.setOutputMode("chromecast");
    b.addFiles({QUrl::fromLocalFile(video), QUrl::fromLocalFile(video)});
    qmlRegisterType<MpvView>("Beam", 1, 0, "MpvView");
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("backend", &b);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.load(QUrl("qrc:/Main.qml"));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    QVERIFY(window);
    window->resize(620, 540);
    QTest::qWait(100);
    auto *mode = findItem(window->contentItem(), "outputMode");
    auto *receiver = findItem(window->contentItem(), "receiver");
    QVERIFY(mode && receiver && receiver->isVisible());
    QCOMPARE(mode->property("currentIndex").toInt(), 1);
    // An MPEG-4 Part 2 file needs a Chromecast copy, offered on its own row.
    auto *prepare = findItem(window->contentItem(), "prepareRow0");
    QVERIFY(prepare);
    QTRY_VERIFY_WITH_TIMEOUT(prepare->isVisible(), 5000);
    b.setOutputMode("dlna");
    QTRY_COMPARE(mode->property("currentIndex").toInt(), 2);
    QCOMPARE(mode->property("displayText").toString(), QString("Wireless · DLNA TV"));
    QVERIFY(receiver->isVisible() && prepare->isVisible());
    b.setOutputMode("local");
    QTest::qWait(20);
    QVERIFY(!receiver->isVisible());
    QCOMPARE(mode->property("currentIndex").toInt(), 0);
  }
  void initTestCase() {
    QQuickStyle::setStyle("Material");
    video = dir.filePath("Test screening.mp4");
    QProcess ff;
    ff.start("ffmpeg", {"-v", "error", "-f", "lavfi", "-i",
                        "testsrc2=size=320x180:rate=24", "-t", "3", "-c:v",
                        "mpeg4", "-y", video});
    QVERIFY(ff.waitForFinished(15000));
    QCOMPARE(ff.exitCode(), 0);
    // H.264 4:2:0 + AAC in MP4: plays on Chromecast without preparation.
    castVideo = dir.filePath("Cast ready.mp4");
    ff.start("ffmpeg", {"-v", "error", "-f", "lavfi", "-i",
                        "testsrc2=size=320x180:rate=24", "-f", "lavfi", "-i",
                        "sine=frequency=440", "-t", "3", "-c:v", "libx264",
                        "-pix_fmt", "yuv420p", "-c:a", "aac", "-y", castVideo});
    QVERIFY(ff.waitForFinished(15000));
    QCOMPARE(ff.exitCode(), 0);
    const QString subtitle = dir.filePath("captions.srt");
    QFile sub(subtitle);
    QVERIFY(sub.open(QIODevice::WriteOnly));
    sub.write("1\n00:00:00,000 --> 00:00:05,000\nSynthetic caption\n");
    sub.close();
    multi = dir.filePath("Multitrack étude.mkv");
    ff.start("ffmpeg", {"-v",
                        "error",
                        "-f",
                        "lavfi",
                        "-i",
                        "testsrc2=size=320x180:rate=24",
                        "-f",
                        "lavfi",
                        "-i",
                        "sine=frequency=440",
                        "-f",
                        "lavfi",
                        "-i",
                        "sine=frequency=660",
                        "-i",
                        subtitle,
                        "-map",
                        "0:v",
                        "-map",
                        "1:a",
                        "-map",
                        "2:a",
                        "-map",
                        "3:s",
                        "-metadata:s:a:0",
                        "language=eng",
                        "-metadata:s:a:1",
                        "language=dan",
                        "-metadata:s:a:1",
                        "title=Danish demo",
                        "-metadata:s:s:0",
                        "language=eng",
                        "-t",
                        "6",
                        "-c:v",
                        "mpeg4",
                        "-c:a",
                        "aac",
                        "-c:s",
                        "srt",
                        "-y",
                        multi});
    QVERIFY(ff.waitForFinished(15000));
    QCOMPARE(ff.exitCode(), 0);
  }
  void queuePreservesActiveAndSession() {
    QString state = dir.filePath("queue.json");
    {
      Backend b(state, true);
      b.addFiles({QUrl::fromLocalFile(video), QUrl::fromLocalFile(video)});
      QCOMPARE(b.playlist().size(), 2);
      QCOMPARE(b.current(), 0);
      b.move(0, 1);
      QCOMPARE(b.current(), 1);
      b.remove(0);
      QCOMPARE(b.current(), 0);
      b.setContinuous(true);
      b.setVolume(42);
    }
    Backend restored(state, true);
    QCOMPARE(restored.playlist().size(), 1);
    QCOMPARE(restored.volume(), 42);
    QVERIFY(restored.continuous());
    restored.addFiles({QUrl::fromLocalFile(dir.filePath("missing.mp4"))});
    QCOMPARE(restored.playlist().size(), 1);
    QVERIFY(!restored.error().isEmpty());
  }
  void realMpvTransportAndStandby() {
    Backend b(dir.filePath("transport.json"), true);
    b.addFiles({QUrl::fromLocalFile(video), QUrl::fromLocalFile(video)});
    b.play();
    QTRY_VERIFY_WITH_TIMEOUT(b.ready(), 6000);
    QTRY_VERIFY_WITH_TIMEOUT(b.duration() > 2, 5000);
    QTRY_VERIFY(b.position() > .1);
    b.togglePause();
    QTRY_VERIFY(!b.playing());
    b.seek(1);
    QTRY_VERIFY(std::abs(b.position() - 1) < .15);
    b.setVolume(36);
    b.setMuted(true);
    b.setSpeed(1.5);
    QTest::qWait(150);
    QCOMPARE(b.volume(), 36);
    QVERIFY(b.muted());
    QCOMPARE(b.speed(), 1.5);
    b.stop();
    QVERIFY(!b.mediaActive());
    QVERIFY(b.projecting());
    const QString image = dir.filePath("standby.png");
    QImage img(320, 180, QImage::Format_RGB32);
    img.fill(Qt::blue);
    QVERIFY(img.save(image));
    b.setPlaceholder(QUrl::fromLocalFile(image));
    QTest::qWait(250);
    QVERIFY(!b.mediaActive());
    QVERIFY(b.error().isEmpty());
    b.play(0);
    QTRY_VERIFY(b.duration() > 2);
    b.seek(2.9);
    QTRY_VERIFY_WITH_TIMEOUT(!b.mediaActive(), 4000);
    QCOMPARE(b.current(), 0);
    QVERIFY(b.projecting());
    b.next();
    QTRY_VERIFY(b.mediaActive());
    QCOMPARE(b.current(), 1);
    b.setContinuous(true);
    b.setRepeat(true);
    QTRY_VERIFY(b.duration() > 2);
    b.seek(2.9);
    QTRY_COMPARE_WITH_TIMEOUT(b.current(), 0, 4000);
    b.endProjection();
    QVERIFY(!b.projecting());
    QVERIFY(!b.ready());
    b.project();
    QTRY_VERIFY_WITH_TIMEOUT(b.ready(), 6000);
    QVERIFY(!b.mediaActive());
    b.endProjection();
    QVERIFY(b.error().isEmpty());
  }
  void mprisSystemControls() {
    Backend b(dir.filePath("mpris.json"), true);
    b.addFiles({QUrl::fromLocalFile(video), QUrl::fromLocalFile(video)});
    const QString service = "org.mpris.MediaPlayer2.beam.test" +
                            QString::number(QCoreApplication::applicationPid());
    Mpris mpris(&b, service);
    QVERIFY(mpris.registered());
    auto call = [&](QStringList arguments, QString *output = nullptr) {
      QProcess client;
      client.start("gdbus", QStringList{"call", "--session", "--dest", service,
                                        "--object-path",
                                        "/org/mpris/MediaPlayer2", "--method"} +
                                arguments);
      QElapsedTimer timer;
      timer.start();
      while (client.state() != QProcess::NotRunning && timer.elapsed() < 5000)
        QTest::qWait(10);
      if (output)
        *output = QString::fromUtf8(client.readAllStandardOutput());
      if (client.state() != QProcess::NotRunning) {
        client.kill();
        client.waitForFinished();
        return false;
      }
      if (client.exitCode() != 0)
        qWarning().noquote() << client.readAllStandardError();
      return client.exitCode() == 0;
    };
    const QString iface = "org.mpris.MediaPlayer2.Player";
    QString result;
    QVERIFY(
        call({"org.freedesktop.DBus.Properties.Get", iface, "PlaybackStatus"},
             &result));
    QVERIFY(result.contains("Stopped"));
    QVERIFY(call({iface + ".PlayPause"}));
    QTRY_VERIFY_WITH_TIMEOUT(b.ready() && b.duration() > 2, 6000);
    QVERIFY(call({iface + ".Pause"}));
    QTRY_VERIFY(!b.playing());
    QVERIFY(
        call({"org.freedesktop.DBus.Properties.Get", iface, "PlaybackStatus"},
             &result));
    QVERIFY(result.contains("Paused"));
    QVERIFY(call({iface + ".Next"}));
    QTRY_COMPARE(b.current(), 1);
    QTRY_VERIFY(b.duration() > 2);
    QTRY_VERIFY(!b.playing());
    for (int attempt = 0; attempt < 6; ++attempt) {
      QVERIFY(call({iface + (attempt % 2 ? ".Next" : ".Previous")}));
      QTRY_COMPARE(b.current(), attempt % 2 ? 1 : 0);
      QTRY_VERIFY(b.duration() > 2);
      QTRY_VERIFY(!b.playing());
      QTest::qWait(120);
      QVERIFY(b.mediaActive());
      QVERIFY(!b.playing());
    }
    QVERIFY(call({iface + ".Play"}));
    QTRY_VERIFY(b.playing());
    QVERIFY(call({iface + ".Pause"}));
    QTRY_VERIFY(!b.playing());
    QVERIFY(call(
        {"org.freedesktop.DBus.Properties.Set", iface, "Volume", "<0.42>"}));
    QTRY_COMPARE(b.volume(), 42);
    QVERIFY(call({iface + ".Seek", "1000000"}));
    QTRY_VERIFY(b.position() > .9);
    QVERIFY(call({"org.freedesktop.DBus.Properties.GetAll", iface}, &result));
    QVERIFY(result.contains("xesam:title"));
    QVERIFY(result.contains("mpris:trackid"));
    QVERIFY(call({iface + ".Stop"}));
    QVERIFY(!b.mediaActive());
    QVERIFY(b.projecting());
    QVERIFY(call({iface + ".Previous"}));
    QCOMPARE(b.current(), 0);
    QVERIFY(!b.mediaActive());
    b.endProjection();
  }
  void privateCueAndPresentation() {
    Backend b(dir.filePath("cue.json"), true);
    b.addFiles({QUrl::fromLocalFile(multi), QUrl::fromLocalFile(multi)});
    const QString first = b.mediaId(0), second = b.mediaId(1);
    QVERIFY(first != second);
    QTRY_VERIFY(b.playlist()[1].toMap()["tracks"].toList().size() == 3);
    b.play(0, true);
    QTRY_VERIFY_WITH_TIMEOUT(b.duration() > 5, 6000);
    QTRY_VERIFY(!b.playing());
    b.togglePause();
    QTRY_VERIFY(b.playing());
    const double beforeCue = b.position();
    b.cue(1);
    b.setCueSetting("start", 1.25);
    QTRY_VERIFY(b.position() > beforeCue + .1);
    QCOMPARE(b.current(), 0);
    b.pause();
    QTRY_VERIFY(!b.playing());
    b.setCueSetting("audio", "2");
    b.setCueSetting("subtitle", "1");
    b.setCueSetting("aspect", "16:9");
    b.setCueSetting("volume", 27);
    QCOMPARE(b.current(), 0);
    QVERIFY(b.mediaActive());
    QVERIFY(!b.playing());
    QCOMPARE(property(b, "aid").toInt(), 1);
    QCOMPARE(property(b, "volume").toInt(), 80);
    QVERIFY(b.position() < 1.);
    b.playCue();
    QTRY_COMPARE(b.current(), 1);
    QTRY_VERIFY(b.duration() > 5);
    QTRY_VERIFY(b.position() > 1.2);
    QCOMPARE(property(b, "aid").toInt(), 2);
    QCOMPARE(property(b, "sid").toInt(), 1);
    QCOMPARE(property(b, "volume").toInt(), 27);
    QVERIFY(std::abs(property(b, "video-aspect-override").toDouble() -
                     16. / 9) < .01);
    b.move(0, 1);
    QCOMPARE(b.mediaId(b.current()), second);
    QCOMPARE(b.mediaId(b.cueIndex()), second);
    b.remove(1);
    QCOMPARE(b.mediaId(b.current()), second);
    QVERIFY(b.mediaActive());
    b.resetCueSettings();
    QCOMPARE(property(b, "volume").toInt(),
             27); // Edits remain private even for the live occurrence.
    b.playCue();
    QTRY_VERIFY(b.position() < 1);
    QTRY_COMPARE(property(b, "volume").toInt(), 80);
    QTRY_COMPARE(property(b, "aid").toInt(), 1);
    QVERIFY(!property(b, "sid").toBool());
    b.setCueSetting("audio", "99");
    b.setCueSetting("subtitle", "99");
    b.playCue();
    QTRY_VERIFY(b.duration() > 5);
    QTRY_COMPARE(property(b, "aid").toInt(), 1);
    QTRY_VERIFY(!property(b, "sid").toBool());
    b.endProjection();
  }
  void reusablePlaylists() {
    const QString named = dir.filePath("Show étude.beam"),
                  m3u = dir.filePath("Show étude.m3u8");
    QString id;
    {
      Backend b(dir.filePath("named-session.json"), true);
      b.addFiles({QUrl::fromLocalFile(multi), QUrl::fromLocalFile(multi)});
      b.cue(1);
      b.setCueSetting("start", 1.5);
      b.setCueSetting("volume", 33);
      b.setCueSetting("audio", "2");
      b.setCueSetting("subtitle", "1");
      b.setCueSetting("aspect", "fill");
      id = b.mediaId(1);
      QVERIFY(b.savePlaylist(named));
      QVERIFY(!b.dirty());
      QVERIFY(b.savePlaylist(m3u, true));
      b.setCueSetting("start", 2);
      QVERIFY(!b.loadPlaylist(named));
      QVERIFY(b.loadPlaylist(named, true));
      QCOMPARE(b.mediaId(1), id);
      b.cue(1);
      QCOMPARE(b.cueItem()["start"].toDouble(), 1.5);
      QCOMPARE(b.cueItem()["volume"].toInt(), 33);
      QCOMPARE(b.cueItem()["audio"].toString(), QString("2"));
      QCOMPARE(b.cueItem()["aspect"].toString(), QString("fill"));
      QVERIFY(b.loadPlaylist(m3u, true));
      QCOMPARE(b.count(), 2);
      QCOMPARE(b.mediaPath(0), multi);
      QCOMPARE(b.mediaPath(1), multi);
      QVERIFY(b.mediaId(0) != b.mediaId(1));
      QVERIFY(!b.savePlaylist(dir.filePath("no-folder/show.beam")));
      QFile remote(dir.filePath("remote.m3u"));
      QVERIFY(remote.open(QIODevice::WriteOnly));
      remote.write("#EXTM3U\nhttps://example.org/movie.mp4\n");
      remote.close();
      QVERIFY(!b.loadPlaylist(remote.fileName(), true));
      QCOMPARE(b.count(), 2);
      QFile missing(dir.filePath("missing.m3u"));
      QVERIFY(missing.open(QIODevice::WriteOnly));
      missing.write("#EXTM3U\n./missing file.mp4\n");
      missing.close();
      QVERIFY(b.loadPlaylist(missing.fileName(), true));
      QVERIFY(b.playlist()[0].toMap()["missing"].toBool());
      QVERIFY(b.totalDuration().contains("unknown"));
      b.playCue();
      QVERIFY(!b.projecting());
      b.relinkCue(QUrl::fromLocalFile(multi));
      QVERIFY(!b.cueItem()["missing"].toBool());
    }
    QFile legacy(dir.filePath("legacy.json"));
    QVERIFY(legacy.open(QIODevice::WriteOnly));
    legacy.write(QJsonDocument(QJsonObject{{"files", QJsonArray{video, video}},
                                           {"volume", 45}})
                     .toJson());
    legacy.close();
    Backend old(legacy.fileName(), true);
    QCOMPARE(old.count(), 2);
    QCOMPARE(old.volume(), 45);
    QVERIFY(!old.mediaId(0).isEmpty());
    QVERIFY(old.mediaId(0) != old.mediaId(1));
    old.setVolume(46);
    old.flushSession();
    QFile migrated(legacy.fileName());
    QVERIFY(migrated.open(QIODevice::ReadOnly));
    QCOMPARE(
        QJsonDocument::fromJson(migrated.readAll()).object()["version"].toInt(),
        2);
  }
  void blackoutAndAudioDevices() {
    Backend b(dir.filePath("blackout.json"), true);
    b.addFiles({QUrl::fromLocalFile(multi), QUrl::fromLocalFile(multi)});
    b.setAudioDevices(
        {QVariantMap{{"id", "null"}, {"label", "Synthetic null output"}}});
    b.setAudioDevice("null");
    QVERIFY(b.audioDeviceAvailable());
    b.play(0, true);
    QTRY_VERIFY_WITH_TIMEOUT(b.duration() > 5, 6000);
    QTRY_VERIFY(!b.playing());
    b.setBlackoutAudio(false);
    b.setBlackout(true);
    QTRY_VERIFY(property(b, "mute").toBool());
    QTRY_VERIFY(!property(b, "vf").toArray().isEmpty());
    QTRY_VERIFY(!property(b, "sub-visibility").toBool());
    const double position = b.position();
    QTest::qWait(200);
    QVERIFY(std::abs(b.position() - position) < .1);
    QVERIFY(!b.playing());
    b.setVolume(38);
    b.setMuted(true);
    b.setBlackout(false);
    QTRY_VERIFY(property(b, "mute").toBool());
    QTRY_COMPARE(property(b, "volume").toInt(), 38);
    b.setMuted(false);
    b.togglePause();
    QTRY_VERIFY(b.playing());
    b.setBlackoutAudio(true);
    b.setBlackout(true);
    QTRY_VERIFY(!property(b, "mute").toBool());
    const double playingPosition = b.position();
    QTRY_VERIFY(b.position() > playingPosition + .15);
    b.next();
    QTRY_COMPARE(b.current(), 1);
    QTRY_VERIFY(b.duration() > 5);
    QVERIFY(b.blackout());
    QTRY_VERIFY(!property(b, "vf").toArray().isEmpty());
    QTRY_VERIFY(!property(b, "sub-visibility").toBool());
    b.seek(5.9);
    QTRY_VERIFY_WITH_TIMEOUT(!b.mediaActive(), 4000);
    QVERIFY(b.blackout());
    b.stop();
    QVERIFY(b.blackout());
    b.endProjection();
    QVERIFY(!b.blackout());
    b.setAudioDevices({});
    QVERIFY(!b.audioDeviceAvailable());
    QCOMPARE(b.audioDevice(), QString("null"));
    b.setAudioDevice("auto");
    QVERIFY(b.audioDeviceAvailable());
    b.setAudioDevice("missing");
    QCOMPARE(b.audioDevice(), QString("auto"));
  }
  // Every still format has a single frame; the cue must show it (it used to be
  // skipped by a needless seek to zero).
  void stillImagesHaveCuePreviews() {
    QImage photo(1200, 675, QImage::Format_RGB32);
    photo.fill(QColor("#c02040"));
    Backend b(dir.filePath("stills.json"), true);
    b.setPreviewEnabled(true);
    for (const QString name : {"photo.jpeg", "photo.png"}) {
      const QString path = dir.filePath(name);
      QVERIFY(photo.save(path));
      b.addFiles({QUrl::fromLocalFile(path)});
      b.cue(b.count() - 1);
      QTRY_VERIFY_WITH_TIMEOUT(!b.cuePreview().isEmpty(), 6000);
      const QImage shown(QUrl(b.cuePreview()).toLocalFile());
      QVERIFY(qAbs(shown.pixelColor(shown.rect().center()).red() - 0xc0) < 12);
    }
  }
  // The controller's monitors play for real: stills appear, video runs at its
  // own frame rate, and once a picture is up it never blinks away.
  void realTimeMonitors() {
    QQuickWindow window;
    window.resize(640, 360);
    MpvView view(window.contentItem());
    view.setSize(QSizeF(640, 360));
    window.show();
    QImage red(1200, 675, QImage::Format_RGB32);
    red.fill(QColor("#c02040"));
    const QString photo = dir.filePath("monitor.jpeg");
    QVERIFY(red.save(photo));
    view.setSource(photo);
    QTRY_VERIFY_WITH_TIMEOUT(view.hasFrame(), 6000);
    QVERIFY(qAbs(view.image().pixelColor(320, 180).red() - 0xc0) < 12);
    QTest::qWait(100);
    QVERIFY(qAbs(window.grabWindow().pixelColor(320, 180).red() - 0xc0) < 12);

    // Opaque in memory too, or the desktop shines through on a real GPU.
    const QImage still = view.image();
    QCOMPARE(qAlpha(reinterpret_cast<const QRgb *>(still.constScanLine(180))[320]),
             255);
    // Changing items cuts directly from the photo to the video.
    QSignalSpy blinks(&view, &MpvView::hasFrameChanged);
    view.setSource(multi);
    QTRY_VERIFY(!view.current());
    QTRY_VERIFY_WITH_TIMEOUT(view.current(), 6000);
    QCOMPARE(blinks.count(), 0);
    const int first = view.framesShown();
    view.setPlaying(true);
    QTest::qWait(2000);
    const double rate = (view.framesShown() - first) / 2.;
    qInfo() << "monitor frames per second" << rate;
    QVERIFY(rate > 24 * .8);
    QCOMPARE(blinks.count(), 0);
    // Scrubbing keeps the previous picture up until the new one is decoded.
    view.setPlaying(false);
    for (double t = 0; t < 4; t += .1) {
      view.setStart(t);
      QTest::qWait(5);
    }
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(view.time() - view.start()) < .15, 3000);
    QCOMPARE(blinks.count(), 0);
    // Reaching the end holds the last frame.
    QSignalSpy ended(&view, &MpvView::ended);
    view.setPlaying(true);
    QTRY_VERIFY_WITH_TIMEOUT(ended.count() > 0, 5000);
    QVERIFY(view.hasFrame());
    view.setSource(dir.filePath("does-not-exist.mp4"));
    QTRY_VERIFY_WITH_TIMEOUT(view.failed() && !view.hasFrame(), 3000);
    view.setSource(photo);
    QTRY_VERIFY_WITH_TIMEOUT(view.hasFrame() && !view.failed(), 3000);
    view.setSource({});
    QTRY_VERIFY(!view.hasFrame());
  }
  // The Output monitor stays on the audience player's clock.
  void outputMonitorFollowsAudience() {
    Backend b(dir.filePath("follow.json"), true);
    b.addFiles({QUrl::fromLocalFile(multi), QUrl::fromLocalFile(video)});
    MpvView view;
    view.setSize(QSizeF(640, 360));
    auto live = [&] {
      const auto v = b.liveView();
      view.setSource(v["path"].toString());
      view.setSerial(v["serial"].toInt());
      view.setStart(v["start"].toDouble());
    };
    connect(&b, &Backend::previewChanged, &view, live);
    connect(&b, &Backend::changed, &view, [&] {
      view.setPlaying(b.playing());
      view.setSpeed(b.speed());
    });
    connect(&b, &Backend::positionChanged, &view, [&] {
      view.setPosition(b.mediaActive() && b.duration() > 0 ? b.position() : -1);
    });
    b.play(0);
    QTRY_VERIFY_WITH_TIMEOUT(view.hasFrame() && b.position() > .5, 6000);
    QCOMPARE(b.liveView()["path"].toString(), multi);
    QTest::qWait(800);
    QVERIFY2(qAbs(view.time() - b.position()) < .12,
             qPrintable(QString("%1 vs %2").arg(view.time()).arg(b.position())));
    b.seek(4);
    QTRY_VERIFY_WITH_TIMEOUT(b.position() > 3.9, 2000);
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(view.time() - b.position()) < .12, 1500);
    b.pause();
    QTRY_VERIFY(!b.playing());
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(view.time() - b.position()) < .05, 1500);
    QVERIFY(view.seeks() < 6);
    // Blackout leaves the monitor's player running underneath.
    const int serial = b.liveView()["serial"].toInt();
    b.setBlackout(true);
    b.setBlackout(false);
    QCOMPARE(b.liveView()["serial"].toInt(), serial);
    b.play(1);
    QCOMPARE(b.liveView()["path"].toString(), video);
    QTRY_VERIFY(!view.current());
    QTRY_VERIFY_WITH_TIMEOUT(view.source() == video && view.current(), 3000);
    b.stop();
    QVERIFY(b.liveView()["path"].toString().isEmpty());
    QTRY_VERIFY(!view.hasFrame());
    // The audience display may not sleep between items either.
    QCOMPARE(property(b, "stop-screensaver").toString(), QString("always"));
  }
  // Sound that outlasts the picture: the monitor ends first, and must still
  // move again when the audience is taken back to the middle.
  void monitorSurvivesItsEnd() {
    const QString uneven = dir.filePath("uneven.mp4");
    QProcess ff;
    ff.start("ffmpeg", {"-v", "error", "-f", "lavfi", "-i",
                        "testsrc2=size=320x180:rate=24:duration=2", "-f", "lavfi",
                        "-i", "sine=duration=5", "-c:v", "libx264", "-pix_fmt",
                        "yuv420p", "-c:a", "aac", "-y", uneven});
    QVERIFY(ff.waitForFinished(15000));
    QCOMPARE(ff.exitCode(), 0);
    MpvView view;
    view.setSize(QSizeF(320, 180));
    view.setSource(uneven);
    view.setPlaying(true);
    view.setPosition(0);
    QElapsedTimer audience;
    audience.start();
    double offset = 0;
    QTimer clock;
    connect(&clock, &QTimer::timeout, &view, [&] { view.setPosition(offset + audience.elapsed() / 1000.); });
    clock.start(40);
    QTRY_VERIFY_WITH_TIMEOUT(view.atEnd(), 6000);
    QTest::qWait(1000);
    const int seeks = view.seeks();
    QTest::qWait(500);
    QCOMPARE(view.seeks(), seeks); // Nothing to chase past the last frame.
    audience.restart();
    offset = .2;
    QTRY_VERIFY_WITH_TIMEOUT(!view.atEnd(), 2000);
    QTest::qWait(200);
    const int frames = view.framesShown();
    QTest::qWait(700);
    QVERIFY2(view.framesShown() - frames > 10, qPrintable(QString::number(view.framesShown() - frames)));
  }
  // Closed, but still finishing copies: nothing may reach the audience.
  void windowlessBeamKeepsOutputClosed() {
    Backend b(dir.filePath("windowless.json"), true);
    b.addFiles({QUrl::fromLocalFile(video)});
    Mpris mpris(&b, "org.mpris.MediaPlayer2.beamwindowless");
    auto *player = mpris.findChild<MprisPlayer *>();
    auto *control = mpris.findChild<BeamControl *>();
    QVERIFY(player && control);
    connect(&mpris, &Mpris::raiseRequested, &b, &Backend::reclaimOutput);
    connect(&mpris, &Mpris::filesReceived, &b, &Backend::addFiles);
    const QStringList files{QUrl::fromLocalFile(castVideo).toString()};
    b.setPreviewEnabled(true);
    QVERIFY(control->Reopen({})); // A second launch only raises the window.
    QCOMPARE(b.count(), 1);
    b.releaseOutput();
    QVERIFY(!player->canPlay() && !player->canNext());
    player->PlayPause();
    player->OpenUri(files[0]);
    b.project();
    QTest::qWait(100);
    QVERIFY(!b.projecting() && b.count() == 1);
    QVERIFY(control->Reopen(files));
    QCOMPARE(b.count(), 2);
    QVERIFY(player->canPlay() && b.previewEnabled());
    b.play(0);
    QTRY_VERIFY_WITH_TIMEOUT(b.ready() && b.mediaActive(), 6000);
  }
  void embeddedTitles() {
    const QString tagged = dir.filePath("raw_name_r720P.mp4");
    QProcess ff;
    ff.start("ffmpeg", {"-v", "error", "-i", castVideo, "-c", "copy",
                        "-metadata", "title=  128. Título de\nprueba  ", "-y", tagged});
    QVERIFY(ff.waitForFinished(15000));
    QCOMPARE(ff.exitCode(), 0);
    Backend b(dir.filePath("titles.json"), true);
    b.addFiles({QUrl::fromLocalFile(tagged), QUrl::fromLocalFile(castVideo)});
    QTRY_COMPARE_WITH_TIMEOUT(b.mediaTitle(0), QString("128. Título de prueba"), 6000);
    QCOMPARE(b.playlist()[0].toMap()["title"].toString(), b.mediaTitle(0));
    QCOMPARE(b.mediaTitle(1), QString("Cast ready")); // No tag: the file name.
    b.cue(0);
    b.relinkCue(QUrl::fromLocalFile(castVideo));
    QCOMPARE(b.mediaTitle(0), QString("Cast ready"));
  }
  void dragReordering() {
    Backend b(dir.filePath("drag.json"), true);
    Theme theme(dir.path());
    Translator translator(dir.filePath("nonexistent"));
    QList<QUrl> urls;
    for (int i = 0; i < 20; ++i)
      urls << QUrl::fromLocalFile(video);
    b.addFiles(urls);
    QTRY_VERIFY_WITH_TIMEOUT(b.playlist().last().toMap()["duration"].toDouble() > 0, 10000);
    qmlRegisterType<MpvView>("Beam", 1, 0, "MpvView");
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("backend", &b);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.load(QUrl("qrc:/Main.qml"));
    auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    QVERIFY(w);
    QTest::qWait(200);
    auto *queue = findItem(w->contentItem(), "queue");
    QVERIFY(queue);
    auto ids = [&] {
      QStringList out;
      for (int i = 0; i < b.count(); ++i)
        out << b.mediaId(i);
      return out;
    };
    auto at = [&](int row) {
      auto *item = findItem(w->contentItem(), "cueRow" + QString::number(row));
      return item->mapToScene(QPointF(120, item->height() / 2)).toPoint();
    };
    auto drag = [&](QPoint from, QPoint to) {
      QTest::mousePress(w, Qt::LeftButton, Qt::NoModifier, from);
      for (int i = 1; i <= 8; ++i)
        QTest::mouseMove(w, from + (to - from) * i / 8, 10);
    };
    const int cue = b.cueIndex();
    QStringList expected = ids();
    // From the title, not only the number: row 1 down to row 4.
    // Fixed points: the rows themselves move aside during the drag.
    const QPoint first = at(0), fourth = at(3);
    drag(first, fourth);
    QTest::qWait(250);
    QVERIFY(queue->property("dragging").toBool());
    QCOMPARE(queue->property("dragTo").toInt(), 3);
    QCOMPARE(ids(), expected); // Nothing changes before the drop.
    // News about files, such as a finished probe or copy, keeps the drag alive.
    b.m_queue.items[5].title = "Probed meanwhile";
    emit b.playlistChanged();
    QTest::qWait(50);
    QVERIFY(queue->property("dragging").toBool());
    QTest::mouseRelease(w, Qt::LeftButton, Qt::NoModifier, fourth);
    expected.move(0, 3);
    QTRY_COMPARE(ids(), expected);
    QTRY_VERIFY(!queue->property("dragging").toBool());
    QCOMPARE(b.cueIndex(), cue + 3); // Same item, new place; a drag is no click.
    // A row added elsewhere ends the drag instead of moving the wrong one.
    drag(first, fourth);
    b.remove(19);
    QVERIFY(!queue->property("dragging").toBool());
    QTest::mouseRelease(w, Qt::LeftButton, Qt::NoModifier, fourth);
    b.addFiles({QUrl::fromLocalFile(video)});
    expected = ids();
    QTRY_VERIFY_WITH_TIMEOUT(b.playlist().last().toMap()["duration"].toDouble() > 0, 5000);
    QTest::qWait(100);
    // Escape abandons the drag and must not stop what the audience sees.
    b.play(0);
    QTRY_VERIFY_WITH_TIMEOUT(b.ready() && b.mediaActive(), 6000);
    const QPoint from = at(1), to = at(4);
    drag(from, to);
    QTest::keyClick(w, Qt::Key_Escape);
    QVERIFY(!queue->property("dragging").toBool());
    QVERIFY(b.mediaActive());
    QTest::mouseRelease(w, Qt::LeftButton, Qt::NoModifier, to);
    QTest::qWait(200);
    QCOMPARE(ids(), expected);
    // Holding a row at the bottom edge scrolls to the rest of the list.
    const QPoint edge(at(1).x(), queue->mapToScene(QPointF(0, queue->height() - 3)).toPoint().y());
    drag(at(1), edge);
    QTRY_VERIFY_WITH_TIMEOUT(queue->property("dragTo").toInt() == 19 &&
                                 queue->property("atYEnd").toBool(), 6000);
    QTest::mouseRelease(w, Qt::LeftButton, Qt::NoModifier, edge);
    expected.move(1, 19);
    QTRY_COMPARE(ids(), expected);
    QVERIFY(queue->property("contentY").toDouble() > 100); // Stays where it was dropped.
    QTest::mouseClick(w, Qt::LeftButton, Qt::NoModifier, at(18));
    QTRY_COMPARE(b.cueIndex(), 18);
  }
  void previewsAndDisplayRecovery() {
    Backend b(dir.filePath("preview.json"), true);
    b.addFiles({QUrl::fromLocalFile(multi)});
    b.setPreviewEnabled(true);
    QTRY_VERIFY_WITH_TIMEOUT(!b.cuePreview().isEmpty(), 6000);
    const QString originalPreview = b.cuePreview();
    b.relinkCue(QUrl::fromLocalFile(video));
    QVERIFY(b.cuePreview().isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(!b.cuePreview().isEmpty(), 6000);
    QVERIFY(b.cuePreview() != originalPreview);
    b.remove(0);
    QVERIFY(b.cuePreview().isEmpty());
    QTest::qWait(250);
    QVERIFY(b.cuePreview().isEmpty());
    b.addFiles({QUrl::fromLocalFile(multi)});
    QTRY_VERIFY_WITH_TIMEOUT(!b.cuePreview().isEmpty(), 6000);
    b.play(0, true);
    QTRY_VERIFY_WITH_TIMEOUT(b.duration() > 5, 6000);
    b.setPreviewEnabled(false);
    QCOMPARE(b.m_cueProcess.state(), QProcess::NotRunning);
    QVERIFY(b.cuePreview().isEmpty());
    b.updateScreens({"DEMO-1", "DEMO-2"}, {"Demo one", "Demo two"});
    b.endProjection();
    b.setScreen("DEMO-2");
    b.project();
    QTRY_VERIFY(b.ready());
    b.testPattern();
    QVERIFY(b.testing());
    b.stop();
    QVERIFY(!b.testing());
    b.updateScreens({"DEMO-1"}, {"Demo one"});
    QVERIFY(!b.projecting());
    QCOMPARE(b.screen(), QString("DEMO-2"));
    b.updateScreens({"DEMO-1", "DEMO-2"}, {"Demo one", "Demo two"});
    QCOMPARE(b.screen(), QString("DEMO-2"));
    QVERIFY(!b.projecting());
    b.identifyDisplays();
    QCOMPARE(b.m_identify.size(), 2);
    for (int i = 0; i < b.m_identify.size(); ++i) {
      auto *process = b.m_identify[i];
      QVERIFY(process->waitForStarted(3000));
      QVERIFY(process->arguments().contains("--fs-screen-name=DEMO-" + QString::number(i + 1)));
      QVERIFY(process->arguments().contains("--screen-name=DEMO-" + QString::number(i + 1)));
    }
    QVERIFY(b.m_identifyTimer.isActive());
    b.dismissIdentify();
    QVERIFY(b.m_identify.isEmpty());
    QVERIFY(!b.m_identifyTimer.isActive());
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
  }
  void damagedSessionIsKept() {
    const QString state = dir.filePath("damaged.json");
    {
      Backend b(state, true);
      b.addFiles({QUrl::fromLocalFile(video)});
    }
    const QByteArray whole = contents(state);
    QVERIFY(write(state, whole.first(whole.size() - 30))); // Power lost mid-write.
    {
      Backend b(state, true);
      QCOMPARE(b.count(), 0);
      QVERIFY(!b.error().isEmpty());
      b.setVolume(33);
    }
    const auto kept = QDir(dir.path()).entryList({"damaged.json.damaged-*"});
    QCOMPARE(kept.size(), 1);
    QCOMPARE(contents(dir.filePath(kept[0])), whole.first(whole.size() - 30));
    QCOMPARE(Backend(state, true).volume(), 33);
  }
  // Every change of the playlist must reach a view through the model's own
  // signals; Qt's tester aborts on any that does not add up.
  void playlistModel() {
    Backend b(dir.filePath("model.json"), true);
    QAbstractItemModelTester tester(&b.m_queue, QAbstractItemModelTester::FailureReportingMode::QtTest);
    QList<QUrl> urls(12, QUrl::fromLocalFile(video));
    b.addFiles(urls);
    const auto title = [&](int i) { return b.m_queue.data(b.m_queue.index(i), Qt::DisplayRole).toString(); };
    QCOMPARE(b.m_queue.rowCount(), 12);
    QCOMPARE(title(3), QFileInfo(video).completeBaseName());
    const QString first = b.mediaId(0), last = b.mediaId(11);
    b.move(0, 11);
    b.move(10, 0);
    QCOMPARE(b.mediaId(11), first);
    QCOMPARE(b.mediaId(0), last);
    b.remove(5);
    b.cue(2);
    b.relinkCue(QUrl::fromLocalFile(multi));
    QCOMPARE(title(2), QFileInfo(multi).completeBaseName());
    QTRY_VERIFY_WITH_TIMEOUT(b.m_queue.items[2].tracks.size() == 3, 5000);
    b.shuffle();
    QVERIFY(b.savePlaylist(dir.filePath("model.beam")));
    while (b.count())
      b.remove(0);
    QVERIFY(b.loadPlaylist(dir.filePath("model.beam"), true));
    QCOMPARE(b.m_queue.rowCount(), 11);
  }
  // What ffprobe said is remembered; a changed file is asked about again.
  void mediaInfoIsRemembered() {
    const QString state = dir.filePath("known.json"), file = dir.filePath("known.mkv");
    QVERIFY(QFile::copy(multi, file));
    {
      Backend b(state, true);
      b.addFiles({QUrl::fromLocalFile(file)});
      QTRY_COMPARE_WITH_TIMEOUT(b.m_queue.items[0].tracks.size(), 3, 5000);
    }
    {
      Backend b(state, true);
      QCOMPARE(b.m_queue.items[0].tracks.size(), 3); // At once: nothing was probed.
      QVERIFY(b.m_queue.items[0].duration > 5);
    }
    QVERIFY(QFile::remove(file) && QFile::copy(video, file));
    Backend b(state, true);
    QTRY_COMPARE_WITH_TIMEOUT(b.m_queue.items[0].tracks.size(), 0, 5000);
  }
  void playlistFilesFromElsewhere() {
    QVERIFY(QDir(dir.path()).mkpath("m3u"));
    const QString colon = dir.filePath("m3u/Movie: part one.mkv"),
                  odd = dir.filePath("m3u/a#1 50%.mkv"), list = dir.filePath("m3u/list.m3u8");
    QVERIFY(QFile::copy(multi, colon) && QFile::copy(multi, odd));
    Backend b(dir.filePath("elsewhere.json"), true);
    QVERIFY(write(list, "#EXTM3U\r\nMovie: part one.mkv\r\n" +
                            QUrl::fromLocalFile(odd).toEncoded() + "\n"));
    QVERIFY(b.loadPlaylist(list, true));
    QCOMPARE(b.count(), 2);
    QCOMPARE(b.m_queue.items[0].path, colon);
    QCOMPARE(b.m_queue.items[1].path, odd);
    // A list without anything to play must not replace the one on screen.
    for (const auto &text : {"https://example.com/a.mp4\n", "#EXTM3U\n\n", ""}) {
      QVERIFY(write(list, text));
      QVERIFY(!b.loadPlaylist(list, true));
      QCOMPARE(b.count(), 2);
    }
    // A shared playlist may not smuggle options into a player: this one used to
    // make the private preview overwrite any file it named.
    const QString victim = dir.filePath("victim.txt"), evil = dir.filePath("evil.beam");
    QVERIFY(write(victim, "precious"));
    QVERIFY(write(evil, QJsonDocument(QJsonObject{
                            {"format", "beam-playlist"},
                            {"version", 2},
                            {"items", QJsonArray{QJsonObject{
                                          {"path", multi},
                                          {"start", -5},
                                          {"volume", 900},
                                          {"aspect", "4:3,log-file=" + victim},
                                          {"audio", "1,log-file=" + victim},
                                          {"subtitle", "no,log-file=" + victim}}}}})
                            .toJson()));
    QVERIFY(b.loadPlaylist(evil, true));
    const auto &item = b.m_queue.items[0];
    QCOMPARE(item.subtitle, QString("no"));
    QCOMPARE(item.audio, QString("auto"));
    QCOMPARE(item.aspect, QString("preserve"));
    QCOMPARE(item.volume, 100);
    QCOMPARE(item.start, 0.);
    // Not even if one gets past the checks.
    MpvView view;
    view.setSize(QSizeF(320, 180));
    view.setSubtitle("no,log-file=" + victim);
    view.setSource(multi);
    QTRY_VERIFY_WITH_TIMEOUT(view.hasFrame() || view.failed(), 6000);
    QCOMPARE(contents(victim), QByteArray("precious"));
    // Dropped or opened from the file manager, a playlist replaces the list; it
    // does not become a row in it. Unsaved work is asked about first.
    QVERIFY(b.savePlaylist(dir.filePath("dropped.beam")));
    b.addFiles({QUrl::fromLocalFile("/nonexistent.mp4")});
    QVERIFY(!b.dirty()); // Nothing was added.
    b.addFiles({QUrl::fromLocalFile(video)});
    QVERIFY(b.dirty() && b.count() == 2);
    QSignalSpy asked(&b, &Backend::discardNeeded);
    b.addFiles({QUrl::fromLocalFile(dir.filePath("dropped.beam"))});
    QCOMPARE(asked.count(), 1);
    QCOMPARE(b.count(), 2);
    b.openWaiting();
    QCOMPARE(b.count(), 1);
    QVERIFY(!b.dirty());
    // Saving over one of the videos would destroy it.
    const auto size = QFileInfo(multi).size();
    QVERIFY(!b.savePlaylist(multi));
    QCOMPARE(QFileInfo(multi).size(), size);
  }
  void filePicker() {
    Backend b(dir.filePath("picker.json"), true);
    FakePortal portal;
    QVERIFY(portal.bus.registerObject("/org/freedesktop/portal/desktop", &portal, QDBusConnection::ExportAllSlots));
    QVERIFY(portal.bus.registerService("org.freedesktop.portal.Desktop"));
    b.chooseFiles();
    b.chooseFiles(); // A double click opens one picker.
    QTRY_COMPARE(portal.asked.size(), 1);
    QVERIFY(portal.options["multiple"].toBool());
    portal.answer({video, multi});
    QTRY_COMPARE(b.count(), 2);
    QCOMPARE(b.m_queue.items[1].path, multi); // Spaces and accents survive.
    b.choosePlaylist("save");
    QTRY_COMPARE(portal.asked, QStringList({"open", "save"}));
    portal.answer({}, 1); // Cancelled.
    QTest::qWait(50);
    QVERIFY(b.dirty());
    b.choosePlaylist("save");
    QTRY_COMPARE(portal.asked.size(), 3);
    portal.answer({dir.filePath("Festival 2.5")});
    QTRY_VERIFY(!b.dirty());
    QVERIFY(QFile::exists(dir.filePath("Festival 2.5.beam")) && !QFile::exists(dir.filePath("Festival 2.5")));
    // A picker that never answers does not disable the buttons for good, and
    // its late answer is ignored.
    b.choosePlaylist("open");
    QTRY_COMPARE(portal.asked.size(), 4);
    const QString lost = portal.request;
    QTest::qWait(1050);
    b.choosePlaylist("image");
    QTRY_COMPARE(portal.asked.size(), 5);
    const QString live = std::exchange(portal.request, lost);
    portal.answer({"/nonexistent.beam"});
    QTest::qWait(100);
    QVERIFY(b.error().isEmpty());
    portal.request = live;
    const QString still = dir.filePath("standby #1.png");
    QImage image(16, 9, QImage::Format_RGB32);
    image.fill(Qt::blue);
    QVERIFY(image.save(still));
    portal.answer({still});
    QTRY_COMPARE(b.placeholder(), still);
  }
  // An operator acts while old news is still on the wire: the end of the last
  // video must not stop the one just started, nor may quick seeks be lost.
  void lateNewsAndQuickHands() {
    const QString brief = dir.filePath("brief.mkv");
    QProcess ff;
    ff.start("ffmpeg", {"-v", "error", "-i", multi, "-map", "0:v", "-t", "1", "-c", "copy", "-y", brief});
    QVERIFY(ff.waitForFinished(15000) && ff.exitCode() == 0);
    Backend b(dir.filePath("late.json"), true);
    b.addFiles({QUrl::fromLocalFile(brief), QUrl::fromLocalFile(multi)});
    b.project();
    QTRY_VERIFY_WITH_TIMEOUT(b.ready(), 6000);
    int tried = 0;
    for (int i = 0; i < 8; ++i) {
      b.play(0);
      QTRY_VERIFY_WITH_TIMEOUT(b.duration() > .5 && b.duration() < 2, 3000);
      b.seek(.95);
      b.m_socket.flush();
      QThread::msleep(60 + i * 15); // Busy interface; the end is waiting to be read.
      if (!b.mediaActive())
        continue;
      ++tried;
      b.play(1);
      QTest::qWait(200);
      QVERIFY(b.mediaActive() && b.current() == 1);
    }
    QVERIFY(tried > 4);
    b.play(1, true);
    QTRY_VERIFY_WITH_TIMEOUT(b.duration() > 5, 3000);
    for (int i = 0; i < 4; ++i)
      b.seekBy(1);
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(property(b, "time-pos").toDouble() - 4) < .2, 2000);
    QVERIFY(qAbs(b.position() - 4) < .2);
  }
  void playFailureIsNotLeftArmed() {
    Backend b(dir.filePath("armed.json"), false);
    b.addFiles({QUrl::fromLocalFile(video)});
    b.updateScreens({"DEMO-1"}, {"Demo one"});
    b.m_screen = "GONE";
    b.play(0);
    QVERIFY(!b.projecting() && !b.error().isEmpty());
    QVERIFY(b.m_pendingId.isEmpty()); // Or the next Start projection would play it.
  }
  void autoNextSkipsWhatCannotPlay() {
    const QString broken = dir.filePath("broken.mp4");
    QVERIFY(write(broken, QByteArray(4096, 'x')));
    Backend b(dir.filePath("skip.json"), true);
    b.addFiles({QUrl::fromLocalFile(broken), QUrl::fromLocalFile(broken), QUrl::fromLocalFile(multi)});
    b.setContinuous(true);
    b.setRepeat(true);
    b.play(2);
    QTRY_VERIFY_WITH_TIMEOUT(b.m_loaded && b.duration() > 5, 6000);
    b.seek(b.duration() - .1);
    // Round past both broken files and back to the only one that plays.
    QTRY_VERIFY_WITH_TIMEOUT(b.current() == 2 && b.duration() > 5 && b.position() < 3 && !b.error().isEmpty(), 8000);
    QVERIFY(b.mediaActive());
    // Nothing playable at all ends in standby, not in an endless loop.
    QVERIFY(write(dir.filePath("gone.mkv"), contents(multi)));
    b.stop();
    b.cue(2);
    b.relinkCue(QUrl::fromLocalFile(dir.filePath("gone.mkv")));
    b.play(2);
    QTRY_VERIFY_WITH_TIMEOUT(b.m_loaded && b.duration() > 5, 6000);
    QVERIFY(QFile::remove(dir.filePath("gone.mkv")));
    b.seek(b.duration() - .1);
    QTRY_VERIFY_WITH_TIMEOUT(!b.mediaActive() && b.projecting(), 8000);
    QTest::qWait(300);
    QVERIFY(!b.mediaActive());
    // One the operator picks by hand is reported and not quietly replaced.
    b.dismissError();
    b.play(0);
    QTRY_VERIFY_WITH_TIMEOUT(!b.mediaActive() && !b.error().isEmpty(), 6000);
    QCOMPARE(b.current(), 0);
    // Next and Previous get past a file that is gone.
    b.addFiles({QUrl::fromLocalFile(video)});
    b.play(1);
    b.next();
    QCOMPARE(b.current(), 3);
    b.previous();
    QCOMPARE(b.current(), 1);
  }
  void crashedOutputReopens() {
    Backend b(dir.filePath("crash.json"), true);
    b.addFiles({QUrl::fromLocalFile(multi)});
    b.project();
    QTRY_VERIFY_WITH_TIMEOUT(b.ready(), 6000);
    // A player that dies while starting would only die again.
    b.m_process.kill();
    QTRY_VERIFY_WITH_TIMEOUT(!b.projecting(), 3000);
    QVERIFY(!b.error().isEmpty());
    b.dismissError();
    b.project();
    QTRY_VERIFY_WITH_TIMEOUT(b.ready(), 6000);
    QTest::qWait(5100);
    b.play(0, true);
    QTRY_VERIFY_WITH_TIMEOUT(b.duration() > 5, 6000);
    b.seek(3);
    b.setBlackout(true);
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(property(b, "time-pos").toDouble() - 3) < .2, 2000);
    const auto pid = b.m_process.processId();
    b.m_process.kill();
    QTRY_VERIFY_WITH_TIMEOUT(b.m_process.processId() != pid && b.ready() && b.duration() > 5, 6000);
    QVERIFY(b.mediaActive() && !b.playing() && b.blackout() && !b.error().isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(property(b, "time-pos").toDouble() - 3) < .3, 3000);
    QCOMPARE(property(b, "pause").toBool(), true);
    // Playing without sound is not left for the audience to notice.
    b.dismissError();
    b.playerSaid("[ffmpeg/video] h264: some harmless complaint\n");
    QVERIFY(b.error().isEmpty());
    b.playerSaid("[ao] Failed to initialize audio driver 'x'\nCould not open/initialize ");
    b.playerSaid("audio device -> no sound.\n");
    QVERIFY(!b.error().isEmpty());
    // Ending on purpose stays ended.
    b.endProjection();
    QTest::qWait(300);
    QVERIFY(!b.projecting());
  }
  void frozenOutputIsReported() {
    Backend b(dir.filePath("frozen.json"), true);
    b.project();
    QTRY_VERIFY_WITH_TIMEOUT(b.ready(), 6000);
    b.m_healthTimer.setInterval(50);
    QTest::qWait(500);
    QVERIFY(b.error().isEmpty());
    ::kill(b.m_process.processId(), SIGSTOP);
    QTRY_VERIFY_WITH_TIMEOUT(!b.error().isEmpty(), 3000);
    ::kill(b.m_process.processId(), SIGCONT);
    QTRY_VERIFY_WITH_TIMEOUT(!b.m_unresponsive, 3000);
    ::kill(b.m_process.processId(), SIGSTOP);
    QElapsedTimer timer;
    timer.start();
    b.endProjection(); // Even a stuck player leaves the audience display.
    QVERIFY(!b.projecting());
    QVERIFY(timer.elapsed() < 3000);
  }
  void disconnectingDoesNotBlock() {
    const QByteArray original = qgetenv("BEAM_CAST_PYTHON");
    const auto restore = qScopeGuard([original] {
      if (original.isNull()) qunsetenv("BEAM_CAST_PYTHON");
      else qputenv("BEAM_CAST_PYTHON", original);
    });
    qputenv("BEAM_CAST_PYTHON", QFINDTESTDATA("fake_cast.py").toUtf8());
    CastOutput output;
    QSignalSpy errors(&output, &OutputDriver::failed);
    output.open("slow-goodbye");
    QTRY_VERIFY_WITH_TIMEOUT(output.ready(), 3000);
    QElapsedTimer timer;
    timer.start();
    output.close();
    QVERIFY(timer.elapsed() < 100);
    QVERIFY(!output.active());
    // The next connection waits until the old one has let go of the port.
    output.open("test-receiver");
    QVERIFY(output.active());
    QTRY_VERIFY_WITH_TIMEOUT(output.ready(), 4000);
    QVERIFY(timer.elapsed() > 600);
    QVERIFY(errors.isEmpty());
  }
  void controlsDuringPlayback() {
    Backend b(dir.filePath("controls.json"), true);
    const QString special = dir.filePath("50% off #1.png");
    QImage green(64, 36, QImage::Format_RGB32);
    green.fill(Qt::green);
    QVERIFY(green.save(special));
    b.setPlaceholder(QUrl::fromLocalFile(special));
    b.addFiles({QUrl::fromLocalFile(multi), QUrl::fromLocalFile(video)});
    QTRY_VERIFY_WITH_TIMEOUT(b.m_queue.items[1].duration > 0, 5000);
    b.setSpeed(.25);
    Ui ui(b, dir.path());
    auto *w = ui.window;
    QVERIFY(w);
    auto *root = w->contentItem();
    b.project();
    auto *output = findItem(root, "output");
    QVERIFY(output);
    QTRY_VERIFY_WITH_TIMEOUT(output->property("hasPicture").toBool(), 6000);
    b.play(0);
    QTRY_VERIFY_WITH_TIMEOUT(b.duration() > 5, 6000);
    // Escape closes what is open; only then does it stop the show.
    auto *settings = w->findChild<QObject *>("settings");
    QVERIFY(settings);
    QMetaObject::invokeMethod(settings, "open");
    QTRY_VERIFY(settings->property("opened").toBool());
    QTest::keyClick(w, Qt::Key_Escape);
    QTRY_VERIFY(!settings->property("visible").toBool());
    QVERIFY(b.mediaActive());
    auto *speed = findItem(root, "speed");
    QVERIFY(speed);
    QTest::mouseClick(w, Qt::LeftButton, Qt::NoModifier, centre(speed));
    auto *menu = speed->property("popup").value<QObject *>();
    QTRY_VERIFY(menu->property("visible").toBool());
    QTest::keyClick(w, Qt::Key_Escape); // Even while it is still opening.
    QTRY_VERIFY(!menu->property("visible").toBool());
    QVERIFY(b.mediaActive());
    // Typing a start time leaves the show's own keys alone.
    auto *start = findItem(root, "cueStart");
    QVERIFY(start);
    QTest::mouseClick(w, Qt::LeftButton, Qt::NoModifier, centre(start));
    QVERIFY(start->hasActiveFocus());
    QTest::keyClick(w, Qt::Key_A, Qt::ControlModifier);
    for (const char key : QByteArray("1.5"))
      QTest::keyClick(w, key);
    QTest::keyClick(w, Qt::Key_B);
    QVERIFY(b.blackout());
    QTest::keyClick(w, Qt::Key_B);
    QVERIFY(!b.blackout());
    QCOMPARE(start->property("text").toString(), QString("1.5"));
    QTest::keyClick(w, Qt::Key_Return);
    QCOMPARE(b.cueItem()["start"].toDouble(), 1.5);
    QVERIFY(!start->hasActiveFocus());
    // Escape abandons what was typed; it does not stop the video.
    QTest::mouseClick(w, Qt::LeftButton, Qt::NoModifier, centre(start));
    QTest::keyClick(w, '9');
    QTest::keyClick(w, Qt::Key_Escape);
    QVERIFY(!start->hasActiveFocus() && b.mediaActive());
    QCOMPARE(b.cueItem()["start"].toDouble(), 1.5);
    QCOMPARE(start->property("text").toString(), QString("1.5"));
    // News about a file between press and release does not swallow the click.
    const QPoint row = centre(findItem(root, "cueRow1"));
    QTest::mousePress(w, Qt::LeftButton, Qt::NoModifier, row);
    b.m_queue.items[0].title = "News";
    b.m_queue.touch(0);
    emit b.m_queue.itemChanged(b.mediaId(0));
    QTest::qWait(60);
    QTest::mouseRelease(w, Qt::LeftButton, Qt::NoModifier, row);
    QTRY_COMPARE(b.cueIndex(), 1);
    // While held, the timeline follows the hand and not the clock.
    auto *timeline = findItem(root, "timeline");
    QVERIFY(timeline && timeline->isEnabled());
    const QPoint middle = centre(timeline);
    QTest::mousePress(w, Qt::LeftButton, Qt::NoModifier, middle - QPoint(40, 0));
    for (int x = 32; x >= 0; x -= 8)
      QTest::mouseMove(w, middle - QPoint(x, 0), 10);
    const double held = timeline->property("value").toDouble();
    QVERIFY(held > 2);
    QTest::qWait(300);
    QCOMPARE(timeline->property("value").toDouble(), held);
    QTest::mouseRelease(w, Qt::LeftButton, Qt::NoModifier, middle);
    QTRY_VERIFY_WITH_TIMEOUT(b.position() > held - .2, 2000);
    // If the next video starts meanwhile, letting go leaves that one alone.
    QTest::mousePress(w, Qt::LeftButton, Qt::NoModifier, middle + QPoint(40, 0));
    b.play(0);
    QTest::mouseRelease(w, Qt::LeftButton, Qt::NoModifier, middle + QPoint(40, 0));
    QTRY_VERIFY_WITH_TIMEOUT(b.duration() > 5, 3000);
    QTest::qWait(200);
    QVERIFY2(b.position() < 2.5, qPrintable(QString::number(b.position())));
  }
  // Hyprland announces a reloaded config; nothing is asked on a timer.
  void hyprlandOptionsFollowItsEvents() {
    const QString socket = dir.filePath("events.sock"), answers = dir.filePath("answers"),
                  hyprctl = dir.filePath("hyprctl"), asked = dir.filePath("asked");
    QLocalServer server;
    QVERIFY(server.listen(socket));
    QVERIFY(write(answers, "{\"option\":\"decoration:rounding\",\"int\":0}\n\n{\"option\":\"animations:enabled\",\"bool\":true}\n"));
    QVERIFY(write(hyprctl, "#!/bin/sh\necho x >> '" + asked.toUtf8() + "'\ncat '" + answers.toUtf8() + "'\n"));
    QVERIFY(QFile::setPermissions(hyprctl, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    // Themes are watched from the folder above; keep unrelated files out of both.
    QVERIFY(QDir(dir.path()).mkpath("quiet/current"));
    Theme theme(dir.filePath("quiet/current"), nullptr, hyprctl, socket);
    QTRY_VERIFY(server.hasPendingConnections());
    auto *hyprland = server.nextPendingConnection();
    qsizetype before = -1;
    while (before != contents(asked).size()) { // Starting up asks once or twice.
      before = contents(asked).size();
      QTest::qWait(400);
    }
    QCOMPARE(theme.radius(), 0);
    QVERIFY(write(answers, "{\"option\":\"decoration:rounding\",\"int\":8}\n\n{\"option\":\"animations:enabled\",\"bool\":false}\n"));
    hyprland->write("workspace>>2\nactivewindow>>foot,shell\n");
    hyprland->flush();
    QTest::qWait(300);
    QCOMPARE(contents(asked).size(), before);
    hyprland->write("configrelo");
    hyprland->flush();
    QTest::qWait(30);
    hyprland->write("aded>>\n");
    hyprland->flush();
    QTRY_COMPARE(theme.radius(), 8);
    QVERIFY(!theme.animations());
  }
  void themeAndLanguage() {
    Theme t(dir.path());
    QCOMPARE(t.accent(), QString("#FFD60A"));
    QDir(dir.path()).mkpath("theme");
    QFile colors(dir.filePath("theme/colors.toml"));
    QVERIFY(colors.open(QIODevice::WriteOnly));
    colors.write("accent = \"#112233\"\n");
    colors.close();
    Theme dark(dir.path());
    QCOMPARE(dark.accent(), QString("#112233"));
    QCOMPARE(dark.accentForeground(), QString("white"));
    QCOMPARE(dark.colors().value("foreground").toString(), QString("#eeeeef"));
    QVERIFY(colors.open(QIODevice::WriteOnly | QIODevice::Truncate));
    colors.write(
        "mode = \"light\"\naccent = \"#123456\"\nbackground = "
        "\"#eff1f5\"\nforeground = \"#4c4f69\"\nselection = \"#ccd0da\"\n");
    colors.close();
    QTRY_VERIFY(dark.light());
    QCOMPARE(dark.colors().value("background").toString(), QString("#eff1f5"));
    QCOMPARE(dark.colors().value("selection").toString(), QString("#ccd0da"));
    QCOMPARE(dark.accent(), QString("#123456"));
    QFile shell(dir.filePath("theme/shell.toml"));
    QVERIFY(shell.open(QIODevice::WriteOnly));
    shell.write("[font]\nbase-size = 13\n");
    shell.close();
    QTRY_COMPARE(dark.fontSize(), 13);
    QFile lang(dir.filePath("language"));
    QVERIFY(lang.open(QIODevice::WriteOnly));
    lang.write("da\n");
    lang.close();
    QFile catalog(dir.filePath("da.json"));
    QVERIFY(catalog.open(QIODevice::WriteOnly));
    catalog.write("{\"Playlist\":\"Afspilningsliste\"}");
    catalog.close();
    Translator tr(dir.filePath("language"), dir.path());
    QCOMPARE(tr.language(), QString("da"));
    QCOMPARE(tr.translate("Main", "Playlist"), QString("Afspilningsliste"));
  }
  void languageRules() {
    // Each language counts in its own way, and capitals and joined letters differ.
    const auto language = [&](const QByteArray &code) {
      QVERIFY(write(dir.filePath("rules"), code + "\n"));
    };
    language("tr");
    Translator tr(dir.filePath("rules"));
    QCOMPARE(tr.upper("Çıkış listesi"), QString("ÇIKIŞ LİSTESİ"));
    QVERIFY(!tr.joined());
    language("ar");
    QTRY_COMPARE(tr.language(), QString("ar"));
    QVERIFY(tr.joined());
    QCOMPARE(QGuiApplication::layoutDirection(), Qt::RightToLeft);
    language("es-MX"); // Omarchy's Spanish; the catalog serves all of them.
    QTRY_COMPARE(tr.language(), QString("es-MX"));
    QCOMPARE(tr.translate("Main", "Settings"), QString("Configuración"));
    QCOMPARE(QGuiApplication::layoutDirection(), Qt::LeftToRight);
    language("en");
    QTRY_COMPARE(tr.language(), QString("en"));
    // A sentence that opens with a name still runs from right to left.
    const QChar mark(0x200F);
    const QString arabic = QString::fromUtf8("لم يستجب");
    QCOMPARE(Translator::directed("mpv " + arabic), mark + ("mpv " + arabic));
    QCOMPARE(Translator::directed("%1 " + arabic), mark + ("%1 " + arabic));
    QCOMPARE(Translator::directed(arabic + " mpv"), arabic + " mpv");
    QCOMPARE(Translator::directed("mpv: %1"), QString("mpv: %1"));
  }
  // Every control shows all its words in every language, in the smallest window.
  void everyLanguageFits() {
    QFont font("monospace");
    font.setPixelSize(100);
    QVERIFY2(QFontMetricsF(font).horizontalAdvance('i') < 90,
             "There are no fonts, so every letter is a square; install the ones in .github/workflows/check.yml.");
    Backend b(dir.filePath("fits.json"), true);
    // Without animations, which would show the last language a little longer.
    const QString hyprctl = dir.filePath("still");
    QVERIFY(write(hyprctl, "#!/bin/sh\necho '{\"option\":\"animations:enabled\",\"bool\":false}'\n"));
    QVERIFY(QFile::setPermissions(hyprctl, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    Theme theme(dir.filePath("no-theme"), nullptr, hyprctl, dir.filePath("no-events"));
    QTRY_VERIFY(!theme.animations());
    const QString file = dir.filePath("fits");
    QVERIFY(write(file, "en\n"));
    Translator translator(file);
    QCoreApplication::installTranslator(&translator);
    const auto done = qScopeGuard([&] {
      QCoreApplication::removeTranslator(&translator);
      QLocale::setDefault(QLocale::c());
      QGuiApplication::setLayoutDirection(Qt::LeftToRight);
    });
    b.setPreviewEnabled(true);
    qmlRegisterType<MpvView>("Beam", 1, 0, "MpvView");
    QQmlApplicationEngine engine;
    connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("backend", &b);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.load(QUrl("qrc:/Main.qml"));
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
    QVERIFY(window);
    window->resize(620, 540);
    QStringList cut;
    const std::function<void(QQuickItem *, const QString &)> look = [&](QQuickItem *item, const QString &where) {
      if (!item->isVisible())
        return;
      const QString text = item->property("text").toString();
      if (item->inherits("QQuickText") && !text.isEmpty()) {
        const QRectF place = item->mapRectToScene(item->boundingRect());
        // Names of files and devices may end in an ellipsis; words on a control may not.
        const bool control = item->parentItem() && item->parentItem()->inherits("QQuickAbstractButton");
        const bool all = control || QStringList{"takeCaption", "slateTitle"}.contains(item->objectName());
        if (place.left() < -1 || place.right() > window->width() + 1 ||
            (all && (item->property("truncated").toBool() ||
                     item->property("contentWidth").toReal() > item->width() + 1)))
          cut << where + ": " + text;
      }
      for (auto *child : item->childItems())
        look(child, where);
    };
    // Whether each monitor's title, which fades from one text to the next, has the new one.
    const auto settled = [&] {
      for (const auto *title : window->findChildren<QQuickItem *>("slateTitle")) {
        const auto *well = title->parentItem();
        while (well && !well->property("slateTitle").isValid())
          well = well->parentItem();
        if (!well || well->property("slateTitle") != title->property("text"))
          return false;
      }
      return true;
    };
    QCOMPARE(window->findChildren<QQuickItem *>("slateTitle").size(), 2);
    const auto catalogs = QDir(":/i18n").entryList({"*.json"});
    QVERIFY(catalogs.size() > 2);
    const auto lookEverywhere = [&](const QString &mode, const QString &name) {
      auto *popup = window->findChild<QObject *>(name);
      if (popup) {
        QVERIFY(QMetaObject::invokeMethod(popup, "open"));
        QTRY_VERIFY(popup->property("opened").toBool());
      }
      // The language changes under the open window, as it does on the desktop.
      for (const auto &catalog : catalogs) {
        const QString code = QFileInfo(catalog).baseName();
        QVERIFY(write(file, code.toUtf8() + "\n"));
        QTRY_COMPARE(translator.language(), code);
        QTest::qWait(20);
        QTRY_VERIFY(settled());
        look(popup ? popup->property("contentItem").value<QQuickItem *>() : window->contentItem(),
             code + " " + mode + " " + name);
      }
      if (popup) {
        QVERIFY(QMetaObject::invokeMethod(popup, "close"));
        QTRY_VERIFY(!popup->property("visible").toBool());
      }
    };
    lookEverywhere("empty", "window");
    // MPEG-4 Part 2 needs a Chromecast copy, so everything about those shows too.
    b.addFiles({QUrl::fromLocalFile(video), QUrl::fromLocalFile(video)});
    b.cue(1);
    for (const QString mode : {"local", "chromecast"}) {
      b.setOutputMode(mode);
      b.dismissError();
      QTRY_VERIFY(mode == "local" || b.castPending());
      for (const QString name : {"window", "settings", "shortcuts", "discard"}) {
        lookEverywhere(mode, name);
        if (QTest::currentTestFailed())
          return;
      }
    }
    cut.removeDuplicates();
    QVERIFY2(cut.isEmpty(), qPrintable("does not fit:\n" + cut.join("\n")));
  }
  void qmlInteraction() {
    Backend b(dir.filePath("qml.json"),
              !qEnvironmentVariableIsSet("BEAM_LIVE_TEST"));
    Theme theme(dir.path());
    Translator translator(dir.filePath("nonexistent"));
    b.addFiles({QUrl::fromLocalFile(video), QUrl::fromLocalFile(video)});
    qmlRegisterType<MpvView>("Beam", 1, 0, "MpvView");
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("backend", &b);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.load(QUrl("qrc:/Main.qml"));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    QVERIFY(w);
    QTest::qWait(100);
    w->requestActivate();
    QTest::qWait(100);
    QTest::keyClick(w, Qt::Key_Space);
    QTRY_VERIFY_WITH_TIMEOUT(b.ready(), 6000);
    QTRY_VERIFY(b.mediaActive());
    QTest::keyClick(w, Qt::Key_S);
    QTRY_VERIFY(!b.mediaActive());
    QVERIFY(b.projecting());
    w->resize(620, 540);
    QTest::qWait(100);
    QVERIFY(!w->grabWindow().isNull());
    b.endProjection();
    auto *cueRow = findItem(w->contentItem(), "cueRow1");
    QVERIFY(cueRow);
    const QPoint cuePoint =
        cueRow->mapToScene(QPointF(cueRow->width() / 2, cueRow->height() / 2))
            .toPoint();
    QTest::mouseClick(w, Qt::LeftButton, Qt::NoModifier, cuePoint);
    QTRY_COMPARE(b.cueIndex(), 1);
    const QString second = b.mediaId(1);
    auto *handle = findItem(w->contentItem(), "reorder1");
    QVERIFY(handle);
    const QPoint source = handle->mapToScene(QPointF(10, 20)).toPoint();
    QTest::mousePress(w, Qt::LeftButton, Qt::NoModifier, source);
    QTest::mouseMove(w, source - QPoint(0, 44), 100);
    QTest::mouseRelease(w, Qt::LeftButton, Qt::NoModifier,
                        source - QPoint(0, 44));
    QTRY_COMPARE(b.mediaId(0), second);
    QCOMPARE(b.cueIndex(), 0);
    auto *settings = w->findChild<QObject *>("settings");
    QVERIFY(settings);
    QVERIFY(QMetaObject::invokeMethod(settings, "open"));
    QTest::qWait(200);
    auto *scroll = settings->findChild<QQuickItem *>("settingsScroll");
    QVERIFY(scroll);
    QVERIFY(scroll->width() > 300);
    QVERIFY(scroll->height() > 450);
    QVERIFY(QMetaObject::invokeMethod(settings, "close"));
    QTest::qWait(200);
    b.setPreviewEnabled(true);
    w->resize(800, 740);
    auto *roll = findItem(w->contentItem(), "rollCue");
    QVERIFY(roll);
    QTRY_VERIFY_WITH_TIMEOUT(roll->isEnabled(), 3000);
    QList<MpvView *> views;
    const std::function<void(QQuickItem *)> collect = [&](QQuickItem *item) {
      if (auto *view = qobject_cast<MpvView *>(item))
        views << view;
      for (auto *child : item->childItems())
        collect(child);
    };
    collect(w->contentItem());
    QCOMPARE(views.size(), 2);
    auto *cueView = views[0]->source().isEmpty() ? views[1] : views[0];
    QTRY_VERIFY_WITH_TIMEOUT(cueView->hasFrame(), 3000);
    QTest::mouseClick(w, Qt::LeftButton, Qt::NoModifier,
                      roll->mapToScene(QPointF(13, 13)).toPoint());
    QTRY_VERIFY_WITH_TIMEOUT(cueView->time() > .3, 3000);
    QVERIFY(!b.projecting()); // Private playback never reaches the audience.
    // Unsaved playlists never block quitting: the session already holds them.
    QVERIFY(b.dirty());
    QVERIFY(w->close());
    QTRY_VERIFY(!w->isVisible());
    b.flushSession();
    Backend reopened(b.m_stateFile, true);
    QCOMPARE(reopened.playlist().size(), b.playlist().size());
    QVERIFY(reopened.dirty());
  }
};
QTEST_MAIN(BeamTests)
#include "beam_tests.moc"
