#include "ffmpeg.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>

#include <QByteArrayView>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>

namespace ffmpeg {

namespace {
// Upper bound on a probe so a hung/unresponsive file (e.g. a stalled
// network mount) can't stall the worker thread running it forever. Callers
// keep probe() off the UI thread; this bounds even that wait.
constexpr int kProbeTimeoutMs = 15000;
// Poll granularity while waiting on a thumbnail child, so cancellation is prompt.
constexpr int kThumbPollMs = 50;
// A thumbnail child that never finishes (a stalled file) must not occupy a
// thumbnail worker forever; single frames take nowhere near this long.
constexpr int kThumbTimeoutMs = 30000;

// Scan trimmed non-empty lines without per-line QByteArray allocations.
template <typename Func>
void forEachLine(QByteArrayView data, Func &&fn) {
    qsizetype pos = 0;
    while (pos < data.size()) {
        const qsizetype nl = data.indexOf('\n', pos);
        const qsizetype end = nl < 0 ? data.size() : nl;
        const QByteArrayView line = data.sliced(pos, end - pos).trimmed();
        if (!line.isEmpty())
            fn(line);
        pos = nl < 0 ? data.size() : nl + 1;
    }
}

// Streamed WebM/MKV captures (e.g. from a browser's MediaRecorder) have no
// duration in the header; scan the video stream's packet timestamps. That
// reads the whole file, so it's only the last resort: a couple of hours of
// cached video takes under a second, a slow disk up to the probe timeout.
double probePacketDuration(const QString &ffprobe, const QString &path, int streamIndex) {
    QProcess proc;
    proc.start(ffprobe, {
        "-v", "error",
        "-select_streams", QString::number(streamIndex),
        "-show_entries", "packet=pts_time,duration_time",
        "-of", "csv=p=0",
        path,
    });
    if (!proc.waitForFinished(kProbeTimeoutMs)) {
        proc.kill();
        proc.waitForFinished(-1);
        return 0.0;
    }
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0)
        return 0.0;

    // From the first timestamp, which a cut or a capture can start well past 0.
    // A single packet is a still image, not a video.
    const QByteArray out = proc.readAllStandardOutput();
    double first = 0.0, end = 0.0;
    int packets = 0;
    forEachLine(out, [&](QByteArrayView line) {
        const qsizetype comma = line.indexOf(',');
        const QByteArrayView ptsField = comma < 0 ? line : line.first(comma);
        bool ptsOk = false;
        const double pts = ptsField.toDouble(&ptsOk);
        if (!ptsOk || !std::isfinite(pts))
            return;
        double pktDur = 0.0;
        if (comma >= 0) {
            const qsizetype nextComma = line.indexOf(',', comma + 1);
            const QByteArrayView durField = nextComma < 0
                ? line.sliced(comma + 1)
                : line.sliced(comma + 1, nextComma - comma - 1);
            bool durOk = false;
            const double parsed = durField.toDouble(&durOk);
            if (durOk && std::isfinite(parsed) && parsed > 0.0)
                pktDur = parsed;
        }
        first = packets == 0 ? pts : qMin(first, pts);
        end = qMax(end, pts + pktDur);
        ++packets;
    });
    return packets > 1 ? end - first : 0.0;
}

bool parseFiniteDouble(const QJsonValue &value, double *out) {
    bool ok = false;
    const double parsed = value.toString().toDouble(&ok);
    if (!ok || !std::isfinite(parsed))
        return false;
    *out = parsed;
    return true;
}
}

QString toolPath(const QString &tool) {
    return QStandardPaths::findExecutable(tool);
}

