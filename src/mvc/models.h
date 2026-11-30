/*
 * Copyright (c) 2026 Wolif
 * All rights reserved.
 */

// ============================================================
// models.h —— MVC 的 Model 层
//
// 职责：纯数据 + 变更信号。不持有任何 Qt 控件。
//   - setter 修改数据后立即 emit 变更信号
//   - View 连接信号做局部重绘，不直接读私有数据以外的状态
//   - Controller 是唯一写入口（"根据广播类型更改 model"）
// ============================================================

#ifndef __WOLIF_HMI_MODELS_H__
#define __WOLIF_HMI_MODELS_H__

#include <QObject>
#include "Event/event_bus.h"
#include "Event/events.h"
#include <QElapsedTimer>
#include <QImage>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QMutex>

namespace wolif {
namespace hmi {

// ============ AppModel：全局运行态 ============
class AppModel : public QObject {
    Q_OBJECT
public:
    enum RunState { Idle = 0, Running = 1, Paused = 2 };

    explicit AppModel(QObject* parent = nullptr);

    QString role = "工程师";
    QString recipe = "打磨-01";
    RunState runState = Idle;
    QString unit = "—";
    int step = 0;
    int totalSteps = 9;
    QString lastEvent = "待机就绪";
    QString errorCode = "0";

    void setRole(const QString& r);
    void setRunState(RunState s);
    void setStep(int s);
    void setUnit(const QString& u);
    void setLastEvent(const QString& e);

signals:
    void roleChanged();
    void runStateChanged();
    void stepChanged();
    void unitChanged();
    void eventChanged();
};

// ============ RecipeModel：工艺步骤表 ============
class RecipeModel : public QObject {
    Q_OBJECT
public:
    explicit RecipeModel(QObject* parent = nullptr);

    QStringList names;
    QStringList datas;
    int selStep = 0;

    /// @brief Replace the step list after a recipe.loaded / recipe.committed event.
    void setSteps(const QStringList& names, const QStringList& datas);

    void refresh();                 ///< 从 names/datas 重建列表（上移/下移/删除后）
    void setSel(int i);
    void move(int delta);
    void remove();
    void save(const QString& name, const QString& data);

signals:
    void listChanged();
    void selChanged(int index);
};

// ============ ToolRackModel：刀库 24 刀位 ============
class ToolRackModel : public QObject {
    Q_OBJECT
public:
    // 0 空位 / 1 在位 / 2 异常刀 / 3 需更换
    enum ToolState { Empty = 0, In = 1, Abnormal = 2, NeedChange = 3 };

    explicit ToolRackModel(QObject* parent = nullptr);

    int state[24] = {};   // 0=Empty; populated by ToolChangeEvent
    int sel = -1;

    void setSel(int i);
    bool op(const QString& inOut);  ///< in / out
    void allIn();
    static QString stateName(int s);
    static QString zoneName(int idx);

public slots:
    /// @brief Apply a ToolChangeEvent: move current tool to new position.
    void applyToolChanged(int toolPos, bool success);

signals:
    void selChanged(int index);
    void changed();
};

// ============ DeviceModel：设备连接 + 电机仪表 ============
class DeviceModel : public QObject {
    Q_OBJECT
public:
    struct DevInfo {
        QString name;
        QString state;   ///< 在线 / 心跳超时 / 未配置
        QString cls;     ///< ok / warn / off
        QString ip;
    };

    explicit DeviceModel(QObject* parent = nullptr);

    DevInfo dev[4];      ///< 0 PLC / 1 非夕 / 2 线扫相机 / 3 视觉相机
    double voltage = 228.0, current = 1.2, pwm = 68.0;
    double rpm = 1420.0, temp = 46.0, freq = 50.0;

