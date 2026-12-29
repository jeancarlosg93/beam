#pragma once
#include "castoutput.h"
#include "castprep.h"
#include "queue.h"
#include <QElapsedTimer>
#include <QJsonArray>
#include <QLocalSocket>
#include <QObject>
#include <QProcess>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
class Backend : public QObject {
  friend class BeamTests;
  Q_OBJECT
  Q_PROPERTY(
      QString outputMode READ outputMode WRITE setOutputMode NOTIFY changed)
  Q_PROPERTY(bool localOutput READ localOutput NOTIFY changed)
  Q_PROPERTY(QVariantList receivers READ receivers NOTIFY receiversChanged)
  Q_PROPERTY(QString receiver READ receiver WRITE setReceiver NOTIFY changed)
  Q_PROPERTY(bool discovering READ discovering NOTIFY changed)
  // Rows for the playlist view. The clock, device lists and cue have signals of
  // their own, so playing a video or editing a cue updates only what shows it.
  Q_PROPERTY(QAbstractItemModel *queue READ queue CONSTANT)
  Q_PROPERTY(int count READ count NOTIFY playlistChanged)
  Q_PROPERTY(bool castPending READ castPending NOTIFY playlistChanged)
  // Of the Chromecast copy being made; its own signal, so progress never
  // rebuilds the playlist.
  Q_PROPERTY(double castProgress READ castProgress NOTIFY castProgressChanged)
  Q_PROPERTY(QStringList screens READ screens NOTIFY screensChanged)
  Q_PROPERTY(QStringList screenLabels READ screenLabels NOTIFY screensChanged)
  Q_PROPERTY(QString screen READ screen WRITE setScreen NOTIFY changed)
  Q_PROPERTY(int current READ current NOTIFY changed)
  Q_PROPERTY(int cueIndex READ cueIndex NOTIFY changed)
  Q_PROPERTY(QVariantMap cueItem READ cueItem NOTIFY cueChanged)
  Q_PROPERTY(QString totalDuration READ totalDuration NOTIFY playlistChanged)
  Q_PROPERTY(QString playlistName READ playlistName NOTIFY changed)
  Q_PROPERTY(bool dirty READ dirty NOTIFY changed)
  Q_PROPERTY(bool projecting READ projecting NOTIFY changed)
  Q_PROPERTY(bool playing READ playing NOTIFY changed)
  Q_PROPERTY(bool mediaActive READ mediaActive NOTIFY changed)
  Q_PROPERTY(bool ready READ ready NOTIFY changed)
  Q_PROPERTY(double position READ position NOTIFY positionChanged)
  Q_PROPERTY(double duration READ duration NOTIFY changed)
  Q_PROPERTY(bool seekable READ seekable NOTIFY changed)
  Q_PROPERTY(int volume READ volume WRITE setVolume NOTIFY changed)
  Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY changed)
  Q_PROPERTY(bool volumeFixed READ volumeFixed NOTIFY changed)
  Q_PROPERTY(double speed READ speed WRITE setSpeed NOTIFY changed)
  Q_PROPERTY(bool continuous READ continuous WRITE setContinuous NOTIFY changed)
  Q_PROPERTY(bool repeat READ repeat WRITE setRepeat NOTIFY changed)
  Q_PROPERTY(QString placeholder READ placeholder NOTIFY changed)
  Q_PROPERTY(QUrl placeholderUrl READ placeholderUrl NOTIFY changed)
  Q_PROPERTY(QString error READ error NOTIFY changed)
  Q_PROPERTY(bool blackout READ blackout WRITE setBlackout NOTIFY changed)
  Q_PROPERTY(bool blackoutAudio READ blackoutAudio WRITE setBlackoutAudio NOTIFY
                 changed)
  Q_PROPERTY(bool previewEnabled READ previewEnabled WRITE setPreviewEnabled
                 NOTIFY changed)
  // What the audience player was last told to show, for the Output monitor.
  Q_PROPERTY(QVariantMap liveView READ liveView NOTIFY previewChanged)
  Q_PROPERTY(QString cuePreview READ cuePreview NOTIFY previewChanged)
  Q_PROPERTY(QString outputState READ outputState NOTIFY changed)
  Q_PROPERTY(QVariantList audioDevices READ audioDevices NOTIFY devicesChanged)
  Q_PROPERTY(
      QString audioDevice READ audioDevice WRITE setAudioDevice NOTIFY changed)
  Q_PROPERTY(bool audioDeviceAvailable READ audioDeviceAvailable NOTIFY changed)
  Q_PROPERTY(bool testing READ testing NOTIFY changed)