VideoInfo probe(const QString &path) {
    VideoInfo info;
    info.path = path;

    const QString ffprobe = toolPath("ffprobe");
    if (ffprobe.isEmpty()) {
        info.error = QCoreApplication::translate("ffmpeg", "`ffprobe` was not found on your PATH. Install ffmpeg.");
        return info;
    }

    QProcess proc;
    proc.start(ffprobe, {
        "-v", "error",
        "-print_format", "json",
        "-show_format",
        "-show_streams",
        path,
    });
    if (!proc.waitForFinished(kProbeTimeoutMs)) {
        proc.kill();
        proc.waitForFinished(-1);
        info.error = QCoreApplication::translate("ffmpeg", "ffprobe timed out reading this file.");
        return info;
    }

    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        info.error = QString::fromUtf8(proc.readAllStandardError()).trimmed();
        if (info.error.isEmpty())
            info.error = QCoreApplication::translate("ffmpeg", "ffprobe failed.");
        return info;
    }

    const QJsonDocument doc = QJsonDocument::fromJson(proc.readAllStandardOutput());
    const QJsonObject root = doc.object();
    QJsonObject stream;
    for (const QJsonValue &value : root.value("streams").toArray()) {
        const QJsonObject candidate = value.toObject();
        const QString type = candidate.value("codec_type").toString();
        // Skip embedded cover art, which ffprobe lists as a single-frame video stream.
        if (type == "video" && stream.isEmpty()
                && candidate.value("disposition").toObject().value("attached_pic").toInt() != 1) {
            stream = candidate;
            info.videoCodec = candidate.value("codec_name").toString();
        } else if (type == "audio") {
            const QString codec = candidate.value("codec_name").toString();
            const QJsonObject tags = candidate.value("tags").toObject();
            const QString title = tags.value("title").toString().trimmed();
            const QString lang = tags.value("language").toString().trimmed();
            const int idx = info.audioTracks.size();
            QString label = QStringLiteral("Track %1").arg(idx + 1);
            if (!title.isEmpty())
                label += QStringLiteral(" · ") + title;
            else if (!lang.isEmpty() && lang != QLatin1String("und"))
                label += QStringLiteral(" · ") + lang;
            if (!codec.isEmpty())
                label += QStringLiteral(" (%1)").arg(codec);
            info.audioTracks.append({idx, codec, label});
            if (!info.audio)
                info.audioCodec = codec;
            info.audio = true;
        }
    }
    if (stream.isEmpty()) {
        info.error = QCoreApplication::translate("ffmpeg", "No video stream found in this file.");
        return info;
    }

    info.width = stream.value("width").toInt();
    info.height = stream.value("height").toInt();
    // Phones record sideways and say how to turn it upright, in a display
    // matrix or the older rotate tag.
    int rotation = -stream.value("tags").toObject().value("rotate").toString().toInt();
    for (const QJsonValue &sideData : stream.value("side_data_list").toArray()) {
        if (sideData.toObject().contains("rotation"))
            rotation = sideData.toObject().value("rotation").toInt();
    }
    info.rotation = rotation;
    // Sized as displayed: widened for non-square pixels, like PAL's 16:15.
    const QStringList sar = stream.value("sample_aspect_ratio").toString().split(':');
    if (sar.size() == 2 && sar[0].toInt() > 0 && sar[1].toInt() > 0)
        info.width = qRound(double(info.width) * sar[0].toInt() / sar[1].toInt());
    if (qAbs(rotation) % 180 == 90)
        std::swap(info.width, info.height);

    parseFiniteDouble(root.value("format").toObject().value("start_time"), &info.start);

    // Duration can live on the stream, on the container, or (for streamed
    // WebM captures) only on the last video packet. Missing or "N/A" values
    // fall through to the next source.
    if (!parseFiniteDouble(stream.value("duration"), &info.duration)
        && !parseFiniteDouble(root.value("format").toObject().value("duration"), &info.duration)) {
        info.duration = probePacketDuration(ffprobe, path, stream.value("index").toInt());
        if (info.duration <= 0.0) {
            info.error = QCoreApplication::translate("ffmpeg", "Could not determine the video duration.");
            return info;
        }
    }

    info.ok = info.duration > 0.0;
    if (!info.ok)
        info.error = QCoreApplication::translate("ffmpeg", "Video has a zero or invalid duration.");
    return info;
}

