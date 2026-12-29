#pragma once
#include "queue.h"
#include <QHash>
#include <QObject>
#include <QEventLoopLocker>
#include <QProcess>
#include <QQueue>
#include <QTimer>
#include <memory>

// Makes Chromecast-ready MP4 copies, one at a time, ahead of a screening or
// while the first showing is already on. Compatible streams are copied; only
// what the receiver cannot decode is re-encoded. Copies are cached by source
// path, size and modification time; originals are untouched.
class CastPrep : public QObject {
  Q_OBJECT
public:
  explicit CastPrep(QObject *parent = nullptr);
  ~CastPrep() override;
  static QString cacheDirectory();
  // The copy of a file with exactly this size and modification time.
  static QString copyPath(const QString &path, qint64 size, qint64 modified);
  // Where the prepared copy of this item lives (whether or not it exists yet).
  QString output(const QueueItem &item) const;
  bool prepared(const QueueItem &item) const;
  void enqueue(const QueueItem &item);
  void cancel(const QString &id);
  void cancelAll();
  // Converts this item now, ahead of any other, and writes an HLS stream beside
  // the copy so that it can be played meanwhile. Returns the stream's playlist
  // once it has a head start, and nothing before; itemChanged() tells when.
  // There is one stream at a time: another item's is given up.
  QString stream(const QueueItem &item);
  // Nobody plays the stream any more. The copy is still finished.
  void endStream();
  // "", "queued", "preparing", "streaming" (preparing, and playable meanwhile)
  // or "failed".
  QString state(const QString &id) const;
  double progress() const { return m_progress; } // Of the running job.
  bool busy() const { return !m_job.id.isEmpty() || !m_jobs.isEmpty(); }
  // Ids still to prepare, the running one first; saved so work resumes later.
  QStringList pending() const;
  // The app keeps running, windowless, until queued copies are finished.
  // Off by default so tests and command-line tools are unaffected.
  static void keepApplicationAlive(bool on);
signals:
  void updated();
  void itemChanged(const QString &id); // Its state(), or its copy.
  // Only the running job's percentage moved; nothing else changed.
  void progressed();
  void failed(const QString &title, const QString &message);
  // Converting is not fast enough to play meanwhile. It goes on as usual.
  void streamTooSlow(const QString &id);

private:
  friend class BeamTests;
  struct Job {
    QString id, input, output, title;
    double duration = -1;
    bool copyVideo = false, copyAudio = false, hasAudio = false,
         hardware = false, stream = false;
  };
  Job makeJob(const QueueItem &item) const;
  QStringList arguments(const Job &job) const;
  // The partial file carries this process's id so another Beam never deletes it.
  static QString partPath(const Job &job);
  static QString streamPath(const Job &job);
  void checkStream();
  void closeStream();
  void removeStream();
  void holdWhileBusy();
  void startNext();
  void finish(int code);
  void read();
  QProcess m_ffmpeg;
  QQueue<Job> m_jobs;
  Job m_job;
  double m_progress = 0;
  QByteArray m_buffer, m_errors;
  QHash<QString, QString> m_failed;
  bool m_cancelling = false;
  bool m_displaced = false; // Cancelled by stream(), to make room.
  struct {
    QString id, path;    // Its playlist; the segments are beside it.
    bool ready = false;  // It has its head start.
    bool wanted = false; // Playing, or about to.
    bool slow = false;   // Its head start took too long.
    bool cut = false;    // It ends before the video does.
  } m_stream;
  QTimer m_streamDeadline;
  std::unique_ptr<QEventLoopLocker> m_keepAlive;
  static bool s_keepAlive;
};
