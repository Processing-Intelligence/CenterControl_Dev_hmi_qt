/*
 * Copyright (c) 2026 Wolif
 * All rights reserved.
 */
#include "trajectory_widget.h"

#include <QPainter>

TrajectoryWidget::TrajectoryWidget(QWidget* parent) : QWidget(parent) {
    setMinimumSize(420, 240);
}

void TrajectoryWidget::setTrajectory(const QVector<QPointF>& pts, const QColor& color) {
    pts_ = pts;
    color_ = color;
    update();
}

void TrajectoryWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    // 网格
    p.setPen(QPen(QColor(10, 132, 255, 20), 1));
    for (int x = 0; x <= width(); x += 40) {
        p.drawLine(x, 0, x, height());
    }
    for (int y = 0; y <= height(); y += 40) {
        p.drawLine(0, y, width(), y);
    }

    if (pts_.isEmpty()) {
        p.setPen(QColor(110, 110, 115));
        p.drawText(rect(), Qt::AlignCenter, "点击左侧轨迹查看曲线");
        return;
    }

    // 轨迹折线
    p.setPen(QPen(color_, 2.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    for (int i = 1; i < pts_.size(); ++i) {
        p.drawLine(pts_[i - 1], pts_[i]);
    }
    // 起点（蓝）终点（红）
    p.setPen(Qt::NoPen);
    p.setBrush(color_);
    p.drawEllipse(pts_.first(), 5, 5);
    p.setBrush(QColor(192, 57, 43));
    p.drawEllipse(pts_.last(), 5, 5);
}
