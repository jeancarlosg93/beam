#include "castoutput.h"
#include "childprocess.h"
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QStandardPaths>
#include <utility>
// Long enough for the helper to stop the video on a slow receiver.
static constexpr int kGoodbye = 3000;
CastOutput::CastOutput(QObject *parent) : OutputDriver(parent) {
  m_deadline.setSingleShot(true);
  m_deadline.setInterval(25000);
  connect(&m_deadline, &QTimer::timeout, this, [this] {
    close();
    emit failed(
        tr("The receiver did not respond. Check the network and try again."));
  });
}
CastOutput::~CastOutput() {
  close();
  // Quitting: the receiver must still be told to stop.
  for (auto *process : std::as_const(m_leaving)) {
    disconnect(process, nullptr, this, nullptr);
    if (process->state() != QProcess::NotRunning &&
        !process->waitForFinished(kGoodbye))
      process->kill();
  }
}
void CastOutput::setProtocol(const QString &protocol) {
  if (protocol == m_protocol || m_active || m_discovering)
    return;
  close(); // A helper that has searched stays to connect, but not to these.
  m_protocol = protocol;
}
void CastOutput::start(const QJsonObject &request) {
  m_first = request;
  m_deadline.start();
  if (m_process || m_leaving.isEmpty())
    launch();
}
void CastOutput::launch() {
  if (m_first.isEmpty())
    return;
  if (!m_process) {
    const QString script = m_protocol + ".py";
    for (const QString &name : {QString("castserver.py"), script})
      if (!QFile::exists(m_dir.filePath(name)) &&
          !QFile::copy(":/" + name, m_dir.filePath(name))) {
        close();
        emit failed(tr("Cannot prepare wireless support."));
        return;
      }
    QString python = qEnvironmentVariable("BEAM_CAST_PYTHON");
    if (python.isEmpty()) {
      python = QDir::homePath() + "/.local/share/beam/cast-env/bin/python";
      if (!chromecast() || !QFile::exists(python))
        python = "python3"; // DLNA needs no package.
    }
    m_buffer.clear();
    m_hadError = false;
    auto *process = m_process = new QProcess(this);
    endWithBeam(*process);
    // Library diagnostics never share the JSON protocol stream.
    process->setStandardErrorFile(QProcess::nullDevice());
    connect(process, &QProcess::readyReadStandardOutput, this,
            &CastOutput::read);
    connect(process, &QProcess::errorOccurred, this,
            [this](QProcess::ProcessError error) {
              if (error != QProcess::FailedToStart)
                return;
              std::exchange(m_process, nullptr)->deleteLater();
              close();
              emit failed(
                  chromecast()
                      ? tr("Cannot start Chromecast support. Install Python 3 "
                           "and PyChromecast (python-pychromecast).")
                      : tr("Cannot start DLNA support. Install Python 3."));
            });
    connect(process,
            qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            &CastOutput::stopped);
    process->start(python, {"-u", m_dir.filePath(script)});
    if (!m_process)
      return; // Failed at once.
  }
  send(std::exchange(m_first, QJsonObject()));
}
void CastOutput::stopped(int code) {
  read();
  if (!m_process)
    return;
  std::exchange(m_process, nullptr)->deleteLater();
  m_deadline.stop();
  m_ready = m_active = m_discovering = false;
  emit stateChanged();
  if (code && !m_hadError)
    emit failed(
        chromecast()
            ? tr("Chromecast support stopped. Check that PyChromecast "
                 "(python-pychromecast) is installed and try again.")
            : tr("DLNA support stopped unexpectedly. Try again."));
}
void CastOutput::send(const QJsonObject &request) {
  if (m_process)
    m_process->write(QJsonDocument(request).toJson(QJsonDocument::Compact) +
                     '\n');
}
void CastOutput::discover() {
  if (m_active || m_discovering)
    return;
  m_discovering = true;
  start({{"op", "discover"}});
  emit stateChanged();
}
void CastOutput::open(const QString &id) {
  if (id.isEmpty() || m_active || m_discovering)
    return;
  m_active = true;
  start({{"op", "connect"}, {"id", id}});
  emit stateChanged();
}
void CastOutput::close() {
  m_deadline.stop();
  m_first = {};
  if (m_process) {
    auto *process = std::exchange(m_process, nullptr);
    disconnect(process, nullptr, this, nullptr);
    if (process->state() == QProcess::NotRunning) {
      process->deleteLater();
    } else {
      m_leaving << process;
      connect(process,
              qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
              [this, process] {
                m_leaving.removeOne(process);
                process->deleteLater();
                if (m_leaving.isEmpty())
                  launch(); // Asked for meanwhile.
              });
      process->write("{\"op\":\"disconnect\"}\n");
      process->closeWriteChannel();
      QTimer::singleShot(kGoodbye, process, &QProcess::kill);
    }
  }
  m_ready = m_active = m_discovering = false;
  emit stateChanged();
}
void CastOutput::read() {
  if (!m_process)
    return;
  m_buffer += m_process->readAllStandardOutput();
  // A listener may close the output, and with it this buffer.
  while (m_process && m_buffer.contains('\n')) {
    const int end = m_buffer.indexOf('\n');
    const auto o = QJsonDocument::fromJson(m_buffer.left(end)).object();
    m_buffer.remove(0, end + 1);
    const auto event = o["event"].toString();
    if (event == "devices") {
      m_deadline.stop();
      m_discovering = false;
      emit devicesFound(o["devices"].toVariant().toList());
    } else if (event == "connected") {
      m_deadline.stop();
      m_fixedVolume = o["fixedVolume"].toBool();
      m_volume = o["volume"].toInt(-1);
      m_streams = o["streams"].toBool(true);
      m_ready = true;
    } else if (event == "error") {
      m_hadError = true;
      m_deadline.stop();
      m_discovering = false;
      emit failed(o["message"].toString());
    } else if (event == "disconnected") {
      close(); // This helper is done; a new connection gets a new one.
      return;
    } else if (event == "status")
      emit status(o);
    emit stateChanged();
  }
}