public:
  explicit Backend(const QString &stateFile = {}, bool headless = false,
                   QObject *parent = nullptr);
  ~Backend() override;
  QVariantList playlist() const;
  QAbstractItemModel *queue() { return &m_queue; }
  bool castPending() const;
  int count() const { return m_queue.items.size(); }
  QString mediaPath(int index) const {
    return index >= 0 && index < count() ? m_queue.items[index].path
                                         : QString();
  }
  Q_INVOKABLE QString mediaTitle(int index) const {
    return index >= 0 && index < count() ? m_queue.items[index].displayTitle()
                                         : QString();
  }
  Q_INVOKABLE QString mediaId(int index) const {
    return index >= 0 && index < count() ? m_queue.items[index].id : QString();
  }
  Q_INVOKABLE void cue(int index);
  void pause();
  QStringList screens() const { return m_screens; }
  QStringList screenLabels() const { return m_screenLabels; }
  QString screen() const { return m_screen; }
  int current() const { return m_current; }
  int cueIndex() const { return m_cue; }
  QVariantMap cueItem() const { return row(m_cue); }
  double castProgress() const { return m_prep.progress(); }
  QString totalDuration() const { return m_queue.total(); }
  QString playlistName() const;
  bool dirty() const { return m_dirty; }
  QString outputMode() const { return m_outputMode; }
  bool localOutput() const { return m_outputMode == "local"; }
  QVariantList receivers() const { return m_receivers; }
  QString receiver() const {
    return m_outputMode == "dlna" ? m_dlnaReceiver : m_receiver;
  }
  bool discovering() const { return m_cast.discovering(); }
  void setOutputMode(const QString &mode);
  void setReceiver(const QString &id);
  Q_INVOKABLE void discoverReceivers();
  bool projecting() const {
    return localOutput() ? m_process.state() != QProcess::NotRunning
                         : m_cast.active();
  }
  bool playing() const { return m_media && !m_paused; }
  // What the operator asked for. A receiver that loads does neither yet.
  bool pauseWanted() const { return m_desiredPaused; }
  bool mediaActive() const { return m_media; }
  bool ready() const {
    return localOutput() ? m_socket.state() == QLocalSocket::ConnectedState
                         : m_cast.ready();
  }
  bool volumeFixed() const { return !localOutput() && m_cast.fixedVolume(); }
  double position() const { return m_position; }
  double duration() const { return m_duration; }
  int volume() const { return m_volume; }
  bool muted() const { return m_muted; }
  double speed() const { return localOutput() ? m_speed : 1.; }
  bool continuous() const { return m_continuous; }
  bool repeat() const { return m_repeat; }
  QString placeholder() const { return m_placeholder; }
  QUrl placeholderUrl() const {
    return m_placeholder.isEmpty() ? QUrl() : QUrl::fromLocalFile(m_placeholder);
  }
  QString error() const { return m_error; }
  bool blackout() const { return m_blackout; }
  bool blackoutAudio() const { return m_blackoutAudio; }
  bool previewEnabled() const { return m_previewEnabled; }
  QVariantMap liveView() const;
  QString cuePreview() const { return m_cuePreview; }
  QString outputState() const;
  QVariantList audioDevices() const { return m_audioDevices; }
  QString audioDevice() const { return m_audioDevice; }
  bool audioDeviceAvailable() const;
  bool testing() const { return m_testing; }
  void setScreen(const QString &value);
  void setVolume(int value);
  void setMuted(bool value);
  void setSpeed(double value);
  void setContinuous(bool value);
  void setRepeat(bool value);
  void setBlackout(bool value);
  void setBlackoutAudio(bool value);
  void setPreviewEnabled(bool value);
  void setAudioDevice(const QString &value);
  void setAudioDevices(const QVariantList &devices);
  void updateScreens(const QStringList &names, const QStringList &labels);
  Q_INVOKABLE void refreshAudioDevices();
  // Adds media. A single Beam or M3U playlist is opened instead.
  Q_INVOKABLE void addFiles(const QList<QUrl> &urls);
  Q_INVOKABLE void chooseFiles(bool placeholder = false);
  Q_INVOKABLE void choosePlaylist(const QString &action);
  Q_INVOKABLE bool savePlaylist(const QString &path, bool m3u = false);
  Q_INVOKABLE bool loadPlaylist(const QString &path, bool discard = false);
  // The playlist given to addFiles, once unsaved changes may be dropped.
  Q_INVOKABLE void openWaiting();
  Q_INVOKABLE void setCueSetting(const QString &key, const QVariant &value);
  Q_INVOKABLE void resetCueSettings();
  Q_INVOKABLE void relinkCue(const QUrl &url);
  Q_INVOKABLE void clearPlaceholder();
  Q_INVOKABLE void project();
  Q_INVOKABLE void endProjection();
  Q_INVOKABLE void play(int index = -1, bool paused = false);
  Q_INVOKABLE void playCue() { play(m_cue); }
  Q_INVOKABLE void togglePause();
  Q_INVOKABLE void stop();
  Q_INVOKABLE void next();
  Q_INVOKABLE void previous();
  Q_INVOKABLE void seek(double seconds);
  // Not while the receiver plays what has no whole copy yet.
  bool seekable() const;
  // Steps add up, however fast they come.
  Q_INVOKABLE void seekBy(double seconds) { seek(m_position + seconds); }
  Q_INVOKABLE void move(int from, int to);
  Q_INVOKABLE void remove(int index);
  Q_INVOKABLE void shuffle();
  Q_INVOKABLE void prepareForCast(int index);
  Q_INVOKABLE void prepareAllForCast();
  Q_INVOKABLE void cancelCastPrep(int index);
  Q_INVOKABLE void identifyDisplays();
  Q_INVOKABLE void dismissIdentify();
  Q_INVOKABLE void testPattern();
  Q_INVOKABLE void dismissError() {
    m_error.clear();
    emit changed();
  }
  Q_INVOKABLE QString clock(double seconds) const;
  void setPlaceholder(const QUrl &url);
  // The window has closed while Chromecast copies are still being made: the
  // audience output closes as on quit, and preparation carries on windowless.
  void releaseOutput();
  // Its window is back. Until then nothing may reach the audience.
  void reclaimOutput();
  bool released() const { return m_released; }
  // Writes a pending session now and waits for it.
  void flushSession();
  // Another Beam owns the session file: work normally, but never write it.
  void leaveSessionAlone();
