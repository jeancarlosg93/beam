#include "queue.h"
#include "castprep.h"
#include "childprocess.h"
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QThread>
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <mutex>
#include <sys/stat.h>
#include <thread>
static const QVector<int> kAllRoles;
// Conservative subset every Cast video receiver decodes: H.264 8-bit 4:2:0 up
// to 1080p (or VP8 in WebM) with AAC/MP3 (Opus/Vorbis in WebM). Anything else
// is prepared into such an MP4 before casting.
static void classifyForCast(QueueItem &item, const QJsonObject &data) {
  const QString format = data["format"].toObject()["format_name"].toString();
  const QString suffix = QFileInfo(item.path).suffix().toLower();
  const bool mp4 = format.startsWith("mov,mp4") &&
                   (suffix == "mp4" || suffix == "m4v");
  const bool webm = format.contains("webm") && suffix == "webm";
  QJsonObject video, audio;
  for (const auto &v : data["streams"].toArray()) {
    const auto s = v.toObject();
    const auto type = s["codec_type"].toString();
    if (type == "video" && video.isEmpty() &&
        !s["disposition"].toObject()["attached_pic"].toInt())
      video = s;
    else if (type == "audio" && audio.isEmpty())
      audio = s;
  }
  const QString vcodec = video["codec_name"].toString();
  const QString pix = video["pix_fmt"].toString();
  const QString profile = video["profile"].toString();
  const int w = video["width"].toInt(), h = video["height"].toInt();
  const bool size = qMax(w, h) <= 1920 && qMin(w, h) <= 1080;
  const bool h264 =
      vcodec == "h264" && (pix == "yuv420p" || pix == "yuvj420p") &&
      (profile == "High" || profile == "Main" || profile == "Baseline" ||
       profile == "Constrained Baseline");
  const QString acodec = audio["codec_name"].toString();
  item.castKnown = true;
  item.castHasAudio = !audio.isEmpty();
  item.castVideoOk = video.isEmpty() || (h264 && size);
  item.castAudioOk = audio.isEmpty() || acodec == "aac" || acodec == "mp3";
  item.castContainerOk = mp4;
  if (webm) {
    // WebM is accepted as is only with WebM codecs; otherwise it becomes MP4.
    const bool vp8 = video.isEmpty() || (vcodec == "vp8" && size);
    const bool webmAudio =
        audio.isEmpty() || acodec == "opus" || acodec == "vorbis";
    item.castContainerOk = vp8 && webmAudio;
    if (item.castContainerOk)
      item.castVideoOk = item.castAudioOk = true;
  }
}
// Track labels are made when shown, so they follow the language.
static QVariantList labelled(const QVariantList &tracks) {
  QVariantList out;
  for (const auto &v : tracks) {
    auto track = v.toMap();
    const QString language = track["language"].toString();
    track["label"] =
        QString("%1 · %2 · %3")
            .arg(track["type"] == "audio" ? MediaQueue::tr("Audio")
                                          : MediaQueue::tr("Subtitle"),
                 language.isEmpty() ? MediaQueue::tr("Unknown language")
                                    : language,
                 track["name"].toString());
    out << track;
  }
  return out;
}
static MediaInfo readProbe(const QString &path, const QJsonObject &data) {
  QueueItem item;
  item.path = path;
  bool known = false;
  const auto format = data["format"].toObject();
  const double duration = format["duration"].toString().toDouble(&known);
  item.duration =
      known && std::isfinite(duration) && duration >= 0 ? duration : -1;
  classifyForCast(item, data);
  const auto tags = format["tags"].toObject();
  for (auto tag = tags.begin(); tag != tags.end(); ++tag)
    if (!tag.key().compare("title", Qt::CaseInsensitive))
      item.title = tag.value().toString().simplified();
  int aid = 0, sid = 0;
  for (const auto &v : data["streams"].toArray()) {
    const auto s = v.toObject();
    const auto type = s["codec_type"].toString();
    if (type != "audio" && type != "subtitle")
      continue;
    const auto tags = s["tags"].toObject();
    item.tracks << QVariantMap{
        {"type", type},
        {"id", QString::number(type == "audio" ? ++aid : ++sid)},
        {"language", tags["language"].toString()},
        {"name", tags["title"].toString(s["codec_name"].toString())}};
  }
  return item;
}
QJsonObject MediaInfo::infoJson() const {
  return {{"duration", duration},
          {"title", title},
          {"tracks", QJsonArray::fromVariantList(tracks)},
          {"castContainerOk", castContainerOk},
          {"castVideoOk", castVideoOk},
          {"castAudioOk", castAudioOk},
          {"castHasAudio", castHasAudio}};
}
MediaInfo MediaInfo::fromJson(const QJsonObject &o) {
  MediaInfo info;
  info.duration = o["duration"].toDouble(-1);
  info.title = o["title"].toString();
  info.tracks = o["tracks"].toArray().toVariantList();
  info.castKnown = true;
  info.castContainerOk = o["castContainerOk"].toBool();
  info.castVideoOk = o["castVideoOk"].toBool();
  info.castAudioOk = o["castAudioOk"].toBool();
  info.castHasAudio = o["castHasAudio"].toBool();
  return info;
}
bool QueueItem::validTrack(const QString &value) {
  static const QRegularExpression number("^[1-9][0-9]{0,4}$");
  return value == "auto" || value == "no" || number.match(value).hasMatch();
}
bool QueueItem::validAspect(const QString &value) {
  return QStringList{"preserve", "fill", "4:3", "16:9"}.contains(value);
}
QString QueueItem::displayTitle() const {
  return title.isEmpty() ? QFileInfo(path).completeBaseName() : title;
}
QJsonObject QueueItem::json() const {
  return {{"id", id},         {"path", path},   {"start", start},
          {"volume", volume}, {"audio", audio}, {"subtitle", subtitle},
          {"aspect", aspect}};
}
QVariantMap QueueItem::row() const {
  auto v = json().toVariantMap();
  v["title"] = displayTitle();
  v["missing"] = missing;
  v["duration"] = duration;
  v["tracks"] = labelled(tracks);
  return v;
}
struct MediaQueue::Guard {
  std::mutex mutex;
  MediaQueue *queue = nullptr;
  bool busy = false;
};
// Plain system calls: this also runs in a thread that may outlast the queue.
static bool lookAt(const char *path, qint64 *size, qint64 *modified) {
  struct stat info;
  if (::stat(path, &info) != 0 || ::access(path, R_OK) != 0)
    return false;
  *size = info.st_size;
  *modified = qint64(info.st_mtim.tv_sec) * 1000 + info.st_mtim.tv_nsec / 1000000;
  return true;
}
MediaQueue::MediaQueue(QObject *parent)
    : QAbstractListModel(parent), m_guard(std::make_shared<Guard>()) {
  m_guard->queue = this;
  // A few at a time: quick for a whole library, light beside a screening.
  const int count = std::clamp(QThread::idealThreadCount() / 2, 1, 4);
  for (int i = 0; i < count; ++i) {
    m_probes.push_back(std::make_unique<Probe>());
    auto *probe = m_probes.back().get();
    endWithBeam(probe->process);
    probe->deadline.setSingleShot(true);
    probe->deadline.setInterval(10000);
    connect(&probe->deadline, &QTimer::timeout, &probe->process,
            &QProcess::kill);
    connect(&probe->process,
            qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            [this, probe](int code, QProcess::ExitStatus status) {
              finished(*probe, status == QProcess::NormalExit ? code : -1);
            });
    connect(&probe->process, &QProcess::errorOccurred, this,
            [this, probe](QProcess::ProcessError e) {
              if (e != QProcess::FailedToStart)
                return;
              probe->deadline.stop();
              probe->id.clear();
              m_pending.clear();
              if (!m_noProbe)
                emit failed(tr("Cannot start ffprobe. Install ffmpeg to "
                               "inspect media durations and tracks."));
              m_noProbe = true; // Said once, not for every file.
            });
  }
  m_infoTimer.setSingleShot(true);
  m_infoTimer.setInterval(2000);
  connect(&m_infoTimer, &QTimer::timeout, this, &MediaQueue::saveInfo);
  m_checkTimer.setInterval(3000);
  connect(&m_checkTimer, &QTimer::timeout, this, &MediaQueue::checkFiles);
  m_checkTimer.start();
}
MediaQueue::~MediaQueue() {
  {
    std::lock_guard lock(m_guard->mutex);
    m_guard->queue = nullptr;
  }
  m_pending.clear();
  for (auto &probe : m_probes) {
    disconnect(&probe->process, nullptr, this, nullptr);
    probe->process.kill();
  }
  for (auto &probe : m_probes)
    probe->process.waitForFinished(1000);
  saveInfo();
}
int MediaQueue::rowCount(const QModelIndex &parent) const {
  return parent.isValid() ? 0 : items.size();
}
QVariant MediaQueue::data(const QModelIndex &index, int role) const {
  if (!index.isValid() || index.row() >= items.size())
    return {};
  const auto &item = items[index.row()];
  switch (role) {
  case ItemIdRole:
    return item.id;
  case Qt::DisplayRole:
  case TitleRole:
    return item.displayTitle();
  case PathRole:
    return item.path;
  case MissingRole:
    return item.missing;
  case DurationRole:
    return item.duration;
  case CastStatusRole:
    return castStatus(item);
  }
  return {};
}
QHash<int, QByteArray> MediaQueue::roleNames() const {
  return {{ItemIdRole, "itemId"},     {TitleRole, "title"},
          {PathRole, "path"},         {MissingRole, "missing"},
          {DurationRole, "duration"}, {CastStatusRole, "castStatus"}};
}
QString MediaQueue::castStatus(const QueueItem &item) const {
  const QString state = preparation ? preparation(item.id) : QString();
  return !state.isEmpty()        ? state
         : !item.castKnown       ? "unknown"
         : item.castCompatible() ? "ok"
         : item.prepared         ? "ready"
                                 : "needed";
}
int MediaQueue::find(const QString &id) const {
  if (!id.isEmpty())
    for (int i = 0; i < items.size(); ++i)
      if (items[i].id == id)
        return i;
  return -1;
}
QJsonArray MediaQueue::json() const {
  QJsonArray a;
  for (const auto &i : items)
    a << i.json();
  return a;
}
void MediaQueue::look(QueueItem &item) const {
  item.missing = !lookAt(QFile::encodeName(item.path).constData(),
                         &item.seenSize, &item.seenModified);
}
void MediaQueue::load(const QJsonArray &array) {
  beginResetModel();
  items.clear();
  m_pending.clear();
  QSet<QString> ids;
  for (const auto &v : array) {
    const auto o = v.toObject();
    QueueItem i;
    i.id = o["id"].toString();
    if (i.id.isEmpty() || ids.contains(i.id))
      i.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    ids.insert(i.id);
    i.path = o["path"].toString();
    if (i.path.isEmpty())
      continue;
    const double start = o["start"].toDouble();
    i.start = std::isfinite(start) ? qMax(0., start) : 0;
    i.volume = qBound(-1, o["volume"].toInt(-1), 100);
    if (const auto v = o["audio"].toString(); QueueItem::validTrack(v))
      i.audio = v;
    if (const auto v = o["subtitle"].toString(); QueueItem::validTrack(v))
      i.subtitle = v;
    if (const auto v = o["aspect"].toString(); QueueItem::validAspect(v))
      i.aspect = v;
    look(i);
    items << i;
    m_pending.enqueue(i.id);
  }
  endResetModel();
  probeNext();
}
void MediaQueue::add(const QStringList &paths) {
  if (paths.isEmpty())
    return;
  beginInsertRows({}, items.size(), items.size() + paths.size() - 1);
  for (const auto &path : paths) {
    QueueItem i;
    i.path = path;
    i.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    look(i);
    items << i;
    m_pending.enqueue(i.id);
  }
  endInsertRows();
  probeNext();
}
void MediaQueue::removeAt(int i) {
  beginRemoveRows({}, i, i);
  items.removeAt(i);
  endRemoveRows();
}
void MediaQueue::move(int from, int to) {
  if (!beginMoveRows({}, from, from, {}, to > from ? to + 1 : to))
    return;
  items.move(from, to);
  endMoveRows();
}
void MediaQueue::shuffle() {
  beginResetModel();
  std::shuffle(items.begin(), items.end(), *QRandomGenerator::global());
  endResetModel();
}
void MediaQueue::relink(int i, const QString &path) {
  auto &item = items[i];
  static_cast<MediaInfo &>(item) = {};
  item.path = path;
  item.size = item.modified = -1;
  item.castCopy.clear();
  item.prepared = false;
  look(item);
  touch(i);
  probe(item.id);
}
void MediaQueue::touch(int i) {
  if (i >= 0 && i < items.size())
    emit dataChanged(index(i), index(i), kAllRoles);
}
void MediaQueue::probe(const QString &id) {
  if (!m_pending.contains(id))
    m_pending.enqueue(id);
  probeNext();
}
void MediaQueue::probeNext() {
  for (auto &probe : m_probes) {
    if (!probe->id.isEmpty())
      continue;
    while (!m_pending.isEmpty()) {
      const QString id = m_pending.dequeue();
      const int i = find(id);
      if (i < 0 || items[i].missing)
        continue; // Gone, or inspected once it returns.
      const auto &item = items[i];
      const auto known = m_info.value(item.path);
      if (!known.isEmpty() && known["size"].toInteger() == item.seenSize &&
          known["modified"].toInteger() == item.seenModified) {
        learned(i, MediaInfo::fromJson(known), item.seenSize, item.seenModified);
        continue;
      }
      probe->id = id;
      probe->path = item.path;
      probe->size = item.seenSize;
      probe->modified = item.seenModified;
      probe->deadline.start();
      probe->process.start("ffprobe", {"-v", "error", "-show_format",
                                       "-show_streams", "-of", "json", "-i",
                                       item.path});
      break;
    }
  }
}
void MediaQueue::finished(Probe &probe, int code) {
  probe.deadline.stop();
  const auto data =
      QJsonDocument::fromJson(probe.process.readAllStandardOutput()).object();
  probe.process.readAllStandardError();
  const int i = find(std::exchange(probe.id, QString()));
  if (i >= 0 && items[i].path == probe.path) {
    if (code == 0 && !data.isEmpty()) {
      const auto info = readProbe(probe.path, data);
      auto entry = info.infoJson();
      entry["size"] = probe.size;
      entry["modified"] = probe.modified;
      m_info[probe.path] = entry;
      m_infoChanged = true;
      if (!m_infoTimer.isActive())
        m_infoTimer.start();
      learned(i, info, probe.size, probe.modified);
    } else {
      // Not media, or unreadable: asked again only when the file changes.
      items[i].size = probe.size;
      items[i].modified = probe.modified;
      touch(i);
      emit itemChanged(items[i].id);
    }
  }
  probeNext();
}
void MediaQueue::learned(int i, const MediaInfo &info, qint64 size,
                         qint64 modified) {
  auto &item = items[i];
  static_cast<MediaInfo &>(item) = info;
  item.size = size;
  item.modified = modified;
  item.castCopy = CastPrep::copyPath(item.path, size, modified);
  item.prepared = QFileInfo(item.castCopy).size() > 0;
  touch(i);
  emit itemChanged(item.id);
}
void MediaQueue::checkFiles() {
  if (items.isEmpty())
    return;
  {
    std::lock_guard lock(m_guard->mutex);
    if (m_guard->busy)
      return; // A disk that does not answer is asked once.
    m_guard->busy = true;
  }
  QList<Look> looks;
  looks.reserve(items.size());
  for (const auto &item : items)
    looks << Look{item.id, QFile::encodeName(item.path),
                  QFile::encodeName(item.castCopy)};
  std::thread([guard = m_guard, looks = std::move(looks)]() mutable {
    for (auto &l : looks) {
      l.readable = lookAt(l.path.constData(), &l.size, &l.modified);
      qint64 size = 0, modified = 0;
      l.prepared = !l.copy.isEmpty() &&
                   lookAt(l.copy.constData(), &size, &modified) && size > 0;
    }
    std::lock_guard lock(guard->mutex);
    guard->busy = false;
    if (auto *queue = guard->queue)
      QMetaObject::invokeMethod(
          queue, [queue, looks = std::move(looks)] { queue->looked(looks); },
          Qt::QueuedConnection);
  }).detach();
}
void MediaQueue::looked(const QList<Look> &looks) {
  for (int n = 0; n < looks.size(); ++n) {
    const auto &l = looks[n];
    // Rows rarely move between the question and the answer.
    const int i = n < items.size() && items[n].id == l.id ? n : find(l.id);
    if (i < 0 || QFile::encodeName(items[i].path) != l.path)
      continue;
    auto &item = items[i];
    // A file still being written is inspected once it stops changing.
    const bool settled =
        l.size == item.seenSize && l.modified == item.seenModified;
    item.seenSize = l.size;
    item.seenModified = l.modified;
    const bool news =
        item.missing == l.readable ||
        (QFile::encodeName(item.castCopy) == l.copy && item.prepared != l.prepared);
    item.missing = !l.readable;
    if (QFile::encodeName(item.castCopy) == l.copy)
      item.prepared = l.prepared;
    if (news) {
      touch(i);
      emit itemChanged(l.id);
    }
    if (l.readable && settled && !m_noProbe &&
        (item.size != l.size || item.modified != l.modified) &&
        std::none_of(m_probes.begin(), m_probes.end(),
                     [&](const auto &p) { return p->id == l.id; }))
      probe(l.id);
  }
}
void MediaQueue::setInfoFile(const QString &path) {
  m_infoFile = path;
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly))
    return;
  const auto root = QJsonDocument::fromJson(file.readAll()).object();
  if (root["version"].toInt() != 1)
    return; // Another recipe; everything is simply inspected again.
  const auto files = root["files"].toObject();
  for (auto it = files.begin(); it != files.end(); ++it)
    m_info.insert(it.key(), it.value().toObject());
}
void MediaQueue::saveInfo() {
  m_infoTimer.stop();
  if (m_infoFile.isEmpty() || !m_infoChanged)
    return;
  m_infoChanged = false;
  if (m_info.size() > 5000) { // Long forgotten files make room.
    QSet<QString> current;
    for (const auto &item : items)
      current.insert(item.path);
    m_info.removeIf([&](auto it) { return !current.contains(it.key()); });
  }
  QJsonObject files;
  for (auto it = m_info.cbegin(); it != m_info.cend(); ++it)
    files.insert(it.key(), it.value());
  // Only a shortcut: without it the next launch probes again.
  QSaveFile file(m_infoFile);
  if (file.open(QIODevice::WriteOnly)) {
    file.write(QJsonDocument(QJsonObject{{"version", 1}, {"files", files}})
                   .toJson(QJsonDocument::Compact));
    file.commit();
  }
}
QString MediaQueue::total() const {
  double seconds = 0;
  int unknown = 0;
  for (const auto &i : items) {
    if (i.duration < 0)
      ++unknown;
    else
      seconds += i.duration;
  }
  const int s = int(seconds);
  const QString time = QString("%1:%2:%3")
                           .arg(s / 3600)
                           .arg(s / 60 % 60, 2, 10, QChar('0'))
                           .arg(s % 60, 2, 10, QChar('0'));
  return unknown ? tr("%1 known · %n unknown", "", unknown).arg(time) : time;
}
