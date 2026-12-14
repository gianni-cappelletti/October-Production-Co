#pragma once

#include <array>
#include <cstddef>
#include <string>
#include <vector>

namespace octob::test
{

inline constexpr double kModelRate = 48000.0;
// Longer than the model's receptive field (~4.1k samples) plus the gain ramp
inline constexpr std::size_t kSettle = 8192;

// Maximum ESR between the knob-conditioned model at an integer setting and the
// discrete capture model of that setting: the larger of the values measured
// with the shipped model on the stimulus and the reversed stimulus, plus 25%.
inline constexpr std::array<double, 11> kMaxEsrVsDiscrete = {
    0.0, 0.017, 0.021, 0.016, 0.016, 0.023, 0.017, 0.017, 0.023, 0.031, 0.021};
inline constexpr double kMaxLevelDifferenceDb = 0.5;

std::string readFile(const std::string& path);
const std::string& shippedModelJson();
std::string discreteModelPath(int setting);

// 4 s, 48 kHz mono: bass DI followed by a guitar amp output
std::vector<float> loadStimulus();

// The discrete capture model of one setting at 48 kHz, followed by the same DC
// blocker the plugin applies after its model.
std::vector<float> renderDiscrete(int setting, const std::vector<float>& input);

}  // namespace octob::test
