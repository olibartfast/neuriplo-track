//
// Sort.cpp: SORT(Simple Online and Realtime Tracking) Class Implementation
//
#include "Sort.hpp"

#include <cfloat>
#include <cmath>
#include <utility>

// Computes IOU between two bounding boxes
double get_iou(tracking::RectF bb_test, tracking::RectF bb_gt) {
    float in = tracking::intersectionArea(bb_test, bb_gt);
    float un = bb_test.area() + bb_gt.area() - in;

    if (un < DBL_EPSILON)
        return 0;

    return (double)(in / un);
}

// Update the state vector with observed bounding box.
std::vector<TrackingBox> Sort::update(const std::vector<TrackingBox> &detect_frame_data) {
    m_frame_count += 1;

    if (m_trackers.size() == 0) { // the first frame met
        // initialize kalman trackers using first detections.
        for (unsigned int i = 0; i < detect_frame_data.size(); i++) {
            KalmanTracker track = KalmanTracker(detect_frame_data[i].box);
            m_trackers.push_back(track);
        }
        return std::vector<TrackingBox>{};
    }

    ///////////////////////////////////////
    // 1. get predicted locations from existing trackers.
    std::vector<tracking::RectF> predicted_boxes;
    for (auto it = m_trackers.begin(); it != m_trackers.end();) {
        const tracking::RectF pBox = (*it).predict();
        // Check for valid box (non-negative coordinates and finite dimensions)
        if (pBox.x >= 0 && pBox.y >= 0 && pBox.width > 0 && pBox.height > 0 && !std::isnan(pBox.x) &&
            !std::isnan(pBox.y) && !std::isnan(pBox.width) && !std::isnan(pBox.height)) {
            predicted_boxes.push_back(pBox);
            it++;
        } else {
            it = m_trackers.erase(it);
        }
    }

    ///////////////////////////////////////
    // 2. associate detections to tracked object (both represented as bounding boxes)
    unsigned int track_num = predicted_boxes.size();
    unsigned int detect_num = detect_frame_data.size();

    if (track_num == 0) {
        // No active trackers left, bootstrap from current detections
        for (unsigned int i = 0; i < detect_num; ++i) {
            m_trackers.push_back(KalmanTracker(detect_frame_data[i].box));
        }
        return std::vector<TrackingBox>{};
    }

    if (detect_num == 0) {
        // No detections this frame, just age existing trackers and drop stale ones
        m_tracking_output.clear();
        for (auto it = m_trackers.begin(); it != m_trackers.end();) {
            if ((*it).m_time_since_update > m_max_age) {
                it = m_trackers.erase(it);
            } else {
                if (((*it).m_time_since_update < 1) &&
                    ((*it).m_hit_streak >= m_min_hits || m_frame_count <= m_min_hits)) {
                    TrackingBox output;
                    output.box = (*it).get_state();
                    output.id = (*it).m_id + 1;
                    m_tracking_output.push_back(output);
                }
                ++it;
            }
        }
        return m_tracking_output;
    }

    std::vector<std::vector<double>> iou_matrix;
    iou_matrix.resize(track_num, std::vector<double>(detect_num, 0));

    for (unsigned int i = 0; i < track_num; i++) { // compute iou matrix as a distance matrix
        for (unsigned int j = 0; j < detect_num; j++) {
            // use 1-iou because the hungarian algorithm computes a minimum-cost assignment.
            iou_matrix[i][j] = 1 - get_iou(predicted_boxes[i], detect_frame_data[j].box);
        }
    }

    // solve the assignment problem using hungarian algorithm.
    // the resulting assignment is [track(prediction) : detection], with len=preNum
    std::vector<int> assignment;
    HungarianAlgorithm HungAlgo;
    HungAlgo.Solve(iou_matrix, assignment);

    // find matches, unmatched_detections and unmatched_predictions
    std::set<int> unmatched_detections;
    std::set<int> unmatched_trajectories;
    std::set<int> all_items;
    std::set<int> matched_items;

    if (detect_num > track_num) { // there are unmatched detections
        for (unsigned int n = 0; n < detect_num; n++)
            all_items.insert(n);

        for (unsigned int i = 0; i < track_num; ++i)
            matched_items.insert(assignment[i]);

        std::set_difference(all_items.begin(), all_items.end(), matched_items.begin(), matched_items.end(),
                            std::insert_iterator<std::set<int>>(unmatched_detections, unmatched_detections.begin()));
    } else if (detect_num < track_num) { // there are unmatched trajectory/predictions
        for (unsigned int i = 0; i < track_num; ++i)
            if (assignment[i] == -1) // unassigned label will be set as -1 in the assignment algorithm
                unmatched_trajectories.insert(i);
    }

    // filter out matched with low IOU
    std::vector<std::pair<int, int>> matched_pairs;
    for (unsigned int i = 0; i < track_num; ++i) {
        if (assignment[i] == -1) { // pass over invalid values
            continue;
        }
        if (1 - iou_matrix[i][assignment[i]] < m_iou_threshold) {
            unmatched_trajectories.insert(i);
            unmatched_detections.insert(assignment[i]);
        } else
            matched_pairs.emplace_back(static_cast<int>(i), assignment[i]);
    }

    ///////////////////////////////////////
    // 3. updating trackers
    // update matched trackers with assigned detections.
    // each prediction is corresponding to a tracker
    int detect_index, track_index;
    for (unsigned int i = 0; i < matched_pairs.size(); i++) {
        track_index = matched_pairs[i].first;
        detect_index = matched_pairs[i].second;
        m_trackers[track_index].update(detect_frame_data[detect_index].box);
    }

    // create and initialise new trackers for unmatched detections
    for (auto unmatched_det_index : unmatched_detections) {
        KalmanTracker tracker = KalmanTracker(detect_frame_data[unmatched_det_index].box);
        m_trackers.push_back(tracker);
    }

    // get trackers' output
    m_tracking_output.clear();
    for (auto it = m_trackers.begin(); it != m_trackers.end();) {
        if (((*it).m_time_since_update < 1) && ((*it).m_hit_streak >= m_min_hits || m_frame_count <= m_min_hits)) {
            TrackingBox output;
            output.box = (*it).get_state();
            output.id = (*it).m_id + 1;
            m_tracking_output.push_back(output);
        }

        // remove dead tracklet
        if ((*it).m_time_since_update > m_max_age) {
            it = m_trackers.erase(it);
        } else {
            it++;
        }
    }
    return m_tracking_output;
}
