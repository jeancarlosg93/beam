#include "backend.h"
#include "mpris.h"
#include "mpvview.h"
#include "theme.h"
#include "translator.h"
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextStream>
#include <QTimer>
#include <csignal>
#include <cstdio>
#include <fcntl.h>
#include <unistd.h>
static int quitPipe[2] = {-1, -1};
// Logging out or `kill` ends Beam like Quit does: the output closes and the
// session is written. A second signal ends it on the spot.
static void quitOnSignals(QCoreApplication &app) {
  if (::pipe2(quitPipe, O_CLOEXEC | O_NONBLOCK) != 0)
    return;
  auto *notifier =
      new QSocketNotifier(quitPipe[0], QSocketNotifier::Read, &app);
  QObject::connect(notifier, &QSocketNotifier::activated, &app, [notifier] {
    notifier->setEnabled(false);
    QCoreApplication::quit();
  });
  struct sigaction action = {};
  action.sa_handler = [](int) {
    [[maybe_unused]] const auto written = ::write(quitPipe[1], "", 1);
  };
  action.sa_flags = SA_RESETHAND | SA_RESTART;
  for (const int signal : {SIGINT, SIGTERM, SIGHUP})
    ::sigaction(signal, &action, nullptr);
}
// Hands the launch to a Beam that is already running, which adds the files to
// its playlist and shows its window.
static bool handOver(const QList<QUrl> &files) {
  auto bus = QDBusConnection::sessionBus();
  const QString service = "org.mpris.MediaPlayer2.beam";
  if (!bus.isConnected() || !bus.interface() ||
      !bus.interface()->isServiceRegistered(service))
    return false;
  auto reopen = QDBusMessage::createMethodCall(
      service, "/org/mpris/MediaPlayer2", "io.github.jeancarlosg93.Beam", "Reopen");
  reopen << QUrl::toStringList(files, QUrl::FullyEncoded);
  const auto reply = bus.call(reopen, QDBus::Block, 2000);
  return reply.type() == QDBusMessage::ReplyMessage &&
         reply.arguments().value(0).toBool();
}
static const char *kUsage =
    "Usage: beam [FILE...]                  Open Beam and add media, or open a playlist\n"
    "       beam check PLAYLIST [--json]    Check that every file is readable\n"
    "       beam convert INPUT OUTPUT [--json]\n"
    "                                       Convert between .beam and .m3u8\n"
    "       beam --help | --version\n";
int main(int argc, char **argv) {
  // Answered before anything needs a display.
  const QByteArray first = argc > 1 ? argv[1] : "";
  if (first == "--version" || first == "-v") {
    std::puts("beam " BEAM_VERSION);
    return 0;
  }
  if (first == "--help" || first == "-h") {
    std::fputs(kUsage, stdout);
    return 0;
  }
  if (first.startsWith("--")) {
    std::fprintf(stderr, "beam: unknown option %s\n%s", argv[1], kUsage);
    return 2;
  }
  const bool commandLine =
      first == "check" || first == "convert";
  if (commandLine) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    qputenv("QT_QPA_PLATFORMTHEME", "");
  }
  QGuiApplication app(argc, argv);
  app.setApplicationName("beam");
  app.setApplicationVersion(BEAM_VERSION);
  app.setDesktopFileName("beam");
  app.setWindowIcon(QIcon::fromTheme("beam"));
  if (commandLine) {
    const auto arguments = app.arguments();
    const bool convert = arguments[1] == "convert";
    const int required = convert ? 4 : 3;
    if (arguments.size() < required) {
      QTextStream(stderr) << kUsage;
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
  QList<QUrl> files;
  for (const auto &arg : app.arguments().mid(1))
    files << (arg.startsWith("file://")
                  ? QUrl(arg)
                  : QUrl::fromLocalFile(QFileInfo(arg).absoluteFilePath()));
  // One Beam per session file: a second one would overwrite its playlist. The
  // lock also covers two launches at the same moment, before either answers.
  const QString capture = qEnvironmentVariable("BEAM_CAPTURE");
  const QString customState = qEnvironmentVariable("BEAM_STATE_FILE");
  const QString state =
      customState.isEmpty()
          ? QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
                "/session.json"
          : customState;
  QDir().mkpath(QFileInfo(state).absolutePath());
  QLockFile lock(state + ".lock");
  lock.setStaleLockTime(0); // Held for as long as its Beam runs.
  bool owner = !capture.isEmpty();
  QElapsedTimer waited;
  for (waited.start(); !owner && waited.elapsed() < 5000;) {
    if (customState.isEmpty() && handOver(files))
      return 0;
    owner = lock.tryLock(100) || lock.error() == QLockFile::PermissionError;
  }
  quitOnSignals(app);
  QQuickStyle::setStyle("Material");
  CastPrep::keepApplicationAlive(true);
  Translator translator(qEnvironmentVariable("BEAM_LANGUAGE_FILE"));
  app.installTranslator(&translator);
  Theme theme(qEnvironmentVariable("BEAM_THEME_DIRECTORY"));
  Backend backend(qEnvironmentVariable("BEAM_STATE_FILE"),
                  qEnvironmentVariableIsSet("BEAM_HEADLESS_MPV"));
  // Both monitors are live from the start; documentation captures opt in.
  if (capture.isEmpty())
    backend.setPreviewEnabled(true);
  if (!owner)
    backend.leaveSessionAlone();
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
  // With the window up, which may have to ask about unsaved changes first.
  if (!files.isEmpty())
    backend.addFiles(files);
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
