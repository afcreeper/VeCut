#include "video_exporter.h"

#include <QProcess>
#include <QStandardPaths>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <vector>

namespace vecut {

namespace {

QString sec_str(std::int64_t ms) {
    return QString::number(static_cast<double>(std::max<std::int64_t>(0, ms)) / 1000.0, 'f', 3);
}

} // namespace

VideoExporter::VideoExporter(QObject* parent) : QObject(parent) {}

VideoExporter::~VideoExporter() {
    cancel();
}

QString VideoExporter::find_ffmpeg_executable() {
    return QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
}

bool VideoExporter::is_running() const noexcept {
    return process_ && process_->state() != QProcess::NotRunning;
}

bool VideoExporter::start_export(const Project& project, const ExportSettings& settings, QString* error) {
    if (is_running()) {
        if (error) *error = QStringLiteral("An export is already in progress.");
        return false;
    }

    std::string validation_error;
    if (!project.validate(&validation_error)) {
        if (error) *error = QString::fromStdString(validation_error);
        return false;
    }

    const std::int64_t total_ms = project.duration_ms();
    if (total_ms <= 0) {
        if (error) *error = QStringLiteral("Add at least one clip to the timeline before exporting.");
        return false;
    }

    if (settings.output_path.isEmpty()) {
        if (error) *error = QStringLiteral("Choose an output file path.");
        return false;
    }

    const QString ffmpeg = find_ffmpeg_executable();
    if (ffmpeg.isEmpty()) {
        if (error) {
            *error = QStringLiteral(
                "FFmpeg was not found on PATH. Install FFmpeg and ensure 'ffmpeg' is available on PATH to export MP4.");
        }
        return false;
    }

    const int width = std::max(16, settings.width - (settings.width % 2));
    const int height = std::max(16, settings.height - (settings.height % 2));
    const int fps = std::clamp(settings.fps, 1, 120);

    auto find_media = [&](const std::string& id) -> const MediaAsset* {
        for (const auto& m : project.media()) {
            if (m.id == id) return &m;
        }
        return nullptr;
    };

    QStringList args;
    args << QStringLiteral("-y")
         << QStringLiteral("-progress") << QStringLiteral("pipe:1")
         << QStringLiteral("-nostats");

    // Base black canvas at target resolution/fps
    args << QStringLiteral("-f") << QStringLiteral("lavfi")
         << QStringLiteral("-i")
         << QString("color=c=black:s=%1x%2:r=%3:d=%4")
                .arg(width).arg(height).arg(fps).arg(sec_str(total_ms));

    int next_input = 1;
    QStringList filter_parts;
    QString last_video_label = QStringLiteral("[0:v]");
    QStringList audio_labels;

    const bool any_solo = std::any_of(project.tracks().begin(), project.tracks().end(),
        [](const Track& t) { return t.solo; });

    int overlay_idx = 0;
    int audio_idx = 0;

    for (const auto& track : project.tracks()) {
        const bool track_audio_enabled = any_solo ? track.solo : !track.muted;

        for (const auto& clip : track.clips) {
            const MediaAsset* asset = find_media(clip.media_id);
            if (!asset) continue;

            const std::int64_t clip_dur_ms = clip.source_out_ms - clip.source_in_ms;
            if (clip_dur_ms <= 0) continue;

            const QString uri = QString::fromStdString(asset->uri);

            if (track.kind != TrackKind::Audio && track.visible && asset->kind != MediaKind::Audio) {
                const int input_idx = next_input++;
                if (asset->kind == MediaKind::Image) {
                    args << QStringLiteral("-loop") << QStringLiteral("1")
                         << QStringLiteral("-t") << sec_str(clip_dur_ms)
                         << QStringLiteral("-i") << uri;
                } else {
                    args << QStringLiteral("-ss") << sec_str(clip.source_in_ms)
                         << QStringLiteral("-t") << sec_str(clip_dur_ms)
                         << QStringLiteral("-i") << uri;
                }

                const QString vlabel = QString("v%1").arg(overlay_idx);
                const QString next_canvas = QString("vc%1").arg(overlay_idx);
                ++overlay_idx;

                QString chain = QString("[%1:v]scale=%2:%3:force_original_aspect_ratio=decrease,"
                                        "pad=%2:%3:(ow-iw)/2:(oh-ih)/2:color=black@0,"
                                        "format=yuva420p,setpts=PTS-STARTPTS+%4/TB")
                                    .arg(input_idx).arg(width).arg(height)
                                    .arg(sec_str(clip.timeline_start_ms));

                if (clip.incoming_transition.fade_in_ms > 0) {
                    chain += QString(",fade=t=in:st=%1:d=%2:alpha=1")
                                 .arg(sec_str(clip.timeline_start_ms),
                                      sec_str(clip.incoming_transition.fade_in_ms));
                }
                if (clip.incoming_transition.fade_out_ms > 0) {
                    const std::int64_t fade_start = clip.timeline_start_ms +
                        std::max<std::int64_t>(0, clip_dur_ms - clip.incoming_transition.fade_out_ms);
                    chain += QString(",fade=t=out:st=%1:d=%2:alpha=1")
                                 .arg(sec_str(fade_start),
                                      sec_str(clip.incoming_transition.fade_out_ms));
                }
                chain += QString("[%1]").arg(vlabel);
                filter_parts << chain;

                filter_parts << QString("%1[%2]overlay=x=0:y=0:enable='between(t,%3,%4)'[%5]")
                                    .arg(last_video_label, vlabel,
                                         sec_str(clip.timeline_start_ms),
                                         sec_str(clip.timeline_start_ms + clip_dur_ms),
                                         next_canvas);
                last_video_label = QString("[%1]").arg(next_canvas);
            }

            if (track_audio_enabled && asset->kind == MediaKind::Audio) {
                const int input_idx = next_input++;
                args << QStringLiteral("-ss") << sec_str(clip.source_in_ms)
                     << QStringLiteral("-t") << sec_str(clip_dur_ms)
                     << QStringLiteral("-i") << uri;

                const QString alabel = QString("a%1").arg(audio_idx++);
                const std::int64_t delay_ms = std::max<std::int64_t>(0, clip.timeline_start_ms);
                filter_parts << QString("[%1:a]aresample=48000,volume=%2,adelay=%3|%3[%4]")
                                    .arg(input_idx)
                                    .arg(QString::number(std::clamp(clip.volume, 0.0, 4.0), 'f', 3))
                                    .arg(delay_ms)
                                    .arg(alabel);
                audio_labels << QString("[%1]").arg(alabel);
            }
        }
    }

    if (audio_labels.size() > 1) {
        filter_parts << QString("%1amix=inputs=%2:duration=longest:dropout_transition=0[aout]")
                            .arg(audio_labels.join(QString()))
                            .arg(audio_labels.size());
    } else if (audio_labels.size() == 1) {
        filter_parts << QString("%1anull[aout]").arg(audio_labels.front());
    }

    if (!filter_parts.isEmpty()) {
        args << QStringLiteral("-filter_complex") << filter_parts.join(QStringLiteral(";"));
    }

    args << QStringLiteral("-map") << last_video_label;
    if (!audio_labels.isEmpty()) {
        args << QStringLiteral("-map") << QStringLiteral("[aout]")
             << QStringLiteral("-c:a") << QStringLiteral("aac")
             << QStringLiteral("-b:a") << QStringLiteral("192k");
    } else {
        args << QStringLiteral("-an");
    }

    args << QStringLiteral("-c:v") << QStringLiteral("libx264")
         << QStringLiteral("-pix_fmt") << QStringLiteral("yuv420p")
         << QStringLiteral("-r") << QString::number(fps)
         << QStringLiteral("-t") << sec_str(total_ms)
         << QStringLiteral("-movflags") << QStringLiteral("+faststart")
         << settings.output_path;

    total_duration_ms_ = total_ms;
    cancelled_ = false;

    process_ = new QProcess(this);
    process_->setProcessChannelMode(QProcess::MergedChannels);

    connect(process_, &QProcess::readyReadStandardOutput, this, [this] {
        if (!process_) return;
        const QString chunk = QString::fromUtf8(process_->readAllStandardOutput());
        const QStringList lines = chunk.split('\n', Qt::SkipEmptyParts);
        for (const QString& line : lines) {
            if (line.startsWith(QStringLiteral("out_time_us="))) {
                bool ok = false;
                const qint64 us = line.mid(12).trimmed().toLongLong(&ok);
                if (ok && total_duration_ms_ > 0) {
                    const int pct = static_cast<int>(std::clamp<qint64>(
                        (us / 1000) * 100 / total_duration_ms_, 0, 99));
                    emit progressChanged(pct);
                }
            }
        }
    });

    connect(process_, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            [this](int exit_code, QProcess::ExitStatus status) {
        QProcess* finished_proc = process_;
        process_ = nullptr;
        if (finished_proc) finished_proc->deleteLater();

        if (cancelled_) {
            emit finished(false, QStringLiteral("Export cancelled."));
        } else if (status == QProcess::NormalExit && exit_code == 0) {
            emit progressChanged(100);
            emit finished(true, QStringLiteral("Export completed successfully."));
        } else {
            emit finished(false, QString("FFmpeg exited with code %1.").arg(exit_code));
        }
    });

    connect(process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError) {
        if (!process_) return;
        const QString err = process_->errorString();
        QProcess* failed_proc = process_;
        process_ = nullptr;
        failed_proc->deleteLater();
        emit finished(false, QString("Export process error: %1").arg(err));
    });

    process_->start(ffmpeg, args);
    return true;
}

void VideoExporter::cancel() {
    if (!process_) return;
    cancelled_ = true;
    process_->kill();
}

} // namespace vecut