namespace {

// The frame at `time`, or with `before`, the last frame in the `before`
// seconds up to it: decoded in order, then reversed to take the last.
QImage frameAt(const QString &path, double time, int height, double before,
               const QElapsedTimer &deadline, const std::function<bool()> &stopRequested) {
    const QString ffmpeg = toolPath("ffmpeg");
    if (ffmpeg.isEmpty())
        return {};

    QStringList args = {"-loglevel", "error", "-ss", QString::number(qMax(time - before, 0.0), 'f', 3)};
    if (before > 0.0)
        args << "-t" << QString::number(qMin(before, time), 'f', 3);
    args << "-i" << path << "-frames:v" << "1"
         << "-vf" << QString("scale=-1:%1%2").arg(height).arg(before > 0.0 ? ",reverse" : "")
         << "-f" << "image2pipe" << "-vcodec" << "mjpeg" << "pipe:1";
    QProcess proc;
    proc.start(ffmpeg, args);

    // Poll instead of waitForFinished(-1) so a stop request can kill the child
    // promptly — otherwise a worker thread would block until ffmpeg finishes
    // on its own. The deadline bounds the wait even if nobody asks to stop.
    while (!proc.waitForFinished(kThumbPollMs)) {
        if (proc.state() == QProcess::NotRunning)
            break;  // failed to start, or exited between polls
        if ((stopRequested && stopRequested())
            || deadline.elapsed() > kThumbTimeoutMs) {
            proc.kill();
            proc.waitForFinished(-1);
            return {};
        }
    }

    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0)
        return {};

    const QByteArray data = proc.readAllStandardOutput();
    QImage img;
    img.loadFromData(data, "JPEG");
    return img;
}

}  // namespace

QImage thumbnail(const QString &path, double time, int height,
                 const std::function<bool()> &stopRequested) {
    QElapsedTimer deadline;  // one for every attempt, so a stalled file costs one timeout
    deadline.start();
    QImage image = frameAt(path, time, height, 0.0, deadline, stopRequested);
    // Past the last frame, which a video stream can end before the file does
    // (or a slow frame rate leaves a while before the end), ffmpeg gives
    // nothing: show the last frame before then rather than a blank. A second
    // back covers any ordinary frame rate; 30 s, a recording's still last
    // frame, held long past its start.
    for (double before : {1.0, 30.0}) {
        if (!image.isNull() || time <= 0.0 || deadline.elapsed() > kThumbTimeoutMs
            || (stopRequested && stopRequested()))
            break;
        image = frameAt(path, time, height, before, deadline, stopRequested);
    }
    return image;
}

QList<double> frameTimes(const QString &path, double start) {
    const QString ffprobe = toolPath("ffprobe");
    if (ffprobe.isEmpty())
        return {};
    QProcess proc;
    proc.start(ffprobe, {"-v", "error", "-select_streams", "V:0",
               "-show_entries", "packet=pts_time", "-of", "csv=p=0", path});
    if (!proc.waitForFinished(kProbeTimeoutMs)) {
        proc.kill();
        proc.waitForFinished(1000);
        return {};
    }
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0)
        return {};
    const QByteArray out = proc.readAllStandardOutput();
    QList<double> times;
    times.reserve(out.count('\n'));
    forEachLine(out, [&](QByteArrayView line) {
        const qsizetype comma = line.indexOf(',');
        const QByteArrayView field = comma < 0 ? line : line.first(comma);
        bool ok = false;
        const double time = field.toDouble(&ok);
        if (ok && std::isfinite(time))
            times.append(time - start);
    });
    std::sort(times.begin(), times.end());
    times.erase(std::unique(times.begin(), times.end()), times.end());
    return times;
}

QList<double> keyframes(const QString &path, double start) {
    const QString ffprobe = toolPath("ffprobe");
    if (ffprobe.isEmpty())
        return {};
    QProcess proc;
    proc.start(ffprobe, {"-v", "error", "-select_streams", "V:0",
               "-show_entries", "packet=pts_time,flags", "-of", "csv=p=0", path});
    if (!proc.waitForFinished(kProbeTimeoutMs)) {
        proc.kill();
        proc.waitForFinished(1000);
        return {};
    }
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0)
        return {};
    const QByteArray out = proc.readAllStandardOutput();
    QList<double> times;
    forEachLine(out, [&](QByteArrayView line) {
        const qsizetype comma = line.indexOf(',');
        if (comma < 0)
            return;
        const QByteArrayView flags = line.sliced(comma + 1);
        if (!flags.startsWith('K'))
            return;
        bool ok = false;
        const double time = line.first(comma).toDouble(&ok);
        if (ok && std::isfinite(time))
            times.append(qMax(0.0, time - start));
    });
    std::sort(times.begin(), times.end());
    times.erase(std::unique(times.begin(), times.end()), times.end());
    return times;
}

