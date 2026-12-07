#pragma once

#include <QImage>
#include <QString>
#include <QStringList>

#include <functional>


// Thin wrappers around the ffmpeg/ffprobe command-line tools.
namespace ffmpeg {

struct AudioTrack {
    int index = 0;
    QString codec;
    QString label;
};

struct VideoInfo {
    QString path;
    double duration = 0.0;  // seconds
    // Where the timestamps start. Packet times include it; seeks and the
    // player's positions count from it as 0.
    double start = 0.0;
    // As displayed: swapped for video rotated a quarter turn.
    int width = 0;
    int height = 0;
    int rotation = 0;
    bool audio = false;
    QString videoCodec;
    QString audioCodec;
    QList<AudioTrack> audioTracks;
    bool ok = false;
    QString error;
};

// Probe a file for a usable video stream and duration (runs ffprobe).
VideoInfo probe(const QString &path);

// Sorted presentation timestamps, relative to the video start. Empty on failure.
QList<double> frameTimes(const QString &path, double start);
QList<double> keyframes(const QString &path, double start);
QList<double> waveformPeaks(const QString &path, int buckets = 400);

// Grab a single frame at `time` seconds, scaled to `height` px.
// Returns a null QImage on failure. If `stopRequested` is set and starts
// returning true while the ffmpeg child is running, the child is killed and
// a null QImage returned; a child that never finishes is killed regardless
// after a generous timeout.
QImage thumbnail(const QString &path, double time, int height = 90,
                 const std::function<bool()> &stopRequested = nullptr);

// ffprobe arguments listing the video packet times around `pts` (a packet
// time, not a seek time), from far enough back to find the frame on screen.
QStringList shownFrameArgs(const QString &path, double pts);
// The frame on screen at `pts`, the latest listed packet time not after it
// (`pts` itself when none is listed), and the keyframe it decodes from (-1
// when none is listed).
struct ShownFrame {
    double time = 0.0;
    double keyframe = -1.0;
    bool hasKeyframe = false;
};
ShownFrame shownFrame(const QByteArray &packets, double pts);
// ffmpeg arguments that write the frame starting at `frameTime` seconds to
// `pngPath`, full size, upright and with square pixels, decoding from the
// keyframe at `keyframeTime` (or from the start, when negative).
QStringList frameArgs(const QString &path, double frameTime, double keyframeTime,
                      const QString &pngPath);

// A stretch [start, end] seconds of one video, as exported.
struct Segment {
    QString path;
    double start = 0.0;
    double end = 0.0;
    bool audio = false;
    int audioTracks = 0;
};

struct ExportOptions {
    int scaleHeight = 0;
    bool streamCopy = true;
    int crf = 18;
    bool keepAudio = true;
    int audioTrack = 0;
    int rotation = 0;
    bool hardwareEncode = false;
    bool separateClips = false;
    QString format = QStringLiteral("mp4");
};

QString hardwareEncoder();

bool canStreamCopy(const QList<Segment> &segments, const VideoInfo &source,
                   int scaleHeight = 0, const QString &format = QStringLiteral("mp4"),
                   bool keepAudio = true, int audioTrack = 0);

QString concatList(const QList<Segment> &segments);

QStringList copyArgs(const QList<Segment> &segments, const QString &dst,
                     const ExportOptions &options, const QString &concatListPath = {},
                     int existingRotation = 0);
QStringList copyArgs(const QList<Segment> &segments, const QString &dst,
                     const QString &concatListPath = {}, bool keepAudio = true,
                     const QString &format = QStringLiteral("mp4"));

QStringList trimArgs(const QList<Segment> &segments, const QString &dst,
                     int width, int height, const ExportOptions &options,
                     const QString &videoEncoder = QStringLiteral("libx264"));
QStringList trimArgs(const QList<Segment> &segments, const QString &dst,
                     int width, int height, int scaleHeight = 0);

// Locate a tool on PATH; returns empty string if missing.
QString toolPath(const QString &tool);

}  // namespace ffmpeg