signals:
  void changed();
  void positionChanged();
  void playlistChanged();
  void cueChanged();
  void screensChanged();
  void receiversChanged();
  void devicesChanged();
  void discardNeeded(); // openWaiting() waits for the operator's answer.
  void castProgressChanged();
  void previewChanged();
  void seeked(double seconds);
private slots:
  void portalResponse(uint response, const QVariantMap &results);

private:
  int command(const QJsonArray &args, const QString &purpose = {});
  void readMessages();
  void readMessage(const QJsonObject &message);
  void startLive(bool paused);
  void loaded();
  void learnedAboutLive(const QString &name, const QJsonValue &value);
  void advance(const QString &problem = {});
  bool playable(int index) const;
  void clockTo(double seconds);
  void playerSaid(const QByteArray &text);
  void playerStopped(int code, QProcess::ExitStatus status);
  void checkPlayer();
  void restoreSession();
  void standby();
  void castMedia(const QString &path, double start, bool paused);
  void leaveStream();
  void forgetAwaited();
  void save();
  void writeSession();
  void edited();
  void refreshScreens();
  void fail(const QString &message);
  void applyItem();
  void applyAudio();
  void captureCue();
  void resetCuePreview();
  void updateLiveView();
  void openPicker(const QString &action);
  void closePicker();
  // Re-queues preparations saved by an earlier session once each item's probe
  // says whether it still needs a copy.
  void resumePreparation();
  void preparationChanged();
  QVariantMap row(int index) const;
  CastOutput m_cast;
  CastPrep m_prep;
  QStringList m_resumePrep, m_savedPrep;
  bool m_prepBatch = false, m_released = false, m_previewOnReclaim = false;
  // The receivers last chosen: a Chromecast's id, and a DLNA TV's.
  QString m_outputMode = "local", m_receiver, m_dlnaReceiver;
  QString m_remoteState, m_remoteId;
  // Beam's volume while m_volume is that of the TV; -1 when it is Beam's.
  int m_ownVolume = -1;
  int m_remoteSequence = 0;
  // An unprepared item plays once its stream has a head start. Until then what
  // the audience sees stays as it is.
  QString m_awaitedId;
  bool m_awaitedPaused = false;
  bool m_streaming = false; // The receiver plays CastPrep's stream.
  QVariantList m_receivers;
  MediaQueue m_queue;
  QueueItem m_liveItem;
  // The load the audience player was last asked for, and the one it is on.
  // Events of any other load are news about something already replaced.
  int m_loadRequest = 0;
  qint64 m_entry = -1, m_startedEntry = -1;
  bool m_loaded = false;
  // After a seek the clock shows its target until the player gets there.
  double m_seekTarget = -1;
  QElapsedTimer m_seekAge, m_clockAge, m_readyAge, m_pickerAge;
  QTimer m_clockTimer, m_healthTimer;
  bool m_ending = false, m_unresponsive = false;
  int m_silent = 0;   // Health questions without an answer.
  int m_failures = 0; // Unplayable items in a row.
  bool m_unattended = false; // Auto next chose the current item, not a person.
  // Reopens the output where it was after the player crashed.
  struct {
    bool armed = false, playing = false, paused = false, blackout = false;
    double position = 0;
  } m_recovery;
  QStringList m_screens, m_screenLabels;
  QString m_screen, m_placeholder, m_error, m_stateFile, m_playlistFile,
      m_pickerAction;
  int m_current = -1, m_cue = -1, m_volume = 80;
  double m_position = 0, m_duration = 0, m_speed = 1;
  bool m_media = false, m_paused = true, m_muted = false, m_dirty = false;
  bool m_desiredPaused = true, m_pendingPaused = false;
  bool m_continuous = false, m_repeat = false, m_headless;
  bool m_blackout = false, m_blackoutAudio = true, m_previewEnabled = false,
       m_testing = false;
  QString m_pendingId, m_audioDevice = "auto", m_cuePreview;
  QString m_cuePath, m_cueToken, m_deviceWarning, m_waitingPlaylist,
      m_portalPath;
  int m_retries = 0, m_requestId = 0, m_captureSequence = 0,
      m_liveSerial = 0;
  QHash<int, QString> m_requests;
  QVariantList m_audioDevices;
  QList<QProcess *> m_identify;
  QProcess m_process, m_deviceProcess, m_cueProcess;
  QLocalSocket m_socket;
  QTimer m_connectTimer, m_cueTimer, m_identifyTimer;
  QTemporaryDir m_runtime;
  QByteArray m_buffer, m_log, m_written;
  QTimer m_saveTimer;
  bool m_sessionBlocked = false;
  QThreadPool m_writer; // One thread; last, so it finishes before the rest goes.
};
