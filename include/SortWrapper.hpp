#pragma once
#include "BaseTracker.hpp"
#include "Sort.hpp"

#include <memory>

class SortWrapper : public BaseTracker {
  private:
    std::unique_ptr<Sort> tracker_;

  public:
    explicit SortWrapper(const TrackConfig &config);
    ~SortWrapper() override;

    std::vector<TrackedObject> update(const std::vector<neuriplo_tasks::Detection> &detections,
                                      const neuriplo_tasks::Image &frame = {}) override;
};
