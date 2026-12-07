import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: dialog
    anchors.fill: parent
    color: theme.colors.scrim
    LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
    LayoutMirroring.childrenInherit: true

    property var info: ({})
    property bool overwriteOriginal: false
    property bool separateClips: false
    property bool streamCopy: true
    property int scaleHeight: 0
    property int crf: 18
    property bool keepAudio: true
    property int audioTrack: 0
    property int rotation: 0
    property bool hardwareEncode: false
    property string format: "mp4"

    readonly property var heights: info && info.heights ? info.heights : []
    readonly property var audioTracks: info && info.audioTracks ? info.audioTracks : []
    readonly property int clipCount: info && info.clipCount ? info.clipCount : 1
    readonly property bool singleSource: info && info.singleSource === true
    readonly property bool hasAudio: info && info.hasAudio === true
    readonly property string hwEncoder: info && info.hardwareEncoder ? info.hardwareEncoder : ""
    readonly property string sourceFormat: info && info.sourceFormat ? info.sourceFormat : ""
    readonly property bool canOverwrite: !separateClips && (sourceFormat === "mp4" || sourceFormat === "mkv")
    readonly property bool canCopy: {
        if (scaleHeight !== 0)
            return false;
        if (!singleSource && !separateClips)
            return false;
        if (format === "mkv")
            return info && info.canCopyMkv === true;
        return info && (keepAudio ? info.canCopyMp4 === true : info.canCopyMp4Muted === true);
    }
    readonly property bool effectiveStreamCopy: canCopy && streamCopy
    readonly property string copyNote: {
        if (effectiveStreamCopy)
            return "Instant · zero quality loss · keyframe-snapped";
        if (!singleSource)
            return "Unavailable: joining multiple videos requires re-encode";
        if (scaleHeight !== 0)
            return "Unavailable: downscaling requires re-encode";
        if (!canCopy)
            return "Unavailable: codec requires re-encode for MP4 (or switch to MKV)";
        return "Frame-accurate re-encode";
    }
    readonly property string hwLabel: {
        if (hwEncoder === "h264_nvenc") return "GPU (NVENC)";
        if (hwEncoder === "h264_amf") return "GPU (AMF)";
        if (hwEncoder === "h264_qsv") return "GPU (QSV)";
        if (hwEncoder === "h264_mf") return "GPU (MF)";
        if (hwEncoder === "h264_videotoolbox") return "GPU (VideoToolbox)";
        return "GPU";
    }

    signal confirmed(var options)
    signal dismissed()

    function loadInfo(exportInfo) {
        info = exportInfo || {};
        overwriteOriginal = false;
        rotation = 0;
        var last = info.lastOptions || {};
        separateClips = (info.clipCount || 1) > 1 && last.separateClips === true;
        streamCopy = last.streamCopy !== undefined ? last.streamCopy : true;
        crf = last.crf !== undefined ? last.crf : 18;
        keepAudio = last.keepAudio !== undefined ? last.keepAudio : true;
        var tracks = info.audioTracks || [];
        var wantedTrack = last.audioTrack !== undefined ? last.audioTrack : 0;
        audioTrack = wantedTrack < tracks.length ? wantedTrack : 0;
        format = last.format === "mkv" ? "mkv" : "mp4";
        var availableHeights = info.heights || [];
        var wantedHeight = last.scaleHeight !== undefined ? last.scaleHeight : 0;
        scaleHeight = availableHeights.indexOf(wantedHeight) >= 0 ? wantedHeight : 0;
        hardwareEncode = (info.hardwareEncoder || "") !== "" && last.hardwareEncode === true;
    }

    function submit() {
        dialog.confirmed({
            overwriteOriginal: dialog.canOverwrite && dialog.overwriteOriginal,
            separateClips: dialog.clipCount > 1 && dialog.separateClips,
            streamCopy: dialog.effectiveStreamCopy,
            scaleHeight: dialog.scaleHeight,
            crf: dialog.crf,
            keepAudio: dialog.hasAudio ? dialog.keepAudio : false,
            audioTrack: dialog.effectiveStreamCopy ? dialog.audioTrack : Math.max(0, dialog.audioTrack),
            rotation: dialog.rotation,
            hardwareEncode: dialog.hwEncoder !== "" && dialog.hardwareEncode,
            format: dialog.format
        });
    }

    onVisibleChanged: {
        if (visible)
            exportBtn.forceActiveFocus();
    }

    component OptionPill: Button {
        id: pill
        property bool active: false
        leftPadding: 12
        rightPadding: 12
        topPadding: 6
        bottomPadding: 6
        opacity: enabled ? 1.0 : 0.38
        contentItem: Label {
            text: pill.text
            color: pill.active ? theme.accentForeground : theme.colors.text
            font.pixelSize: 12
            font.weight: pill.active ? Font.DemiBold : Font.Normal
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
        background: Rectangle {
            implicitHeight: 30
            radius: Math.min(4, theme.radius)
            color: pill.active
                ? Qt.darker(theme.accent, pill.down ? 1.2 : pill.hovered ? 1.08 : 1)
                : pill.down ? theme.colors.controlDown : pill.hovered ? theme.colors.controlHover : theme.colors.control
            border.width: pill.activeFocus ? 2 : 1
            border.color: pill.activeFocus ? theme.colors.text
                : pill.active ? Qt.darker(theme.accent, 1.15) : theme.colors.border
        }
        HoverHandler { cursorShape: pill.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }
    }

    MouseArea {
        anchors.fill: parent
        onClicked: dialog.dismissed()
    }

    DialogPanel {
        anchors.centerIn: parent
        width: Math.min(dialog.width - 64, Math.max(430, contentCol.implicitWidth + 64))
        height: contentCol.implicitHeight + 48

        MouseArea { anchors.fill: parent }

        ColumnLayout {
            id: contentCol
            anchors.fill: parent
            anchors.margins: 24
            spacing: 14

            Label {
                text: qsTr("Export")
                color: theme.colors.text
                font.pixelSize: 16
                font.weight: Font.DemiBold
            }

            GridLayout {
                Layout.fillWidth: true
                columns: 2
                columnSpacing: 18
                rowSpacing: 10

                Label {
                    text: "Lossless cut"
                    color: theme.colors.textSecondary
                    font.pixelSize: 13
                    Layout.alignment: Qt.AlignVCenter
                }
                Row {
                    spacing: 6
                    OptionPill {
                        text: "On"
                        enabled: dialog.canCopy
                        active: dialog.effectiveStreamCopy
                        onClicked: dialog.streamCopy = true
                    }
                    OptionPill {
                        text: "Off"
                        enabled: dialog.canCopy
                        active: !dialog.effectiveStreamCopy
                        onClicked: dialog.streamCopy = false
                    }
                }

                Item { width: 1; height: 1 }
                Label {
                    text: dialog.copyNote
                    color: theme.colors.textTertiary
                    font.pixelSize: 11
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                    Layout.topMargin: -6
                }

                Label {
                    visible: dialog.clipCount > 1
                    text: "Clips"
                    color: theme.colors.textSecondary
                    font.pixelSize: 13
                    Layout.alignment: Qt.AlignVCenter
                }
                Row {
                    visible: dialog.clipCount > 1
                    spacing: 6
                    OptionPill {
                        text: "Merge"
                        active: !dialog.separateClips
                        onClicked: dialog.separateClips = false
                    }
                    OptionPill {
                        text: "Separate (" + dialog.clipCount + ")"
                        active: dialog.separateClips
                        onClicked: {
                            dialog.separateClips = true;
                            dialog.overwriteOriginal = false;
                        }
                    }
                }

                Label {
                    text: "Format"
                    color: dialog.overwriteOriginal ? theme.colors.textQuiet : theme.colors.textSecondary
                    font.pixelSize: 13
                    Layout.alignment: Qt.AlignVCenter
                }
                Row {
                    spacing: 6
                    OptionPill {
                        text: "MP4"
                        enabled: !dialog.overwriteOriginal
                        active: dialog.format === "mp4"
                        onClicked: dialog.format = "mp4"
                    }
                    OptionPill {
                        text: "MKV"
                        enabled: !dialog.overwriteOriginal
                        active: dialog.format === "mkv"
                        onClicked: dialog.format = "mkv"
                    }
                }

                Label {
                    text: "Resolution"
                    color: theme.colors.textSecondary
                    font.pixelSize: 13
                    Layout.alignment: Qt.AlignVCenter
                }
                Row {
                    spacing: 6
                    OptionPill {
                        text: qsTr("Original")
                        active: dialog.scaleHeight === 0
                        onClicked: dialog.scaleHeight = 0
                    }
                    Repeater {
                        model: dialog.heights
                        OptionPill {
                            required property int modelData
                            text: modelData + "p"
                            active: dialog.scaleHeight === modelData
                            onClicked: dialog.scaleHeight = modelData
                        }
                    }
                }

                Label {
                    text: "Audio"
                    color: theme.colors.textSecondary
                    font.pixelSize: 13
                    Layout.alignment: Qt.AlignVCenter
                }
                Flow {
                    Layout.fillWidth: true
                    spacing: 6
                    OptionPill {
                        visible: dialog.audioTracks.length <= 1
                        text: dialog.hasAudio ? "Keep" : "No audio"
                        enabled: dialog.hasAudio
                        active: dialog.hasAudio && dialog.keepAudio
                        onClicked: {
                            dialog.keepAudio = true;
                            dialog.audioTrack = 0;
                        }
                    }
                    OptionPill {
                        visible: dialog.audioTracks.length > 1
                        text: "All"
                        enabled: dialog.hasAudio && dialog.effectiveStreamCopy
                        active: dialog.hasAudio && dialog.keepAudio && dialog.effectiveStreamCopy && dialog.audioTrack < 0
                        onClicked: {
                            dialog.keepAudio = true;
                            dialog.audioTrack = -1;
                        }
                    }
                    Repeater {
                        model: dialog.audioTracks.length > 1 ? dialog.audioTracks : []
                        OptionPill {
                            required property var modelData
                            text: "Track " + (modelData.index + 1)
                            ToolTip.visible: hovered
                            ToolTip.text: modelData.label
                            enabled: dialog.hasAudio
                            active: dialog.hasAudio && dialog.keepAudio
                                && (dialog.audioTrack === modelData.index || (!dialog.effectiveStreamCopy && dialog.audioTrack < 0 && modelData.index === 0))
                            onClicked: {
                                dialog.keepAudio = true;
                                dialog.audioTrack = modelData.index;
                            }
                        }
                    }
                    OptionPill {
                        text: "Remove"
                        enabled: dialog.hasAudio
                        active: dialog.hasAudio && !dialog.keepAudio
                        onClicked: dialog.keepAudio = false
                    }
                }

                Label {
                    text: "Rotate"
                    color: theme.colors.textSecondary
                    font.pixelSize: 13
                    Layout.alignment: Qt.AlignVCenter
                }
                Row {
                    spacing: 6
                    Repeater {
                        model: [0, 90, 180, 270]
                        OptionPill {
                            required property int modelData
                            text: modelData + "°"
                            active: dialog.rotation === modelData
                            onClicked: dialog.rotation = modelData
                        }
                    }
                }

                Label {
                    text: qsTr("Quality")
                    color: dialog.effectiveStreamCopy ? theme.colors.textQuiet : theme.colors.textSecondary
                    font.pixelSize: 13
                    Layout.alignment: Qt.AlignVCenter
                }
                Row {
                    spacing: 6
                    OptionPill {
                        text: "High"
                        enabled: !dialog.effectiveStreamCopy
                        active: !dialog.effectiveStreamCopy && dialog.crf === 18
                        onClicked: dialog.crf = 18
                    }
                    OptionPill {
                        text: "Medium"
                        enabled: !dialog.effectiveStreamCopy
                        active: !dialog.effectiveStreamCopy && dialog.crf === 23
                        onClicked: dialog.crf = 23
                    }
                    OptionPill {
                        text: "Small"
                        enabled: !dialog.effectiveStreamCopy
                        active: !dialog.effectiveStreamCopy && dialog.crf === 28
                        onClicked: dialog.crf = 28
                    }
                }

                Label {
                    text: "Encoder"
                    color: dialog.effectiveStreamCopy ? theme.colors.textQuiet : theme.colors.textSecondary
                    font.pixelSize: 13
                    Layout.alignment: Qt.AlignVCenter
                }
                Row {
                    spacing: 6
                    OptionPill {
                        text: "CPU (x264)"
                        enabled: !dialog.effectiveStreamCopy
                        active: !dialog.effectiveStreamCopy && !dialog.hardwareEncode
                        onClicked: dialog.hardwareEncode = false
                    }
                    OptionPill {
                        text: dialog.hwLabel
                        enabled: !dialog.effectiveStreamCopy && dialog.hwEncoder !== ""
                        active: !dialog.effectiveStreamCopy && dialog.hwEncoder !== "" && dialog.hardwareEncode
                        onClicked: dialog.hardwareEncode = true
                    }
                }
            }

            Label {
                visible: dialog.overwriteOriginal
                text: "WARNING: Original file will be overwritten, this cannot be undone"
                color: "#ef4444"
                font.pixelSize: 11
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 6
                spacing: 10

                CheckBox {
                    id: overwriteBox
                    text: "Overwrite original"
                    enabled: dialog.canOverwrite
                    checked: dialog.overwriteOriginal
                    opacity: enabled ? 1.0 : 0.38
                    padding: 0
                    spacing: 8
                    indicator: Rectangle {
                        implicitWidth: 16
                        implicitHeight: 16
                        anchors.verticalCenter: parent.verticalCenter
                        radius: Math.min(3, theme.radius)
                        color: overwriteBox.checked ? theme.accent : theme.colors.control
                        border.width: overwriteBox.activeFocus ? 2 : 1
                        border.color: overwriteBox.activeFocus ? theme.colors.text
                            : overwriteBox.checked ? Qt.darker(theme.accent, 1.15) : theme.colors.border
                        Label {
                            anchors.centerIn: parent
                            visible: overwriteBox.checked
                            text: "✓"
                            color: theme.accentForeground
                            font.pixelSize: 11
                            font.weight: Font.Bold
                        }
                    }
                    contentItem: Label {
                        text: overwriteBox.text
                        color: theme.colors.textSecondary
                        font.pixelSize: 12
                        verticalAlignment: Text.AlignVCenter
                        leftPadding: overwriteBox.indicator.width + overwriteBox.spacing
                    }
                    HoverHandler { cursorShape: overwriteBox.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }
                    onToggled: {
                        dialog.overwriteOriginal = checked;
                        if (checked)
                            dialog.format = dialog.sourceFormat;
                    }
                }

                Item { Layout.fillWidth: true }

                DialogButton {
                    id: cancelBtn
                    text: qsTr("Cancel")
                    mnemonic: "C"
                    onClicked: dialog.dismissed()
                    Keys.onLeftPressed: exportBtn.forceActiveFocus()
                    Keys.onRightPressed: exportBtn.forceActiveFocus()
                    Keys.onTabPressed: exportBtn.forceActiveFocus()
                    Keys.onBacktabPressed: exportBtn.forceActiveFocus()
                }
                DialogButton {
                    id: exportBtn
                    text: qsTr("Export")
                    mnemonic: "E"
                    primary: true
                    onClicked: dialog.submit()
                    Keys.onLeftPressed: cancelBtn.forceActiveFocus()
                    Keys.onRightPressed: cancelBtn.forceActiveFocus()
                    Keys.onTabPressed: cancelBtn.forceActiveFocus()
                    Keys.onBacktabPressed: cancelBtn.forceActiveFocus()
                }
            }
        }
    }
}
