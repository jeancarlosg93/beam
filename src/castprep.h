#pragma once
#include "queue.h"
#include <QHash>
#include <QObject>
#include <QProcess>
#include <QQueue>

// Prepares Chromecast-ready MP4 copies ahead of a screening, one at a time,
// so nothing is transcoded while the audience watches. Compatible streams are
// copied; only what the receiver cannot decode is re-encoded. Copies are
// cached by source path, size and modification time; originals are untouched.
class CastPrep : public QObject {
  Q_OBJECT
public:
  explicit CastPrep(QObject *parent = nullptr);
  ~CastPrep() override;
  static QString cacheDirectory();
  // Where the prepared copy of this item lives (whether or not it exists yet).
  QString output(const QueueItem &item) const;
  bool prepared(const QueueItem &item) const;
  void enqueue(const QueueItem &item);
  void cancel(const QString &id);
  void cancelAll();
  // "", "queued", "preparing" or "failed".
  QString state(const QString &id) const;
  double progress(const QString &id) const;
  bool busy() const { return !m_job.id.isEmpty() || !m_jobs.isEmpty(); }
signals:
  void updated();
  void failed(const QString &title, const QString &message);

private:
  struct Job {
    QString id, input, output, title;
    double duration = -1;
    bool copyVideo = false, copyAudio = false, hasAudio = false,
         hardware = false;
  };
  QStringList arguments(const Job &job) const;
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
};
