#pragma once
#include <QElapsedTimer>
#include <QImage>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTimer>
#include <array>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
struct mpv_handle;
struct mpv_render_context;
// A silent, real-time picture inside the controller. Each view owns a private
// libmpv player, separate from the audience process, so previewing can never
// disturb the projection. Frames are rendered on a worker thread and the last
// one stays on screen until the next is ready: the picture never blinks.
//
// The Cue monitor drives it with `start` and `playing`. The Output monitor also
// passes `position`, the audience player's reported time, and the view keeps
// itself on that clock with small speed trims, or a seek after a jump.
class MpvView : public QQuickItem {
  Q_OBJECT
  Q_PROPERTY(QString source READ source WRITE setSource NOTIFY sourceChanged)
  Q_PROPERTY(int serial READ serial WRITE setSerial NOTIFY sourceChanged)
  Q_PROPERTY(double start READ start WRITE setStart NOTIFY sourceChanged)
  Q_PROPERTY(QString subtitle READ subtitle WRITE setSubtitle NOTIFY sourceChanged)
  Q_PROPERTY(QString aspect READ aspect WRITE setAspect NOTIFY sourceChanged)
  Q_PROPERTY(bool playing READ playing WRITE setPlaying NOTIFY sourceChanged)
  Q_PROPERTY(double speed READ speed WRITE setSpeed NOTIFY sourceChanged)
  Q_PROPERTY(double position READ position WRITE setPosition NOTIFY sourceChanged)
  Q_PROPERTY(bool hasFrame READ hasFrame NOTIFY hasFrameChanged)
  Q_PROPERTY(bool failed READ failed NOTIFY failedChanged)
  Q_PROPERTY(double time READ time NOTIFY timeChanged)
  Q_PROPERTY(bool atEnd READ atEnd NOTIFY atEndChanged)
public:
  explicit MpvView(QQuickItem *parent = nullptr);
  ~MpvView() override;
  QString source() const { return m_source; }
  int serial() const { return m_serial; }
  double start() const { return m_start; }
  QString subtitle() const { return m_subtitle; }
  QString aspect() const { return m_aspect; }
  bool playing() const { return m_playing; }
  double speed() const { return m_speed; }
  double position() const { return m_position; }
  bool hasFrame() const { return m_hasFrame; }
  bool failed() const { return m_failed; }
  double time() const { return m_time; }
  // The last frame is up. It can come well before the file's stated duration.
  bool atEnd() const { return m_atEnd; }
  // The picture belongs to the current source, not a held previous one.
  bool current() const { return m_current; }
  int framesShown() const { return m_framesShown; }
  int seeks() const { return m_seeks; }
  QImage image();
  Q_INVOKABLE void restart() { seekTo(m_start); }
  void setSource(const QString &value);
  void setSerial(int value); // A new serial replays an unchanged source.
  void setStart(double value);
  void setSubtitle(const QString &value);
  void setAspect(const QString &value);
  void setPlaying(bool value);
  void setSpeed(double value);
  void setPosition(double value); // Negative: no clock to follow.
signals:
  void sourceChanged();
  void hasFrameChanged();
  void failedChanged();
  void timeChanged();
  void atEndChanged();
  void ended();

protected:
  QSGNode *updatePaintNode(QSGNode *node, UpdatePaintNodeData *) override;
  void geometryChange(const QRectF &now, const QRectF &before) override;
  void itemChange(ItemChange change, const ItemChangeData &data) override;
  bool eventFilter(QObject *object, QEvent *event) override;

private:
  bool create();
  void destroy();
  void reload(); // Coalesces binding updates into one load.
  void load();
  void seekTo(double seconds);
  void follow();
  void applySpeed(double value);
  void setHasFrame(bool value);
  void setFailed(bool value);
  void setAtEnd(bool value);
  void drainEvents();
  void frameReady(int epoch);
  void resizeTarget();
  void wakeRenderer();
  void renderLoop();
  void updateHidden();
  mpv_handle *m_mpv = nullptr;
  mpv_render_context *m_render = nullptr;
  QString m_source, m_subtitle = "no", m_aspect = "preserve";
  int m_serial = 0, m_framesShown = 0, m_seeks = 0;
  double m_start = 0, m_speed = 1, m_appliedSpeed = 1, m_position = -1,
         m_time = 0, m_pendingSeek = -1;
  bool m_playing = false, m_hasFrame = false, m_failed = false,
       m_reloadQueued = false, m_seeking = false, m_dirtyImage = false, m_current = false,
       m_atEnd = false;
  // A load is accepted step by step, so late events and frames of the previous
  // file can never be shown as the new one.
  quint64 m_loadId = 0;
  enum { Idle, Requested, Accepted, Started, Showing } m_stage = Idle;
  QElapsedTimer m_positionAge, m_timeAge, m_catchUpAge;
  int m_catchUpWait = 0; // Milliseconds; grows while catching up fails.
  QTimer m_followTimer, m_holdTimer, m_pictureTimer;
  std::atomic<bool> m_draining = false; // A visit to drainEvents is on its way.
  std::atomic<bool> m_hidden = false;   // Nobody can see the window.
  std::thread m_thread;
  std::mutex m_mutex;
  std::condition_variable m_wake;
  bool m_quit = false, m_frameDue = false, m_redraw = false;
  QSize m_target{640, 360};
  QImage m_image;
  int m_epoch = 0, m_imageEpoch = -1;
  QPointer<QQuickWindow> m_window;
};
