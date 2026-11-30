/*
 * Copyright (c) 2026 Wolif
 * All rights reserved.
 */

/**
 * @file
 * @brief Line-scan profile waveform widget.
 *
 * Mimics the official EdgeImaging contour view (sensing head A):
 *   - black plot area with a subtle grid;
 *   - yellow profile polyline over raw heightdata;
 *   - X / Z axis with per-division mm labels in the corner;
 *   - invalid heights (SrOnlineCamera::InvalidData) are drawn as gaps,
 *     not filtered out before display.
 */

#ifndef __WOLIF_HMI_PROFILE_WIDGET_H__
#define __WOLIF_HMI_PROFILE_WIDGET_H__

#include <QString>
#include <QVector>
#include <QWidget>

#include <cstdint>

namespace wolif {
namespace hmi {

class ProfileWidget : public QWidget {
    Q_OBJECT
public:
    explicit ProfileWidget(QWidget* parent = nullptr);

    /// @brief Set the latest committed profile and repaint.
    void setProfile(uint64_t version, uint64_t seq, int width, double xPitch,
                    const QString& csvFile, const QVector<int>& heights);
    /// @brief Clear to the empty state.
    void clearProfile();

protected:
    void paintEvent(QPaintEvent* ev) override;

private:
    uint64_t version_ = 0;
    uint64_t seq_ = 0;
    int width_ = 0;
    double xPitch_ = 0.0;
    QString csvFile_;
    QVector<int> heights_;
    bool hasProfile_ = false;
};

}  // namespace hmi
}  // namespace wolif

#endif  // __WOLIF_HMI_PROFILE_WIDGET_H__
