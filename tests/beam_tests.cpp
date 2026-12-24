#include "backend.h"
#include "mpris.h"
#include "mpvview.h"
#include "theme.h"
#include "translator.h"
#include <QFile>
#include <QElapsedTimer>
#include <QImage>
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
#include <functional>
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
    // Playing an unprepared file never transcodes live: it starts preparing.
    b.play(1);
    QVERIFY(!b.error().isEmpty());
    QVERIFY(!b.mediaActive());
    QVERIFY(status(1) == "preparing" || status(1) == "queued");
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
    Backend reopened(state, true);
    QTRY_VERIFY_WITH_TIMEOUT(status(reopened) != "unknown", 5000);
    QVERIFY2(QStringList({"queued", "preparing", "ready"}).contains(status(reopened)),
             qPrintable(status(reopened)));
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
    const QString photo = dir.filePath("photo.jpeg");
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
    QVERIFY(!control->Reopen(files)); // Its window is open.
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
    QTRY_VERIFY_WITH_TIMEOUT(queue->property("dragTo").toInt() == 19, 6000);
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
    if (qEnvironmentVariableIsSet("BEAM_LIVE_TEST"))
      w->grabWindow().save(
          "/home/jeanc/Work/beam/.impeccable/review/live-test-desktop.png");
    QTest::keyClick(w, Qt::Key_Space);
    QTRY_VERIFY_WITH_TIMEOUT(b.ready(), 6000);
    QTRY_VERIFY(b.mediaActive());
    QTest::keyClick(w, Qt::Key_S);
    QTRY_VERIFY(!b.mediaActive());
    QVERIFY(b.projecting());
    w->resize(620, 540);
    QTest::qWait(100);
    QVERIFY(!w->grabWindow().isNull());
    if (qEnvironmentVariableIsSet("BEAM_LIVE_TEST"))
      w->grabWindow().save(
          "/home/jeanc/Work/beam/.impeccable/review/live-test-compact.png");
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
    Backend reopened(b.m_stateFile, true);
    QCOMPARE(reopened.playlist().size(), b.playlist().size());
    QVERIFY(reopened.dirty());
  }
};
QTEST_MAIN(BeamTests)
#include "beam_tests.moc"
