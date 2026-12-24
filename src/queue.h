#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QQueue>
#include <QVariantList>
struct QueueItem {
  QString id, path;
  QString title; // From the media's own metadata; empty when it has none.
  double duration = -1, start = 0;
  int volume = -1;
  QString audio = "auto", subtitle = "no", aspect = "preserve";
  QVariantList tracks;
  // Chromecast Default Media Receiver compatibility, from the last probe.
  // Unknown items are sent unchanged, as before probing existed.
  bool castKnown = false, castContainerOk = false, castVideoOk = false,
       castAudioOk = false, castHasAudio = false;
  bool castCompatible() const {
    return !castKnown || (castContainerOk && castVideoOk && castAudioOk);
  }
  // What people read: the embedded title, or else the file name.
  QString displayTitle() const;
  QJsonObject json() const;
  QVariantMap row() const; // As the playlist shows it.
};
// Owns playlist data and a single asynchronous probe, independent of audience
// playback.
class MediaQueue : public QObject {
  Q_OBJECT
public:
  explicit MediaQueue(QObject *parent = nullptr);
  ~MediaQueue();
  QList<QueueItem> items;
  QVariantList list() const;
  QJsonArray json() const;
  void load(const QJsonArray &array);
  void add(const QString &path);
  void probe(const QString &id);
  int index(const QString &id) const;
  QString total() const;
signals:
  void updated();
  void failed(const QString &message);

private:
  void probeNext();
  QProcess m_probe;
  QQueue<QString> m_pending;
  QString m_probing, m_probePath;
  int m_probeGeneration = 0;
};