QList<double> waveformPeaks(const QString &path, int buckets) {
    if (buckets <= 0)
        return {};
    const QString ffmpegBin = toolPath("ffmpeg");
    if (ffmpegBin.isEmpty())
        return {};

    QProcess proc;
    proc.start(ffmpegBin, {
        "-v", "error",
        "-i", path,
        "-vn", "-ac", "1", "-ar", "2000",
        "-f", "s16le", "pipe:1",
    });
    if (!proc.waitForFinished(kProbeTimeoutMs)) {
        proc.kill();
        proc.waitForFinished(1000);
        return {};
    }
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0)
        return {};

    const QByteArray raw = proc.readAllStandardOutput();
    const qsizetype sampleCount = raw.size() / 2;
    if (sampleCount <= 0)
        return {};

    const int count = static_cast<int>(qMin<qsizetype>(buckets, sampleCount));
    QList<double> peaks(count, 0.0);
    double maxPeak = 0.0;
    const char *bytes = raw.constData();
    for (qsizetype i = 0; i < sampleCount; ++i) {
        int16_t sample = 0;
        std::memcpy(&sample, bytes + i * 2, sizeof(sample));
        const double mag = std::abs(static_cast<double>(sample));
        const int bucket = static_cast<int>((i * count) / sampleCount);
        if (mag > peaks[bucket]) {
            peaks[bucket] = mag;
            if (mag > maxPeak)
                maxPeak = mag;
        }
    }
    if (maxPeak > 0.0) {
        for (double &p : peaks)
            p /= maxPeak;
    }
    return peaks;
}

QStringList shownFrameArgs(const QString &path, double pts) {
    // Packets only, nothing decoded, so reaching back 30s is cheap. That
    // covers a recording's still last frame, held long past its start. The
    // 10s past it covers B-frames, whose packets come after later frames',
    // by a few frames: seconds, at a frame a second. Leaving the start empty
    // near zero keeps negative-PTS packets at the beginning of the stream.
    const double from = pts - 30.0;
    const QString interval = from > 0.0
        ? QString("%1%%2").arg(from, 0, 'f', 3).arg(pts + 10.0, 0, 'f', 3)
        : QString("%%1").arg(pts + 10.0, 0, 'f', 3);
    return {
        "-v", "error",
        "-select_streams", "V:0",
        "-read_intervals", interval,
        "-show_entries", "packet=pts_time,flags",
        "-of", "csv=p=0",
        path,
    };
}

ShownFrame shownFrame(const QByteArray &packets, double pts) {
    QList<std::pair<double, bool>> listed;  // time, keyframe
    bool hasShown = false;
    double shown = 0.0;
    for (const QByteArray &line : packets.split('\n')) {
        // "time,flags", with empty fields after it in some containers.
        const QList<QByteArray> fields = line.trimmed().split(',');
        bool ok = false;
        const double time = fields.value(0).toDouble(&ok);
        if (!ok || !std::isfinite(time))
            continue;
        listed.append({time, fields.value(1).startsWith('K')});
        if (time <= pts + 0.0005) {
            shown = hasShown ? qMax(shown, time) : time;
            hasShown = true;
        }
    }
    ShownFrame frame;
    frame.time = hasShown ? shown : pts;
    for (const auto &[time, key] : listed) {
        if (key && time <= frame.time) {
            frame.keyframe = frame.hasKeyframe ? qMax(frame.keyframe, time) : time;
            frame.hasKeyframe = true;
        }
    }
    return frame;
}

