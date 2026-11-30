/*
 * Copyright (c) 2026 Wolif
 * All rights reserved.
 */
#include "controller.h"
#include "models.h"

#include "Process/process_flow.h"
#include "Process/process_flow_factory.h"
#include "Scheduler/scheduler.h"
#include "Scheduler/command.h"
#include "Event/event_bus.h"
#include "production_record.h"

#include <QDebug>
#include <QDateTime>
#include <QImage>
#include <QtGlobal>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <random>

// 只使用其中的像素格式枚举常量做格式判定/转换（不链接 SDK）。
#include "camera/MvCameraControl.h"

using wolif::event::EventBus;

namespace {

// Offline telemetry jitter generator.
std::mt19937 rng(20261017);
double jitter(double base, double amp) {
    std::uniform_real_distribution<double> d(-amp, amp);
    return base + d(rng);
}

// No synthetic log seeds: real log lines come from sys.log events published
// by the backend. The offline shim only publishes motor.telemetry for the gauges.

// Map a device name to the DeviceModel row index.
int deviceIndex(const std::string& name) {
    if (name == "PLC")          return 0;
    if (name == "flexiv")       return 1;
    if (name == "srlink")       return 2;
    return 3;
}

std::string unitIdToStepName(int id) {
    switch (id) {
        case 1: return "精定位";
        case 2: return "粗定位";
        case 3: return "旋转";
        case 4: return "打磨";
        case 5: return "切割";
        case 6: return "换刀";
        case 7: return "刀检";
        case 8: return "翻面";
        case 9: return "完工";
        default: return "step_" + std::to_string(id);
    }
}

std::vector<std::string> flowStepSequence(
        const std::shared_ptr<wolif::process::ProcessFlowBase>& flow) {
    std::vector<std::string> out;
    if (!flow) return out;
    for (int id : flow->unitIds()) out.push_back(unitIdToStepName(id));
    return out;
}

// ---- camera frame pixel conversion (Hikvision MvGvspPixelType -> QImage) ----

QString pixelTypeName(uint32_t pt) {
    switch (pt) {
        case PixelType_Gvsp_Mono8:     return "Mono8";
        case PixelType_Gvsp_Mono10:    return "Mono10";
        case PixelType_Gvsp_Mono12:    return "Mono12";
        case PixelType_Gvsp_Mono16:    return "Mono16";
        case PixelType_Gvsp_BayerRG8:  return "BayerRG8";
        case PixelType_Gvsp_BayerGR8:  return "BayerGR8";
        case PixelType_Gvsp_BayerGB8:  return "BayerGB8";
        case PixelType_Gvsp_BayerBG8:  return "BayerBG8";
        case PixelType_Gvsp_RGB8_Packed:  return "RGB8";
        case PixelType_Gvsp_BGR8_Packed:  return "BGR8";
        default: return QString("pt=%1").arg(pt, 0, 16);
    }
}

/// Simple 2x2-neighbour Bayer demosaic (RGGB/GRBG/GBRG/BGGR), good enough
/// for a live debug preview.
QImage bayerToRgb(const uint8_t* p, uint32_t w, uint32_t h,
                  uint32_t rowBytes, uint32_t bayer) {
    QImage out(w, h, QImage::Format_RGB888);
    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t* row = p + static_cast<size_t>(y) * rowBytes;
        const uint8_t* rowN = p + static_cast<size_t>(std::min(y + 1, h - 1)) * rowBytes;
        uint8_t* dst = out.scanLine(static_cast<int>(y));
        for (uint32_t x = 0; x < w; ++x) {
            const uint32_t xn = std::min(x + 1, w - 1);
            const uint8_t v00 = row[x], v01 = row[xn];
            const uint8_t v10 = rowN[x], v11 = rowN[xn];
            const bool ex = (x % 2) == 0, ey = (y % 2) == 0;
            uint8_t r = 0, g = 0, b = 0;
            switch (bayer) {
                case PixelType_Gvsp_BayerRG8:  // RG / GB
                    if (ey && ex)      { r = v00; g = (v01 + v10 + 1) / 2; b = v11; }
                    else if (ey)       { g = v00; r = v01; b = v10; }
                    else if (ex)       { g = v00; r = v10; b = v01; }
                    else               { b = v00; g = (v01 + v10 + 1) / 2; r = v11; }
                    break;
                case PixelType_Gvsp_BayerGR8:  // GR / BG
                    if (ey && ex)      { g = v00; r = v01; b = v10; }
                    else if (ey)       { r = v00; g = (v01 + v10 + 1) / 2; b = v11; }
                    else if (ex)       { b = v00; g = (v01 + v10 + 1) / 2; r = v11; }
                    else               { g = v00; r = v10; b = v01; }
                    break;
                case PixelType_Gvsp_BayerGB8:  // GB / RG
                    if (ey && ex)      { g = v00; b = v01; r = v10; }
                    else if (ey)       { b = v00; g = (v01 + v10 + 1) / 2; r = v11; }
                    else if (ex)       { r = v00; g = (v01 + v10 + 1) / 2; b = v11; }
                    else               { g = v00; b = v10; r = v01; }
                    break;
                case PixelType_Gvsp_BayerBG8:  // BG / GR
                    if (ey && ex)      { b = v00; g = (v01 + v10 + 1) / 2; r = v11; }
                    else if (ey)       { g = v00; b = v01; r = v10; }
                    else if (ex)       { g = v00; b = v10; r = v01; }
                    else               { r = v00; g = (v01 + v10 + 1) / 2; b = v11; }
                    break;
                default:
                    g = v00; r = v00; b = v00;
                    break;
            }
            dst[x * 3] = r; dst[x * 3 + 1] = g; dst[x * 3 + 2] = b;
        }
    }
    return out;
}

