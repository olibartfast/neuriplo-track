//
// OCSort.cpp: OC-SORT (Observation-Centric SORT) class implementation.
//
#include "OCSort.hpp"

#include "Hungarian.hpp"

#include <cmath>
#include <opencv2/core/types.hpp> // TODO(opencv-purge part 2): only the Kalman bridge needs it

namespace ocsort {
namespace {

constexpr float kPi = 3.14159265358979323846f;

// Cost given to a pair that is already below the IoU threshold. The solver must
// assign min(rows, cols) pairs whatever the costs are, so making invalid edges
// expensive stops one of them from displacing a valid pairing elsewhere in the
// matrix; the post-assignment threshold check then discards them.
constexpr double kUnmatchableCost = 1e6;

// TODO(opencv-purge part 2): OCSortKalmanTracker still speaks cv types.
cv::Rect_<float> toTrackerBox(const tracking::RectF &box) {
    return cv::Rect_<float>(box.x, box.y, box.width, box.height);
}

tracking::RectF fromTrackerBox(const cv::Rect_<float> &box) {
    return tracking::RectF{box.x, box.y, box.width, box.height};
}

float iou(const tracking::RectF &a, const tracking::RectF &b) {
    const float intersection = tracking::intersectionArea(a, b);
    const float uni = a.area() + b.area() - intersection;
    return uni > 1e-6f ? intersection / uni : 0.0f;
}

bool isUsableBox(const tracking::RectF &box) {
    return std::isfinite(box.x) && std::isfinite(box.y) && std::isfinite(box.width) && std::isfinite(box.height) &&
           box.width > 0.0f && box.height > 0.0f;
}

tracking::PointF center(const tracking::RectF &box) { return {box.x + box.width / 2, box.y + box.height / 2}; }

} // namespace

OCSort::OCSort(int max_age, int min_hits, float iou_threshold, int delta_t, float inertia, float det_thresh,
               float mask_iou_weight)
    : max_age_(max_age), min_hits_(min_hits), iou_threshold_(iou_threshold), delta_t_(delta_t > 0 ? delta_t : 1),
      inertia_(inertia), det_thresh_(det_thresh), mask_iou_weight_(mask_iou_weight) {}

// OCM. Track i is paired with detection j by minimising
//   (1 - IoU) + inertia * (0.5 - direction_consistency) * detection_score
// where direction_consistency compares the track's direction of travel with the
// direction from its last observation to the candidate detection. It lies in
// [-0.5, 0.5], so a detection that continues the motion is favoured and one that
// contradicts it is penalised, without ever overriding IoU on its own.
void OCSort::associateWithMomentum(const std::vector<DetectionBox> &detections,
                                   const std::vector<tracking::RectF> &predictions,
                                   std::vector<int> &detection_for_track, std::vector<bool> &detection_matched) const {
    const size_t track_num = predictions.size();
    const size_t detect_num = detections.size();
    if (track_num == 0 || detect_num == 0) {
        return;
    }

    std::vector<std::vector<double>> cost_matrix(track_num, std::vector<double>(detect_num, 0.0));
    std::vector<std::vector<float>> iou_matrix(track_num, std::vector<float>(detect_num, 0.0f));

    for (size_t i = 0; i < track_num; ++i) {
        const OCSortKalmanTracker &tracker = *trackers_[i];
        // TODO(opencv-purge part 2): the tracker still exposes a cv::Point2f.
        const cv::Point2f &velocity_raw = tracker.velocityDirection();
        const tracking::PointF velocity{velocity_raw.x, velocity_raw.y};
        const bool has_direction = tracker.hasObservation() && (velocity.x != 0.0f || velocity.y != 0.0f);
        // TODO(opencv-purge part 2): lastObservation() still returns a cv box.
        const tracking::PointF previous = center(fromTrackerBox(tracker.lastObservation()));

        for (size_t j = 0; j < detect_num; ++j) {
            // With a mask weight the overlap that both the cost and the
            // threshold gate see is the blended one, so the mask can decide an
            // association that boxes alone leave ambiguous.
            iou_matrix[i][j] = tracking::blendOverlap(iou(predictions[i], detections[j].box), tracker.lastMask(),
                                                      detections[j].mask, mask_iou_weight_);

            float direction_cost = 0.0f;
            if (has_direction) {
                const tracking::PointF candidate = center(detections[j].box);
                const float dx = candidate.x - previous.x;
                const float dy = candidate.y - previous.y;
                const float norm = std::sqrt(dx * dx + dy * dy);
                if (norm > 1e-6f) {
                    float cos_angle = velocity.x * (dx / norm) + velocity.y * (dy / norm);
                    cos_angle = std::max(-1.0f, std::min(1.0f, cos_angle));
                    const float angle = std::acos(cos_angle);
                    direction_cost = (kPi / 2.0f - std::abs(angle)) / kPi;
                }
            }

            // The solver requires non-negative costs, so the reward form
            // (IoU + inertia * direction) is expressed as a distance. The
            // offset that keeps it non-negative has to be the same for every
            // entry: when there are more detections than tracks the solver
            // chooses a subset of columns, so an offset scaled by detection
            // score would quietly penalise confident detections.
            const float score = std::max(0.0f, std::min(1.0f, detections[j].score));
            cost_matrix[i][j] =
                static_cast<double>((1.0f - iou_matrix[i][j]) + inertia_ * 0.5f - inertia_ * direction_cost * score);
            if (iou_matrix[i][j] < iou_threshold_) {
                cost_matrix[i][j] = kUnmatchableCost;
            }
        }
    }

    std::vector<int> assignment;
    HungarianAlgorithm solver;
    solver.Solve(cost_matrix, assignment);

    for (size_t i = 0; i < track_num; ++i) {
        const int detection_index = assignment[i];
        if (detection_index < 0) {
            continue;
        }
        // The assignment is optimal over the whole cost matrix, so a pair may
        // still be a poor match; IoU has the final say.
        if (iou_matrix[i][static_cast<size_t>(detection_index)] < iou_threshold_) {
            continue;
        }
        detection_for_track[i] = detection_index;
        detection_matched[static_cast<size_t>(detection_index)] = true;
    }
}

// OCR. Tracks that stayed unmatched are compared against the leftover
// detections using their last real observation rather than the drifting
// prediction, which is what lets a track survive a short disappearance.
void OCSort::associateWithObservations(const std::vector<DetectionBox> &detections,
                                       std::vector<int> &detection_for_track,
                                       std::vector<bool> &detection_matched) const {
    std::vector<size_t> track_indices;
    for (size_t i = 0; i < trackers_.size(); ++i) {
        // TODO(opencv-purge part 2): lastObservation() still returns a cv box.
        if (detection_for_track[i] < 0 && trackers_[i]->hasObservation() &&
            isUsableBox(fromTrackerBox(trackers_[i]->lastObservation()))) {
            track_indices.push_back(i);
        }
    }

    std::vector<size_t> detection_indices;
    for (size_t j = 0; j < detections.size(); ++j) {
        if (!detection_matched[j]) {
            detection_indices.push_back(j);
        }
    }

    if (track_indices.empty() || detection_indices.empty()) {
        return;
    }

    std::vector<std::vector<double>> cost_matrix(track_indices.size(),
                                                 std::vector<double>(detection_indices.size(), 0.0));
    std::vector<std::vector<float>> iou_matrix(track_indices.size(),
                                               std::vector<float>(detection_indices.size(), 0.0f));

    for (size_t i = 0; i < track_indices.size(); ++i) {
        const OCSortKalmanTracker &tracker = *trackers_[track_indices[i]];
        // TODO(opencv-purge part 2): lastObservation() still returns a cv box.
        const tracking::RectF observation = fromTrackerBox(tracker.lastObservation());
        for (size_t j = 0; j < detection_indices.size(); ++j) {
            const DetectionBox &detection = detections[detection_indices[j]];
            iou_matrix[i][j] = tracking::blendOverlap(iou(observation, detection.box), tracker.lastMask(),
                                                      detection.mask, mask_iou_weight_);
            cost_matrix[i][j] =
                iou_matrix[i][j] < iou_threshold_ ? kUnmatchableCost : 1.0 - static_cast<double>(iou_matrix[i][j]);
        }
    }

    std::vector<int> assignment;
    HungarianAlgorithm solver;
    solver.Solve(cost_matrix, assignment);

    for (size_t i = 0; i < track_indices.size(); ++i) {
        const int column = assignment[i];
        if (column < 0 || iou_matrix[i][static_cast<size_t>(column)] < iou_threshold_) {
            continue;
        }
        const size_t detection_index = detection_indices[static_cast<size_t>(column)];
        detection_for_track[track_indices[i]] = static_cast<int>(detection_index);
        detection_matched[detection_index] = true;
    }
}

std::vector<TrackBox> OCSort::update(const std::vector<DetectionBox> &detections) {
    frame_count_ += 1;

    // OC-SORT associates high-confidence detections only; the rest are dropped
    // rather than used to keep a track alive.
    std::vector<DetectionBox> dets;
    dets.reserve(detections.size());
    for (const auto &detection : detections) {
        if (detection.score >= det_thresh_ && isUsableBox(detection.box)) {
            dets.push_back(detection);
        }
    }

    // Predict, dropping trackers whose state has become unusable.
    std::vector<tracking::RectF> predictions;
    predictions.reserve(trackers_.size());
    for (auto it = trackers_.begin(); it != trackers_.end();) {
        // TODO(opencv-purge part 2): predict() still returns a cv box.
        const tracking::RectF predicted = fromTrackerBox((*it)->predict());
        if (isUsableBox(predicted)) {
            predictions.push_back(predicted);
            ++it;
        } else {
            it = trackers_.erase(it);
        }
    }

    std::vector<int> detection_for_track(trackers_.size(), -1);
    std::vector<bool> detection_matched(dets.size(), false);

    associateWithMomentum(dets, predictions, detection_for_track, detection_matched);
    associateWithObservations(dets, detection_for_track, detection_matched);

    for (size_t i = 0; i < trackers_.size(); ++i) {
        if (detection_for_track[i] >= 0) {
            const DetectionBox &detection = dets[static_cast<size_t>(detection_for_track[i])];
            // TODO(opencv-purge part 2): update() still takes a cv box.
            trackers_[i]->update(toTrackerBox(detection.box), detection.score, detection.mask);
            trackers_[i]->class_id = detection.class_id;
        } else {
            trackers_[i]->markMissed();
        }
    }

    for (size_t j = 0; j < dets.size(); ++j) {
        if (!detection_matched[j]) {
            // TODO(opencv-purge part 2): the tracker constructor still takes a cv box.
            trackers_.push_back(std::make_unique<OCSortKalmanTracker>(toTrackerBox(dets[j].box), dets[j].score,
                                                                      dets[j].class_id, delta_t_, dets[j].mask));
        }
    }

    std::vector<TrackBox> output;
    for (auto it = trackers_.begin(); it != trackers_.end();) {
        OCSortKalmanTracker &tracker = **it;
        if (tracker.time_since_update < 1 && (tracker.hit_streak >= min_hits_ || frame_count_ <= min_hits_)) {
            TrackBox track;
            track.id = tracker.id + 1;
            // TODO(opencv-purge part 2): outputBox() still returns a cv box.
            track.box = fromTrackerBox(tracker.outputBox());
            track.score = tracker.score;
            track.class_id = tracker.class_id;
            output.push_back(track);
        }

        if (tracker.time_since_update > max_age_) {
            it = trackers_.erase(it);
        } else {
            ++it;
        }
    }

    return output;
}

} // namespace ocsort
