#include "theme.h"

#include <QColor>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QPalette>
#include <QStyleHints>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTextStream>
#include <cmath>

namespace {
const QString kDefaultAccent = QStringLiteral("#FFD60A");
}

Theme::Theme(const QString &directory, QObject *parent, const QString &hyprctl)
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
        const auto value = QJsonDocument::fromJson(m_roundingProcess.readAllStandardOutput()).object().value("int");
        if (code != 0 || status != QProcess::NormalExit || !value.isDouble() || value.toInt(-1) < 0)
            return;
        if (value.toInt() != m_radius) {
            m_radius = value.toInt();
            emit changed();
        }
    });
    m_roundingPoll.setInterval(1000);
    connect(&m_roundingPoll, &QTimer::timeout, this, &Theme::refreshRounding);
    if (!m_hyprctl.isEmpty())
        m_roundingPoll.start();

#ifdef Q_OS_MACOS
    m_native = directory.isEmpty();
#endif
    if (m_native) {
        // About a macOS window's corner, which the app can't read.
        m_radius = 10;
        // A palette change carries both an accent and a light/dark switch.
        qApp->installEventFilter(this);
    }
    reload();
}

bool Theme::eventFilter(QObject *watched, QEvent *event) {
    if (watched == qApp && event->type() == QEvent::ApplicationPaletteChange)
        m_debounce.start();
    return QObject::eventFilter(watched, event);
}

QString Theme::monoFamily() const {
    return m_native ? QFontDatabase::systemFont(QFontDatabase::FixedFont).family() : QStringLiteral("monospace");
}

// Dark is the Omarchy look; light only appears on macOS. The video stage and
// what is drawn over filmstrip frames stay dark in both, so they aren't here.
QVariantMap Theme::colorsFor(bool light) {
    const auto pick = [light](const char *dark, const char *bright) {
        return QString::fromLatin1(light ? bright : dark);
    };
    return {
        {"window", pick("#0e0e10", "#ececee")},
        {"surface", pick("#1c1c1e", "#ffffff")},
        {"control", pick("#2c2c2f", "#dcdce0")},
        {"controlHover", pick("#35353a", "#d0d0d5")},
        {"controlDown", pick("#3c3c40", "#c4c4ca")},
        {"border", pick("#3a3a3e", "#c6c6cb")},
        {"text", pick("white", "#1d1d1f")},
        {"textSecondary", pick("#d6d6da", "#3c3c43")},
        {"textTertiary", pick("#b8b8bc", "#5e5e64")},
        {"textQuiet", pick("#7a7a80", "#86868b")},
        {"scrim", pick("#cc000000", "#66000000")},
        {"dropScrim", pick("#cc0e0e10", "#d9ececee")},
    };
}

Theme::~Theme() {
    m_roundingProcess.disconnect(this);
    if (m_roundingProcess.state() != QProcess::NotRunning) {
        m_roundingProcess.kill();
        m_roundingProcess.waitForFinished(1000);
    }
}

void Theme::refreshRounding() {
    if (m_hyprctl.isEmpty() || m_roundingProcess.state() != QProcess::NotRunning)
        return;
    m_roundingProcess.start(m_hyprctl, {"-j", "getoption", "decoration:rounding"});
    m_roundingTimeout.start();
}

// The accent from an Omarchy colors.toml, or the fallback when the file is
// missing or holds no usable accent, which keeps the app working without Omarchy.
QString Theme::readAccent(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return kDefaultAccent;

    QTextStream in(&file);
    while (!in.atEnd()) {
        const QString line = in.readLine().trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
            continue;

        const int equals = line.indexOf(QLatin1Char('='));
        if (equals < 0 || line.left(equals).trimmed() != QStringLiteral("accent"))
            continue;

        QString value = line.mid(equals + 1).trimmed();

        // A value can carry a trailing comment. Inside quotes the '#' belongs
        // to the string; outside them it starts one -- except the leading '#'
        // of a bare hex colour, which is the value itself.
        if (value.startsWith(QLatin1Char('"')) || value.startsWith(QLatin1Char('\''))) {
            const QChar quote = value.front();
            const int closing = value.indexOf(quote, 1);
            value = closing > 0 ? value.mid(1, closing - 1) : value.mid(1);
        } else {
            const int comment =
                value.indexOf(QLatin1Char('#'), value.startsWith(QLatin1Char('#')) ? 1 : 0);
            if (comment >= 0)
                value = value.left(comment).trimmed();
        }

        return QColor::fromString(value).isValid() ? value : kDefaultAccent;
    }
    return kDefaultAccent;
}

// Black or white, whichever reads on the accent (WCAG relative luminance).
QString Theme::accentForeground() const {
    const QColor c = QColor::fromString(m_accent);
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
    while (!QFileInfo::exists(ancestor)) {
        const QString parent = QFileInfo(ancestor).absolutePath();
        if (parent == ancestor)
            break;
        ancestor = parent;
    }
    QStringList candidates{ancestor, QFileInfo(ancestor).absolutePath(), m_directory,
                           m_directory + "/theme", m_directory + "/theme/colors.toml"};
    candidates.removeDuplicates();
    for (const auto &path : candidates)
        if (QFileInfo::exists(path))
            m_watcher.addPath(path);

    const QString colorsFile = m_directory + "/theme/colors.toml";
    const auto accent = m_native && !QFileInfo::exists(colorsFile)
        ? QGuiApplication::palette().color(QPalette::Accent).name()
        : readAccent(colorsFile);
    const bool light = m_native && QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Light;
    if (accent != m_accent || light != m_light) {
        m_accent = accent;
        if (light != m_light) {
            m_light = light;
            m_colors = colorsFor(light);
        }
        emit changed();
    }
}
