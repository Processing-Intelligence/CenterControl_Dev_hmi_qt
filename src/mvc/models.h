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
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QVector>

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
    int totalSteps = 7;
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
