#include "backend.h"
#include "childprocess.h"
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImageReader>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScreen>
#include <QStandardPaths>
#include <QStringDecoder>
#include <algorithm>
#include <cmath>
#include <utility>

static QString needsCopy(const QueueItem &item) {
  return Backend::tr("%1 is not in a format the receiver can play. Beam is "
                     "preparing a copy; play it again when the playlist shows "
                     "it is ready.")
      .arg(item.displayTitle());
}
Backend::Backend(const QString &stateFile, bool headless, QObject *parent)
    : QObject(parent), m_queue(this), m_stateFile(stateFile),
      m_headless(headless) {
  if (m_stateFile.isEmpty())
    m_stateFile =
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
        "/session.json";
  const QFileInfo state(m_stateFile);
  m_queue.setInfoFile(state.path() + "/" + state.completeBaseName() +
                      ".media.json");
  m_queue.preparation = [this](const QString &id) { return m_prep.state(id); };
  m_writer.setMaxThreadCount(1);
  m_saveTimer.setSingleShot(true);
  m_saveTimer.setInterval(200);
  connect(&m_saveTimer, &QTimer::timeout, this, &Backend::writeSession);
  restoreSession();
  // A whole library may be inspected at once; its totals are news only once.
  auto *summary = new QTimer(this);
  summary->setSingleShot(true);
  summary->setInterval(30);
  connect(summary, &QTimer::timeout, this, [this] {
    emit playlistChanged();
    emit changed();
  });
  connect(&m_queue, &MediaQueue::itemChanged, this,
          [this, summary](const QString &id) {
            resumePreparation();
            if (id == mediaId(m_cue))
              emit cueChanged();
            if (!summary->isActive())
              summary->start();
          });
  connect(&m_queue, &MediaQueue::failed, this, &Backend::fail);
  connect(&m_prep, &CastPrep::updated, this, &Backend::preparationChanged);
  connect(&m_prep, &CastPrep::itemChanged, this, [this](const QString &id) {
    const int i = m_queue.find(id);
    if (i < 0)
      return;
    auto &item = m_queue.items[i];
    item.castCopy = m_prep.output(item);
    item.prepared = m_prep.prepared(item);
    m_queue.touch(i);
    if (i == m_cue)
      emit cueChanged();
    if (id == m_awaitedId || (m_streaming && id == m_liveItem.id))
      emit changed(); // It may be sought now.
  });
  // Later, not amid the preparation's own bookkeeping.
  connect(&m_prep, &CastPrep::updated, this, [this] {
    if (m_awaitedId.isEmpty())
      return;
    const int i = m_queue.find(m_awaitedId);
    const QString state = m_prep.state(m_awaitedId);
    if (i >= 0 && (state == "streaming" || m_prep.prepared(m_queue.items[i])))
      play(i, m_awaitedPaused);
    else if (i < 0 || (state != "queued" && state != "preparing")) {
      m_awaitedId.clear(); // Cancelled, or it failed.
      emit changed();
    }
  }, Qt::QueuedConnection);
  connect(&m_prep, &CastPrep::streamTooSlow, this, [this](const QString &id) {
    if (id != m_awaitedId)
      return;
    m_awaitedId.clear();
    fail(needsCopy(m_queue.items.value(m_queue.find(id))));
  });
  connect(&m_prep, &CastPrep::progressed, this, &Backend::castProgressChanged);
  connect(&m_prep, &CastPrep::failed, this,
          [this](const QString &title, const QString &message) {
            fail(tr("Could not prepare %1 for the receiver: %2")
                     .arg(title, message));
            if (!m_released)
              return;
            // No window to say it in, and Beam may exit right after this.
            auto notice = QDBusMessage::createMethodCall(
                "org.freedesktop.Notifications", "/org/freedesktop/Notifications",
                "org.freedesktop.Notifications", "Notify");
            notice << "Beam" << 0u << "beam" << "Beam" << m_error.toHtmlEscaped()
                   << QStringList{} << QVariantMap{} << 0;
            QDBusConnection::sessionBus().call(notice, QDBus::Block, 2000);
          });
  connect(&m_cast, &OutputDriver::failed, this, &Backend::fail);
  connect(&m_cast, &OutputDriver::devicesFound, this,
          [this](const QVariantList &devices) {
            m_receivers = devices;
            emit receiversChanged();
            emit changed();
          });
  connect(&m_cast, &OutputDriver::stateChanged, this, [this] {
    if (localOutput())
      return;
    // A TV has a volume of its own, and Beam's would be loud on it. Beam shows
    // the TV's, and leaves it alone until the operator changes it.
    if (m_cast.volume() >= 0 && m_ownVolume < 0)
      m_ownVolume = std::exchange(m_volume, m_cast.volume());
    else if (!m_cast.ready() && m_ownVolume >= 0)
      m_volume = std::exchange(m_ownVolume, -1);
    if (!m_cast.active()) {
      m_media = false;
      m_pendingId.clear();
      forgetAwaited();
      leaveStream();
      m_position = m_duration = 0;
      m_seekTarget = -1;
      m_remoteState.clear();
      emit positionChanged();
    } else if (ready() && !m_pendingId.isEmpty()) {
      const int i = m_queue.find(m_pendingId);
      m_pendingId.clear();
      if (i >= 0)
        play(i, m_pendingPaused);
    }
    emit changed();
  });
  connect(&m_cast, &OutputDriver::status, this, [this](const QJsonObject &o) {
    if (localOutput() || !m_media || o["id"].toString() != m_remoteId)
      return;
    const auto state = o["state"].toString();
    m_remoteState = state;
    // A stream's own length grows with it.
    m_duration = m_streaming && m_liveItem.duration > 0
                     ? m_liveItem.duration
                     : o["duration"].toDouble();
    if (state == "finished") {
      if (m_awaitedId.isEmpty())
        advance();
      else
        standby(); // What comes next was chosen and is on its way.
    } else if (state == "stopped" || state == "error")
      standby();
    else {
      clockTo(o["position"].toDouble());
      m_paused = state != "PLAYING";
      if (state == "PAUSED" || state == "PLAYING")
        m_desiredPaused = m_paused;
    }
    emit changed();
  });
  refreshScreens();
  connect(qApp, &QGuiApplication::screenAdded, this,
          [this] { refreshScreens(); });
  connect(qApp, &QGuiApplication::screenRemoved, this,
          [this] { refreshScreens(); });
  connect(&m_connectTimer, &QTimer::timeout, this, [this] {
    if (++m_retries > 600) {
      endProjection();
      fail(tr("mpv did not respond. End projection and try again."));
      return;
    }
    m_socket.abort();
    m_socket.connectToServer(m_runtime.path() + "/mpv.sock");
  });
  // Files that are already known send no news, so ask once.
  QTimer::singleShot(0, this, &Backend::resumePreparation);
  m_connectTimer.setInterval(25);
  m_clockTimer.setSingleShot(true);
  m_clockTimer.setInterval(60);
  connect(&m_clockTimer, &QTimer::timeout, this, [this] {
    m_clockAge.start();
    emit positionChanged();
  });
  m_healthTimer.setInterval(2000);
  connect(&m_healthTimer, &QTimer::timeout, this, &Backend::checkPlayer);
  connect(&m_socket, &QLocalSocket::connected, this, [this] {
    m_connectTimer.stop();
    m_readyAge.start();
    m_silent = 0;
    m_healthTimer.start();
    int id = 0;
    for (const QString p : {"pause", "time-pos", "duration", "speed"})
      command({"observe_property", ++id, p});
    if (!m_headless) // Notices devices that are plugged in or lost.
      command({"observe_property", ++id, "audio-device-list"});
    applyAudio();
    command({"set_property", "speed", m_speed});
    const auto recovery = std::exchange(m_recovery, {});
    const int pending = m_queue.find(std::exchange(m_pendingId, QString()));
    if (pending >= 0) {
      play(pending, m_pendingPaused);
    } else if (recovery.playing && m_current >= 0 &&
               mediaId(m_current) == m_liveItem.id) {
      m_liveItem.start = recovery.position;
      startLive(recovery.paused);
    } else
      standby();
    emit changed();
  });
  connect(&m_socket, &QLocalSocket::readyRead, this, &Backend::readMessages);
  endWithBeam(m_process);
  endWithBeam(m_deviceProcess);
  endWithBeam(m_cueProcess);
  m_process.setProcessChannelMode(QProcess::MergedChannels);
  m_process.setStandardInputFile(QProcess::nullDevice());
  connect(&m_process, &QProcess::readyReadStandardOutput, this, [this] {
    playerSaid(m_process.readAllStandardOutput());
  });
  connect(&m_process, &QProcess::errorOccurred, this,
          [this](QProcess::ProcessError e) {
            if (e == QProcess::FailedToStart) {
              m_connectTimer.stop();
              m_pendingId.clear(); // Must not start by itself later.
              m_recovery = {};
              fail(tr("Cannot start mpv. Install the mpv package and try "
                      "again."));
            }
          });
  connect(&m_process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
          this, &Backend::playerStopped);
  m_identifyTimer.setSingleShot(true);
  m_identifyTimer.setInterval(5000);
  connect(&m_identifyTimer, &QTimer::timeout, this, &Backend::dismissIdentify);
  m_cueTimer.setSingleShot(true);
  m_cueTimer.setInterval(180);
  connect(&m_cueTimer, &QTimer::timeout, this, &Backend::captureCue);
  connect(&m_cueProcess,
          qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
          [this](int code, QProcess::ExitStatus) {
            if (m_previewEnabled && code == 0 &&
                m_cueToken ==
                    mediaId(m_cue) +
                        QString::number(cueItem().value("start").toDouble()) &&
                QFileInfo::exists(m_cuePath))
              m_cuePreview = QUrl::fromLocalFile(m_cuePath).toString();
            emit previewChanged();
          });
  connect(&m_deviceProcess,
          qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
          [this](int, QProcess::ExitStatus) {
            const QString output =
                QString::fromUtf8(m_deviceProcess.readAllStandardOutput());
            QVariantList devices;
            const QRegularExpression re("^\\s*'([^']+)'\\s*\\((.*)\\)\\s*$");
            for (const auto &line : output.split('\n')) {
              const auto m = re.match(line);
              if (m.hasMatch() && m.captured(1) != "auto")
                devices << QVariantMap{{"id", m.captured(1)},
                                       {"label", m.captured(2)}};
            }
            setAudioDevices(devices);
          });
  connect(&m_deviceProcess, &QProcess::errorOccurred, this,
          [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
              fail(tr("Cannot enumerate audio devices. Install mpv and refresh "
                      "devices."));
          });
  m_audioDevices = {
      QVariantMap{{"id", "auto"}, {"label", tr("System default")}}};
  refreshAudioDevices();
}
void Backend::restoreSession() {
  QFile file(m_stateFile);
  if (!file.exists())
    return;
  if (!file.open(QIODevice::ReadOnly)) {
    m_sessionBlocked = true; // Never replace what could not be read.
    fail(tr("Cannot read the saved session. Changes will not be saved: %1")
             .arg(m_stateFile));
    return;
  }
  const auto bytes = file.readAll();
  const auto document = QJsonDocument::fromJson(bytes);
  if (!document.isObject()) {
    if (bytes.trimmed().isEmpty())
      return;
    const QString kept =
        m_stateFile + ".damaged-" +
        QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss");
    m_sessionBlocked = !QFile::copy(m_stateFile, kept);
    fail(m_sessionBlocked
             ? tr("Cannot read the saved session. Changes will not be saved: %1")
                   .arg(m_stateFile)
             : tr("The saved session was damaged, so Beam starts empty. The old "
                  "file was kept as %1.")
                   .arg(QString(kept).replace(QDir::homePath() + "/", "~/")));
    return;
  }
  const auto o = document.object();
  QJsonArray items = o["items"].toArray();
  if (items.isEmpty())
    for (const auto &p : o["files"].toArray())
      items << QJsonObject{{"path", p.toString()}};
  m_queue.load(items);
  const QString mode = o["outputMode"].toString();
  if (mode == "chromecast" || mode == "dlna")
    m_cast.setProtocol(m_outputMode = mode);
  m_receiver = o["receiver"].toString();
  m_dlnaReceiver = o["dlnaReceiver"].toString();
  m_placeholder = o["placeholder"].toString();
  m_screen = o["screen"].toString();
  m_volume = qBound(0, o["volume"].toInt(80), 100);
  m_continuous = o["continuous"].toBool();
  m_repeat = o["repeat"].toBool();
  m_audioDevice = o["audioDevice"].toString("auto");
  m_blackoutAudio = o["blackoutAudio"].toBool(true);
  m_playlistFile = o["playlistFile"].toString();
  m_dirty = o["dirty"].toBool();
  m_current = count() ? 0 : -1;
  m_cue = m_queue.find(o["cueId"].toString());
  if (m_cue < 0 && count())
    m_cue = 0;
  for (const auto &id : o["castPrepIds"].toArray())
    if (m_queue.find(id.toString()) >= 0)
      m_resumePrep << id.toString();
  m_savedPrep = m_resumePrep;
}
Backend::~Backend() {
  dismissIdentify();
  setPreviewEnabled(false);
  endProjection();
  flushSession();
  disconnect(&m_cast, nullptr, this, nullptr);
  m_cast.close();
  if (m_deviceProcess.state() != QProcess::NotRunning) {
    m_deviceProcess.kill();
    m_deviceProcess.waitForFinished(1000);
  }
}
void Backend::fail(const QString &s) {
  m_error = s;
  emit changed();
}
// Errors only. Most are kept to explain a later crash, but a video that plays
// without its sound has to be known at once.
void Backend::playerSaid(const QByteArray &text) {
  m_log = (m_log + text).right(1500);
  if (!m_log.contains("-> no sound"))
    return;
  m_log.clear();
  fail(tr("There is no sound, because the audio output could not be opened. "
          "Choose another one in Settings."));
}
// The player ended by itself. After a crash the output opens again where it
// was, once; one that keeps crashing stays closed.
void Backend::playerStopped(int code, QProcess::ExitStatus status) {
  m_log = (m_log + m_process.readAllStandardOutput()).right(1500);
  m_connectTimer.stop();
  m_healthTimer.stop();
  m_socket.abort();
  m_buffer.clear();
  m_requests.clear();
  const bool crashed =
      !m_ending && (code != 0 || status == QProcess::CrashExit);
  const bool settled = m_readyAge.isValid() && m_readyAge.elapsed() > 5000;
  const bool reopen = crashed && settled && localOutput() && !m_released &&
                      (m_headless || m_screens.contains(m_screen));
  m_recovery = {};
  if (reopen)
    m_recovery = {true, m_media, m_desiredPaused, m_blackout, m_position};
  const QString detail =
      QString::fromUtf8(m_log).trimmed().section('\n', -2).simplified();
  const QString at = m_media ? clock(m_position) : QString();
  m_readyAge.invalidate();
  m_media = m_testing = m_loaded = m_unresponsive = false;
  m_entry = -1;
  m_pendingId.clear();
  m_seekTarget = -1;
  m_position = m_duration = 0;
  m_blackout = reopen && m_recovery.blackout;
  updateLiveView();
  emit positionChanged();
  if (reopen) {
    project();
    fail(at.isEmpty()
             ? tr("The output stopped unexpectedly and was opened again. %1")
                   .arg(detail)
                   .trimmed()
             : tr("The output stopped unexpectedly and was opened again at %1. "
                  "%2")
                   .arg(at, detail)
                   .trimmed());
  } else if (crashed)
    fail(tr("mpv exited unexpectedly: %1").arg(detail));
  emit changed();
}
// A frozen player still shows its last frame; say so, or the operator would
// trust it. Counting questions rather than time keeps suspend out of it.
void Backend::checkPlayer() {
  if (!localOutput() || !ready())
    return;
  if (++m_silent > 4 && !m_unresponsive) {
    m_unresponsive = true;
    fail(tr("The output is not responding. End projection and start it again."));
  }
  command({"get_property", "pid"}, "alive");
}
QString Backend::playlistName() const {
  return m_playlistFile.isEmpty() ? tr("Unsaved playlist")
                                  : QFileInfo(m_playlistFile).fileName();
}
QString Backend::outputState() const {
  if (!projecting())
    return tr("Projection off");
  if (!ready())
    return tr("Connecting…");
  if (!localOutput()) {
    if (!m_media)
      return m_awaitedId.isEmpty() ? tr("Connected · No video")
                                   : tr("Loading video…");
    if (m_remoteState == "loading" || m_remoteState == "BUFFERING")
      return tr("Loading video…");
  }
  if (m_unresponsive)
    return tr("Not responding");
  if (m_blackout)
    return tr("BLACKOUT");
  if (m_testing)
    return tr("Test pattern");
  if (!m_media)
    return tr("Standby");
  return playing() ? tr("Playing") : tr("Paused");
}
void Backend::refreshScreens() {
  QStringList names, labels;
  for (auto *s : QGuiApplication::screens()) {
    names << s->name();
    labels << QString("%1 · %2 %3 · %4×%5")
                  .arg(s->name(), s->manufacturer(), s->model())
                  .arg(s->size().width())
                  .arg(s->size().height());
  }
  updateScreens(names, labels);
}
void Backend::updateScreens(const QStringList &names,
                            const QStringList &labels) {
  if (m_screens != names || m_screenLabels != labels) {
    m_screens = names;
    m_screenLabels = labels;
    emit screensChanged();
  }
  if (m_screen.isEmpty())
    m_screen = names.size() > 1 ? names.last() : names.value(0);
  if (localOutput() && !names.contains(m_screen) && projecting()) {
    const QString at =
        m_media ? " " + tr("Playback stopped at %1.").arg(clock(m_position))
                : QString();
    endProjection();
    fail(tr("Output %1 disconnected. Reconnect it or explicitly choose another "
            "display.")
             .arg(m_screen) +
         at);
  }
  emit changed();
}
// Dragging a slider changes the session many times a second. It is written
// shortly after, by another thread, so a slow disk never holds up the controls.
void Backend::save() {
  m_savedPrep = m_prep.pending() + m_resumePrep;
  if (!m_saveTimer.isActive())
    m_saveTimer.start();
}
void Backend::writeSession() {
  m_saveTimer.stop();
  if (m_sessionBlocked)
    return;
  const QByteArray bytes =
      QJsonDocument(
          QJsonObject{{"version", 2},
                      {"items", m_queue.json()},
                      {"cueId", mediaId(m_cue)},
                      {"placeholder", m_placeholder},
                      {"screen", m_screen},
                      {"outputMode", m_outputMode},
                      {"receiver", m_receiver},
                      {"dlnaReceiver", m_dlnaReceiver},
                      {"volume", m_ownVolume < 0 ? m_volume : m_ownVolume},
                      {"continuous", m_continuous},
                      {"repeat", m_repeat},
                      {"audioDevice", m_audioDevice},
                      {"blackoutAudio", m_blackoutAudio},
                      {"playlistFile", m_playlistFile},
                      {"dirty", m_dirty},
                      {"castPrepIds", QJsonArray::fromStringList(
                                          m_prep.pending() + m_resumePrep)}})
          .toJson();
  if (bytes == m_written)
    return;
  m_written = bytes;
  m_writer.start([this, bytes, path = m_stateFile] {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size() &&
        f.commit())
      return;
    QMetaObject::invokeMethod(this, [this] {
      m_written.clear(); // The next change tries again.
      fail(tr("Could not save the playlist session. Check available disk space "
              "and permissions."));
    });
  });
}
void Backend::flushSession() {
  if (m_saveTimer.isActive())
    writeSession();
  m_writer.waitForDone();
}
void Backend::leaveSessionAlone() {
  m_sessionBlocked = true;
  fail(tr("Another Beam is using the saved session, so changes in this window "
          "are not kept. Save a playlist to keep them."));
}
void Backend::edited() {
  m_dirty = true;
  save();
  emit playlistChanged();
  emit cueChanged();
  emit changed();
}
void Backend::setOutputMode(const QString &mode) {
  if ((mode != "local" && mode != "chromecast" && mode != "dlna") ||
      projecting() || discovering() || mode == m_outputMode)
    return;
  setPreviewEnabled(false);
  dismissIdentify();
  m_outputMode = mode;
  if (!localOutput() && mode != m_cast.protocol()) {
    m_cast.setProtocol(mode);
    m_receivers.clear();
    emit receiversChanged();
  }
  m_error.clear();
  save();
  resumePreparation();
  emit changed();
}
void Backend::setReceiver(const QString &id) {
  if (projecting() || discovering())
    return;
  for (const auto &device : m_receivers) {
    if (device.toMap()["id"].toString() == id) {
      (m_outputMode == "dlna" ? m_dlnaReceiver : m_receiver) = id;
      save();
      emit receiversChanged();
      emit changed();
      return;
    }
  }
}
void Backend::discoverReceivers() {
  if (!localOutput() && !projecting()) {
    m_error.clear();
    m_cast.discover();
  }
}
void Backend::setScreen(const QString &s) {
  if (projecting() || !m_screens.contains(s))
    return;
  m_screen = s;
  save();
  emit changed();
}
static bool isPlaylist(const QString &path) {
  return QStringList{"beam", "m3u", "m3u8"}.contains(
      QFileInfo(path).suffix().toLower());
}
void Backend::addFiles(const QList<QUrl> &urls) {
  if (urls.size() == 1 && isPlaylist(urls[0].toLocalFile()) &&
      QFileInfo(urls[0].toLocalFile()).isFile()) {
    m_waitingPlaylist = urls[0].toLocalFile();
    if (m_dirty && count())
      emit discardNeeded();
    else
      openWaiting();
    return;
  }
  QStringList paths;
  for (const auto &u : urls) {
    const QString p = u.toLocalFile();
    if (isPlaylist(p))
      fail(tr("Open playlists one at a time, without other files."));
    else if (p.isEmpty() || !QFileInfo(p).isFile() ||
             !QFileInfo(p).isReadable())
      fail(tr("Cannot open %1. Choose a readable local media file.")
               .arg(u.toDisplayString()));
    else
      paths << QFileInfo(p).absoluteFilePath();
  }
  if (paths.isEmpty())
    return; // Nothing changed, so there is nothing to save.
  m_queue.add(paths);
  if (m_current < 0)
    m_current = 0;
  if (m_cue < 0) {
    m_cue = 0;
    resetCuePreview();
  }
  edited();
}
void Backend::openWaiting() {
  const QString path = std::exchange(m_waitingPlaylist, QString());
  if (!path.isEmpty())
    loadPlaylist(path, true);
}
int Backend::command(const QJsonArray &args, const QString &purpose) {
  if (!localOutput() || !ready())
    return 0;
  QJsonObject o{{"command", args}};
  int id = 0;
  if (!purpose.isEmpty()) {
    id = ++m_requestId;
    o["request_id"] = id;
    m_requests[id] = purpose;
  }
  m_socket.write(QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n');
  return id;
}
void Backend::project() {
  if (projecting() || m_released)
    return;
  if (!localOutput()) {
    if (discovering())
      return;
    if (receiver().isEmpty()) {
      fail(tr("Search for and choose a receiver first."));
      return;
    }
    m_error.clear();
    m_cast.open(receiver());
    return;
  }
  if (!m_headless && !m_screens.contains(m_screen)) {
    fail(tr("The selected output is unavailable. Choose a connected display."));
    return;
  }
  m_error.clear();
  m_log.clear();
  m_retries = 0;
  m_readyAge.invalidate();
  m_unresponsive = false;
  m_buffer.clear();
  m_requests.clear();
  QStringList args{"--no-config",
                   "--idle=yes",
                   "--keep-open=no",
                   // Silent but for errors, which explain a failure.
                   "--input-terminal=no",
                   "--msg-level=all=error",
                   "--msg-color=no",
                   "--ytdl=no",
                   "--osc=no",
                   "--osd-level=0",
                   "--input-default-bindings=no",
                   "--input-vo-keyboard=no",
                   "--cursor-autohide=always",
                   // Also while paused or on standby: the audience must never
                   // see a screensaver or lock screen between items.
                   "--stop-screensaver=always",
                   "--image-display-duration=inf",
                   "--audio-client-name=Beam",
                   // Decoded pictures return to memory, where the blackout
                   // filter can always reach them. mpv falls back by itself.
                   "--hwdec=" + qEnvironmentVariable("BEAM_HWDEC",
                                                     "auto-copy-safe"),
                   "--input-ipc-server=" + m_runtime.path() + "/mpv.sock"};
  if (m_headless)
    args << "--vo=null" << "--ao=null";
  else
    args << "--force-window=immediate" << "--fullscreen=yes"
         << "--screen-name=" + m_screen << "--fs-screen-name=" + m_screen
         << "--wayland-app-id=beam-output" << "--title=Beam output";
  m_process.start("mpv", args);
  m_connectTimer.start();
  emit changed();
}
void Backend::endProjection() {
  if (!localOutput()) {
    m_pendingId.clear();
    forgetAwaited();
    m_cast.close();
    leaveStream();
    m_media = false;
    m_position = m_duration = 0;
    m_seekTarget = -1;
    emit positionChanged();
    emit changed();
    return;
  }
  m_connectTimer.stop();
  m_healthTimer.stop();
  m_pendingId.clear();
  m_recovery = {};
  // However it has to be stopped, that is no crash to report.
  m_ending = true;
  if (m_process.state() != QProcess::NotRunning) {
    command({"quit"});
    m_socket.flush();
    if (!m_process.waitForFinished(1500)) {
      m_process.terminate();
      if (!m_process.waitForFinished(500)) {
        m_process.kill();
        m_process.waitForFinished(500);
      }
    }
  }
  m_ending = false;
  m_socket.abort();
  m_requests.clear();
  m_media = m_loaded = false;
  m_blackout = false;
  m_testing = m_unresponsive = false;
  m_entry = -1;
  m_seekTarget = -1;
  m_position = m_duration = 0;
  updateLiveView();
  emit positionChanged();
  emit changed();
}
void Backend::leaveStream() {
  if (std::exchange(m_streaming, false))
    m_prep.endStream();
}
void Backend::forgetAwaited() {
  if (!std::exchange(m_awaitedId, QString()).isEmpty())
    m_prep.endStream();
}
void Backend::play(int i, bool paused) {
  if (m_released)
    return;
  m_unattended = false;
  if (i < 0)
    i = m_media ? m_current : m_cue;
  if (i < 0 || i >= count())
    return;
  if (!QFileInfo(mediaPath(i)).isReadable()) {
    fail(tr("File is missing or unreadable: %1. Relink or remove it.")
             .arg(mediaPath(i)));
    return;
  }
  if (!localOutput() && (discovering() || receiver().isEmpty())) {
    fail(tr("Search for and choose a receiver first."));
    return;
  }
  QString castPath = mediaPath(i);
  bool stream = false;
  if (!localOutput() && !m_queue.items[i].castCompatible()) {
    const auto &item = m_queue.items[i];
    if (m_prep.prepared(item)) {
      castPath = m_prep.output(item);
    } else if (item.start > 0) {
      // A stream is made from the beginning; its middle needs the whole copy.
      if (m_awaitedId == item.id)
        forgetAwaited(); // Its start was moved while it was on its way.
      m_prep.enqueue(item);
      fail(needsCopy(item));
      return;
    } else {
      stream = true;
    }
  }
  if (!ready()) {
    m_pendingId = mediaId(i);
    m_pendingPaused = paused;
    if (!projecting())
      project();
    if (!projecting()) // It must not start by itself once a display returns.
      m_pendingId.clear();
    return;
  }
  if (stream && !m_cast.streams()) {
    const auto item = m_queue.items[i];
    m_prep.enqueue(item);
    fail(needsCopy(item));
    return;
  }
  if (!stream || m_awaitedId != mediaId(i))
    forgetAwaited();
  if (stream) {
    // Copied: leaving the present stream reports news about the playlist.
    const auto item = m_queue.items[i];
    if (m_streaming && !(m_liveItem.id == item.id &&
                         m_prep.state(item.id) == "streaming"))
      standby(); // There is one stream at a time.
    m_awaitedId = item.id;
    m_awaitedPaused = paused;
    castPath = m_prep.stream(item);
    if (castPath.isEmpty()) {
      emit changed();
      return;
    }
    m_awaitedId.clear();
  } else {
    leaveStream();
  }
  m_streaming = stream;
  m_current = i;
  m_liveItem = m_queue.items[i];
  if (localOutput()) {
    startLive(paused);
    return;
  }
  m_media = true;
  m_paused = m_desiredPaused = paused;
  m_position = m_duration = 0;
  m_seekTarget = -1;
  castMedia(castPath, m_liveItem.start, paused);
  emit positionChanged();
  emit changed();
}
// Has the receiver open this file, which is m_liveItem or a copy of it.
void Backend::castMedia(const QString &path, double start, bool paused) {
  m_remoteState = "loading";
  m_remoteId = m_liveItem.id + ":" + QString::number(++m_remoteSequence);
  applyAudio();
  m_cast.send({{"op", "play"},
               {"id", m_remoteId},
               {"path", path},
               {"title", m_liveItem.displayTitle()},
               {"start", start},
               {"duration", qMax(0., m_liveItem.duration)},
               {"paused", paused}});
}
// Puts m_liveItem on the audience's display, from its start.
void Backend::startLive(bool paused) {
  m_media = true;
  m_testing = m_loaded = false;
  m_paused = m_desiredPaused = paused;
  m_position = m_duration = 0;
  m_seekTarget = -1;
  m_entry = -1;
  m_log.clear();
  command({"set_property", "pause", paused});
  updateLiveView();
  // Per-load options are applied atomically before the first decoded frame.
  const auto &item = m_liveItem;
  QJsonObject options{{"start", QString::number(item.start, 'f', 3)},
                      {"aid", item.audio},
                      {"sid", item.subtitle},
                      {"video-aspect-override", item.aspect == "4:3"    ? "4:3"
                                                : item.aspect == "16:9" ? "16:9"
                                                                        : "-1"},
                      {"panscan", item.aspect == "fill" ? "1" : "0"}};
  options["sub-visibility"] = m_blackout ? "no" : "yes";
  options["vf"] = m_blackout ? "lavfi=[drawbox=c=black:t=fill]" : "";
  m_loadRequest =
      command({"loadfile", item.path, "replace", -1, options}, "load");
  applyAudio();
  command({"set_property", "speed", m_speed});
  emit positionChanged();
  emit changed();
}
// The player has opened the item it was last asked for.
void Backend::loaded() {
  m_loaded = true;
  command({"set_property", "pause", m_desiredPaused});
  applyItem();
  // Asked for outright: a value equal to the previous file's is not announced.
  const QString load = ":" + QString::number(m_loadRequest);
  for (const QString name : {"track-list", "duration", "time-pos"})
    command({"get_property", name}, name + load);
}
// One step of the audience clock, which arrives with every frame.
void Backend::clockTo(double seconds) {
  if (m_seekTarget >= 0) {
    if (m_seekAge.elapsed() < 1500 && std::abs(seconds - m_seekTarget) > 1)
      return; // From before the seek.
    m_seekTarget = -1;
  }
  m_position = seconds;
  if (m_clockAge.isValid() && m_clockAge.elapsed() < 90) {
    m_clockTimer.start(); // Shown if nothing newer follows.
    return;
  }
  m_clockTimer.stop();
  m_clockAge.start();
  emit positionChanged();
}
void Backend::applyItem() {
  if (!m_media || m_current < 0)
    return;
  const auto &i = m_liveItem;
  command({"set_property", "aid", i.audio});
  command({"set_property", "sid", i.subtitle});
  command({"set_property", "video-aspect-override",
           i.aspect == "4:3"    ? "4:3"
           : i.aspect == "16:9" ? "16:9"
                                : "-1"});
  command({"set_property", "panscan", i.aspect == "fill" ? 1 : 0});
  applyAudio();
}
void Backend::standby() {
  m_media = m_loaded = false;
  m_testing = false;
  m_paused = m_desiredPaused = true;
  m_position = m_duration = 0;
  m_seekTarget = -1;
  m_loadRequest = 0;
  m_entry = -1;
  updateLiveView();
  emit positionChanged();
  if (!localOutput()) {
    if (ready())
      m_cast.send({{"op", "stop"}});
    leaveStream();
    m_remoteState.clear();
    applyAudio();
    emit changed();
    return;
  }
  command({"stop"});
  if (!m_placeholder.isEmpty()) {
    if (QFileInfo::exists(m_placeholder)) {
      command({"loadfile", m_placeholder, "replace", -1,
               QJsonObject{{"vf", m_blackout ? "lavfi=[drawbox=c=black:t=fill]"
                                             : ""}}});
      command({"set_property", "pause", false});
    } else
      fail(tr("Standby image is missing. Showing black instead."));
  }
  emit changed();
}
void Backend::stop() {
  m_pendingId.clear();
  forgetAwaited();
  standby();
}
void Backend::togglePause() {
  if (!m_media) {
    play();
    return;
  }
  m_desiredPaused = !m_desiredPaused;
  if (localOutput())
    command({"set_property", "pause", m_desiredPaused});
  else
    m_cast.send({{"op", "pause"}, {"paused", m_desiredPaused}});
}
void Backend::pause() {
  if (!m_media)
    return;
  m_desiredPaused = true;
  if (localOutput())
    command({"set_property", "pause", true});
  else
    m_cast.send({{"op", "pause"}, {"paused", true}});
}
bool Backend::playable(int i) const {
  const auto &item = m_queue.items[i];
  return QFileInfo(item.path).isReadable() &&
         (localOutput() || item.castCompatible() || m_prep.prepared(item));
}
// Next and Previous pass over files that are gone, or they would never get
// beyond one.
void Backend::next() {
  if (!count())
    return;
  QStringList gone;
  for (int step = 1; step <= count(); ++step) {
    const int i = m_current + step;
    if (i >= count() && !m_repeat)
      break;
    if (QFileInfo(mediaPath(i % count())).isReadable()) {
      play(i % count());
      if (!gone.isEmpty())
        fail(tr("Skipped, because it cannot be played: %1").arg(gone.join(", ")));
      return;
    }
    gone << mediaTitle(i % count());
  }
  stop();
}
void Backend::previous() {
  if (m_current < 0)
    return;
  int i = qMax(0, m_current - 1);
  while (i > 0 && !QFileInfo(mediaPath(i)).isReadable())
    --i;
  play(i);
}
// The item ended by itself. An unattended playlist passes over what cannot be
// played instead of stopping on it.
void Backend::advance(const QString &problem) {
  QStringList skipped;
  if (m_continuous && m_failures < count())
    for (int step = 1; step <= count(); ++step) {
      const int i = m_current + step;
      if (i >= count() && !m_repeat)
        break;
      if (playable(i % count())) {
        play(i % count());
        m_unattended = true;
        if (!problem.isEmpty())
          fail(problem);
        else if (!skipped.isEmpty())
          fail(tr("Skipped, because it cannot be played: %1")
                   .arg(skipped.join(", ")));
        return;
      }
      skipped << mediaTitle(i % count());
    }
  m_failures = 0;
  standby();
  if (!problem.isEmpty())
    fail(problem);
  else if (!skipped.isEmpty())
    fail(tr("Skipped, because it cannot be played: %1").arg(skipped.join(", ")));
}
bool Backend::seekable() const {
  return !m_streaming || m_prep.prepared(m_liveItem);
}
void Backend::seek(double s) {
  // Until the item is open it has no position, only the start it was given.
  if (!m_media || !seekable() || (localOutput() ? !m_loaded : m_remoteState == "loading"))
    return;
  // Some files never state a duration; they can still be moved through.
  const double target = m_duration > 0 ? qBound(0., s, m_duration) : qMax(0., s);
  if (localOutput())
    command({"seek", target, "absolute+exact"}, "seek");
  else if (m_streaming) {
    // A receiver takes a stream for live even once it is whole, and lands
    // elsewhere than it is told. From here on it plays the copy.
    castMedia(m_prep.output(m_liveItem), target, m_desiredPaused);
    leaveStream();
  } else
    m_cast.send({{"op", "seek"},
                 {"position", target},
                 {"paused", m_desiredPaused}});
  m_position = m_seekTarget = target;
  m_seekAge.start();
  emit positionChanged();
  emit seeked(target);
  if (!localOutput())
    emit changed();
}
void Backend::applyAudio() {
  const int override = m_media && m_current >= 0 ? m_liveItem.volume : -1;
  if (!localOutput()) {
    if (ready() && !volumeFixed())
      m_cast.send({{"op", "volume"},
                   {"volume", override < 0 ? m_volume : override},
                   {"muted", m_muted}});
    return;
  }
  command({"set_property", "volume", override < 0 ? m_volume : override});
  command(
      {"set_property", "mute", m_muted || (m_blackout && !m_blackoutAudio)});
  command({"set_property", "audio-device",
           audioDeviceAvailable() ? m_audioDevice : "auto"},
          "audio:" + m_audioDevice);
}
void Backend::setVolume(int v) {
  if (qBound(0, v, 100) == m_volume)
    return;
  m_volume = qBound(0, v, 100);
  applyAudio();
  save();
  emit changed();
}
void Backend::setMuted(bool v) {
  if (m_muted == v)
    return;
  m_muted = v;
  applyAudio();
  emit changed();
}
void Backend::setSpeed(double v) {
  if (!localOutput())
    return;
  m_speed = qBound(.25, v, 3.);
  command({"set_property", "speed", m_speed});
  emit changed();
}
void Backend::setContinuous(bool v) {
  if (m_continuous == v)
    return;
  m_continuous = v;
  save();
  emit changed();
}
void Backend::setRepeat(bool v) {
  if (m_repeat == v)
    return;
  m_repeat = v;
  save();
  emit changed();
}
void Backend::cue(int i) {
  if (i < 0 || i >= count())
    return;
  m_cue = i;
  if (!m_media)
    m_current = i;
  resetCuePreview();
  save();
  emit cueChanged();
  emit changed();
}
void Backend::setCueSetting(const QString &key, const QVariant &v) {
  if (m_cue < 0 || m_cue >= count())
    return;
  auto &i = m_queue.items[m_cue];
  const auto before = i.json();
  if (key == "start") {
    const double start = v.toDouble();
    i.start = std::isfinite(start) ? qMax(0., start) : 0;
    if (i.duration >= 0)
      i.start = qMin(i.start, qMax(0., i.duration - .05));
  } else if (key == "volume")
    i.volume = qBound(-1, v.toInt(), 100);
  else if (key == "audio" || key == "subtitle") {
    const QString value = v.toString();
    if (!QueueItem::validTrack(value))
      return;
    if (key == "audio")
      i.audio = value;
    else
      i.subtitle = value;
  } else if (key == "aspect") {
    if (!QueueItem::validAspect(v.toString()))
      return;
    i.aspect = v.toString();
  } else
    return;
  if (i.json() == before)
    return;
  if (key == "start")
    resetCuePreview();
  // Cue edits are always private; they take effect only on the next explicit
  // Play cue.
  edited();
}
void Backend::resetCueSettings() {
  if (m_cue < 0)
    return;
  auto &i = m_queue.items[m_cue];
  i.start = 0;
  i.volume = -1;
  i.audio = "auto";
  i.subtitle = "no";
  i.aspect = "preserve";
  edited();
  resetCuePreview();
}
QVariantMap Backend::row(int index) const {
  if (index < 0 || index >= count())
    return {};
  const auto &item = m_queue.items[index];
  auto out = item.row();
  out["castStatus"] = m_queue.castStatus(item);
  return out;
}
bool Backend::castPending() const {
  return std::any_of(m_queue.items.begin(), m_queue.items.end(),
                     [this](const QueueItem &item) {
                       const auto status = m_queue.castStatus(item);
                       return !item.missing &&
                              (status == "needed" || status == "failed");
                     });
}
QVariantList Backend::playlist() const {
  QVariantList out;
  for (int i = 0; i < count(); ++i)
    out << row(i);
  return out;
}
void Backend::preparationChanged() {
  if (m_prepBatch)
    return; // Reported once, when the whole batch is queued.
  if (m_prep.pending() + m_resumePrep != m_savedPrep)
    save();
  emit playlistChanged();
}
void Backend::resumePreparation() {
  // Never on a connected display: a conversion nobody asked for tonight would
  // compete with the audience player. It waits for wireless output.
  if (m_resumePrep.isEmpty() || localOutput())
    return;
  m_prepBatch = true;
  const auto ids = m_resumePrep;
  for (const auto &id : ids) {
    const int i = m_queue.find(id);
    if (i < 0) {
      m_resumePrep.removeAll(id);
      continue;
    }
    const auto &item = m_queue.items[i];
    if (!item.castKnown)
      continue; // Its probe has not answered yet.
    m_resumePrep.removeAll(id);
    if (!item.castCompatible() && !m_prep.prepared(item) &&
        QFileInfo(item.path).isReadable())
      m_prep.enqueue(item);
  }
  m_prepBatch = false;
  preparationChanged();
}
void Backend::releaseOutput() {
  if (m_released)
    return;
  m_released = true;
  m_previewOnReclaim = m_previewEnabled;
  dismissIdentify();
  setPreviewEnabled(false);
  endProjection();
  flushSession();
  emit changed();
}
void Backend::reclaimOutput() {
  if (!m_released)
    return;
  m_released = false;
  setPreviewEnabled(m_previewOnReclaim);
  emit changed();
}
void Backend::prepareForCast(int index) {
  if (index >= 0 && index < count())
    m_prep.enqueue(m_queue.items[index]);
}
void Backend::prepareAllForCast() {
  m_prepBatch = true;
  for (const auto &item : m_queue.items)
    if (QFileInfo(item.path).isReadable())
      m_prep.enqueue(item);
  m_prepBatch = false;
  preparationChanged();
}
void Backend::cancelCastPrep(int index) {
  // What the audience is watching is not cut short.
  if (index >= 0 && index < count() &&
      m_prep.state(m_queue.items[index].id) != "streaming")
    m_prep.cancel(m_queue.items[index].id);
}
void Backend::relinkCue(const QUrl &url) {
  if (m_cue < 0 || !url.isLocalFile() ||
      !QFileInfo(url.toLocalFile()).isReadable()) {
    fail(tr("Choose a readable local replacement file."));
    return;
  }
  if (m_media && m_cue == m_current) {
    fail(tr("Stop the live item before relinking it."));
    return;
  }
  m_prep.cancel(mediaId(m_cue));
  m_queue.relink(m_cue, url.toLocalFile());
  resetCuePreview();
  edited();
}
void Backend::move(int from, int to) {
  if (from < 0 || to < 0 || from >= count() || to >= count() || from == to)
    return;
  const QString active = mediaId(m_current), cueId = mediaId(m_cue);
  m_queue.move(from, to);
  m_current = m_queue.find(active);
  m_cue = m_queue.find(cueId);
  edited();
}
void Backend::remove(int i) {
  if (i < 0 || i >= count())
    return;
  if (i == m_current && m_media)
    stop();
  const QString active = mediaId(m_current), cueId = mediaId(m_cue);
  m_prep.cancel(mediaId(i));
  m_queue.removeAt(i);
  m_current = m_queue.find(active);
  m_cue = m_queue.find(cueId);
  if (m_current < 0 && count())
    m_current = qMin(i, count() - 1);
  if (m_cue < 0 && count())
    m_cue = qMin(i, count() - 1);
  if (cueId != mediaId(m_cue))
    resetCuePreview();
  edited();
}
void Backend::shuffle() {
  const QString active = mediaId(m_current), cueId = mediaId(m_cue);
  m_queue.shuffle();
  m_current = m_queue.find(active);
  m_cue = m_queue.find(cueId);
  edited();
}
QString Backend::clock(double seconds) const {
  if (seconds < 0)
    return tr("Unknown");
  const int s = qMax(0, int(seconds));
  return s >= 3600
             ? QString("%1:%2:%3")
                   .arg(s / 3600)
                   .arg(s / 60 % 60, 2, 10, QChar('0'))
                   .arg(s % 60, 2, 10, QChar('0'))
             : QString("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QChar('0'));
}
void Backend::setPlaceholder(const QUrl &url) {
  const auto p = url.toLocalFile();
  if (!QFileInfo(p).isFile() || !QImageReader(p).canRead()) {
    fail(tr("Choose a readable local image file (PNG, JPEG or WebP)."));
    return;
  }
  m_placeholder = p;
  save();
  if (ready() && !m_media)
    standby();
  emit changed();
}
void Backend::clearPlaceholder() {
  m_placeholder.clear();
  save();
  if (ready() && !m_media)
    standby();
  emit changed();
}
void Backend::setBlackout(bool v) {
  if (!localOutput() || !projecting() || m_blackout == v)
    return;
  m_blackout = v;
  command({"set_property", "sub-visibility", !v});
  command({"set_property", "vf", v ? "lavfi=[drawbox=c=black:t=fill]" : ""},
          "blackout");
  applyAudio();
  emit changed();
}
void Backend::setBlackoutAudio(bool v) {
  if (m_blackoutAudio == v)
    return;
  m_blackoutAudio = v;
  applyAudio();
  save();
  emit changed();
}
bool Backend::audioDeviceAvailable() const {
  for (const auto &v : m_audioDevices)
    if (v.toMap()["id"].toString() == m_audioDevice)
      return true;
  return m_audioDevice == "auto";
}
void Backend::setAudioDevices(const QVariantList &devices) {
  m_audioDevices = {
      QVariantMap{{"id", "auto"}, {"label", tr("System default")}}};
  for (const auto &v : devices)
    if (v.toMap()["id"].toString() != "auto")
      m_audioDevices << v;
  if (!audioDeviceAvailable()) {
    m_deviceWarning =
        tr("Saved audio output %1 is unavailable. Using System default until "
           "it returns or you select another device.")
            .arg(m_audioDevice);
    fail(m_deviceWarning);
  }
  if (audioDeviceAvailable() && m_error == m_deviceWarning)
    m_error.clear();
  if (ready())
    applyAudio();
  emit devicesChanged();
  emit changed();
}
void Backend::refreshAudioDevices() {
  if (m_deviceProcess.state() != QProcess::NotRunning)
    return;
  m_deviceProcess.start("mpv", {"--no-config", "--audio-device=help"});
  // A sound server that does not answer must not disable Refresh for good.
  QTimer::singleShot(8000, &m_deviceProcess, &QProcess::kill);
}
void Backend::setAudioDevice(const QString &v) {
  bool found = false;
  for (const auto &d : m_audioDevices)
    if (d.toMap()["id"].toString() == v)
      found = true;
  if (!found) {
    fail(tr("That audio device is unavailable. Choose System default or "
            "reconnect it."));
    return;
  }
  m_audioDevice = v;
  applyAudio();
  save();
  emit changed();
}
void Backend::updateLiveView() {
  ++m_liveSerial;
  emit previewChanged();
}
QVariantMap Backend::liveView() const {
  if (!localOutput() || !projecting() || (!m_media && !m_testing))
    return {{"path", QString()}, {"serial", m_liveSerial}, {"start", 0.},
            {"subtitle", "no"}, {"aspect", "preserve"}};
  if (m_testing)
    return {{"path", m_runtime.filePath("test-pattern.png")},
            {"serial", m_liveSerial}, {"start", 0.}, {"subtitle", "no"},
            {"aspect", "preserve"}};
  return {{"path", m_liveItem.path}, {"serial", m_liveSerial},
          {"start", m_liveItem.start}, {"subtitle", m_liveItem.subtitle},
          {"aspect", m_liveItem.aspect}};
}
void Backend::setPreviewEnabled(bool v) {
  if (v && !localOutput())
    return;
  if (m_previewEnabled == v)
    return;
  m_previewEnabled = v;
  if (v) {
    m_cueTimer.start();
  } else {
    m_cueTimer.stop();
    if (m_cueProcess.state() != QProcess::NotRunning) {
      m_cueProcess.kill();
      m_cueProcess.waitForFinished(1000);
    }
    updateLiveView();
    m_cuePreview.clear();
  }
  emit changed();
  emit previewChanged();
}
void Backend::resetCuePreview() {
  // Reject an in-flight frame before changing the cue's identity or contents.
  m_cueToken.clear();
  m_cuePreview.clear();
  m_cueTimer.stop();
  if (m_cueProcess.state() != QProcess::NotRunning)
    m_cueProcess.kill();
  if (m_previewEnabled && m_cue >= 0)
    m_cueTimer.start();
  emit previewChanged();
}
void Backend::captureCue() {
  if (!m_previewEnabled || m_cue < 0)
    return;
  if (m_cueProcess.state() != QProcess::NotRunning) {
    m_cueProcess.kill();
    m_cueProcess.waitForFinished(1000);
  }
  m_cueToken =
      mediaId(m_cue) + QString::number(cueItem().value("start").toDouble());
  if (!m_cuePath.isEmpty())
    QFile::remove(m_cuePath);
  m_cuePreview.clear();
  m_cuePath =
      m_runtime.filePath(QString("cue-%1.png").arg(++m_captureSequence));
  QStringList args{"-v", "error", "-nostdin"};
  // Even "-ss 0" makes ffmpeg skip the only frame of a still image.
  if (const double start = cueItem().value("start").toDouble(); start > 0)
    args << "-ss" << QString::number(start);
  args << "-i" << mediaPath(m_cue) << "-frames:v" << "1" << "-vf"
       << "scale=480:-1" << "-an" << "-y" << m_cuePath;
  m_cueProcess.start("ffmpeg", args);
  const QString token = m_cueToken;
  QTimer::singleShot(10000, this, [this, token] {
    if (token == m_cueToken && m_cueProcess.state() != QProcess::NotRunning)
      m_cueProcess.kill();
  });
  emit previewChanged();
}
void Backend::readMessages() {
  m_buffer += m_socket.readAll();
  // A message may end the projection, and with it this buffer.
  for (qsizetype end; (end = m_buffer.indexOf('\n')) >= 0;) {
    const auto message = QJsonDocument::fromJson(m_buffer.first(end)).object();
    m_buffer.remove(0, end + 1);
    readMessage(message);
  }
}
void Backend::readMessage(const QJsonObject &o) {
  m_silent = 0;
  if (m_unresponsive) {
    m_unresponsive = false;
    m_error.clear();
    emit changed();
  }
  const QString event = o["event"].toString();
  if (event == "property-change") {
    const auto name = o["name"].toString();
    const auto v = o["data"];
    if (name == "time-pos") {
      if (m_loaded && v.isDouble())
        clockTo(v.toDouble());
    } else if (name == "duration") {
      if (m_loaded && v.isDouble() && m_duration != v.toDouble()) {
        m_duration = v.toDouble();
        emit changed();
      }
    } else if (name == "pause") {
      if (m_paused != v.toBool()) {
        m_paused = v.toBool();
        emit changed();
      }
    } else if (name == "speed") {
      if (m_speed != v.toDouble(1)) {
        m_speed = v.toDouble(1);
        emit changed();
      }
    } else if (name == "audio-device-list") {
      QVariantList devices;
      for (const auto &d : v.toArray())
        if (const auto device = d.toObject(); device["name"] != "auto")
          devices << QVariantMap{
              {"id", device["name"].toString()},
              {"label", device["description"].toString()}};
      if (!devices.isEmpty() && devices != m_audioDevices.mid(1))
        setAudioDevices(devices);
    }
  } else if (event == "start-file") {
    m_startedEntry = o["playlist_entry_id"].toInteger();
  } else if (event == "file-loaded") {
    if (m_media && m_startedEntry == m_entry)
      loaded();
  } else if (event == "end-file") {
    // The previous item's end can arrive after the next one was started.
    if (!m_media || o["playlist_entry_id"].toInteger() != m_entry)
      return;
    const auto reason = o["reason"].toString();
    if (reason == "eof") {
      m_failures = 0;
      advance();
    } else if (reason == "error") {
      const QString problem =
          tr("mpv could not play this file: %1")
              .arg(m_liveItem.displayTitle() + " · " +
                   o["file_error"].toString());
      if (m_unattended) {
        ++m_failures;
        advance(problem);
      } else {
        standby();
        fail(problem);
      }
    }
  } else if (event.isEmpty()) {
    const int request = o["request_id"].toInt();
    const QString purpose = m_requests.take(request);
    const QString error = o["error"].toString();
    const bool ok = error == "success";
    if (purpose == "load") {
      if (request != m_loadRequest)
        return;
      if (ok)
        m_entry = o["data"].toObject()["playlist_entry_id"].toInteger();
      else {
        standby();
        fail(tr("mpv: %1").arg(error));
      }
    } else if (purpose.contains(':') && !purpose.startsWith("audio:")) {
      if (ok && m_loaded && purpose.section(':', 1).toInt() == m_loadRequest)
        learnedAboutLive(purpose.section(':', 0, 0), o["data"]);
    } else if (!ok && !error.isEmpty() && purpose != "seek" &&
               purpose != "alive") {
      if (purpose.startsWith("audio:") && purpose.mid(6) != m_audioDevice)
        return;
      if (purpose == "blackout") {
        m_blackout = false;
        applyAudio();
      }
      fail(purpose.startsWith("audio:")
               ? tr("mpv could not apply the selected audio device: %1")
                     .arg(error)
               : tr("mpv: %1").arg(error));
    }
  }
}
void Backend::learnedAboutLive(const QString &name, const QJsonValue &value) {
  if (name == "duration") {
    m_duration = value.toDouble();
    emit changed();
  } else if (name == "time-pos") {
    clockTo(value.toDouble());
  } else if (name == "track-list") {
    // A track the file no longer has falls back to automatic audio and no
    // subtitles.
    const auto has = [&](const QString &type, const QString &wanted) {
      for (const auto &t : value.toArray())
        if (t.toObject()["type"] == type &&
            QString::number(t.toObject()["id"].toInt()) == wanted)
          return true;
      return wanted == "auto" || wanted == "no";
    };
    if (!has("audio", m_liveItem.audio))
      command({"set_property", "aid", "auto"});
    if (!has("sub", m_liveItem.subtitle))
      command({"set_property", "sid", "no"});
  }
}
bool Backend::savePlaylist(const QString &path, bool m3u) {
  if (path.isEmpty())
    return false;
  const QString target = QFileInfo(path).absoluteFilePath();
  for (const auto &i : m_queue.items)
    if (i.path == target) {
      fail(tr("%1 is one of the videos in this playlist. Choose another name.")
               .arg(path));
      return false;
    }
  QSaveFile f(path);
  QByteArray bytes;
  if (m3u) {
    bytes = "#EXTM3U\n";
    const QDir base(QFileInfo(path).absolutePath());
    for (const auto &i : m_queue.items) {
      const QString relative = base.relativeFilePath(i.path);
      if (relative.contains('\n') || relative.contains('\r')) {
        fail(tr("M3U cannot represent filenames containing line breaks. Save a "
                "Beam playlist instead."));
        return false;
      }
      bytes += ("./" + relative + "\n").toUtf8();
    }
  } else
    bytes = QJsonDocument(QJsonObject{{"format", "beam-playlist"},
                                      {"version", 2},
                                      {"items", m_queue.json()}})
                .toJson();
  if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size() ||
      !f.commit()) {
    fail(tr("Cannot save %1. Check the folder and permissions.").arg(path));
    return false;
  }
  if (!m3u) {
    m_playlistFile = QFileInfo(path).absoluteFilePath();
    m_dirty = false;
    save();
    emit changed();
  }
  return true;
}
bool Backend::loadPlaylist(const QString &path, bool discard) {
  if (m_dirty && !discard) {
    fail(tr("Save the current playlist or confirm discarding changes before "
            "opening another."));
    return false;
  }
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) {
    fail(tr("Cannot read playlist: %1").arg(path));
    return false;
  }
  // Choosing a film by mistake must not read all of it into memory.
  if (f.size() > 32 * 1024 * 1024) {
    fail(tr("This is not a supported Beam playlist (version 2)."));
    return false;
  }
  const auto bytes = f.readAll();
  QJsonArray items;
  const QDir base(QFileInfo(path).absolutePath());
  // A Beam playlist is recognised by content, whatever it was saved as.
  const bool m3u = (path.endsWith(".m3u", Qt::CaseInsensitive) ||
                    path.endsWith(".m3u8", Qt::CaseInsensitive)) &&
                   !bytes.trimmed().startsWith('{');
  if (m3u) {
    QStringDecoder utf8(QStringDecoder::Utf8);
    QString text = utf8(bytes);
    if (utf8.hasError()) // Plain .m3u files predate UTF-8.
      text = QString::fromLatin1(bytes);
    if (text.startsWith(QChar(0xfeff)))
      text.remove(0, 1);
    for (QString line : text.split('\n')) {
      if (line.endsWith('\r'))
        line.chop(1);
      if (line.isEmpty() || line.startsWith('#'))
        continue;
      // "Film: part one.mkv" is a name; only "scheme://" makes an address.
      static const QRegularExpression address("^[A-Za-z][A-Za-z0-9+.-]*://");
      if (address.match(line).hasMatch()) {
        line = QUrl(line).toLocalFile();
        if (line.isEmpty()) {
          fail(tr("Only local paths are supported in M3U playlists."));
          return false;
        }
      }
      items << QJsonObject{
          {"path", QDir::cleanPath(base.absoluteFilePath(line))}};
    }
    if (items.isEmpty()) {
      fail(tr("This playlist lists no local media."));
      return false;
    }
  } else {
    QJsonParseError error;
    const auto o = QJsonDocument::fromJson(bytes, &error).object();
    if (error.error != QJsonParseError::NoError ||
        o["format"] != "beam-playlist" || o["version"].toInt() != 2 ||
        !o["items"].isArray()) {
      fail(tr("This is not a supported Beam playlist (version 2)."));
      return false;
    }
    items = o["items"].toArray();
    for (const auto &v : items) {
      const auto p = v.toObject()["path"].toString();
      if (p.isEmpty() || !QDir::isAbsolutePath(p) ||
          !QUrl(p).scheme().isEmpty()) {
        fail(tr("Beam playlists require absolute local paths."));
        return false;
      }
    }
  }
  if (m_media || m_testing)
    stop();
  m_prep.cancelAll();
  m_resumePrep.clear();
  m_queue.load(items);
  m_current = m_cue = count() ? 0 : -1;
  m_playlistFile = m3u ? QString() : QFileInfo(path).absoluteFilePath();
  m_dirty = m3u;
  save();
  emit playlistChanged();
  emit cueChanged();
  emit changed();
  resetCuePreview();
  return true;
}
void Backend::chooseFiles(bool placeholder) {
  openPicker(placeholder ? "image" : "media");
}
void Backend::choosePlaylist(const QString &action) { openPicker(action); }
static const QString kPortal = "org.freedesktop.portal.Desktop",
                     kPortalRequest = "org.freedesktop.portal.Request";