QStringList frameArgs(const QString &path, double frameTime, double keyframeTime,
                      const QString &pngPath) {
    // Jump to the keyframe, then decode up to a hair before the frame's start
    // (which ffprobe printed rounded). Jumping anywhere else can come up
    // empty: MPEG-TS has no index, so it lands mid-stream with nothing to
    // decode from.
    const double target = qMax(frameTime - 0.0005, 0.0);
    const double jump = qBound(0.0, keyframeTime, target);
    return {
        "-loglevel", "error",
        "-y",
        "-ss", QString::number(jump, 'f', 6),
        "-i", path,
        "-ss", QString::number(target - jump, 'f', 6),
        "-frames:v", "1",
        "-vf", "scale=round(iw*sar):ih,setsar=1",
        pngPath,
    };
}

QString hardwareEncoder() {
    static std::once_flag once;
    static QString detected;
    std::call_once(once, [] {
        const QString ffmpegBin = toolPath("ffmpeg");
        if (ffmpegBin.isEmpty())
            return;
#ifdef Q_OS_WIN
        const QStringList candidates = {
            QStringLiteral("h264_nvenc"),
            QStringLiteral("h264_amf"),
            QStringLiteral("h264_qsv"),
            QStringLiteral("h264_mf"),
        };
#elif defined(Q_OS_MACOS)
        const QStringList candidates = {QStringLiteral("h264_videotoolbox")};
#else
        const QStringList candidates = {
            QStringLiteral("h264_nvenc"),
            QStringLiteral("h264_qsv"),
        };
#endif
        for (const QString &encoder : candidates) {
            QProcess proc;
            proc.start(ffmpegBin, {
                "-hide_banner", "-loglevel", "error",
                "-f", "lavfi", "-i", "color=c=black:s=256x256:d=0.04",
                "-frames:v", "1", "-pix_fmt", "yuv420p",
                "-c:v", encoder, "-f", "null", "-",
            });
            if (!proc.waitForFinished(4000)) {
                proc.kill();
                proc.waitForFinished(1000);
                continue;
            }
            if (proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0) {
                detected = encoder;
                return;
            }
        }
    });
    return detected;
}

bool canStreamCopy(const QList<Segment> &segments, const VideoInfo &source,
                   int scaleHeight, const QString &format, bool keepAudio, int audioTrack) {
    if (scaleHeight != 0 || segments.isEmpty())
        return false;
    for (const Segment &segment : segments) {
        if (segment.path != segments.first().path)
            return false;
    }

    if (format.compare(QStringLiteral("mkv"), Qt::CaseInsensitive) == 0)
        return !source.videoCodec.isEmpty();

    if (source.width <= 0 || source.height <= 0 || (source.width & 1) != 0 || (source.height & 1) != 0)
        return false;

    auto in = [](const QString &value, std::initializer_list<const char *> allowed) {
        for (const char *name : allowed) {
            if (value == QLatin1String(name))
                return true;
        }
        return false;
    };
    if (!in(source.videoCodec, {"h264", "hevc", "av1", "mpeg4"}))
        return false;
    if (keepAudio && source.audio) {
        if (!source.audioTracks.isEmpty()) {
            if (audioTrack < 0) {
                for (const AudioTrack &track : source.audioTracks) {
                    if (!in(track.codec, {"aac", "mp3", "ac3", "eac3", "opus", "alac"}))
                        return false;
                }
            } else {
                const int idx = audioTrack < source.audioTracks.size() ? audioTrack : 0;
                if (!in(source.audioTracks[idx].codec, {"aac", "mp3", "ac3", "eac3", "opus", "alac"}))
                    return false;
            }
        } else if (!in(source.audioCodec, {"aac", "mp3", "ac3", "eac3", "opus", "alac"})) {
            return false;
        }
    }
    return true;
}

QString concatList(const QList<Segment> &segments) {
    QString out;
    for (const Segment &segment : segments) {
        QString escaped = segment.path;
        escaped.replace(QLatin1Char('\\'), QLatin1Char('/'));
        escaped.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
        out += QStringLiteral("file '%1'\ninpoint %2\noutpoint %3\n")
                   .arg(escaped)
                   .arg(segment.start, 0, 'f', 3)
                   .arg(segment.end, 0, 'f', 3);
    }
    return out;
}

