#include "mpvview.h"
#include <QFile>
#include <QQuickWindow>
#include <QSGSimpleTextureNode>
#include <clocale>
#include <cmath>
#include <mpv/client.h>
#include <mpv/render.h>

static constexpr quint64 SeekReply = ~0ull;

MpvView::MpvView(QQuickItem *parent) : QQuickItem(parent) {
  setFlag(ItemHasContents);
  m_followTimer.setInterval(200);
  // Changing items cuts from picture to picture; only a slow file goes black.
  m_holdTimer.setInterval(300);
  m_holdTimer.setSingleShot(true);
  connect(&m_holdTimer, &QTimer::timeout, this, [this] {
    if (!m_current)
      setHasFrame(false);
  });
  connect(&m_followTimer, &QTimer::timeout, this, &MpvView::follow);
  // Sound alone never brings a picture; say so instead of loading forever.
  m_pictureTimer.setInterval(2500);
  m_pictureTimer.setSingleShot(true);
  connect(&m_pictureTimer, &QTimer::timeout, this, [this] {
    if (!m_current && !m_hidden)
      setFailed(true);
  });
}
MpvView::~MpvView() { destroy(); }
bool MpvView::create() {
  if (m_mpv)
    return true;
  // libmpv refuses to start under a localized decimal separator.
  std::setlocale(LC_NUMERIC, "C");
  m_mpv = mpv_create();
  if (!m_mpv)
    return false;
  const std::pair<const char *, const char *> options[] = {
      {"config", "no"},          {"terminal", "no"},
      {"load-scripts", "no"},    {"ytdl", "no"},
      {"vo", "libmpv"},          {"audio", "no"},
      {"idle", "yes"},           {"keep-open", "yes"},
      // At the end it must not pause itself, or a later seek would stay frozen.
      {"keep-open-pause", "no"},
      {"pause", "yes"},          {"hwdec", "auto-copy-safe"},
      {"hr-seek", "yes"},        {"osd-level", "0"},
      {"image-display-duration", "inf"},
      {"input-default-bindings", "no"},
      // A monitor is small: one thread and a simple filter are plenty.
      {"zimg-scaler", "bilinear"}, {"zimg-dither", "no"},
      {"zimg-threads", "1"},       {"sws-scaler", "bilinear"}};
  for (const auto &[name, value] : options)
    mpv_set_option_string(m_mpv, name, value);
  if (mpv_initialize(m_mpv) < 0) {
    mpv_terminate_destroy(m_mpv);
    m_mpv = nullptr;
    return false;
  }
  mpv_render_param params[] = {
      {MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_SW)},
      {MPV_RENDER_PARAM_INVALID, nullptr}};
  if (mpv_render_context_create(&m_render, m_mpv, params) < 0) {
    m_render = nullptr;
    mpv_terminate_destroy(m_mpv);
    m_mpv = nullptr;
    return false;
  }
  mpv_observe_property(m_mpv, 0, "time-pos", MPV_FORMAT_DOUBLE);
  mpv_observe_property(m_mpv, 0, "eof-reached", MPV_FORMAT_FLAG);
  mpv_set_wakeup_callback(
      m_mpv,
      [](void *self) {
        auto *view = static_cast<MpvView *>(self);
        if (!view->m_draining.exchange(true))
          QMetaObject::invokeMethod(view, [view] { view->drainEvents(); },
                                    Qt::QueuedConnection);
      },
      this);
  m_quit = false;
  m_thread = std::thread([this] { renderLoop(); });
  mpv_render_context_set_update_callback(
      m_render,
      [](void *self) {
        auto *view = static_cast<MpvView *>(self);
        {
          std::lock_guard lock(view->m_mutex);
          view->m_frameDue = true;
        }
        view->m_wake.notify_one();
      },
      this);
  return true;
}
void MpvView::destroy() {
  if (!m_mpv)
    return;
  mpv_set_wakeup_callback(m_mpv, nullptr, nullptr);
  mpv_render_context_set_update_callback(m_render, nullptr, nullptr);
  {
    std::lock_guard lock(m_mutex);
    m_quit = true;
  }
  m_wake.notify_one();
  m_thread.join();
  mpv_render_context_free(m_render);
  mpv_terminate_destroy(m_mpv);
  m_render = nullptr;
  m_mpv = nullptr;
}
void MpvView::renderLoop() {
  std::array<QImage, 4> pool;
  for (;;) {
    QSize size;
    bool redraw;
    int epoch;
    {
      std::unique_lock lock(m_mutex);
      m_wake.wait(lock, [this] { return m_quit || m_frameDue || m_redraw; });
      if (m_quit)
        return;
      m_frameDue = false;
      redraw = m_redraw;
      m_redraw = false;
      size = m_target;
      epoch = m_epoch;
    }
    const bool frame =
        mpv_render_context_update(m_render) & MPV_RENDER_UPDATE_FRAME;
    if (!frame && !redraw)
      continue;
    if (m_hidden) {
      // Keeps the clock running without converting pictures nobody sees.
      int skip = 1, wait = frame;
      mpv_render_param params[] = {
          {MPV_RENDER_PARAM_SKIP_RENDERING, &skip},
          {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &wait},
          {MPV_RENDER_PARAM_INVALID, nullptr}};
      mpv_render_context_render(m_render, params);
      continue;
    }
    // Reuse a buffer nobody is displaying any more.
    QImage *buffer = nullptr;
    for (auto &candidate : pool)
      if (candidate.isNull() || candidate.isDetached()) {
        buffer = &candidate;
        break;
      }
    if (!buffer)
      buffer = &pool[0];
    if (buffer->size() != size || !buffer->isDetached())
      *buffer = QImage(size, QImage::Format_RGB32);
    int dimensions[] = {size.width(), size.height()};
    size_t stride = buffer->bytesPerLine();
    // Waiting for a frame's display time is fine here, off the GUI thread; a
    // plain repaint must not wait for the next one.
    int wait = frame;
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_SW_SIZE, dimensions},
        {MPV_RENDER_PARAM_SW_FORMAT, const_cast<char *>("bgr0")},
        {MPV_RENDER_PARAM_SW_STRIDE, &stride},
        {MPV_RENDER_PARAM_SW_POINTER, buffer->bits()},
        {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &wait},
        {MPV_RENDER_PARAM_INVALID, nullptr}};
    if (mpv_render_context_render(m_render, params) < 0)
      continue;
    // "bgr0" leaves the fourth byte zero, which the GPU takes as transparent:
    // the desktop would shine through the picture. Make every pixel opaque.
    for (int y = 0; y < size.height(); ++y) {
      auto *line = reinterpret_cast<QRgb *>(buffer->scanLine(y));
      for (int x = 0; x < size.width(); ++x)
        line[x] |= 0xff000000u;
    }
    {
      std::lock_guard lock(m_mutex);
      m_image = *buffer;
      m_imageEpoch = epoch;
    }
    QMetaObject::invokeMethod(this, [this, epoch] { frameReady(epoch); },
                              Qt::QueuedConnection);
  }
}
void MpvView::wakeRenderer() {
  {
    std::lock_guard lock(m_mutex);
    m_redraw = true;
  }
  m_wake.notify_one();
}
QImage MpvView::image() {
  std::lock_guard lock(m_mutex);
  return m_hasFrame && m_imageEpoch == m_epoch ? m_image : QImage();
}
void MpvView::frameReady(int epoch) {
  if (m_stage != Showing || epoch != m_epoch)
    return;
  ++m_framesShown;
  m_dirtyImage = true;
  m_current = true;
  m_holdTimer.stop();
  m_pictureTimer.stop();
  setFailed(false);
  setHasFrame(true);
  update();
}
void MpvView::setHasFrame(bool value) {
  if (m_hasFrame == value)
    return;
  m_hasFrame = value;
  emit hasFrameChanged();
  update();
}
void MpvView::setFailed(bool value) {
  if (m_failed == value)
    return;
  m_failed = value;
  emit failedChanged();
}
void MpvView::setAtEnd(bool value) {
  if (m_atEnd == value)
    return;
  m_atEnd = value;
  emit atEndChanged();
  if (value)
    emit ended();
}
QSGNode *MpvView::updatePaintNode(QSGNode *old, UpdatePaintNodeData *) {
  auto *node = static_cast<QSGSimpleTextureNode *>(old);
  if (!m_hasFrame) {
    delete node;
    m_dirtyImage = true;
    return nullptr;
  }
  if (m_dirtyImage || !node) {
    const QImage current = image();
    if (current.isNull())
      return node;
    auto *texture = window()->createTextureFromImage(
        current, QQuickWindow::TextureIsOpaque);
    if (!texture)
      return node;
    if (!node) {
      node = new QSGSimpleTextureNode;
      node->setOwnsTexture(true);
      node->setFiltering(QSGTexture::Linear);
    }
    node->setTexture(texture);
    m_dirtyImage = false;
  }
  node->setRect(boundingRect());
  return node;
}
void MpvView::geometryChange(const QRectF &now, const QRectF &before) {
  QQuickItem::geometryChange(now, before);
  resizeTarget();
}
void MpvView::itemChange(ItemChange change, const ItemChangeData &data) {
  QQuickItem::itemChange(change, data);
  if (change == ItemSceneChange) {
    if (m_window)
      m_window->removeEventFilter(this);
    m_window = data.window;
    if (m_window)
      m_window->installEventFilter(this);
    updateHidden();
  }
  if (change == ItemDevicePixelRatioHasChanged || change == ItemSceneChange)
    resizeTarget();
}
bool MpvView::eventFilter(QObject *object, QEvent *event) {
  if (object == m_window && event->type() == QEvent::Expose)
    updateHidden();
  return QQuickItem::eventFilter(object, event);
}
void MpvView::updateHidden() {
  const bool hidden = m_window && !m_window->isExposed();
  if (!m_hidden.exchange(hidden) || hidden || !m_mpv)
    return;
  wakeRenderer(); // Catch up with the picture of this moment.
  if (m_stage == Showing && !m_current)
    m_pictureTimer.start();
}
void MpvView::resizeTarget() {
  if (width() < 1 || height() < 1)
    return;
  const double ratio = window() ? window()->effectiveDevicePixelRatio() : 1;
  const QSizeF full = size() * ratio;
  const double cap = std::min(1., 1280. / full.width());
  const QSize wanted(std::max(16, int(std::lround(full.width() * cap))),
                     std::max(16, int(std::lround(full.height() * cap))));
  {
    std::lock_guard lock(m_mutex);
    if (m_target == wanted)
      return;
    m_target = wanted;
  }
  if (m_mpv)
    wakeRenderer();
}
void MpvView::reload() {
  emit sourceChanged();
  if (m_reloadQueued)
    return;
  m_reloadQueued = true;
  QMetaObject::invokeMethod(this, [this] { load(); }, Qt::QueuedConnection);
}
void MpvView::load() {
  m_reloadQueued = false;
  ++m_loadId;
  m_pendingSeek = -1;
  m_seeking = false;
  m_current = false;
  m_catchUpWait = 0;
  setAtEnd(false);
  setFailed(false);
  if (m_source.isEmpty()) {
    m_holdTimer.stop();
    m_pictureTimer.stop();
    setHasFrame(false);
    m_stage = Idle;
    m_followTimer.stop();
    if (m_mpv) {
      const char *stop[] = {"stop", nullptr};
      mpv_command_async(m_mpv, 0, stop);
    }
    return;
  }
  if (!create()) {
    setHasFrame(false);
    setFailed(true);
    return;
  }
  m_stage = Requested;
  m_holdTimer.start();
  m_pictureTimer.stop();
  int paused = !m_playing;
  mpv_set_property_async(m_mpv, 0, "pause", MPV_FORMAT_FLAG, &paused);
  applySpeed(m_speed);
  // Every value travels on its own. In one option string, a crafted playlist
  // could add mpv options that write files.
  QByteArray path = QFile::encodeName(m_source), subtitle = m_subtitle.toUtf8(),
             start = QByteArray::number(m_start, 'f', 3);
  const auto text = [](const char *value) {
    mpv_node node;
    node.format = MPV_FORMAT_STRING;
    node.u.string = const_cast<char *>(value);
    return node;
  };
  const char *names[] = {"start", "sid", "video-aspect-override", "panscan"};
  mpv_node values[] = {text(start), text(subtitle),
                       text(m_aspect == "4:3"    ? "4:3"
                            : m_aspect == "16:9" ? "16:9"
                                                 : "-1"),
                       text(m_aspect == "fill" ? "1" : "0")};
  mpv_node_list options{4, values, const_cast<char **>(names)};
  mpv_node arguments[] = {text("loadfile"), text(path), text("replace"), {}, {}};
  arguments[3].format = MPV_FORMAT_INT64;
  arguments[3].u.int64 = -1;
  arguments[4].format = MPV_FORMAT_NODE_MAP;
  arguments[4].u.list = &options;
  mpv_node_list list{5, arguments, nullptr};
  mpv_node command;
  command.format = MPV_FORMAT_NODE_ARRAY;
  command.u.list = &list;
  mpv_command_node_async(m_mpv, m_loadId, &command);
  m_followTimer.start();
}
void MpvView::drainEvents() {
  m_draining = false; // Anything newer asks for another visit.
  while (m_mpv) {
    const mpv_event *event = mpv_wait_event(m_mpv, 0);
    if (event->event_id == MPV_EVENT_NONE)
      return;
    switch (event->event_id) {
    case MPV_EVENT_COMMAND_REPLY:
      if (event->reply_userdata == SeekReply && event->error < 0)
        m_seeking = false;
      if (event->reply_userdata == m_loadId && m_stage == Requested) {
        if (event->error < 0)
          setFailed(true);
        else
          m_stage = Accepted;
      }
      break;
    case MPV_EVENT_START_FILE:
      if (m_stage == Accepted)
        m_stage = Started;
      break;
    case MPV_EVENT_PLAYBACK_RESTART:
      if (m_stage == Started) {
        m_stage = Showing;
        {
          std::lock_guard lock(m_mutex);
          ++m_epoch;
        }
        wakeRenderer();
        m_pictureTimer.start();
      }
      m_seeking = false;
      if (m_pendingSeek >= 0) {
        const double next = m_pendingSeek;
        m_pendingSeek = -1;
        seekTo(next);
      }
      break;
    case MPV_EVENT_END_FILE:
      if (m_stage >= Started &&
          static_cast<mpv_event_end_file *>(event->data)->reason ==
              MPV_END_FILE_REASON_ERROR) {
        setHasFrame(false);
        setFailed(true);
      }
      break;
    case MPV_EVENT_PROPERTY_CHANGE: {
      const auto *property = static_cast<mpv_event_property *>(event->data);
      if (m_stage < Started || !property->data)
        break;
      if (!qstrcmp(property->name, "time-pos")) {
        m_time = *static_cast<double *>(property->data);
        m_timeAge.start();
        emit timeChanged();
      } else if (!qstrcmp(property->name, "eof-reached"))
        setAtEnd(*static_cast<int *>(property->data));
      break;
    }
    default:
      break;
    }
  }
}
void MpvView::seekTo(double seconds) {
  if (m_stage != Showing || m_seeking) {
    m_pendingSeek = seconds; // Only the newest request of a drag matters.
    return;
  }
  m_seeking = true;
  ++m_seeks;
  const QByteArray target = QByteArray::number(std::max(0., seconds), 'f', 3);
  const char *command[] = {"seek", target.constData(), "absolute+exact",
                           nullptr};
  mpv_command_async(m_mpv, SeekReply, command);
}
void MpvView::applySpeed(double value) {
  if (!m_mpv || std::abs(value - m_appliedSpeed) < .0005)
    return;
  m_appliedSpeed = value;
  mpv_set_property_async(m_mpv, 0, "speed", MPV_FORMAT_DOUBLE, &value);
}
void MpvView::follow() {
  if (m_position < 0 || m_stage != Showing || m_seeking ||
      !m_timeAge.isValid() || !m_positionAge.isValid())
    return;
  // Both clocks are advanced to now. A silent audience clock is not
  // extrapolated far, so a stalled output also holds its monitor.
  double expected = m_position, own = m_time;
  if (m_playing) {
    expected += std::min(.5, m_positionAge.elapsed() / 1000.) * m_speed;
    own += std::min(.5, m_timeAge.elapsed() / 1000.) * m_appliedSpeed;
  }
  const double behind = expected - own;
  // The audience's sound may outlast the picture; there is nothing to chase.
  if (m_atEnd && behind > 0)
    return;
  if (!m_playing) {
    if (std::abs(behind) > .02)
      seekTo(expected);
  } else if (std::abs(behind) > .4) {
    applySpeed(m_speed);
    // A computer too slow for this file would only fall further behind by
    // decoding again from every keyframe, so each failed attempt waits longer.
    if (m_catchUpWait && m_catchUpAge.elapsed() < m_catchUpWait)
      return;
    m_catchUpWait = m_catchUpWait ? std::min(16000, m_catchUpWait * 2) : 1000;
    m_catchUpAge.start();
    seekTo(expected + .06 * m_speed);
  } else {
    if (m_catchUpWait && m_catchUpAge.elapsed() > 2 * m_catchUpWait)
      m_catchUpWait = 0;
    applySpeed(std::abs(behind) < .015
                   ? m_speed
                   : m_speed * (1 + std::clamp(behind * .5, -.08, .08)));
  }
}
void MpvView::setSource(const QString &value) {
  if (m_source == value)
    return;
  m_source = value;
  reload();
}
void MpvView::setSerial(int value) {
  if (m_serial == value)
    return;
  m_serial = value;
  reload();
}
void MpvView::setSubtitle(const QString &value) {
  if (m_subtitle == value)
    return;
  m_subtitle = value;
  reload();
}
void MpvView::setAspect(const QString &value) {
  if (m_aspect == value)
    return;
  m_aspect = value;
  reload();
}
void MpvView::setStart(double value) {
  if (m_start == value)
    return;
  m_start = value;
  emit sourceChanged();
  if (!m_reloadQueued && m_stage != Idle)
    seekTo(value);
}
void MpvView::setPlaying(bool value) {
  if (m_playing == value)
    return;
  m_playing = value;
  emit sourceChanged();
  if (!m_mpv || m_reloadQueued)
    return;
  int paused = !value;
  mpv_set_property_async(m_mpv, 0, "pause", MPV_FORMAT_FLAG, &paused);
  applySpeed(m_speed);
}
void MpvView::setSpeed(double value) {
  if (m_speed == value)
    return;
  m_speed = value;
  emit sourceChanged();
  applySpeed(value);
}
void MpvView::setPosition(double value) {
  if (m_position == value)
    return;
  const double jump = std::abs(value - m_position);
  const bool known = m_position >= 0 && value >= 0;
  m_position = value;
  m_positionAge.start();
  emit sourceChanged();
  if (known && jump > .4) {
    m_catchUpWait = 0;
    follow(); // The operator seeked: react now instead of on the next tick.
  }
}
