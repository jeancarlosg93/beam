#include "backend.h"
#include "mpris.h"
#include "mpvview.h"
#include "theme.h"
#include "translator.h"
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QTextStream>
#include <QTimer>
int main(int argc, char **argv) {
  const bool commandLine =
      argc > 1 && (QString::fromLocal8Bit(argv[1]) == "check" ||
                   QString::fromLocal8Bit(argv[1]) == "convert");
  if (commandLine) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    qputenv("QT_QPA_PLATFORMTHEME", "");
  }
  QGuiApplication app(argc, argv);
  app.setApplicationName("beam");
  app.setApplicationVersion("0.2.0");
  app.setDesktopFileName("beam");
  app.setWindowIcon(QIcon::fromTheme("beam"));
  if (commandLine) {
    const auto arguments = app.arguments();
    const bool convert = arguments[1] == "convert";
    const int required = convert ? 4 : 3;
    if (arguments.size() < required) {
      QTextStream(stderr) << "Usage: beam check PLAYLIST [--json] | beam "
                             "convert INPUT OUTPUT [--json]\n";
      return 1;
    }
    QTemporaryDir temporary;
    Backend checker(temporary.filePath("session.json"), true);
    bool ok =
        checker.loadPlaylist(QFileInfo(arguments[2]).absoluteFilePath(), true);
    QStringList missing;
    if (ok)
      for (const auto &item : checker.playlist())
        if (item.toMap().value("missing").toBool())
          missing << item.toMap().value("path").toString();
    if (ok && convert) {
      const auto output = QFileInfo(arguments[3]).absoluteFilePath();
      ok = checker.savePlaylist(
          output, output.endsWith(".m3u", Qt::CaseInsensitive) ||
                      output.endsWith(".m3u8", Qt::CaseInsensitive));
    }
    const QString error = ok ? QString() : checker.error();
    if (!convert && !missing.isEmpty())
      ok = false;
    const QJsonObject result{{"ok", ok},
                             {"items", checker.count()},
                             {"missing", QJsonArray::fromStringList(missing)},
                             {"error", error}};
    QTextStream(stdout) << QJsonDocument(result).toJson(QJsonDocument::Compact)
                        << "\n";
    if (!ok)
      QTextStream(stderr)
          << (error.isEmpty()
                  ? QString("Missing media: %1").arg(missing.join(", "))
                  : error)
          << "\n";
    return ok ? 0 : 1;
  }
  // A Beam that is still finishing Chromecast copies without a window answers a
  // launch by showing its window again, with any files added to its playlist, so
  // its work is not duplicated and two Beams never write one session. While its
  // window is open only a plain relaunch goes to it. A custom session is separate.
  QList<QUrl> files;
  for (const auto &arg : app.arguments().mid(1))
    files << QUrl::fromLocalFile(QFileInfo(arg).absoluteFilePath());
  if (qEnvironmentVariableIsEmpty("BEAM_STATE_FILE") &&
      qEnvironmentVariableIsEmpty("BEAM_CAPTURE")) {
    auto bus = QDBusConnection::sessionBus();
    const QString service = "org.mpris.MediaPlayer2.beam";
    if (bus.isConnected() && bus.interface() &&
        bus.interface()->isServiceRegistered(service)) {
      auto reopen = QDBusMessage::createMethodCall(
          service, "/org/mpris/MediaPlayer2", "io.github.jeancarlosg93.Beam", "Reopen");
      reopen << QUrl::toStringList(files, QUrl::FullyEncoded);
      const auto reopened = bus.call(reopen, QDBus::Block, 2000);
      if (reopened.type() == QDBusMessage::ReplyMessage &&
          reopened.arguments().value(0).toBool())
        return 0;
      const auto raise = QDBusMessage::createMethodCall(
          service, "/org/mpris/MediaPlayer2", "org.mpris.MediaPlayer2", "Raise");
      if (files.isEmpty() &&
          bus.call(raise, QDBus::Block, 2000).type() == QDBusMessage::ReplyMessage)
        return 0;
    }
  }
  QQuickStyle::setStyle("Material");
  CastPrep::keepApplicationAlive(true);
  Translator translator(qEnvironmentVariable("BEAM_LANGUAGE_FILE"));
  app.installTranslator(&translator);
  Theme theme(qEnvironmentVariable("BEAM_THEME_DIRECTORY"));
  Backend backend(qEnvironmentVariable("BEAM_STATE_FILE"),
                  qEnvironmentVariableIsSet("BEAM_HEADLESS_MPV"));
  // Both monitors are live from the start; documentation captures opt in.
  if (qEnvironmentVariableIsEmpty("BEAM_CAPTURE"))
    backend.setPreviewEnabled(true);
  if (!files.isEmpty())
    backend.addFiles(files);
  Mpris mpris(&backend);
  qmlRegisterType<MpvView>("Beam", 1, 0, "MpvView");
  QQmlApplicationEngine engine;
  QObject::connect(&translator, &Translator::changed, &engine,
                   &QQmlEngine::retranslate);
  engine.rootContext()->setContextProperty("translator", &translator);
  engine.rootContext()->setContextProperty("theme", &theme);
  engine.rootContext()->setContextProperty("backend", &backend);
  engine.load(QUrl("qrc:/Main.qml"));
  if (engine.rootObjects().isEmpty())
    return 1;
  // Closing the window ends projection at once; queued Chromecast copies keep
  // the process alive until they are written, then Beam exits by itself.
  QObject::connect(&app, &QGuiApplication::lastWindowClosed, &backend,
                   &Backend::releaseOutput);
  // A session restored in wireless mode looks for receivers right away, so the
  // operator does not have to press Search before the first connection.
  if (!backend.localOutput())
    QTimer::singleShot(0, &app, [&] { backend.discoverReceivers(); });
  QObject::connect(&mpris, &Mpris::raiseRequested, &engine, [&] {
    backend.reclaimOutput();
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    window->show();
    window->raise();
    window->requestActivate();
  });
  QObject::connect(&mpris, &Mpris::filesReceived, &backend, &Backend::addFiles);
  if (qEnvironmentVariableIsSet("BEAM_CAPTURE_COMPACT")) {
    auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    w->resize(620, 540);
  }
  if (qEnvironmentVariableIsSet("BEAM_CAPTURE_PREVIEW")) {
    backend.setPreviewEnabled(true);
    qobject_cast<QQuickWindow *>(engine.rootObjects().first())
        ->resize(800, 740);
  }
  if (qEnvironmentVariableIsSet("BEAM_CAPTURE_SETTINGS") ||
      qEnvironmentVariableIsSet("BEAM_CAPTURE_SHORTCUTS"))
    QTimer::singleShot(200, &app, [&] {
      auto *drawer =
          engine.rootObjects().first()->findChild<QObject *>(
              qEnvironmentVariableIsSet("BEAM_CAPTURE_SHORTCUTS") ? "shortcuts" : "settings");
      if (drawer)
        QMetaObject::invokeMethod(drawer, "open");
    });
  const auto capture = qEnvironmentVariable("BEAM_CAPTURE");
  if (!capture.isEmpty()) {
    backend.updateScreens({"DEMO-HDMI-1"},
                          {"DEMO-HDMI-1 · Demo display · 1920×1080"});
    backend.setScreen("DEMO-HDMI-1");
  }
  // Documentation captures of a screening in progress: project, put the first
  // video on air and cue the second; optionally black the output out.
  if (!capture.isEmpty() && qEnvironmentVariableIsSet("BEAM_CAPTURE_LIVE")) {
    QTimer::singleShot(100, &app, [&] { backend.project(); });
    QTimer::singleShot(450, &app, [&] {
      backend.play(0);
      backend.cue(1);
    });
    if (qEnvironmentVariableIsSet("BEAM_CAPTURE_BLACKOUT"))
      QTimer::singleShot(800, &app, [&] { backend.setBlackout(true); });
  }
  if (!capture.isEmpty())
    QTimer::singleShot(1200, &app, [&] {
      auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
      w->grabWindow().save(capture);
      app.quit();
    });
  return app.exec();
}
