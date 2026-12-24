#pragma once
#include "outputdriver.h"
#include <QProcess>
#include <QTemporaryDir>
#include <QTimer>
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
  // Receiver volume is set on the TV itself (HDMI-CEC / remote).
  bool fixedVolume() const { return m_ready && m_fixedVolume; }

private:
  void start(const QJsonObject &request);
  void launch();
  void stopped(int code);
  void read();
  QTemporaryDir m_dir;
  QProcess *m_process = nullptr;
  // Helpers saying goodbye. The next one waits: they share the media port.
  QList<QProcess *> m_leaving;
  QJsonObject m_first; // Sent as soon as a helper runs.
  QTimer m_deadline;
  QByteArray m_buffer;
  bool m_active = false, m_ready = false, m_discovering = false,
       m_hadError = false, m_fixedVolume = false;
};
