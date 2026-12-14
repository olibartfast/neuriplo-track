#pragma once
#include "BaseTracker.hpp"
#include "ByteTrack/BYTETracker.h"

#include <memory>

class ByteTrackWrapper : public BaseTracker {
  private:
    std::unique_ptr<byte_track::BYTETracker> tracker_;

  public:
    explicit ByteTrackWrapper(const TrackConfig &config);
    ~ByteTrackWrapper() override;

    std::vector<TrackedObject> update(const std::vector<neuriplo_tasks::Detection> &detections,
                                      const neuriplo_tasks::Image &frame = {}) override;
};
