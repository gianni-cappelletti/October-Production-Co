#pragma once

#include <numbers>

namespace octob
{

// First-order 5 Hz high-pass, the same DC blocker the NAM plugin applies after
// its model: y[n] = a * (y[n-1] + x[n] - x[n-1]), a = 1 / (2 pi fc / fs + 1).
class DcBlocker
{
 public:
  static constexpr double kCutoffHz = 5.0;

  void prepare(double sampleRate)
  {
    alpha_ = static_cast<float>(1.0 / (2.0 * std::numbers::pi * kCutoffHz / sampleRate + 1.0));
    settleAt(0.0f);
  }

  // Puts the filter in the steady state it reaches after a long constant input.
  void settleAt(float constantInput)
  {
    previousInput_ = constantInput;
    previousOutput_ = 0.0f;
  }

  void process(float* samples, int numSamples)
  {
    for (int i = 0; i < numSamples; ++i)
    {
      const float input = samples[i];
      previousOutput_ = alpha_ * (previousOutput_ + input - previousInput_);
      previousInput_ = input;
      samples[i] = previousOutput_;
    }
  }

 private:
  float alpha_ = 1.0f;
  float previousInput_ = 0.0f;
  float previousOutput_ = 0.0f;
};

}  // namespace octob