QStringList copyArgs(const QList<Segment> &segments, const QString &dst,
                     const ExportOptions &options, const QString &concatListPath,
                     int existingRotation) {
    QStringList args = {"-y", "-loglevel", "error", "-progress", "pipe:1"};
    const bool audio = options.keepAudio && !segments.isEmpty() && segments.first().audio;
    const int rot = ((options.rotation % 360) + 360) % 360;
    if (rot != 0) {
        int ccw = ((existingRotation - rot) % 360 + 360) % 360;
        if (ccw > 180)
            ccw -= 360;
        args << "-display_rotation" << QString::number(ccw);
    }
    if (segments.size() == 1) {
        const Segment &segment = segments.first();
        const QString length = QString::number(qMax(segment.end - segment.start, 0.0), 'f', 3);
        args << "-ss" << QString::number(segment.start, 'f', 3)
             << "-i" << segment.path
             << "-t" << length;
    } else {
        args << "-f" << "concat" << "-safe" << "0" << "-i" << concatListPath;
    }
    args << "-map" << "0:V:0";
    if (audio) {
        if (options.audioTrack < 0)
            args << "-map" << "0:a";
        else
            args << "-map" << QStringLiteral("0:a:%1").arg(options.audioTrack);
    } else {
        args << "-an";
    }
    args << "-c" << "copy";
    if (options.format.compare(QStringLiteral("mkv"), Qt::CaseInsensitive) != 0)
        args << "-movflags" << "+faststart";
    args << dst;
    return args;
}

QStringList copyArgs(const QList<Segment> &segments, const QString &dst,
                     const QString &concatListPath, bool keepAudio, const QString &format) {
    ExportOptions options;
    options.keepAudio = keepAudio;
    options.format = format;
    return copyArgs(segments, dst, options, concatListPath);
}

