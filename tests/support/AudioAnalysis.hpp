#pragma once

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <numbers>
#include <vector>

namespace octob::test
{

inline double errorToSignalRatio(const std::vector<float>& reference,
                                 const std::vector<float>& estimate, std::size_t from = 0)
{
  double error = 0.0;
  double energy = 0.0;
  for (std::size_t i = from; i < reference.size(); ++i)
  {
    const double difference = static_cast<double>(reference[i]) - estimate[i];
    error += difference * difference;
    energy += static_cast<double>(reference[i]) * reference[i];
  }
  return error / energy;
}

inline double rmsDb(const std::vector<float>& signal, std::size_t from = 0)
{
  double energy = 0.0;
  for (std::size_t i = from; i < signal.size(); ++i)
    energy += static_cast<double>(signal[i]) * signal[i];
  return 10.0 * std::log10(energy / static_cast<double>(signal.size() - from) + 1e-30);
}

// Lag (in samples) of `delayed` relative to `reference` that maximises their
// cross-correlation, searched over [-maxLag, maxLag].
inline int bestLag(const std::vector<float>& reference, const std::vector<float>& delayed,
                   int maxLag, std::size_t from)
{
  int best = 0;
  double bestCorrelation = -1e300;
  const auto margin = static_cast<std::size_t>(maxLag);
  for (int lag = -maxLag; lag <= maxLag; ++lag)
  {
    double correlation = 0.0;
    for (std::size_t i = std::max(from, margin); i + margin < reference.size(); ++i)
      correlation += static_cast<double>(reference[i]) *
                     delayed[static_cast<std::size_t>(static_cast<long>(i) + lag)];
    if (correlation > bestCorrelation)
    {
      bestCorrelation = correlation;
      best = lag;
    }
  }
  return best;
}

// Complex amplitude of `frequency` over signal[from, end), Hann-windowed so
// neighbouring partials leak as little as possible.
inline std::complex<double> toneAmplitude(const std::vector<float>& signal, double frequency,
                                          double sampleRate, std::size_t from)
{
  const std::size_t length = signal.size() - from;
  std::complex<double> sum{0.0, 0.0};
  double windowSum = 0.0;
  for (std::size_t n = 0; n < length; ++n)
  {
    const double window = 0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * static_cast<double>(n) /
                                               static_cast<double>(length - 1));
    const double phase =
        -2.0 * std::numbers::pi * frequency * static_cast<double>(from + n) / sampleRate;
    sum += window * signal[from + n] * std::polar(1.0, phase);
    windowSum += window;
  }
  return 2.0 * sum / windowSum;
}

inline double toneLevelDb(const std::vector<float>& signal, double frequency, double sampleRate,
                          std::size_t from)
{
  return 20.0 * std::log10(std::abs(toneAmplitude(signal, frequency, sampleRate, from)) + 1e-30);
}

inline std::vector<float> sine(double frequency, double amplitude, double sampleRate,
                               std::size_t length)
{
  std::vector<float> signal(length);
  for (std::size_t n = 0; n < length; ++n)
    signal[n] = static_cast<float>(amplitude * std::sin(2.0 * std::numbers::pi * frequency *
                                                        static_cast<double>(n) / sampleRate));
  return signal;
}

// Largest absolute second difference: a hard edge in the waveform (a click)
// shows up as a spike that a smooth signal of the same level does not have.
inline double maxSecondDifference(const std::vector<float>& signal, std::size_t from,
                                  std::size_t to)
{
  double largest = 0.0;
  for (std::size_t n = std::max<std::size_t>(from, 2); n < std::min(to, signal.size()); ++n)
    largest = std::max(
        largest, std::abs(static_cast<double>(signal[n]) - 2.0 * signal[n - 1] + signal[n - 2]));
  return largest;
}

}  // namespace octob::test