/// Convert a raw camera frame to QImage. Returns a null QImage on failure.
QImage frameToQImage(uint32_t w, uint32_t h, uint32_t pixelType,
                     uint32_t stride,
                     const std::shared_ptr<const std::vector<uint8_t>>& data) {
    if (!data || data->empty() || w == 0 || h == 0) return QImage();
    const uint8_t* p = data->data();
    const size_t bytes = data->size();
    const uint32_t rowBytes = stride ? stride
                                     : static_cast<uint32_t>(bytes / h);
    switch (pixelType) {
        case PixelType_Gvsp_Mono8:
            return QImage(p, static_cast<int>(w), static_cast<int>(h),
                          static_cast<int>(rowBytes), QImage::Format_Grayscale8)
                .copy();
        case PixelType_Gvsp_BayerRG8:
        case PixelType_Gvsp_BayerGR8:
        case PixelType_Gvsp_BayerGB8:
        case PixelType_Gvsp_BayerBG8:
            return bayerToRgb(p, w, h, rowBytes, pixelType);
        case PixelType_Gvsp_RGB8_Packed:
            return QImage(p, static_cast<int>(w), static_cast<int>(h),
                          static_cast<int>(rowBytes), QImage::Format_RGB888)
                .copy();
        case PixelType_Gvsp_BGR8_Packed: {
            std::vector<uint8_t> rgb(bytes);
            for (size_t i = 0; i + 2 < bytes; i += 3) {
                rgb[i] = p[i + 2]; rgb[i + 1] = p[i + 1]; rgb[i + 2] = p[i];
            }
            return QImage(rgb.data(), static_cast<int>(w), static_cast<int>(h),
                          static_cast<int>(rowBytes), QImage::Format_RGB888)
                .copy();
        }
        case PixelType_Gvsp_Mono10:
        case PixelType_Gvsp_Mono12:
        case PixelType_Gvsp_Mono16: {
            // Unpacked 16-bit samples: take the high byte for display.
            std::vector<uint8_t> gray(static_cast<size_t>(w) * h);
            const size_t n = std::min<size_t>(static_cast<size_t>(w) * h,
                                              bytes / 2);
            for (size_t i = 0; i < n; ++i) gray[i] = p[i * 2 + 1];
            return QImage(gray.data(), static_cast<int>(w), static_cast<int>(h),
                          static_cast<int>(w), QImage::Format_Grayscale8)
                .copy();
        }
        default:
            // Fallback: treat as 8-bit gray when the buffer looks like one byte
            // per pixel.
            if (rowBytes == w && bytes >= static_cast<size_t>(w) * h)
                return QImage(p, static_cast<int>(w), static_cast<int>(h),
                              static_cast<int>(rowBytes),
                              QImage::Format_Grayscale8).copy();
            return QImage();
    }
}

}  // namespace

