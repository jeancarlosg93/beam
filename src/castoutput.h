#pragma once
#include "outputdriver.h"
#include <QProcess>
#include <QTemporaryDir>
#include <QTimer>
// Receivers on the network, through one helper process for each protocol.
class CastOutput : public OutputDriver {
  Q_OBJECT
public:
  explicit CastOutput(QObject *parent = nullptr);
  ~CastOutput() override;
  bool active() const override { return m_active; }
  bool ready() const override { return m_ready; }
  void discover() override;
  void open(const QString &id) override;
  // Returns at once; the helper stops the receiver on its own time.
  void close() override;
  void send(const QJsonObject &request) override;
  bool discovering() const { return m_discovering; }
  // "chromecast" or "dlna". Changes only while there is no connection.
  QString protocol() const { return m_protocol; }
  void setProtocol(const QString &protocol);
  // Receiver volume is set on the TV itself (HDMI-CEC / remote).
  bool fixedVolume() const { return m_ready && m_fixedVolume; }
  // What the receiver was set to when it was connected; -1 if it did not say.
  int volume() const { return m_ready ? m_volume : -1; }
  // It can play a video that is still being converted.
  bool streams() const { return m_ready && m_streams; }

private:
  void start(const QJsonObject &request);
  void launch();
  bool chromecast() const { return m_protocol == "chromecast"; }
  void stopped(int code);
  void read();
  QTemporaryDir m_dir;
  QProcess *m_process = nullptr;
  // Helpers saying goodbye. The next one waits: they share the media port.
  QList<QProcess *> m_leaving;
  QJsonObject m_first; // Sent as soon as a helper runs.
  QTimer m_deadline;
  QByteArray m_buffer;
  QString m_protocol = "chromecast";
  int m_volume = -1;
  bool m_active = false, m_ready = false, m_discovering = false,
       m_hadError = false, m_fixedVolume = false, m_streams = true;
};
