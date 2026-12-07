#pragma once

#include <QFileSystemWatcher>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <QVariantMap>

// Follows the Omarchy accent live, hands QML a readable color to put on it,
// and tracks Hyprland's window rounding as radius. On macOS, without Omarchy,
// it follows the system accent and light/dark appearance instead.
class Theme : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString accent READ accent NOTIFY changed)
    Q_PROPERTY(QString accentForeground READ accentForeground NOTIFY changed)
    Q_PROPERTY(int radius READ radius NOTIFY changed)
    Q_PROPERTY(bool light READ light NOTIFY changed)
    // The UI's colors by role: window, surface, control, controlHover,
    // controlDown, border, text, textSecondary, textTertiary, textQuiet,
    // scrim, dropScrim.
    Q_PROPERTY(QVariantMap colors READ colors NOTIFY changed)
    Q_PROPERTY(QString monoFamily READ monoFamily CONSTANT)

public:
    explicit Theme(const QString &currentDirectory = {}, QObject *parent = nullptr, const QString &hyprctl = {});
    ~Theme() override;

    QString accent() const { return m_accent; }
    QString accentForeground() const;
    int radius() const { return m_radius; }
    bool light() const { return m_light; }
    QVariantMap colors() const { return m_colors; }
    QString monoFamily() const;

    static QString readAccent(const QString &path);
    static QVariantMap colorsFor(bool light);

signals:
    void changed();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void reload();
    void refreshRounding();

    // The real desktop on macOS, not a test's theme directory.
    bool m_native = false;
    bool m_light = false;
    QVariantMap m_colors = colorsFor(false);
    QString m_directory;
    QString m_accent = "#FFD60A";
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
    QString m_hyprctl;
    int m_radius = 0;
    QProcess m_roundingProcess;
    QTimer m_roundingPoll, m_roundingTimeout;
};
