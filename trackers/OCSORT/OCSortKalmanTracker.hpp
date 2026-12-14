//
// OCSortKalmanTracker.hpp: observation-centric Kalman box tracker used by OC-SORT.
//
// Extends the SORT box tracker with the state OC-SORT needs
// (https://arxiv.org/abs/2203.14360):
//   - the history of real observations, keyed by track age,
//   - the last observation, used for observation-centric recovery (OCR),
//   - a velocity direction estimated from observations delta_t frames apart,
//     used for observation-centric momentum (OCM),
//   - an observation-centric re-update (ORU) that replays the Kalman filter over
//     a virtual trajectory when a track is re-associated after a gap.
//
#pragma once
#include "Geometry.hpp"
#include "KalmanFilter.hpp"
#include "MaskOverlap.hpp"

#include <map>

namespace ocsort {

class OCSortKalmanTracker {
  public:
    OCSortKalmanTracker(const tracking::RectF &box, float score, int class_id, int delta_t,
                        const tracking::MaskRegion &mask = tracking::MaskRegion{});

    // Advances the filter by one frame and returns the predicted box.
    tracking::RectF predict();

    // Associates a real observation: estimates the OCM direction, replays the
    // filter over the virtual trajectory covering any gap (ORU), then corrects.
    void update(const tracking::RectF &box, float score);
    void update(const tracking::RectF &box, float score, const tracking::MaskRegion &mask);

    // Marks a frame without an associated observation.
    void markMissed();

    tracking::RectF state() const;

    // Box reported to the caller: the last real observation when there is one,
    // the filter state otherwise.
    tracking::RectF outputBox() const;

    bool hasObservation() const { return has_observation_; }
    const tracking::RectF &lastObservation() const { return last_observation_; }

    // Unit-length direction of travel, or (0, 0) when it is not known yet.
    const tracking::PointF &velocityDirection() const { return velocity_; }

    // Mask of the last observation; empty when the detector supplied none.
    const tracking::MaskRegion &lastMask() const { return last_mask_; }

    static void resetIdCounter();

    int id{};
    int time_since_update{};
    int hits{};
    int hit_streak{};
    int age{};
    float score{};
    int class_id{};

  private:
    void initKalmanFilter(const tracking::RectF &box);
    // Snapshots the filter as it stands after a real observation, so ORU can
    // rewind to it instead of replaying on top of prediction-only drift.
    void rememberObservationState();
    void correct(const tracking::RectF &box);
    tracking::RectF boxFromState(float cx, float cy, float s, float r) const;

    static int id_counter_;

    tracking::BoxKalmanFilter kf_;
    tracking::BoxKalmanFilter::StateVector state_at_observation_{};
    tracking::BoxKalmanFilter::StateMatrix covariance_at_observation_{};
    bool has_observation_state_{false};

    std::map<int, tracking::RectF> observations_;
    tracking::RectF last_observation_{};
    bool has_observation_{false};
    tracking::PointF velocity_{0.0f, 0.0f};
    tracking::MaskRegion last_mask_;
    int delta_t_{3};
};

} // namespace ocsort
