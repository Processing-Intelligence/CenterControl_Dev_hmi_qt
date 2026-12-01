/*
 * Copyright (c) 2026 Wolif
 * All rights reserved.
 */
#include "models.h"

#include <cmath>
#include <iostream>

namespace wolif {
namespace hmi {

/* ---------- AppModel ---------- */
AppModel::AppModel(QObject* parent) : QObject(parent) {}

void AppModel::setRole(const QString& r) {
    if (role == r) return;
    role = r;
    emit roleChanged();
}

void AppModel::setRunState(RunState s) {
    if (runState == s) return;
    runState = s;
    emit runStateChanged();
}

void AppModel::setStep(int s) {
    if (step == s) return;
    step = s;
    emit stepChanged();
}

void AppModel::setUnit(const QString& u) {
    if (unit == u) return;
    unit = u;
    emit unitChanged();
}

void AppModel::setLastEvent(const QString& e) {
    if (lastEvent == e) return;
    lastEvent = e;
    emit eventChanged();
}

/* ---------- RecipeModel ---------- */
RecipeModel::RecipeModel(QObject* parent) : QObject(parent) {
    // Steps are populated by Controller on recipe.loaded / recipe.committed
    // events, or by setCurrentFlow() when the user picks a recipe.
    selStep = 0;
}

void RecipeModel::setSteps(const QStringList& n, const QStringList& d) {
    names = n;
    datas = d;
    if (selStep >= names.size()) selStep = names.isEmpty() ? 0 : names.size() - 1;
    emit listChanged();
    emit selChanged(selStep);
}

void RecipeModel::refresh() { emit listChanged(); }

void RecipeModel::setSel(int i) {
    if (i < 0 || i >= names.size()) return;
    selStep = i;
    emit selChanged(i);
}

void RecipeModel::move(int delta) {
    const int n = selStep + delta;
    if (n < 0 || n >= names.size()) return;
    #if QT_VERSION >= QT_VERSION_CHECK(6,0,0)
        names.swapItemsAt(selStep, n);
        datas.swapItemsAt(selStep, n);
    #else
        names.swap(selStep, n);
        datas.swap(selStep, n);
    #endif
    selStep = n;
    emit selChanged(n);
    emit listChanged();
}

void RecipeModel::remove() {
    if (names.size() <= 1) return;
    names.removeAt(selStep);
    datas.removeAt(selStep);
    selStep = qMin(selStep, names.size() - 1);
    emit selChanged(selStep);
    emit listChanged();
}

void RecipeModel::save(const QString& name, const QString& data) {
    if (selStep < 0 || selStep >= names.size()) return;
    names[selStep] = name;
    datas[selStep] = data;
    emit selChanged(selStep);
    emit listChanged();
}

/* ---------- ToolRackModel ---------- */
ToolRackModel::ToolRackModel(QObject* parent) : QObject(parent) {
    // Start empty; tool positions are driven by ToolChangeEvent.
    for (int i = 0; i < 24; ++i) state[i] = Empty;
    sel = -1;
}

void ToolRackModel::applyToolChanged(int toolPos, bool success) {
    if (!success) return;
    if (toolPos < 0 || toolPos >= 24) return;
    // Mark the new position as "in" and clear the previous selection slot.
    for (int i = 0; i < 24; ++i) {
        if (i == toolPos) state[i] = In;
    }
    sel = toolPos;
    emit changed();
    emit selChanged(sel);
}

void ToolRackModel::setSel(int i) {
    if (i < 0 || i >= 24) return;
    sel = i;
    emit selChanged(i);
}

bool ToolRackModel::op(const QString& inOut) {
    if (sel < 0) return false;
    if (inOut == "in") {
        if (state[sel] != Empty) return false;
        state[sel] = In;
    } else {
        if (state[sel] == Empty) return false;
        state[sel] = Empty;
    }
    emit changed();
    return true;
}

void ToolRackModel::allIn() {
    for (int i = 0; i < 24; ++i)
        if (state[i] == Empty) state[i] = In;
    emit changed();
}

QString ToolRackModel::stateName(int s) {
    switch (s) {
        case Empty:     return "空位";
        case In:        return "在位";
        case Abnormal:  return "异常刀";
        default:        return "需更换";
    }
}

QString ToolRackModel::zoneName(int idx) { return idx < 12 ? "切割区" : "打磨区"; }

/* ---------- DeviceModel ---------- */
DeviceModel::DeviceModel(QObject* parent) : QObject(parent) {
    // Offline mode: all devices offline by default
    dev[0] = {"PLC", "离线", "off", "IP: 192.168.1.10 · Modbus TCP"};
    dev[1] = {"非夕 Rizon", "离线", "off", "IP: 192.168.1.20 · RDK"};
    dev[2] = {"线扫相机", "离线", "off", "IP: 192.168.2.30 · Srlink"};
    dev[3] = {"视觉相机", "未配置", "off", "IP: —"};
    // NOTE: motor.telemetry subscription lives in Controller so that callbacks
    // are marshalled onto the GUI thread before touching Model data.
}

void DeviceModel::applyTelemetry(double v, double c, double r, double t) {
    voltage = v;
    current = c;
    rpm = r;
    temp = t;
    emit motorDataUpdated();
}

void DeviceModel::setDevState(int idx, const QString& state, const QString& cls) {
    if (idx < 0 || idx >= 4) return;
    dev[idx].state = state;
    dev[idx].cls = cls;
    emit devChanged(idx);
}

void DeviceModel::setMotor(const QString& key, double v) {
    if (key == "voltage") voltage = v;
    else if (key == "current") current = v;
    else if (key == "pwm") pwm = v;
    else if (key == "rpm") rpm = v;
    else if (key == "temp") temp = v;
    else if (key == "freq") freq = v;
    else return;
    emit motorChanged();
}

/* ---------- CameraModel ---------- */
CameraModel::CameraModel(QObject* parent) : QObject(parent) {
    fpsTimer_.start();
}

void CameraModel::setFrame(const QImage& img, uint64_t frameSeq, const QString& meta) {
    frame = img;             // QImage 隐式共享：仅引用计数增减
    seq = frameSeq;
    info = meta;
    hasFrame = true;
    ++fpsCount_;
    if (fpsTimer_.elapsed() >= 1000) {
        fps = fpsCount_;
        fpsCount_ = 0;
        fpsTimer_.restart();
    }
    emit frameChanged();
}

void CameraModel::setBoxes(const QVector<Box>& boxes, uint64_t frameSeq, float inferMs) {
    this->boxes = boxes;
    boxCount = boxes.size();
    inferenceMs = inferMs;
    // Only repaint if we already have a frame; otherwise wait for next frame.
    if (hasFrame) emit frameChanged();
}

void CameraModel::setBoxesThreadSafe(const QVector<Box>& boxes, float inferMs) {
    QMutexLocker locker(&boxesMutex_);
    this->boxes = boxes;
    boxCount = boxes.size();
    inferenceMs = inferMs;
    locker.unlock();
    // Schedule repaint on GUI thread. frameChanged() is a Qt signal,
    // emit() from any thread is safe (auto-queues if receiver lives elsewhere).
    if (hasFrame) emit frameChanged();
}

/* ---------- TrajectoryModel ---------- */
TrajectoryModel::TrajectoryModel(QObject* parent) : QObject(parent) {
    names << "T-01 打磨A" << "T-02 切割B" << "T-03 打磨C";
    sel = 0;
    rebuild(0);
}

void TrajectoryModel::setSel(int i) {
    if (i < 0 || i >= names.size()) return;
    sel = i;
    rebuild(i);
    emit selChanged(i);
}

void TrajectoryModel::rebuild(int i) {
    points.clear();
    if (i == 0) {
        points << QPointF(30, 130) << QPointF(90, 90) << QPointF(150, 140)
               << QPointF(210, 80) << QPointF(270, 130) << QPointF(330, 100)
               << QPointF(390, 140);
        colorName = "#0A84FF";
    } else if (i == 1) {
        points << QPointF(30, 70) << QPointF(110, 70) << QPointF(190, 150)
               << QPointF(270, 150) << QPointF(350, 70) << QPointF(400, 70);
        colorName = "#22A06B";
    } else {
        points << QPointF(30, 170) << QPointF(80, 120) << QPointF(130, 170)
               << QPointF(180, 110) << QPointF(230, 170) << QPointF(280, 100)
               << QPointF(330, 170) << QPointF(380, 120) << QPointF(410, 170);
        colorName = "#D9822B";
    }
}

/* ---------- ProfileModel ---------- */
ProfileModel::ProfileModel(QObject* parent) : QObject(parent) {}

void ProfileModel::setProfile(uint64_t ver, uint64_t profileSeq, int w, double pitch,
                              const QString& csv, const QVector<int>& heights) {
    version = ver;
    seq = profileSeq;
    width = w;
    xPitch = pitch;
    csvFile = csv;
    heightdata = heights;      // 原始高度，含 InvalidData（视图绘制时跳过无效点）
    hasProfile = true;
    emit profileChanged();
}

/* ---------- LogModel ---------- */
LogModel::LogModel(QObject* parent) : QObject(parent) {}

void LogModel::append(const QString& level, const QString& source, const QString& message) {
    const QString line = QString("[%1] %2  %3").arg(level).arg(source).arg(message);
    entries << line;
    ++counter;
    emit appended(line);
}

void LogModel::setFilter(const QString& f) {
    if (filter == f) return;
    filter = f;
    emit filterChanged();
}

QString LogModel::visible() const {
    QString out;
    for (const auto& e : entries) {
        if (filter != "全部" && !e.startsWith("[" + filter + "]")) continue;
        out += e + "\n";
    }
    return out;
}

}  // namespace hmi
}  // namespace wolif
