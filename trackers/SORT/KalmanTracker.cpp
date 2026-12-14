#include "KalmanTracker.hpp"

#include <cmath>

int KalmanTracker::kf_count = 0;

// initialize Kalman filter
void KalmanTracker::init_kf(tracking::RectF stateMat) {
    // initialize state vector with bounding box in [cx,cy,s,r] style; the
    // velocity components start at zero, as the previous filter left them.
    kf.setState(tracking::BoxKalmanFilter::StateVector{stateMat.x + stateMat.width / 2,
                                                       stateMat.y + stateMat.height / 2, stateMat.area(),
                                                       stateMat.width / stateMat.height, 0.0f, 0.0f, 0.0f});
}

// Predict the estimated bounding box.
tracking::RectF KalmanTracker::predict() {
    // predict
    const tracking::BoxKalmanFilter::StateVector p = kf.predict();
    m_age += 1;

    if (m_time_since_update > 0)
        m_hit_streak = 0;
    m_time_since_update += 1;

    tracking::RectF predictBox = get_rect_xysr(p(0), p(1), p(2), p(3));

    m_history.push_back(predictBox);
    return m_history.back();
}

// Update the state vector with observed bounding box.
void KalmanTracker::update(tracking::RectF stateMat) {
    m_time_since_update = 0;
    m_history.clear();
    m_hits += 1;
    m_hit_streak += 1;

    // measurement
    kf.correct(tracking::BoxKalmanFilter::MeasurementVector{stateMat.x + stateMat.width / 2,
                                                            stateMat.y + stateMat.height / 2, stateMat.area(),
                                                            stateMat.width / stateMat.height});
}

// Return the current state vector
tracking::RectF KalmanTracker::get_state() {
    const tracking::BoxKalmanFilter::StateVector &s = kf.state();
    return get_rect_xysr(s(0), s(1), s(2), s(3));
}

// cx: The x-coordinate of the center of the bounding box.
// cy: The y-coordinate of the center of the bounding box.
// s: The scale of the bounding box. This is a value that represents the size of the bounding box relative to the size
// of the object it encloses. r: The aspect ratio of the bounding box. This is the ratio of the width of the bounding
// box to its height.
//  Convert bounding box from [cx,cy,s,r] to [x,y,w,h] style.
tracking::RectF KalmanTracker::get_rect_xysr(float cx, float cy, float s, float r) {
    float w = std::sqrt(s * r);
    float h = s / w;
    float x = (cx - w / 2);
    float y = (cy - h / 2);

    if (x < 0 && cx > 0)
        x = 0;
    if (y < 0 && cy > 0)
        y = 0;

    return tracking::RectF{x, y, w, h};
}