namespace wolif {
namespace hmi {

Controller::Controller(AppModel* app, RecipeModel* recipe, ToolRackModel* rack,
                       DeviceModel* dev, TrajectoryModel* traj, LogModel* log,
                       CameraModel* cam, ProfileModel* profile,
                       scheduler::Scheduler* scheduler,
                       QObject* parent)
    : QObject(parent), app_(app), recipe_(recipe), rack_(rack),
      dev_(dev), traj_(traj), log_(log), cam_(cam), profile_(profile),
      scheduler_(scheduler) {

    // Queued delivery of camera frames across threads (shared_ptr payload).
    qRegisterMetaType<uint64_t>("uint64_t");
    qRegisterMetaType<uint32_t>("uint32_t");
    qRegisterMetaType<int32_t>("int32_t");
    qRegisterMetaType<std::shared_ptr<const std::vector<uint8_t>>>(
        "std::shared_ptr<const std::vector<uint8_t>>");

    currentFlow_ = std::make_shared<wolif::process::FullProcessFlow>();

    // --- Cross-thread signal wiring (GUI thread receives all of these) ---
    connect(this, &Controller::processStateRequested,
            this, &Controller::onProcessState);
    connect(this, &Controller::processNodeRequested,
            this, &Controller::onProcessNode);
    connect(this, &Controller::deviceOnlineRequested,
            this, &Controller::onDeviceOnline);
    connect(this, &Controller::deviceOfflineRequested,
            this, &Controller::onDeviceOffline);
    connect(this, &Controller::estopRequested,
            this, &Controller::onEstop);
    connect(this, &Controller::sysLogRequested,
            this, &Controller::onSysLog);
    connect(this, &Controller::telemetryRequested,
            dev_, &DeviceModel::applyTelemetry);
    connect(this, &Controller::uiCmdRequested,
            this, &Controller::onUiCmd);
    connect(this, &Controller::toolChangeRequested,
            this, &Controller::onToolChange);
    connect(this, &Controller::recipeLoadedRequested,
            this, &Controller::onRecipeLoaded);
    connect(this, &Controller::configSnapshotRequested,
            this, &Controller::onConfigSnapshot);
    connect(this, &Controller::configSavedRequested,
            this, &Controller::onConfigSaved);
    connect(this, &Controller::cameraFrameRequested,
            this, &Controller::onCameraFrame);
    connect(this, &Controller::detectionRequested,
            this, &Controller::onDetection);
    connect(this, &Controller::profileCommittedRequested,
            this, &Controller::onProfileCommitted);
    connect(this, &Controller::profilePersistFailedRequested,
            this, &Controller::onProfilePersistFailed);

    // ---- EventBus subscriptions. Each lambda runs on the EventBus dispatcher
    // thread (after EventBus::start()). They MUST NOT touch QObject state;
    // they only emit Qt signals, which Qt queues onto the GUI thread. ----

    // ui.cmd: external modules / View can dispatch commands by publishing.
    sub_ui_cmd_ = EventBus::instance().subscribe<wolif::event::UiCmdEvent>(
        wolif::event::topic::kUiCmd,
        [this](const wolif::event::UiCmdEvent& e) {
            emit uiCmdRequested(QString::fromStdString(e.cmd),
                               QString::fromStdString(e.data));
        });

    sub_dev_online_ = EventBus::instance().subscribe<wolif::event::DeviceOnlineEvent>(
        wolif::event::topic::kDeviceOnline,
        [this](const wolif::event::DeviceOnlineEvent& e) {
            emit deviceOnlineRequested(QString::fromStdString(e.device),
                                       QString::fromStdString(e.ip));
        });

    sub_dev_offline_ = EventBus::instance().subscribe<wolif::event::DeviceOfflineEvent>(
        wolif::event::topic::kDeviceOffline,
        [this](const wolif::event::DeviceOfflineEvent& e) {
            emit deviceOfflineRequested(QString::fromStdString(e.device),
                                        QString::fromStdString(e.reason));
        });

    sub_process_ = EventBus::instance().subscribe<wolif::event::ProcessStateEvent>(
        "process.*",
        [this](const wolif::event::ProcessStateEvent& e) {
            emit processStateRequested(QString::fromStdString(e.unit),
                                       e.state, e.data);
        });

    sub_process_node_ = EventBus::instance().subscribe<wolif::event::NodeStateEvent>(
        "process.*",
        [this](const wolif::event::NodeStateEvent& e) {
            emit processNodeRequested(QString::fromStdString(e.unit),
                                      e.node_index, e.state, e.error_code);
        });

    sub_estop_ = EventBus::instance().subscribe<wolif::event::EstopEvent>(
        "estop.state",
        [this](const wolif::event::EstopEvent& e) {
            emit estopRequested(e.active);
        });

    // sys.log: mirror backend log lines into LogModel.
    sub_sys_log_ = EventBus::instance().subscribe<wolif::event::SysLogEvent>(
        wolif::event::topic::kSysLog,
        [this](const wolif::event::SysLogEvent& e) {
            emit sysLogRequested(QString::fromStdString(e.level),
                                 QString::fromStdString(e.source),
                                 QString::fromStdString(e.message));
        });

    // motor.telemetry: forward to DeviceModel on GUI thread.
    sub_telemetry_ = EventBus::instance().subscribe<wolif::event::MotorTelemetryEvent>(
        wolif::event::MotorTelemetryEvent::kTopic,
        [this](const wolif::event::MotorTelemetryEvent& e) {
            emit telemetryRequested(e.voltage, e.current, e.rpm, e.temp);
        });

    // tool.change.changed: drive ToolRackModel.
    sub_tool_change_ = EventBus::instance().subscribe<wolif::event::ToolChangeEvent>(
        wolif::event::ToolChangeEvent::kTopic,
        [this](const wolif::event::ToolChangeEvent& e) {
            emit toolChangeRequested(e.tool_pos, e.success);
        });

    // recipe.committed / recipe.loaded: refresh RecipeModel.
    sub_recipe_ = EventBus::instance().subscribe<wolif::event::RecipeCommittedEvent>(
        wolif::event::RecipeCommittedEvent::kTopic,
        [this](const wolif::event::RecipeCommittedEvent& e) {
            emit recipeLoadedRequested(QString::fromStdString(e.name), e.version);
        });
    EventBus::instance().subscribe<wolif::event::RecipeLoadedEvent>(
        wolif::event::RecipeLoadedEvent::kTopic,
        [this](const wolif::event::RecipeLoadedEvent& e) {
            emit recipeLoadedRequested(QString::fromStdString(e.file), 0);
        });

    // error.raised: forward to LogModel as ERROR entries.
    EventBus::instance().subscribe<wolif::event::ErrorEvent>(
        wolif::event::topic::kErrorRaised,
        [this](const wolif::event::ErrorEvent& e) {
            const char* tag = e.severity >= (int)wolif::event::ErrorSeverity::Fatal ? "FATAL"
                            : e.severity == (int)wolif::event::ErrorSeverity::Error ? "ERROR" : "WARN";
            log_->append(QString::fromUtf8(tag),
                         QString::fromStdString(e.source),
                         QString::fromStdString(e.message));
        });

    // config.snapshot: backend pushes config JSON to UI.
    sub_config_snap_ = EventBus::instance().subscribe<wolif::event::ConfigSnapshotEvent>(
        wolif::event::ConfigSnapshotEvent::kTopic,
        [this](const wolif::event::ConfigSnapshotEvent& e) {
            emit configSnapshotRequested(QString::fromStdString(e.json));
        });
    sub_config_saved_ = EventBus::instance().subscribe<wolif::event::ConfigSavedEvent>(
        wolif::event::ConfigSavedEvent::kTopic,
        [this](const wolif::event::ConfigSavedEvent& e) {
            emit configSavedRequested(e.ok, QString::fromStdString(e.message));
        });

    // vision.frame: camera driver publishes every grabbed frame (in-memory
    // payload). The lambda only emits a Qt signal; the frame is written into
    // CameraModel on the GUI thread (see onCameraFrame).
    sub_cam_frame_ = EventBus::instance().subscribe<wolif::event::CameraFrameEvent>(
        wolif::event::topic::kCameraFrame,
        [this](const wolif::event::CameraFrameEvent& e) {
            emit cameraFrameRequested(e.seq, e.width, e.height, e.pixel_type,
                                      e.stride, e.data);
        });

    // vision.detected: detection results from the backend service.
    // Forward to CameraModel on the GUI thread.
    sub_detection_ = EventBus::instance().subscribe<wolif::event::DetectionEvent>(
        wolif::event::DetectionEvent::kTopic,
        [this](const wolif::event::DetectionEvent& e) {
            if (!cam_) return;
            QVector<wolif::hmi::Box> boxes;
            boxes.reserve(e.boxes.size());
            for (const auto& b : e.boxes) {
                wolif::hmi::Box r;
                r.x = b.x; r.y = b.y; r.w = b.w; r.h = b.h;
                r.score = b.score;
                boxes.push_back(r);
            }
            // Directly call thread-safe setter. No custom signal/slot needed,
            // avoids QVector<custom-type> queued connection issues.
            cam_->setBoxesThreadSafe(boxes, e.inference_ms);
        });

    // srlink.profile.committed: line-scan profile persisted (CSV + COW snapshot).
    // The lambda only emits a Qt signal; ProfileModel is written on the GUI
    // thread (see onProfileCommitted), where it triggers the waveform repaint.
    sub_profile_committed_ = EventBus::instance().subscribe<wolif::event::SrlProfileCommittedEvent>(
        wolif::event::SrlProfileCommittedEvent::kTopic,
        [this](const wolif::event::SrlProfileCommittedEvent& e) {
            QVector<int> heights;
            if (e.heightdata) {
                heights.reserve((int)e.heightdata->size());
                for (int v : *e.heightdata) heights.push_back(v);
            }
            emit profileCommittedRequested(e.version, e.seq, e.width, e.x_pitch,
                                           QString::fromStdString(e.csv_file),
                                           heights);
        });

    // srlink.profile.persist_failed: material layer failed to write the CSV.
    // Data itself is fine (the driver already returned it); only persistence
    // failed. Report via log/UI without blocking the driver.
    sub_profile_persist_failed_ = EventBus::instance().subscribe<wolif::event::SrlProfilePersistFailedEvent>(
        wolif::event::SrlProfilePersistFailedEvent::kTopic,
        [this](const wolif::event::SrlProfilePersistFailedEvent& e) {
            emit profilePersistFailedRequested(QString::fromStdString(e.csv_file),
                                               e.error_code);
        });

    // Ask backend for current config on startup.
    EventBus::instance().publish(wolif::event::topic::kConfigRead,
                                wolif::event::ConfigReadEvent{});

    // Timers (offline shim only).
    heartbeatTimer_ = new QTimer(this);
    heartbeatTimer_->setInterval(2000);
    connect(heartbeatTimer_, &QTimer::timeout, this, &Controller::heartbeat);

    logTimer_ = new QTimer(this);
    logTimer_->setInterval(2500);
    connect(logTimer_, &QTimer::timeout, this, &Controller::pushLog);

    // Ask backend to re-publish all registered device methods.
    EventBus::instance().publish(wolif::event::topic::kRequestMethods,
                                wolif::event::RequestMethodsEvent{});

    // Populate RecipeModel from the default flow so P3 isn't empty on startup.
    if (currentFlow_) {
        QStringList n, d;
        for (int id : currentFlow_->unitIds()) {
            n << QString::fromStdString(unitIdToStepName(id));
            d << QString::number(id);
        }
        recipe_->setSteps(n, d);
        app_->totalSteps = currentFlow_->totalSteps();
    }
}

Controller::~Controller() = default;

void Controller::startSim() {
    heartbeatTimer_->start();
    logTimer_->start();
}

void Controller::stopSim() {
    heartbeatTimer_->stop();
    logTimer_->stop();
}

void Controller::setCurrentFlow(const QString& recipe) {
    currentFlow_ = wolif::process::ProcessFlowFactory::create(recipe.toStdString());
    app_->totalSteps = currentFlow_ ? currentFlow_->totalSteps() : 0;
    app_->setStep(0);
    app_->setUnit("-");
    app_->setRunState(AppModel::Idle);
    // Rebuild recipe step list from the flow.
    if (currentFlow_) {
        QStringList n, d;
        for (int id : currentFlow_->unitIds()) {
            n << QString::fromStdString(unitIdToStepName(id));
            d << QString::number(id);
        }
        recipe_->setSteps(n, d);
    }
    app_->setLastEvent(QString("Recipe: %1").arg(recipe));
}

void Controller::handleCmd(const QString& cmd, const QString& data) {
    // Publish on the bus so external modules see the same command stream.
    wolif::event::UiCmdEvent ev;
    ev.cmd = cmd.toStdString();
    ev.data = data.toStdString();
    ev.source = "hmi";
    EventBus::instance().publish(wolif::event::topic::kUiCmd, ev);
}

// ---- GUI-thread handlers (all run on the main thread) -------------------

void Controller::onUiCmd(const QString& cmd, const QString& data) {
    processCmd(cmd, data);
}

void Controller::onProcessState(const QString& unit, int state, int data) {
    QString status;
    switch (state) {
        case 1:  // RUNNING
            app_->setUnit(unit);
            app_->setRunState(AppModel::Running);
            status = QString("▶ Running: %1").arg(unit);
            app_->setLastEvent(status);
            log_->append("INFO", "PROCESS", status);
            break;
        case 2: {  // SUCCESS
            app_->setStep(app_->step + 1);
            status = QString("✓ Done: %1 (%2/%3)")
                         .arg(unit).arg(app_->step).arg(app_->totalSteps);
            app_->setLastEvent(status);
            log_->append("INFO", "PROCESS", status);
            if (app_->step >= app_->totalSteps) {
                app_->setRunState(AppModel::Idle);
                const QString allDone = "✓ All units finished.";
                app_->setLastEvent(allDone);
                log_->append("INFO", "PROCESS", allDone);

                wolif::event::ProcessFinishedEvent fin;
                fin.success = true;
                fin.process_name = currentFlow_ ? currentFlow_->name() : "完整工艺流程";
                fin.sequence = flowStepSequence(currentFlow_);
                if (processStarted_) {
                    fin.total_duration_sec = static_cast<int32_t>(
                        std::chrono::duration_cast<std::chrono::seconds>(
                            std::chrono::steady_clock::now() - processStart_).count());
                }
                EventBus::instance().publish(
                    wolif::event::topic::kProcessAllFinished, fin);

                app_->setStep(0);
                app_->setUnit("-");
                processStarted_ = false;
            }
            break;
        }
        case 3: {  // FAILED
            app_->setRunState(AppModel::Idle);
            status = QString("✗ FAILED: %1 (code=%2)").arg(unit).arg(data);
            app_->setLastEvent(status);
            log_->append("ERROR", "PROCESS", status);

            wolif::event::ProcessFinishedEvent fin;
            fin.success = false;
            fin.process_name = currentFlow_ ? currentFlow_->name() : "完整工艺流程";
            fin.sequence = flowStepSequence(currentFlow_);
            fin.error_code = std::to_string(data);
            fin.error_msg = unit.toStdString() + " failed (code=" + std::to_string(data) + ")";
            if (processStarted_) {
                fin.total_duration_sec = static_cast<int32_t>(
                    std::chrono::duration_cast<std::chrono::seconds>(
                        std::chrono::steady_clock::now() - processStart_).count());
            }
            EventBus::instance().publish(
                wolif::event::topic::kProcessAllFinished, fin);
            processStarted_ = false;
            break;
        }
        case 4:  // ABORTED
            app_->setRunState(AppModel::Idle);
            status = QString("✗ Aborted: %1").arg(unit);
            app_->setLastEvent(status);
            log_->append("WARN", "PROCESS", status);
            processStarted_ = false;
            break;
        default:
            break;
    }
}

void Controller::onProcessNode(const QString& unit, int nodeIdx, int state, int errCode) {
    Q_UNUSED(unit);
    QString status;
    switch (state) {
        case 1:  status = QString("  └─ Node %1 running...").arg(nodeIdx);
                 log_->append("INFO", "NODE", status); break;
        case 2:  status = QString("  └─ Node %1 done ✓").arg(nodeIdx);
                 log_->append("INFO", "NODE", status); break;
        case 3:  status = QString("  └─ Node %1 FAILED (code=%2) ✗").arg(nodeIdx).arg(errCode);
                 log_->append("ERROR", "NODE", status); break;
        default: break;
    }
}

void Controller::onDeviceOnline(const QString& device, const QString& ip) {
    const int idx = deviceIndex(device.toStdString());
    dev_->setDevState(idx, device, "ok");
    app_->setLastEvent(QString("%1 online at %2").arg(device, ip));
}

void Controller::onDeviceOffline(const QString& device, const QString& reason) {
    const int idx = deviceIndex(device.toStdString());
    dev_->setDevState(idx, device, "off");
    app_->setLastEvent(QString("%1 offline: %2").arg(device, reason));
}

void Controller::onEstop(bool active) {
    if (!active) return;
    app_->setStep(0);
    app_->setUnit("");
    app_->setRunState(AppModel::Idle);
    processStarted_ = false;
    std::cout << "[Controller] Estop received, progress reset to 0" << std::endl;
}

void Controller::onSysLog(const QString& level, const QString& source, const QString& message) {
    log_->append(level, source, message);
}

void Controller::onToolChange(int toolPos, bool success) {
    rack_->applyToolChanged(toolPos, success);
    if (success) {
        app_->setLastEvent(QString("换刀完成：刀位 %1").arg(toolPos + 1));
    }
}

void Controller::onRecipeLoaded(const QString& name, int version) {
    if (currentFlow_) {
        QStringList n, d;
        for (int id : currentFlow_->unitIds()) {
            n << QString::fromStdString(unitIdToStepName(id));
            d << QString::number(id);
        }
        recipe_->setSteps(n, d);
    }
    app_->setLastEvent(QString("Recipe: %1 (v%2)").arg(name).arg(version));
}

void Controller::onConfigSnapshot(const QString& json) {
    // Forward to MainWindow; MainWindow::onConfigSnapshot() populates the form.
    emit configSnapshotForwarded(json);
}

void Controller::onConfigSaved(bool ok, const QString& message) {
    app_->setLastEvent(ok ? QString("配置已保存: %1").arg(message)
                          : QString("保存失败: %1").arg(message));
}

void Controller::onCameraFrame(uint64_t seq, uint32_t width, uint32_t height,
                               uint32_t pixelType, uint32_t stride,
                               std::shared_ptr<const std::vector<uint8_t>> data) {
    if (!cam_) {
        static bool warn_no_cam = false;
        if (!warn_no_cam) { std::cout << "[onCameraFrame] WARNING: cam_ is null" << std::endl; warn_no_cam = true; }
        return;
    }
    static int dbg_cnt = 0;
    if (++dbg_cnt % 30 == 1) {
        std::cout << "[onCameraFrame] frame #" << seq << ": " << width << "x" << height
                  << " type=" << pixelType << " stride=" << stride << std::endl;
    }
    QImage img = frameToQImage(width, height, pixelType, stride, data);
    if (img.isNull()) {
        static bool warn_null = false;
        if (!warn_null) { std::cout << "[onCameraFrame] WARNING: QImage is null, unsupported pixel format!" << std::endl; warn_null = true; }
        return;
    }
    const QString meta = QString("%1x%2 · %3 · #%4")
                             .arg(width).arg(height)
                             .arg(pixelTypeName(pixelType))
                             .arg(seq);
    cam_->setFrame(img, seq, meta);
}

void Controller::onDetection(const QVector<wolif::hmi::Box>& boxes,
                             uint64_t frameSeq, float inferMs) {
    static int dbg = 0;
    if (++dbg % 30 == 1) {
        std::cerr << "[Controller::onDetection] boxes=" << boxes.size()
                  << " seq=" << frameSeq << " infer_ms=" << inferMs << "\n";
        for (int i = 0; i < boxes.size(); ++i) {
            std::cerr << "  box[" << i << "] x=" << boxes[i].x
                      << " y=" << boxes[i].y
                      << " w=" << boxes[i].w
                      << " h=" << boxes[i].h
                      << " score=" << boxes[i].score << "\n";
        }
    }
    if (!cam_) {
        std::cerr << "[Controller::onDetection] cam_ is NULL!\n";
        return;
    }
    cam_->setBoxes(boxes, frameSeq, inferMs);
}

void Controller::onProfileCommitted(uint64_t version, uint64_t seq,
                                    uint32_t width, double xPitch,
                                    const QString& csvFile,
                                    const QVector<int>& heights) {
    if (!profile_) {
        static bool warn_no_profile = false;
        if (!warn_no_profile) { std::cout << "[onProfileCommitted] WARNING: profile_ is null" << std::endl; warn_no_profile = true; }
        return;
    }
    static int dbg_cnt = 0;
    if (++dbg_cnt % 1 == 0) {
        std::cout << "[onProfileCommitted] v" << version << " seq=" << seq
                  << " width=" << width << " pitch=" << xPitch
                  << " pts=" << heights.size()
                  << " csv=" << csvFile.toStdString() << std::endl;
    }
    profile_->setProfile(version, seq, (int)width, xPitch, csvFile, heights);
}

void Controller::onProfilePersistFailed(const QString& csvFile, int errorCode) {
    // 数据本身已读到（驱动返回成功）；只有物料层落盘失败。走系统日志，不阻断测量。
    std::cout << "[onProfilePersistFailed] CSV 落盘失败 rc=" << errorCode
              << " csv=" << csvFile.toStdString() << "（数据已采集，波形仍显示）"
              << std::endl;
    wolif::event::SysLogEvent ev;
    ev.level = "warn";
    ev.source = "srlink";
    ev.message = "线扫数据已采集但 CSV 落盘失败 rc=" + std::to_string(errorCode);
    EventBus::instance().publish(wolif::event::topic::kSysLog, ev);
}

// ---- Command processing (GUI thread) ------------------------------------

void Controller::processCmd(const QString& cmd, const QString& data) {
    if (cmd == "start") {
        app_->setStep(0);
        app_->setRunState(AppModel::Running);
        app_->setLastEvent("Started, running full process flow...");
        processStart_ = std::chrono::steady_clock::now();
        processStarted_ = true;
        if (scheduler_ && currentFlow_) {
            auto c = std::make_shared<scheduler::RunProcessCommand>();
            c->process_list = currentFlow_->unitIds();
            std::cout << "[processCmd] submitting RunProcessCommand with "
                      << c->process_list.size() << " units" << std::endl;
            scheduler_->submit(c);
        } else {
            std::cout << "[processCmd] scheduler_ null or no flow; offline-only UI state"
                      << std::endl;
        }
    } else if (cmd == "pause") {
        app_->setRunState(AppModel::Paused);
        app_->setLastEvent(QString("Paused at step %1/%2")
                               .arg(app_->step).arg(app_->totalSteps));
        wolif::event::PauseEvent ev;
        ev.paused = true;
        EventBus::instance().publish("process.pause", ev);
    } else if (cmd == "resume") {
        app_->setRunState(AppModel::Running);
        app_->setLastEvent("Resumed.");
        wolif::event::PauseEvent ev;
        ev.paused = false;
        EventBus::instance().publish("process.pause", ev);
    } else if (cmd == "stop") {
        app_->setStep(0);
        app_->setUnit("-");
        app_->setRunState(AppModel::Idle);
        app_->setLastEvent("Stopped.");
        processStarted_ = false;
        wolif::event::EstopEvent ev;
        ev.active = true;
        ev.source = "hmi";
        EventBus::instance().publish("estop.state", ev);
    } else if (cmd == "role") {
        app_->setRole(data);
        app_->setLastEvent("Role set: " + data);
    } else if (cmd == "tool_sel") {
        rack_->setSel(data.toInt());
    } else if (cmd == "tool_in" || cmd == "tool_out") {
        const bool ok = rack_->op(cmd == "tool_in" ? "in" : "out");
        app_->setLastEvent(ok ? QString("Tool slot %1 %2")
                                    .arg(rack_->sel + 1)
                                    .arg(cmd == "tool_in" ? "in" : "out")
                              : "Tool magazine busy.");
    } else if (cmd == "tool_allin") {
        rack_->allIn();
        app_->setLastEvent("All tools in: 24/24.");
    } else if (cmd == "flow_sel") {
        recipe_->setSel(data.toInt());
    } else if (cmd == "flow_move") {
        recipe_->move(data.toInt());
        app_->setLastEvent("Recipe step moved.");
    } else if (cmd == "flow_del") {
        recipe_->remove();
        app_->setLastEvent("Recipe step removed.");
    } else if (cmd == "flow_save") {
        const int sep = data.indexOf('|');
        recipe_->save(data.left(sep), data.mid(sep + 1));
        app_->setLastEvent("Recipe saved, will commit via recipe.committed.");
    } else if (cmd == "traj_sel") {
        traj_->setSel(data.toInt());
        app_->setLastEvent("Trajectory: " + traj_->names.value(data.toInt()));
    } else if (cmd == "pwm") {
        dev_->setMotor("pwm", data.toDouble());
        app_->setLastEvent("PWM set: " + data + "%");
    } else if (cmd == "pwm_stop") {
        dev_->setMotor("pwm", 0.0);
        app_->setLastEvent("Spindle PWM stopped.");
    } else if (cmd == "log_level") {
        log_->setFilter(data);
    } else if (cmd == "nav") {
        app_->setLastEvent("Navigated.");
    } else if (cmd == "config_save") {
        // data is a JSON string collected from the P5 form.
        wolif::event::ConfigSaveEvent ev;
        ev.json = data.toStdString();
        EventBus::instance().publish(wolif::event::topic::kConfigSave, ev);
    } else if (cmd == "config_read") {
        EventBus::instance().publish(wolif::event::topic::kConfigRead,
                                    wolif::event::ConfigReadEvent{});
    }
}

// ---- Offline shim timers -------------------------------------------------

void Controller::heartbeat() {
    ++beat_;
    wolif::event::MotorTelemetryEvent ev;
    ev.voltage = jitter(228.0, 2.0);
    ev.current = jitter(1.2, 0.15);
    ev.rpm = jitter(1420.0, 30.0);
    ev.temp = jitter(46.0, 2.0);
    ev.source = "offline-shim";
    EventBus::instance().publish("motor.telemetry", ev);

    if (beat_ % 14 == 0) {
        log_->append("WARN", "FLEXIV", "Spindle temp high.");
    }
}

void Controller::pushLog() {
    // No synthetic log lines. Real logs arrive via sys.log events.
}

}  // namespace hmi
}  // namespace wolif
