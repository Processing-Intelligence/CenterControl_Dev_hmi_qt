/*
 * Copyright (c) 2026 Wolif
 * All rights reserved.
 */

#include "profile_widget.h"

#include <QPainter>
#include <QPainterPath>
#include <QPaintEvent>
#include <algorithm>

namespace wolif {
namespace hmi {

namespace {
// SDK 非法高度值（与 SrOnlineCamera::InvalidData 一致）：显示时跳过该点。
constexpr int kInvalidData = -1000000000;
// 官方界面风格：黑底 + 黄色轮廓线。
constexpr int kMarginLeft   = 48;    // 左侧留白（Z 轴刻度）
constexpr int kMarginBottom = 32;    // 底部留白（X 轴刻度）
constexpr int kMarginTop    = 24;
constexpr int kMarginRight  = 16;
// ── 固定画布：完全对齐官方 EdgeImaging 的分度值与上下界 ──
constexpr int kGridDivX = 8;                       // X 8 格
constexpr int kGridDivY = 6;                       // Z 6 格
constexpr double kXRangeMm = 96.0;                 // X 画布 ±48mm
constexpr double kZRangeMm = 240.0;                // Z 画布 ±120mm
constexpr double kXDivMm   = 12.0;                 // 12.00mm/div
constexpr double kZDivMm   = 40.0;                 // 40.00mm/div
// 深视 SRI 系列 32bit 高度数据换算：raw / 100000.0 = mm
// （官方示例 heightData[i]/100000.0 转 mm；实测 raw min=-5645584 → -56.46mm，
//   与 SR7IF_GetMeasuringRangeZ 下限 -56.62mm 吻合）
constexpr double kZToMmDiv = 100000.0;
}  // namespace

ProfileWidget::ProfileWidget(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(240);
}

void ProfileWidget::setProfile(uint64_t version, uint64_t seq, int width,
                               double xPitch, const QString& csvFile,
                               const QVector<int>& heights) {
    version_ = version;
    seq_ = seq;
    width_ = width;
    xPitch_ = xPitch;
    csvFile_ = csvFile;
    heights_ = heights;
    hasProfile_ = true;
    update();
}

void ProfileWidget::clearProfile() {
    hasProfile_ = false;
    heights_.clear();
    width_ = 0;
    update();
}

void ProfileWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), QColor(0x14, 0x16, 0x18));   // 深色底

    if (!hasProfile_ || heights_.isEmpty() || width_ <= 0) {
        p.setPen(QColor(0x8A, 0x8F, 0x98));
        p.drawText(rect(), Qt::AlignCenter, QStringLiteral("无采集数据 —— 点击「单条测量」"));
        return;
    }

    const int plotW = width() - kMarginLeft - kMarginRight;
    const int plotH = height() - kMarginTop - kMarginBottom;
    if (plotW <= 0 || plotH <= 0) return;
    const QRect plot(kMarginLeft, kMarginTop, plotW, plotH);

    // ---- 网格与坐标轴 ----
    p.setPen(QColor(0x2A, 0x2E, 0x33));
    for (int i = 0; i <= kGridDivX; ++i) {
        const int x = plot.left() + plot.width() * i / kGridDivX;
        p.drawLine(x, plot.top(), x, plot.bottom());
    }
    for (int j = 0; j <= kGridDivY; ++j) {
        const int y = plot.top() + plot.height() * j / kGridDivY;
        p.drawLine(plot.left(), y, plot.right(), y);
    }
    // 轴线（更亮）
    p.setPen(QColor(0x55, 0x5A, 0x62));
    p.drawLine(plot.left(), plot.bottom(), plot.right(), plot.bottom());
    p.drawLine(plot.left(), plot.top(), plot.left(), plot.bottom());

    // ---- 数据映射：固定官方画布（X ±48mm、Z ±120mm），超界数据钳位到边界 ----
    // 列 i 的物理位置 = xPitch*i - 满量程/2，落在 [-full/2, +full/2] → 画布 [-48, 48]
    const double xDataFullMm = (xPitch_ > 0.0 && width_ > 1) ? (xPitch_ * width_) : 0.0;
    auto toPlotX = [&](int i) -> int {
        if (xDataFullMm <= 0.0 || width_ <= 1) return plot.center().x();
        const double xMm = xPitch_ * i - xDataFullMm * 0.5;
        return plot.left() + (int)(plot.width() * (xMm + kXRangeMm * 0.5) / kXRangeMm);
    };
    auto toPlotY = [&](double vm) -> int {
        if (vm > kZRangeMm * 0.5) vm = kZRangeMm * 0.5;      // 钳位 +120
        if (vm < -kZRangeMm * 0.5) vm = -kZRangeMm * 0.5;    // 钳位 -120
        return plot.top() + (int)(plot.height() * (kZRangeMm * 0.5 - vm) / kZRangeMm);
    };

    // ---- 黄色轮廓：无效点断线，不剔除（画为缺口）；Z 值换算 mm 并钳位 ----
    bool anyValid = false;
    for (int v : heights_) if (v != kInvalidData) { anyValid = true; break; }
    if (!anyValid) {
        p.setPen(QColor(0xFF, 0xD4, 0x00));
        p.drawText(plot, Qt::AlignCenter, QStringLiteral("无有效数据（全部为 InvalidData）"));
    } else {
        QPainterPath path;
        bool penDown = false;
        for (int i = 0; i < heights_.size(); ++i) {
            const int v = heights_.at(i);
            if (v == kInvalidData) { penDown = false; continue; }
            const QPointF pt(toPlotX(i), toPlotY(v / kZToMmDiv));
            if (!penDown) { path.moveTo(pt); penDown = true; }
            else path.lineTo(pt);
        }
        QPen line(QColor(0xFF, 0xD4, 0x00), 2);
        p.setPen(line);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.drawPath(path);
        p.setRenderHint(QPainter::Antialiasing, false);
    }

    // ---- X / Z 刻度标签（固定官方分度值） ----
    p.setPen(QColor(0xC8, 0xCC, 0xD4));
    p.drawText(QRect(plot.left(), height() - 24, plot.width(), 20),
               Qt::AlignRight | Qt::AlignVCenter,
               QString("X:[%1mm/div]  Z:[%2mm/div]")
                   .arg(kXDivMm, 0, 'f', 2)
                   .arg(kZDivMm, 0, 'f', 2));

    // ---- Z 轴刻度标签：-120/-80/-40/0/40/80/120（官方同款 7 个） ----
    p.setPen(QColor(0x8A, 0x8F, 0x98));
    for (int j = 0; j <= kGridDivY; ++j) {
        const double v = kZRangeMm * 0.5 - kZRangeMm * j / kGridDivY;   // 120 → -120
        const int y = toPlotY(v);
        p.drawText(QRect(0, y - 8, kMarginLeft - 4, 16),
                   Qt::AlignRight | Qt::AlignVCenter,
                   QString::number(v, 'f', 2));
    }
    // ---- X 轴刻度标签：-48/-36/.../48（官方同款 9 个） ----
    {
        QFont small = p.font();
        small.setPointSize(8);
        p.setFont(small);
        for (int i = 0; i <= kGridDivX; ++i) {
            const double v = -kXRangeMm * 0.5 + kXRangeMm * i / kGridDivX;   // -48 → 48
            const int x = plot.left() + (int)(plot.width() * i / kGridDivX);
            p.drawText(QRect(x - 20, plot.bottom() + 6, 40, 14),
                       Qt::AlignHCenter | Qt::AlignTop,
                       QString::number(v, 'f', 0));
        }
        p.setFont(p.font());
    }

    // ---- 信息角标：传感头 A（官方同款橙色边框）+ 版本/序号/文件 ----
    {
        QRect tagRect(plot.left() + 6, plot.top() + 4, 64, 18);
        p.setPen(QPen(QColor(0xFF, 0x7A, 0x00), 2));       // 橙色边框
        p.drawRect(tagRect);
        p.setPen(QColor(0xFF, 0xD4, 0x00));
        p.drawText(tagRect.adjusted(2, 0, -2, 0), Qt::AlignLeft | Qt::AlignVCenter,
                   QStringLiteral("传感头 A"));
    }
    p.setPen(QColor(0x8A, 0x8F, 0x98));
    p.drawText(QRect(plot.left() + 6, plot.top() + 24, plot.width() - 12, 16),
               Qt::AlignLeft | Qt::AlignVCenter,
               QString("v%1 · seq%2 · %3 点%4")
                   .arg(version_)
                   .arg(seq_)
                   .arg(heights_.size())
                   .arg(csvFile_.isEmpty() ? QString() : QString(" · " + csvFile_)));
}

}  // namespace hmi
}  // namespace wolif
