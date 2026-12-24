// Adapted from Omacut (MIT, David Heinemeier Hansson); see THIRD_PARTY.md.
#pragma once

#include <QFileSystemWatcher>
#include <QLocalSocket>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <QVariantMap>

class Theme : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString accent READ accent NOTIFY changed)
    Q_PROPERTY(QString accentForeground READ accentForeground NOTIFY changed)
    Q_PROPERTY(QVariantMap colors READ colors NOTIFY changed)
    Q_PROPERTY(bool light READ light NOTIFY changed)
    Q_PROPERTY(int fontSize READ fontSize NOTIFY changed)
    Q_PROPERTY(int radius READ radius NOTIFY changed)
    // Off when Hyprland's animations are off (`omarchy toggle animations`), as the
    // shell does; every Beam animation then runs for zero milliseconds.
    Q_PROPERTY(bool animations READ animations NOTIFY changed)

public:
    // `events` is the path of Hyprland's event socket.
    explicit Theme(const QString &currentDirectory = {}, QObject *parent = nullptr, const QString &hyprctl = {},
                   const QString &events = {});
    ~Theme() override;

    QVariantMap colors() const { return m_colors; }
    bool light() const { return m_light; }
    int fontSize() const { return m_fontSize; }
    QString accent() const { return m_accent; }
    QString accentForeground() const;
    int radius() const { return m_radius; }
    bool animations() const { return m_animations; }

    static QString readAccent(const QString &path);

signals:
    void changed();

private:
    void reload();
    void refreshRounding();

    QVariantMap m_colors;
    bool m_light = false;
    int m_fontSize = 12;
    QString m_directory;
    QString m_accent = "#FFD60A";
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
    QString m_hyprctl;
    int m_radius = 0;
    bool m_animations = true;
    QProcess m_roundingProcess;
    QTimer m_roundingPoll, m_roundingTimeout;
    QLocalSocket m_events;
    QString m_eventsPath;
    QByteArray m_eventsBuffer;
};
