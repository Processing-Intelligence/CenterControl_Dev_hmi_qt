/*
 * Copyright (c) 2026 Wolif
 * All rights reserved.
 */
#ifndef WOLIF_HMI_TRAJECTORY_WIDGET_H
#define WOLIF_HMI_TRAJECTORY_WIDGET_H

#include <QWidget>
#include <QVector>

class TrajectoryWidget : public QWidget {
    Q_OBJECT
public:
    explicit TrajectoryWidget(QWidget* parent = nullptr);

    void setTrajectory(const QVector<QPointF>& pts, const QColor& color);

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    QVector<QPointF> pts_;
    QColor color_{10, 132, 255};
};

#endif  // WOLIF_HMI_TRAJECTORY_WIDGET_H