QStringList trimArgs(const QList<Segment> &segments, const QString &dst,
                     int width, int height, const ExportOptions &options,
                     const QString &videoEncoder) {
    const int scaleHeight = options.scaleHeight;
    const int crf = qBound(0, options.crf, 51);
    bool audio = false;
    bool mixed = false;
    for (const Segment &segment : segments) {
        audio = audio || (options.keepAudio && segment.audio);
        mixed = mixed || segment.path != segments.first().path;
    }

    // Machine-readable progress on stdout (errors stay on stderr), so the UI
    // can show how far along the encode is.
    QStringList args = {"-y", "-loglevel", "error", "-progress", "pipe:1"};
    // One input per segment: -ss before -i seeks fast and -t bounds it, so
    // only what survives the cut is decoded. The concat filter joins them.
    // V:0 is the first video stream that isn't cover art, as probe picks.
    QString graph;
    QString inputs;
    for (int i = 0; i < segments.size(); ++i) {
        const Segment &segment = segments[i];
        const int aTrack = (options.audioTrack > 0 && options.audioTrack < segment.audioTracks)
            ? options.audioTrack : 0;
        const QString length = QString::number(qMax(segment.end - segment.start, 0.0), 'f', 3);
        args << "-ss" << QString::number(segment.start, 'f', 3) << "-t" << length
             << "-i" << segment.path;
        if (!mixed) {
            inputs += QString("[%1:V:0]").arg(i) + (audio ? QString("[%1:a:%2]").arg(i).arg(aTrack) : QString());
            continue;
        }
        // Concat needs one frame size and one audio format throughout. Pixels
        // are squared first, so non-square video keeps its shape; -1 centres
        // the padding; libx264 needs even sides.
        graph += QString("[%1:V:0]scale='trunc(iw*sar/2)*2':ih,setsar=1,"
                         "scale=%2:%3:force_original_aspect_ratio=decrease,"
                         "pad=%2:%3:-1:-1,setsar=1,format=yuv420p[v%1];")
                     .arg(i).arg(width / 2 * 2).arg(height / 2 * 2);
        if (audio) {
            if (segment.audio)
                graph += QString("[%1:a:%2]aresample=48000,aformat=sample_fmts=fltp:channel_layouts=stereo[a%1];")
                             .arg(i).arg(aTrack);
            else
                graph += QString("anullsrc=r=48000:cl=stereo,atrim=duration=%2,aformat=sample_fmts=fltp[a%1];")
                             .arg(i).arg(length);
        }
        inputs += QString("[v%1]").arg(i) + (audio ? QString("[a%1]").arg(i) : QString());
    }
    graph += inputs + QString("concat=n=%1:v=1:a=%2").arg(segments.size()).arg(audio ? 1 : 0);
    const int rot = ((options.rotation % 360) + 360) % 360;
    const QString rotateFilter = rot == 90 ? QStringLiteral(",transpose=1")
                               : rot == 180 ? QStringLiteral(",transpose=1,transpose=1")
                               : rot == 270 ? QStringLiteral(",transpose=2")
                               : QString();
    // Cap the shorter side, judged on the decoded (rotation-applied) frame, so
    // portrait and landscape both keep their aspect ratio. -2 keeps the other
    // side divisible by two, which libx264 requires.
    if (scaleHeight > 0)
        graph += QString("[joined]%1;[joined]scale='if(gt(iw,ih),-2,%2)':'if(gt(iw,ih),%2,-2)'%3[v]")
                     .arg(audio ? "[a]" : "").arg(scaleHeight).arg(rotateFilter);
    // libx264 needs even sides. Judged on the decoded frame, since the probed
    // size is the displayed one; cropping the odd pixel keeps pixels square.
    else if (!mixed)
        graph += QString("[joined]%1;[joined]crop=trunc(iw/2)*2:trunc(ih/2)*2:0:0%2[v]")
                     .arg(audio ? "[a]" : "").arg(rotateFilter);
    else if (!rotateFilter.isEmpty())
        graph += QString("[joined]%1;[joined]%2[v]")
                     .arg(audio ? "[a]" : "").arg(rotateFilter.mid(1));
    else
        graph += QString("[v]") + (audio ? "[a]" : "");
    args << "-filter_complex" << graph << "-map" << "[v]";
    if (audio)
        args << "-map" << "[a]" << "-c:a" << "aac";
    else
        args << "-an";

    const QString encoder = videoEncoder.isEmpty() ? QStringLiteral("libx264") : videoEncoder;
    args << "-c:v" << encoder << "-pix_fmt" << "yuv420p";
    if (encoder == QLatin1String("h264_nvenc")) {
        args << "-preset" << "p4" << "-rc" << "vbr" << "-cq" << QString::number(crf) << "-b:v" << "0";
    } else if (encoder == QLatin1String("h264_amf")) {
        args << "-rc" << "cqp" << "-qp_i" << QString::number(crf) << "-qp_p" << QString::number(crf);
    } else if (encoder == QLatin1String("h264_qsv")) {
        args << "-global_quality" << QString::number(crf);
    } else if (encoder == QLatin1String("h264_mf")) {
        const int mfQuality = crf <= 20 ? 85 : crf <= 25 ? 70 : 55;
        args << "-rate_control" << "quality" << "-quality" << QString::number(mfQuality);
    } else if (encoder == QLatin1String("h264_videotoolbox")) {
        const int vtQuality = crf <= 20 ? 75 : crf <= 25 ? 60 : 45;
        args << "-q:v" << QString::number(vtQuality);
    } else {
        args << "-preset" << "veryfast" << "-crf" << QString::number(crf);
    }

    // +faststart puts the moov atom up front for MP4 playback over HTTP.
    if (options.format.compare(QStringLiteral("mkv"), Qt::CaseInsensitive) != 0)
        args << "-movflags" << "+faststart";
    args << dst;
    return args;
}

QStringList trimArgs(const QList<Segment> &segments, const QString &dst,
                     int width, int height, int scaleHeight) {
    ExportOptions options;
    options.scaleHeight = scaleHeight;
    return trimArgs(segments, dst, width, height, options);
}

}  // namespace ffmpeg
