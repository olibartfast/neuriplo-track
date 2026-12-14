//
// KalmanFilter.hpp: the constant-velocity box filter shared by SORT and OC-SORT.
//
// Both trackers estimate the state [cx, cy, s, r, dcx, dcy, ds] from
// measurements [cx, cy, s, r]. This used to be cv::KalmanFilter; the model is
// implemented here so the trackers' motion prediction does not pull OpenCV into
// a library whose headers are meant to stay imaging-free. The matrices, noise
// levels and float precision match the previous configuration, so track output
// is unchanged.
//
#pragma once
#include <eigen3/Eigen/Core>
#include <eigen3/Eigen/LU>

namespace tracking {

class BoxKalmanFilter {
  public:
    static constexpr int kStateDimensions = 7;
    static constexpr int kMeasurementDimensions = 4;

    using StateVector = Eigen::Matrix<float, kStateDimensions, 1>;
    using MeasurementVector = Eigen::Matrix<float, kMeasurementDimensions, 1>;
    using StateMatrix = Eigen::Matrix<float, kStateDimensions, kStateDimensions>;
    using MeasurementMatrix = Eigen::Matrix<float, kMeasurementDimensions, kStateDimensions>;
    using MeasurementCovariance = Eigen::Matrix<float, kMeasurementDimensions, kMeasurementDimensions>;
    using GainMatrix = Eigen::Matrix<float, kStateDimensions, kMeasurementDimensions>;

    // Identity posterior covariance and the process/measurement noise SORT and
    // OC-SORT have always used.
    BoxKalmanFilter();

    // Sets the posterior state without touching the covariance.
    void setState(const StateVector &state) noexcept { state_ = state; }

    // Restores a posterior state and covariance captured earlier. OC-SORT's
    // observation-centric re-update rewinds the filter with these.
    void restore(const StateVector &state, const StateMatrix &covariance) noexcept {
        state_ = state;
        covariance_ = covariance;
    }

    // Advances the state one frame and returns it. Unlike cv::KalmanFilter,
    // which kept a separate prior and left statePost stale until correct(),
    // this single-state filter overwrites the posterior with the prediction.
    // No caller reads state() between a predict-only step and the next
    // correction, so track output is unaffected.
    StateVector predict();

    // Folds a measurement into the current prior.
    void correct(const MeasurementVector &measurement);

    [[nodiscard]] const StateVector &state() const noexcept { return state_; }
    [[nodiscard]] const StateMatrix &errorCovariance() const noexcept { return covariance_; }

  private:
    StateMatrix transition_;
    MeasurementMatrix measurement_;
    StateMatrix process_noise_;
    MeasurementCovariance measurement_noise_;
    StateVector state_;
    StateMatrix covariance_;
};

inline BoxKalmanFilter::BoxKalmanFilter()
    : transition_(StateMatrix::Identity()), measurement_(MeasurementMatrix::Zero()),
      process_noise_(StateMatrix::Identity() * 1e-2f), measurement_noise_(MeasurementCovariance::Identity() * 1e-1f),
      state_(StateVector::Zero()), covariance_(StateMatrix::Identity()) {
    // Constant velocity on centre and scale; the aspect ratio has no velocity.
    transition_(0, 4) = 1.0f;
    transition_(1, 5) = 1.0f;
    transition_(2, 6) = 1.0f;
    measurement_.leftCols<kMeasurementDimensions>().setIdentity();
}

inline BoxKalmanFilter::StateVector BoxKalmanFilter::predict() {
    state_ = transition_ * state_;
    covariance_ = transition_ * covariance_ * transition_.transpose() + process_noise_;
    return state_;
}

inline void BoxKalmanFilter::correct(const MeasurementVector &measurement) {
    const GainMatrix covariance_times_measurement = covariance_ * measurement_.transpose();
    const MeasurementCovariance innovation_covariance =
        measurement_ * covariance_times_measurement + measurement_noise_;
    const GainMatrix gain = covariance_times_measurement * innovation_covariance.inverse();

    state_ += gain * (measurement - measurement_ * state_);
    covariance_ -= gain * (measurement_ * covariance_);
}

} // namespace tracking
