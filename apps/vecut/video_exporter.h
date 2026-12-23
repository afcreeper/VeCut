#pragma once

#include "vecut/project.h"

#include <QObject>
#include <QString>

#include <cstdint>

class QProcess;

namespace vecut {

struct ExportSettings {
    QString output_path;
    int width = 1280;
    int height = 720;
    int fps = 30;
};

class VideoExporter final : public QObject {
    Q_OBJECT
public:
    explicit VideoExporter(QObject* parent = nullptr);
    ~VideoExporter() override;

    static QString find_ffmpeg_executable();
    bool is_running() const noexcept;

    bool start_export(const Project& project, const ExportSettings& settings, QString* error = nullptr);
    void cancel();

signals:
    void progressChanged(int percent);
    void finished(bool success, const QString& message);

private:
    QProcess* process_ = nullptr;
    std::int64_t total_duration_ms_ = 0;
    bool cancelled_ = false;
};

} // namespace vecut
