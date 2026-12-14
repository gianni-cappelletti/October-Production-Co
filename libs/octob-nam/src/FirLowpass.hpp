#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace octob
{

// Kaiser-windowed sinc low-pass, linear phase about a centre that can be up
// to one sample later than the midpoint so a chain's total delay can be made
// whole. Taps are stored oldest-sample first.
// The delay line is stored twice so every output is one contiguous dot product.
class FirLowpass
{
 public:
  static constexpr double kPi = 3.14159265358979323846;

  void design(double passbandEdgeHz, double stopbandEdgeHz, double sampleRate,
              double stopbandAttenuationDb, double extraDelaySamples = 0.0)
  {
    const double transition = 2.0 * kPi * (stopbandEdgeHz - passbandEdgeHz) / sampleRate;
    auto numTaps =
        static_cast<int>(std::ceil((stopbandAttenuationDb - 7.95) / (2.285 * transition)));
    numTaps += 1 - numTaps % 2;
    const double beta = kaiserBeta(stopbandAttenuationDb);
    const double cutoff = 0.5 * (passbandEdgeHz + stopbandEdgeHz) / sampleRate;
    const double halfWidth = 0.5 * (numTaps - 1);
    const double centre = halfWidth - extraDelaySamples;

    taps_.assign(static_cast<size_t>(numTaps), 0.0f);
    double sum = 0.0;
    std::vector<double> coefficients(taps_.size());
    for (int n = 0; n < numTaps; ++n)
    {
      const double x = n - centre;
      const double sinc = x == 0.0 ? 2.0 * cutoff : std::sin(2.0 * kPi * cutoff * x) / (kPi * x);
      const double ratio = x / halfWidth;
      const double window = std::abs(ratio) > 1.0
                                ? 0.0
                                : besselI0(beta * std::sqrt(1.0 - ratio * ratio)) / besselI0(beta);
      coefficients[static_cast<size_t>(n)] = sinc * window;
      sum += coefficients[static_cast<size_t>(n)];
    }
    for (size_t n = 0; n < taps_.size(); ++n)
      taps_[n] = static_cast<float>(coefficients[n] / sum);

    history_.assign(2 * taps_.size(), 0.0f);
    writeIndex_ = 0;
  }

  void clear()
  {
    std::fill(history_.begin(), history_.end(), 0.0f);
    writeIndex_ = 0;
  }

  void process(float* samples, int numSamples)
  {
    const size_t length = taps_.size();
    for (int i = 0; i < numSamples; ++i)
    {
      history_[writeIndex_] = samples[i];
      history_[writeIndex_ + length] = samples[i];
      writeIndex_ = writeIndex_ + 1 == length ? 0 : writeIndex_ + 1;

      const float* newestLast = history_.data() + writeIndex_;
      float accumulator = 0.0f;
      for (size_t k = 0; k < length; ++k)
        accumulator += taps_[k] * newestLast[k];
      samples[i] = accumulator;
    }
  }

 private:
  static double kaiserBeta(double attenuationDb)
  {
    if (attenuationDb > 50.0)
      return 0.1102 * (attenuationDb - 8.7);
    if (attenuationDb >= 21.0)
      return 0.5842 * std::pow(attenuationDb - 21.0, 0.4) + 0.07886 * (attenuationDb - 21.0);
    return 0.0;
  }

  static double besselI0(double x)
  {
    double sum = 1.0;
    double term = 1.0;
    for (int k = 1; k < 64; ++k)
    {
      term *= (x / (2.0 * k)) * (x / (2.0 * k));
      sum += term;
      if (term < sum * 1e-17)
        break;
    }
    return sum;
  }

  std::vector<float> taps_;
  std::vector<float> history_;
  size_t writeIndex_ = 0;
};

}  // namespace octob