void Backend::openPicker(const QString &action) {
  auto bus = QDBusConnection::sessionBus();
  if (!m_portalPath.isEmpty()) {
    if (m_pickerAge.elapsed() < 1000)
      return; // A double click asks once.
    // The last picker is forgotten or lost, such as after its portal restarted.
    // It must not disable every file button until Beam is restarted.
    bus.send(QDBusMessage::createMethodCall(kPortal, m_portalPath,
                                            kPortalRequest, "Close"));
    closePicker();
  }
  m_pickerAction = action;
  m_pickerAge.start();
  const QString token =
      "beam" + QString::number(QRandomGenerator::global()->generate());
  QString sender = bus.baseService().mid(1);
  sender.replace('.', '_');
  const QString path = m_portalPath =
      "/org/freedesktop/portal/desktop/request/" + sender + "/" + token;
  bus.connect(kPortal, path, kPortalRequest, "Response", this,
              SLOT(portalResponse(uint, QVariantMap)));
  const bool saving = action == "save" || action == "export";
  QVariantMap options{{"handle_token", token},
                      {"multiple", action == "media"},
                      {"modal", false}};
  if (saving)
    options["current_name"] =
        action == "save" ? "Screening.beam" : "Screening.m3u8";
  auto call = QDBusMessage::createMethodCall(
      kPortal, "/org/freedesktop/portal/desktop",
      "org.freedesktop.portal.FileChooser", saving ? "SaveFile" : "OpenFile");
  call << QString()
       << (saving               ? tr("Save playlist")
           : action == "image"  ? tr("Choose standby image")
           : action == "media"  ? tr("Add media")
           : action == "relink" ? tr("Relink cue")
                                : tr("Open playlist"))
       << options;
  auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(call), this);
  connect(watcher, &QDBusPendingCallWatcher::finished, this,
          [this, watcher, path](QDBusPendingCallWatcher *) {
            QDBusPendingReply<QDBusObjectPath> reply = *watcher;
            if (reply.isError() && path == m_portalPath) {
              closePicker();
              fail(tr("Cannot open the system file picker: %1")
                       .arg(reply.error().message()));
            }
            watcher->deleteLater();
          });
}
void Backend::closePicker() {
  QDBusConnection::sessionBus().disconnect(
      kPortal, m_portalPath, kPortalRequest, "Response", this,
      SLOT(portalResponse(uint, QVariantMap)));
  m_portalPath.clear();
}
void Backend::portalResponse(uint response, const QVariantMap &results) {
  closePicker();
  if (response != 0)
    return;
  const QStringList uris = qdbus_cast<QStringList>(results.value("uris"));
  QList<QUrl> urls;
  for (const auto &s : uris)
    urls << QUrl(s);
  if (urls.isEmpty())
    return;
  const auto url = urls.first();
  if (!url.isLocalFile()) {
    fail(tr("Choose a local file."));
    return;
  }
  if (m_pickerAction == "image")
    setPlaceholder(url);
  else if (m_pickerAction == "media")
    addFiles(urls);
  else if (m_pickerAction == "relink")
    relinkCue(url);
  else if (m_pickerAction == "save" || m_pickerAction == "export") {
    const bool m3u = m_pickerAction == "export";
    QString path = url.toLocalFile();
    // Without its ending it could not be told apart later. The picker has only
    // asked about replacing the name as typed.
    const QString full = path + (m3u ? ".m3u8" : ".beam");
    if (!isPlaylist(path) && !QFile::exists(path) && !QFile::exists(full))
      path = full;
    savePlaylist(path, m3u);
  } else
    loadPlaylist(url.toLocalFile(), m_pickerAction == "open-discard");
}
void Backend::identifyDisplays() {
  if (!localOutput())
    return;
  dismissIdentify();
  const QString inputPath = m_runtime.filePath("identify-input.conf");
  QFile input(inputPath);
  if (!input.open(QIODevice::WriteOnly) ||
      input.write("ESC quit\nMBTN_LEFT quit\n") < 0) {
    fail(tr("Cannot create the test pattern."));
    return;
  }
  input.close();
  for (int n = 0; n < m_screens.size(); ++n) {
    const QString connector = m_screens[n];
    QString manufacturer, model;
    for (auto *screen : QGuiApplication::screens())
      if (screen->name() == connector) {
        manufacturer = screen->manufacturer();
        model = screen->model();
      }
    QImage card(1280, 720, QImage::Format_RGB32);
    card.fill(Qt::black);
    QPainter painter(&card);
    QFont font("monospace");
    font.setPixelSize(54);
    painter.setFont(font);
    painter.setPen(Qt::white);
    painter.drawText(card.rect().adjusted(40, 40, -40, -40),
                     Qt::AlignCenter | Qt::TextWordWrap,
                     tr("Display %1\n%2\n%3 %4")
                         .arg(n + 1)
                         .arg(connector, manufacturer, model));
    painter.end();
    const QString path = m_runtime.filePath(QString("identify-%1.png").arg(n));
    if (!card.save(path)) {
      dismissIdentify();
      fail(tr("Cannot create the test pattern."));
      return;
    }
    // Qt's top-level screen hint can be ignored on Wayland. Route these
    // temporary cards through the same connector-aware mpv path as projection.
    auto *process = new QProcess(this);
    m_identify << process;
    endWithBeam(*process);
    process->setStandardOutputFile(QProcess::nullDevice());
    process->setStandardErrorFile(QProcess::nullDevice());
    connect(
        process, &QProcess::errorOccurred, this,
        [this](QProcess::ProcessError) {
          dismissIdentify();
          fail(tr("Cannot start mpv. Install the mpv package and try again."));
        });
    connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
            this, [this](int, QProcess::ExitStatus) { dismissIdentify(); });
    QStringList args{"--no-config",
                     "--terminal=no",
                     "--osc=no",
                     "--osd-level=0",
                     "--audio=no",
                     "--image-display-duration=inf",
                     "--input-default-bindings=no",
                     "--input-vo-keyboard=yes",
                     "--input-conf=" + inputPath,
                     "--cursor-autohide=always",
                     "--screen-name=" + connector,
                     "--fs-screen-name=" + connector};
    if (m_headless)
      args << "--vo=null" << "--ao=null";
    else
      args << "--fullscreen=yes" << "--force-window=immediate"
           << "--wayland-app-id=beam-identify"
           << "--title=Beam display identification";
    args << "--" << path;
    process->start("mpv", args);
  }
  m_identifyTimer.start();
}
void Backend::dismissIdentify() {
  m_identifyTimer.stop();
  const auto processes = m_identify;
  m_identify.clear();
  for (auto *process : processes) {
    disconnect(process, nullptr, this, nullptr);
    if (process->state() == QProcess::NotRunning) {
      process->deleteLater();
      continue;
    }
    connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
            process, &QObject::deleteLater);
    process->terminate();
    QTimer::singleShot(500, process, &QProcess::kill);
  }
}
void Backend::testPattern() {
  if (!localOutput())
    return;
  if (m_media) {
    fail(tr("Stop playback before showing a test pattern."));
    return;
  }
  if (!ready()) {
    fail(tr("Start projection before showing a test pattern."));
    return;
  }
  QImage image(1280, 720, QImage::Format_RGB32);
  QPainter p(&image);
  const QColor colors[] = {Qt::white,   Qt::yellow, Qt::cyan, Qt::green,
                           Qt::magenta, Qt::red,    Qt::blue, Qt::black};
  for (int i = 0; i < 8; ++i)
    p.fillRect(i * 160, 0, 160, 720, colors[i]);
  p.setPen(QPen(Qt::white, 4));
  p.drawRect(2, 2, 1275, 715);
  p.setPen(QPen(Qt::black, 3));
  p.drawEllipse(QPoint(640, 360), 250, 250);
  p.drawLine(600, 360, 680, 360);
  p.drawLine(640, 320, 640, 400);
  p.end();
  const QString path = m_runtime.filePath("test-pattern.png");
  if (!image.save(path)) {
    fail(tr("Cannot create the test pattern."));
    return;
  }
  m_testing = true;
  command({"loadfile", path, "replace", -1,
           QJsonObject{
               {"vf", m_blackout ? "lavfi=[drawbox=c=black:t=fill]" : ""}}});
  command({"set_property", "pause", false});
  updateLiveView();
  emit changed();
}
