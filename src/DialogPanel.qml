import QtQuick

// Every dialog's panel: dark, a quiet border, and the corners Hyprland gives
// windows (sharp on Omarchy's default).
Rectangle {
    color: theme.colors.surface
    border.width: 1
    border.color: theme.colors.border
    radius: theme.radius
}
