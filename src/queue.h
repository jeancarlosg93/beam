#pragma once
#include <QAbstractListModel>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>
#include <QQueue>
#include <QTimer>
#include <QVariantList>
#include <functional>
#include <memory>
#include <vector>
// What ffprobe found in a file. Kept between sessions, so a library is
// inspected once and not on every launch.
struct MediaInfo {
  double duration = -1;
  QString title; // From the media's own metadata; empty when it has none.
  QVariantList tracks;
  // Chromecast Default Media Receiver compatibility, from the last probe.
  // Unknown items are sent unchanged, as before probing existed.
  bool castKnown = false, castContainerOk = false, castVideoOk = false,
       castAudioOk = false, castHasAudio = false;
  QJsonObject infoJson() const;
  static MediaInfo fromJson(const QJsonObject &o);
};
struct QueueItem : MediaInfo {
  QString id, path;
  double start = 0;
  int volume = -1;
  QString audio = "auto", subtitle = "no", aspect = "preserve";
  // As last seen on disk. Rows show these instead of asking the disk each time.
  bool missing = false, prepared = false;
  qint64 size = -1, modified = -1;         // Of the contents that were probed.
  qint64 seenSize = -1, seenModified = -1; // At the last look.
  QString castCopy; // Where the Chromecast copy of these contents belongs.
  bool castCompatible() const {
    return !castKnown || (castContainerOk && castVideoOk && castAudioOk);
  }
  // Only these reach a player; a playlist file may contain anything.
  static bool validTrack(const QString &value);
  static bool validAspect(const QString &value);
  // What people read: the embedded title, or else the file name.
  QString displayTitle() const;
  QJsonObject json() const;
  QVariantMap row() const; // As the playlist shows it.
};
// The playlist and its list model. Rows are read freely through `items`; adding,
// removing and moving go through here, so views update only what changed.
class MediaQueue : public QAbstractListModel {
  Q_OBJECT
public:
  enum Role {
    ItemIdRole = Qt::UserRole + 1,
    TitleRole,
    PathRole,
    MissingRole,
    DurationRole,
    CastStatusRole
  };
  explicit MediaQueue(QObject *parent = nullptr);
  ~MediaQueue() override;
  QList<QueueItem> items;
  int rowCount(const QModelIndex &parent = {}) const override;
  QVariant data(const QModelIndex &index, int role) const override;
  QHash<int, QByteArray> roleNames() const override;
  int find(const QString &id) const;
  QJsonArray json() const;
  void load(const QJsonArray &array);
  void add(const QStringList &paths);
  void removeAt(int index);
  void move(int from, int to);
  void shuffle();
  void relink(int index, const QString &path);
  void touch(int index); // Its row shows something new.
  void probe(const QString &id);
  QString total() const;
  QString castStatus(const QueueItem &item) const;
  // "queued", "preparing" or "failed" while Beam works on a copy.
  std::function<QString(const QString &id)> preparation;
  // Remembers probe results in this file.
  void setInfoFile(const QString &path);
  void saveInfo();
  void checkFiles(); // Looks for changed, lost and returned files, off-thread.
signals:
  void itemChanged(const QString &id); // Probed, or changed on disk.
  void failed(const QString &message);

private:
  struct Probe {
    QProcess process;
    QTimer deadline;
    QString id, path;
    qint64 size = -1, modified = -1;
  };
  struct Look {
    QString id;
    QByteArray path, copy;
    bool readable = false, prepared = false;
    qint64 size = -1, modified = -1;
  };
  // Outlives the queue while a look at a slow disk is still under way.
  struct Guard;
  void look(QueueItem &item) const;
  void probeNext();
  void finished(Probe &probe, int code);
  void learned(int index, const MediaInfo &info, qint64 size, qint64 modified);
  void looked(const QList<Look> &looks);
  std::vector<std::unique_ptr<Probe>> m_probes;
  QQueue<QString> m_pending;
  QHash<QString, QJsonObject> m_info;
  QString m_infoFile;
  bool m_infoChanged = false, m_noProbe = false;
  QTimer m_infoTimer, m_checkTimer;
  std::shared_ptr<Guard> m_guard;
};
