#pragma once
#include "Geometry.hpp"
#include "KalmanFilter.hpp"

#include <vector>

// This class represents the internal state of individual tracked objects observed as bounding box.
class KalmanTracker {
  public:
    KalmanTracker() {
        init_kf(tracking::RectF());
        m_time_since_update = 0;
        m_hits = 0;
        m_hit_streak = 0;
        m_age = 0;
        m_id = kf_count;
        kf_count++;
    }
    explicit KalmanTracker(tracking::RectF initRect) {
        init_kf(initRect);
        m_time_since_update = 0;
        m_hits = 0;
        m_hit_streak = 0;
        m_age = 0;
        m_id = kf_count;
        kf_count++;
    }

    ~KalmanTracker() { m_history.clear(); }

    tracking::RectF predict();
    void update(tracking::RectF stateMat);

    tracking::RectF get_state();
    tracking::RectF get_rect_xysr(float cx, float cy, float s, float r);

    static int kf_count;

    int m_time_since_update;
    int m_hits;
    int m_hit_streak;
    int m_age;
    int m_id;

  private:
    void init_kf(tracking::RectF stateMat);

    tracking::BoxKalmanFilter kf;

    std::vector<tracking::RectF> m_history;
};