    void setDevState(int idx, const QString& state, const QString& cls);
    void setMotor(const QString& key, double v);
    /// @brief Mark all devices as online (offline/stub mode).
    void setAllOnline();

public slots:
    /// @brief Apply a telemetry snapshot. Always call on the GUI thread.
    void applyTelemetry(double voltage, double current, double rpm, double temp);

signals:
    void devChanged(int idx);
    void motorChanged();
    /// @brief Motor data changed signal (UI subscribes to this).
    void motorDataUpdated();
};

// ============ CameraModel：相机帧缓存区 ============
//
// 职责：缓存最近一帧相机图像 + 帧元信息，不持有任何 Qt 控件。
//   - Controller 订阅 "vision.frame" 广播，在 GUI 线程把帧写入本缓存
//   - View 连接 frameChanged() 信号做局部重绘
//   - QImage 隐式共享：写入与取用都只是引用计数增减，无大块内存拷贝
struct Box {
    float x = 0, y = 0, w = 0, h = 0;  ///< original-image coordinates
    float score = 0;
};


class CameraModel : public QObject {
    Q_OBJECT
public:
    explicit CameraModel(QObject* parent = nullptr);

    QImage frame;           ///< 最近一帧（视图直接绘制）
    uint64_t seq = 0;       ///< 帧序号
    int fps = 0;            ///< 近 1 秒帧数（调试信息）
    QString info;           ///< 如 "1280x1024 · Mono8 · #123"
    bool hasFrame = false;  ///< 是否已收到至少一帧
    QVector<Box> boxes;      ///< 最近一帧检测到的目标框（原图坐标）
    float inferenceMs = 0.f; ///< 推理耗时（调试信息）
    int boxCount = 0;        ///< 检测到的目标数

public slots:
    /// @brief 写入新帧（必须在 GUI 线程调用）。
    void setFrame(const QImage& img, uint64_t frameSeq, const QString& meta);
    /// @brief 写入目标检测结果（必须在 GUI 线程调用）。
    void setBoxes(const QVector<Box>& boxes, uint64_t frameSeq, float inferMs);

signals:
    void frameChanged();

public:
    /// @brief Thread-safe way to set detection boxes from any thread.
    ///        Locks a mutex, copies data, and schedules a repaint.
    void setBoxesThreadSafe(const QVector<Box>& boxes, float inferMs);
    mutable QMutex boxesMutex_;  ///< public for read-lock in view layer

private:
    QElapsedTimer fpsTimer_;
    int fpsCount_ = 0;
};

// ============ TrajectoryModel：轨迹列表 ============
class TrajectoryModel : public QObject {
    Q_OBJECT
public:
    explicit TrajectoryModel(QObject* parent = nullptr);

    QStringList names;
    QVector<QPointF> points;
    QString colorName;    ///< #0A84FF 等
    int sel = 0;

    void setSel(int i);
    void rebuild(int i);  ///< 按 index 生成演示点集

signals:
    void selChanged(int index);
};

// ============ ProfileModel：线扫轮廓缓存 ============
//
// 职责：缓存最近一次「已提交」的线扫轮廓（CSV 已落盘 + COW 快照已切换），
// 供波形视图绘制。Controller 订阅 "srlink.profile.committed" 广播后在本类
// 写入；高度数据为原始值（含 InvalidData），视图绘制时自行跳过无效点。
class ProfileModel : public QObject {
    Q_OBJECT
public:
    explicit ProfileModel(QObject* parent = nullptr);

    bool hasProfile = false;       ///< 是否已收到至少一版
    uint64_t version = 0;          ///< 版控版本号
    uint64_t seq = 0;              ///< 轮廓序号
    int width = 0;                 ///< 列数
    double xPitch = 0.0;           ///< 每行的间距 (mm/列)
    QString csvFile;               ///< 落盘 CSV 路径
    QVector<int> heightdata;       ///< 原始高度（含 InvalidData，不剔除）

public slots:
    /// @brief 写入新提交的轮廓（必须在 GUI 线程调用）。
    void setProfile(uint64_t ver, uint64_t profileSeq, int w, double pitch,
                    const QString& csv, const QVector<int>& heights);

signals:
    void profileChanged();
};

// ============ LogModel：日志流 ============
class LogModel : public QObject {
    Q_OBJECT
public:
    explicit LogModel(QObject* parent = nullptr);

    QStringList entries;   ///< 每行 "[LEVEL] source  message"
    QString filter = "全部";
    int counter = 0;

    void append(const QString& level, const QString& source, const QString& message);
    void setFilter(const QString& f);
    QString visible() const;

signals:
    void appended(const QString& line);  ///< 增量追加（tail 视图用）
    void filterChanged();
};

}  // namespace hmi
}  // namespace wolif

#endif  // __WOLIF_HMI_MODELS_H__
