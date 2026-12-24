// Adapted from Omacut (MIT, David Heinemeier Hansson); see THIRD_PARTY.md.
#include "theme.h"
#include "childprocess.h"

#include <QColor>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStandardPaths>
#include <cmath>

Theme::Theme(const QString &directory, QObject *parent, const QString &hyprctl, const QString &events)
    : QObject(parent),
      m_directory(directory.isEmpty() ? QDir::homePath() + "/.local/state/omarchy/current" : directory) {
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(80);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_debounce.start(); });
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { m_debounce.start(); });
    connect(&m_debounce, &QTimer::timeout, this, &Theme::reload);

    // Corners follow Hyprland's effective rounding, which themes and personal
    // overrides can both set, so ask hyprctl rather than reading its config.
    // Without Hyprland the corners stay sharp, like Omarchy's default.
    m_hyprctl = !hyprctl.isEmpty() ? hyprctl
              : directory.isEmpty() && !qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE")
                  ? QStandardPaths::findExecutable("hyprctl") : QString();
    m_roundingTimeout.setSingleShot(true);
    m_roundingTimeout.setInterval(500);
    connect(&m_roundingTimeout, &QTimer::timeout, &m_roundingProcess, &QProcess::kill);
    connect(&m_roundingProcess, &QProcess::errorOccurred, this, [this] { m_roundingTimeout.stop(); });
    connect(&m_roundingProcess, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        m_roundingTimeout.stop();
        if (code != 0 || status != QProcess::NormalExit)
            return;
        // A batch answers with one JSON object per option, separated by blank lines.
        int radius = m_radius;
        bool animations = m_animations;
        const auto chunks = QString::fromUtf8(m_roundingProcess.readAllStandardOutput())
                                .split(QRegularExpression("\\n\\s*\\n"), Qt::SkipEmptyParts);
        for (const auto &chunk : chunks) {
            const auto object = QJsonDocument::fromJson(chunk.trimmed().toUtf8()).object();
            const auto option = object.value("option").toString();
            if (option == "animations:enabled" && object.value("bool").isBool())
                animations = object.value("bool").toBool();
            else if (option != "animations:enabled" && object.value("int").toInt(-1) >= 0)
                radius = object.value("int").toInt();
        }
        if (radius != m_radius || animations != m_animations) {
            m_radius = radius;
            m_animations = animations;
            emit changed();
        }
    });
    // Hyprland says when its config was reloaded, which every Omarchy setting
    // does; only without its event socket are the options asked for on a timer.
    endWithBeam(m_roundingProcess);
    m_eventsPath = !events.isEmpty() ? events
                 : qEnvironmentVariable("XDG_RUNTIME_DIR") + "/hypr/" +
                       qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE") + "/.socket2.sock";
    m_roundingPoll.setInterval(5000);
    connect(&m_roundingPoll, &QTimer::timeout, this, [this] {
        refreshRounding();
        if (m_events.state() == QLocalSocket::UnconnectedState)
            m_events.connectToServer(m_eventsPath, QIODevice::ReadOnly);
    });
    connect(&m_events, &QLocalSocket::connected, this, [this] { m_roundingPoll.stop(); refreshRounding(); });
    connect(&m_events, &QLocalSocket::disconnected, this, [this] { m_eventsBuffer.clear(); m_roundingPoll.start(); });
    connect(&m_events, &QLocalSocket::readyRead, this, [this] {
        m_eventsBuffer += m_events.readAll();
        const auto end = m_eventsBuffer.lastIndexOf('\n') + 1;
        if (m_eventsBuffer.first(end).contains("configreloaded>>"))
            m_debounce.start();
        m_eventsBuffer.remove(0, end);
    });
    if (!m_hyprctl.isEmpty()) {
        m_roundingPoll.start();
        m_events.connectToServer(m_eventsPath, QIODevice::ReadOnly);
    }
    reload();
}

Theme::~Theme() {
    if (m_roundingProcess.state() != QProcess::NotRunning) {
        m_roundingProcess.kill();
        m_roundingProcess.waitForFinished(1000);
    }
}

void Theme::refreshRounding() {
    if (m_hyprctl.isEmpty() || m_roundingProcess.state() != QProcess::NotRunning)
        return;
    m_roundingProcess.start(m_hyprctl, {"-j", "--batch", "getoption decoration:rounding ; getoption animations:enabled"});
    m_roundingTimeout.start();
}

QString Theme::readAccent(const QString &path) {
    QFile file(path);
    if (file.open(QIODevice::ReadOnly)) {
        const QRegularExpression expression(R"re(^\s*accent\s*=\s*["'](#[0-9a-fA-F]{6})["'])re",
                                            QRegularExpression::MultilineOption);
        const auto match = expression.match(QString::fromUtf8(file.readAll()));
        if (match.hasMatch())
            return match.captured(1);
    }
    return "#FFD60A";
}

// Black or white, whichever reads on the accent (WCAG relative luminance).
QString Theme::accentForeground() const {
    const QColor c(m_accent);
    auto linear = [](double v) { return v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4); };
    const double luminance = .2126 * linear(c.redF()) + .7152 * linear(c.greenF()) + .0722 * linear(c.blueF());
    return luminance > .179 ? "black" : "white";
}

void Theme::reload() {
    refreshRounding();
    const auto paths = m_watcher.files() + m_watcher.directories();
    if (!paths.isEmpty())
        m_watcher.removePaths(paths);

    // A theme switch replaces symlinks and files, so watch the parents too and
    // re-arm after every change. Watching the nearest existing ancestor means
    // installing Omarchy later works without restarting the app.
    QString ancestor = m_directory;
    while (!QFileInfo::exists(ancestor) && ancestor != "/")
        ancestor = QFileInfo(ancestor).absolutePath();
    QStringList candidates{ancestor, QFileInfo(ancestor).absolutePath(), m_directory,
                           m_directory + "/theme", m_directory + "/theme/colors.toml", m_directory + "/theme/shell.toml"};
    candidates.removeDuplicates();
    for (const auto &path : candidates)
        if (QFileInfo::exists(path))
            m_watcher.addPath(path);

    QVariantMap colors{{"background", "#0e0e10"}, {"foreground", "#eeeeef"},
        {"dark_background", "#19191c"}, {"lighter_background", "#25252b"},
        {"light_foreground", "#b6b6bf"}, {"selection", "#35353c"}, {"red", "#ef667a"}};
    QFile file(m_directory + "/theme/colors.toml");
    QString text;
    if (file.open(QIODevice::ReadOnly)) text = QString::fromUtf8(file.readAll());
    const QRegularExpression expression(R"re(^\s*([a-z_]+)\s*=\s*["'](#[0-9a-fA-F]{6})["'])re", QRegularExpression::MultilineOption);
    auto matches = expression.globalMatch(text);
    while (matches.hasNext()) { const auto match = matches.next(); colors[match.captured(1)] = match.captured(2); }
    m_colors = colors;
    m_accent = readAccent(m_directory + "/theme/colors.toml");
    m_light = QRegularExpression(R"re(mode\s*=\s*["']light["'])re").match(text).hasMatch();
    QFile shell(m_directory + "/theme/shell.toml");
    m_fontSize = 12;
    if (shell.open(QIODevice::ReadOnly)) {
        const auto font = QRegularExpression(R"(^\s*base-size\s*=\s*(\d+))", QRegularExpression::MultilineOption).match(QString::fromUtf8(shell.readAll()));
        if (font.hasMatch()) m_fontSize = qBound(8, font.captured(1).toInt(), 24);
    }
    emit changed();
}
