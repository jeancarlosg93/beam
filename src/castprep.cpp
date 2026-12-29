#include "castprep.h"
#include "childprocess.h"
#include <QCryptographicHash>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <utility>

// Bump when the recipe changes so older copies are not reused.
static const char *kRecipe = "1";
static const char *kRenderNode = "/dev/dri/renderD128";
// A stream may be played once this much of it is converted, in seconds. Taking
// longer than the deadline means less than about 1.3 times real time: too close
// to a picture that stops in front of the audience.
static constexpr double kHeadStart = 10;
static constexpr int kHeadStartDeadline = 8000;

CastPrep::CastPrep(QObject *parent) : QObject(parent) {
  m_ffmpeg.setProcessChannelMode(QProcess::SeparateChannels);
  endWithBeam(m_ffmpeg);
  connect(&m_ffmpeg, &QProcess::readyReadStandardOutput, this, &CastPrep::read);
  connect(&m_ffmpeg, &QProcess::readyReadStandardError, this, [this] {
    m_errors = (m_errors + m_ffmpeg.readAllStandardError()).right(2000);
  });
  connect(&m_ffmpeg, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
          this, [this](int code, QProcess::ExitStatus status) {
            finish(status == QProcess::NormalExit ? code : -1);
          });
  connect(&m_ffmpeg, &QProcess::errorOccurred, this,
          [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
              finish(-2);
          });
  m_streamDeadline.setSingleShot(true);
  m_streamDeadline.setInterval(kHeadStartDeadline);
  connect(&m_streamDeadline, &QTimer::timeout, this, [this] {
    m_stream.slow = true;
    m_stream.wanted = false;
    emit streamTooSlow(m_stream.id);
  });
  // Interrupted conversions never become usable copies. What belongs to a Beam
  // still running (finishing its queue without a window) is left alone.
  QDir dir(cacheDirectory());
  for (const auto &part :
       dir.entryList({"*.part", "*.stream"}, QDir::Files | QDir::Dirs)) {
    bool numeric = false;
    const qint64 pid = part.section('.', -2, -2).toLongLong(&numeric);
    if (numeric && pid != QCoreApplication::applicationPid() &&
        QFileInfo::exists("/proc/" + QString::number(pid)))
      continue;
    if (part.endsWith(".stream"))
      QDir(dir.filePath(part)).removeRecursively();
    else
      dir.remove(part);
  }
}
bool CastPrep::s_keepAlive = false;
void CastPrep::keepApplicationAlive(bool on) { s_keepAlive = on; }
QString CastPrep::partPath(const Job &job) {
  return job.output + "." + QString::number(QCoreApplication::applicationPid()) + ".part";
}
QString CastPrep::streamPath(const Job &job) {
  return job.output + "." + QString::number(QCoreApplication::applicationPid()) +
         ".stream/index.m3u8";
}
void CastPrep::holdWhileBusy() {
  if (s_keepAlive && busy() && !m_keepAlive)
    m_keepAlive = std::make_unique<QEventLoopLocker>();
  else if (!busy())
    m_keepAlive.reset(); // The last release lets a windowless Beam quit.
}
QStringList CastPrep::pending() const {
  QStringList ids;
  if (!m_job.id.isEmpty())
    ids << m_job.id;
  for (const auto &job : m_jobs)
    ids << job.id;
  return ids;
}
CastPrep::~CastPrep() {
  m_keepAlive.reset();
  disconnect(&m_ffmpeg, nullptr, this, nullptr);
  m_jobs.clear();
  if (m_ffmpeg.state() != QProcess::NotRunning) {
    m_ffmpeg.kill();
    m_ffmpeg.waitForFinished(2000);
  }
  if (!m_job.id.isEmpty())
    QFile::remove(partPath(m_job));
  removeStream();
}
QString CastPrep::cacheDirectory() {
  const QString custom = qEnvironmentVariable("BEAM_CAST_CACHE");
  return custom.isEmpty()
             ? QStandardPaths::writableLocation(
                   QStandardPaths::GenericCacheLocation) +
                   "/beam/chromecast"
             : custom;
}
QString CastPrep::output(const QueueItem &item) const {
  const QFileInfo info(item.path);
  return copyPath(info.absoluteFilePath(), info.size(),
                  info.lastModified().toMSecsSinceEpoch());
}
QString CastPrep::copyPath(const QString &path, qint64 size, qint64 modified) {
  const QByteArray key = (path + '\n' + QString::number(size) + '\n' +
                          QString::number(modified) + '\n' + kRecipe)
                             .toUtf8();
  return cacheDirectory() + "/" +
         QCryptographicHash::hash(key, QCryptographicHash::Sha1).toHex() +
         ".mp4";
}
bool CastPrep::prepared(const QueueItem &item) const {
  return QFileInfo(output(item)).size() > 0;
}
QString CastPrep::state(const QString &id) const {
  if (m_job.id == id)
    return m_job.stream && m_stream.ready && m_stream.wanted ? "streaming"
                                                             : "preparing";
  for (const auto &job : m_jobs)
    if (job.id == id)
      return "queued";
  return m_failed.contains(id) ? "failed" : QString();
}
void CastPrep::enqueue(const QueueItem &item) {
  const QString current = state(item.id);
  if (item.castCompatible() || prepared(item) ||
      (!current.isEmpty() && current != "failed"))
    return;
  m_failed.remove(item.id);
  const Job job = makeJob(item);
  m_jobs.enqueue(job);
  emit itemChanged(job.id);
  emit updated();
  startNext();
  holdWhileBusy();
}
CastPrep::Job CastPrep::makeJob(const QueueItem &item) const {
  Job job;
  job.id = item.id;
  job.input = item.path;
  job.output = output(item);
  job.title = item.displayTitle();
  job.duration = item.duration;
  job.copyVideo = item.castVideoOk;
  job.copyAudio = item.castAudioOk;
  job.hasAudio = item.castHasAudio;
  job.hardware = !job.copyVideo && QFile::exists(kRenderNode) &&
                 qEnvironmentVariable("BEAM_CAST_ENCODER") != "software";
  return job;
}
QString CastPrep::stream(const QueueItem &item) {
  Job job = makeJob(item);
  if (m_stream.id == item.id && m_stream.path == streamPath(job) &&
      !m_stream.cut) {
    if (m_stream.slow) {
      emit streamTooSlow(item.id);
      return {};
    }
    // One stopped a moment ago goes on.
    const bool wanted = std::exchange(m_stream.wanted, true);
    if (m_stream.ready) {
      if (!wanted)
        emit itemChanged(item.id);
      return m_stream.path;
    }
    if (!wanted && m_job.id == item.id)
      m_streamDeadline.start();
    return {};
  }
  removeStream();
  m_failed.remove(item.id);
  job.stream = true;
  m_stream = {job.id, streamPath(job), false, true};
  for (int i = m_jobs.size() - 1; i >= 0; --i)
    if (m_jobs[i].id == job.id)
      m_jobs.removeAt(i);
  if (!m_job.id.isEmpty()) {
    // The audience goes first. What was running starts over afterwards.
    if (m_job.id != job.id) {
      m_jobs.prepend(m_job);
      m_jobs.first().stream = false;
    }
    m_cancelling = m_displaced = true;
    m_ffmpeg.kill();
  }
  m_jobs.prepend(job);
  emit itemChanged(job.id);
  emit updated();
  startNext();
  holdWhileBusy();
  return {};
}
void CastPrep::endStream() {
  m_streamDeadline.stop();
  if (m_stream.id.isEmpty() || !m_stream.wanted)
    return;
  const QString id = m_stream.id;
  m_stream.wanted = false;
  // While its conversion runs the stream stays, in case it is played again.
  if (m_stream.cut || state(id).isEmpty() || state(id) == "failed")
    removeStream();
  emit itemChanged(id);
}
void CastPrep::removeStream() {
  m_streamDeadline.stop();
  if (!m_stream.path.isEmpty())
    QFileInfo(m_stream.path).dir().removeRecursively();
  m_stream = {};
}
// The conversion was cut short: whoever is watching sees what there is and then
// the end, instead of waiting forever for more.
void CastPrep::closeStream() {
  QFile playlist(m_stream.path);
  if (playlist.open(QIODevice::Append))
    playlist.write("#EXT-X-ENDLIST\n");
  m_stream.cut = true;
}
void CastPrep::checkStream() {
  if (!m_job.stream || m_job.id != m_stream.id || m_stream.ready ||
      m_stream.slow || m_displaced)
    return;
  QFile playlist(m_stream.path);
  if (!playlist.open(QIODevice::ReadOnly))
    return;
  double seconds = 0;
  for (const auto &line : playlist.readAll().split('\n'))
    if (line.startsWith("#EXTINF:"))
      seconds += line.mid(8, line.indexOf(',') - 8).toDouble();
  if (seconds < kHeadStart)
    return;
  m_streamDeadline.stop();
  m_stream.ready = true;
  emit itemChanged(m_job.id);
  emit updated();
}
void CastPrep::cancel(const QString &id) {
  m_failed.remove(id);
  if (m_stream.id == id && !m_stream.ready)
    removeStream();
  for (int i = m_jobs.size() - 1; i >= 0; --i)
    if (m_jobs[i].id == id)
      m_jobs.removeAt(i);
  if (m_job.id == id && m_ffmpeg.state() != QProcess::NotRunning) {
    m_cancelling = true;
    m_ffmpeg.kill(); // finish() removes the partial file and moves on.
  }
  holdWhileBusy();
  emit itemChanged(id);
  emit updated();
}
void CastPrep::cancelAll() {
  m_jobs.clear();
  m_failed.clear();
  if (!m_stream.ready)
    removeStream();
  if (!m_job.id.isEmpty())
    cancel(m_job.id);
  holdWhileBusy();
  emit updated();
}
QStringList CastPrep::arguments(const Job &job) const {
  QStringList a{"-nostdin", "-y", "-v", "error", "-nostats", "-progress",
                "pipe:1"};
  if (job.hardware)
    a << "-vaapi_device" << kRenderNode;
  a << "-i" << job.input << "-map" << "0:V:0?" << "-map" << "0:a:0?" << "-sn"
    << "-dn" << "-map_chapters" << "-1";
  // Fit within 1920×1080 (either orientation); even sizes for 4:2:0.
  const QString fit =
      "scale=w='if(gte(iw,ih),min(1920,iw),min(1080,iw))'"
      ":h='if(gte(iw,ih),min(1080,ih),min(1920,ih))'"
      ":force_original_aspect_ratio=decrease:force_divisible_by=2";
  if (job.copyVideo)
    a << "-c:v" << "copy";
  else if (job.hardware)
    a << "-vf" << fit + ",format=nv12,hwupload" << "-c:v" << "h264_vaapi"
      << "-profile:v" << "high" << "-qp" << "20";
  else
    a << "-vf" << fit + ",format=yuv420p" << "-c:v" << "libx264" << "-preset"
      << "veryfast" << "-profile:v" << "high" << "-crf" << "20";
  if (job.hasAudio) {
    if (job.copyAudio)
      a << "-c:a" << "copy";
    else
      a << "-c:a" << "aac" << "-b:a" << "192k" << "-ac" << "2";
  }
  if (job.stream) {
    // Encoded once, written twice. The stream goes first, so it is whole before
    // the copy is rearranged, and the copy survives the stream's failure. Names
    // are relative: these plain ones need no escaping, a folder's might.
    if (!job.copyVideo)
      a << "-force_key_frames" << "expr:gte(t,n_forced*4)";
    const QDir cache(cacheDirectory());
    a << "-flags" << "+global_header" << "-f" << "tee"
      << "[f=hls:hls_time=4:hls_playlist_type=event:onfail=ignore]" +
             cache.relativeFilePath(streamPath(job)) +
             "|[f=mp4:movflags=+faststart]" +
             cache.relativeFilePath(partPath(job));
  } else
    a << "-movflags" << "+faststart" << "-f" << "mp4" << partPath(job);
  return a;
}
void CastPrep::startNext() {
  if (!m_job.id.isEmpty() || m_jobs.isEmpty())
    return;
  m_job = m_jobs.dequeue();
  m_progress = 0;
  m_buffer.clear();
  m_errors.clear();
  m_cancelling = false;
  if (!QDir().mkpath(m_job.stream ? QFileInfo(streamPath(m_job)).path()
                                  : cacheDirectory())) {
    finish(-3);
    return;
  }
  if (m_job.stream && m_stream.wanted)
    m_streamDeadline.start();
  m_ffmpeg.setWorkingDirectory(cacheDirectory());
  m_ffmpeg.start("ffmpeg", arguments(m_job));
  emit itemChanged(m_job.id);
  emit updated();
}
void CastPrep::read() {
  m_buffer += m_ffmpeg.readAllStandardOutput();
  bool changed = false;
  while (m_buffer.contains('\n')) {
    const int end = m_buffer.indexOf('\n');
    const QByteArray line = m_buffer.left(end).trimmed();
    m_buffer.remove(0, end + 1);
    // ffmpeg reports out_time_us (and the historically misnamed out_time_ms)
    // in microseconds.
    if (line.startsWith("out_time_us=") && m_job.duration > 0) {
      const double seconds = line.mid(12).toDouble() / 1e6;
      m_progress = qBound(0., seconds / m_job.duration, 0.99);
      changed = true;
    }
  }
  checkStream();
  if (changed)
    emit progressed();
}
void CastPrep::finish(int code) {
  if (m_job.id.isEmpty())
    return;
  const QString id = m_job.id, part = partPath(m_job);
  // The stream of a displaced job is gone, or is already the next one's.
  const bool streamed = m_job.stream && m_stream.id == id && !m_displaced;
  if (code == 0 && !m_cancelling && QFileInfo(part).size() > 0 &&
      (QFile::remove(m_job.output) || !QFile::exists(m_job.output)) &&
      QFile::rename(part, m_job.output)) {
    m_job = {};
    // Played to its end, but not started any more: now there is the copy.
    if (m_stream.id == id && !(m_stream.ready && m_stream.wanted))
      removeStream();
  } else {
    QFile::remove(part);
    const bool again = m_job.hardware && !m_cancelling && code != -2;
    if (streamed) {
      if (m_stream.ready && m_stream.wanted) {
        closeStream();
        m_job.stream = false;
      } else if (again && m_stream.wanted) {
        const QString path = m_stream.path;
        removeStream();
        m_stream = {id, path, false, true};
      } else {
        removeStream();
        m_job.stream = false;
      }
    }
    if (m_cancelling) {
      m_job = {};
    } else if (again) {
      // The VAAPI driver may reject a format or be unavailable; the software
      // encoder is slower but always present with ffmpeg.
      Job retry = m_job;
      retry.hardware = false;
      m_jobs.prepend(retry);
      m_job = {};
    } else {
      const QString title = m_job.title;
      QString message =
          code == -2   ? tr("Cannot start ffmpeg. Install ffmpeg.")
          : code == -3 ? tr("Cannot write to %1.").arg(cacheDirectory())
                       : QString::fromUtf8(m_errors).trimmed().section('\n', -1);
      if (message.isEmpty())
        message = tr("ffmpeg stopped unexpectedly.");
      m_failed.insert(m_job.id, message);
      m_job = {};
      emit failed(title, message);
    }
  }
  m_cancelling = m_displaced = false;
  emit itemChanged(id);
  emit updated();
  startNext();
  holdWhileBusy();
}
