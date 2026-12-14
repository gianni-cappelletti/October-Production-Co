#include <NAM/dsp.h>
#include <NAM/get_dsp.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <numbers>
#include <string>
#include <vector>

#include "AllocationTracker.hpp"
#include "AudioAnalysis.hpp"
#include "octob-nam/NamModelLoader.hpp"
#include "octobass-core/NamProcessor.hpp"

using namespace octob;
using namespace octob::test;

namespace
{

constexpr double kModelRate = 48000.0;
constexpr int kBlockSize = 256;

const std::string kModel48k = std::string(TEST_DATA_DIR) + "/INPUT_octobass_hm2_a1.nam";
const std::string kModel44k = std::string(TEST_DATA_DIR) + "/INPUT_calibration_linear.nam";
const std::string kIdentity48k = std::string(TEST_DATA_DIR) + "/INPUT_identity_48k.nam";

void prepare(NamProcessor& processor, double sampleRate)
{
  processor.setSampleRate(sampleRate);
  processor.setMaxBlockSize(kBlockSize);
}

void load(NamProcessor& processor, const std::string& path)
{
  std::string error;
  ASSERT_TRUE(processor.loadModel(path, error)) << error;
}

std::vector<float> render(NamProcessor& processor, const std::vector<float>& input)
{
  std::vector<float> output(input.size());
  for (std::size_t pos = 0; pos < input.size(); pos += kBlockSize)
  {
    const auto n = std::min<std::size_t>(kBlockSize, input.size() - pos);
    processor.process(input.data() + pos, output.data() + pos, n);
  }
  return output;
}

std::vector<float> renderAt(double sampleRate, const std::string& model,
                            const std::vector<float>& input)
{
  NamProcessor processor;
  prepare(processor, sampleRate);
  load(processor, model);
  return render(processor, input);
}

double phaseDelaySamples(const std::vector<float>& reference, double referenceRate,
                         std::size_t referenceFrom, const std::vector<float>& delayed,
                         double delayedRate, std::size_t delayedFrom, double frequency)
{
  const double phaseLag =
      std::remainder(std::arg(toneAmplitude(reference, frequency, referenceRate, referenceFrom)) -
                         std::arg(toneAmplitude(delayed, frequency, delayedRate, delayedFrom)),
                     2.0 * std::numbers::pi);
  return phaseLag / (2.0 * std::numbers::pi * frequency) * delayedRate;
}

}  // namespace

TEST(NamSampleRateTest, ModelAtItsOwnRateRunsUnchangedWithNoLatency)
{
  const auto input = sine(1000.0, 0.3, kModelRate, 24000);
  const auto output = renderAt(kModelRate, kModel48k, input);

  NamProcessor processor;
  prepare(processor, kModelRate);
  load(processor, kModel48k);
  EXPECT_EQ(processor.getLatencySamples(), 0);

  ensureNamArchitecturesRegistered();
  auto model = nam::get_dsp(std::filesystem::path(kModel48k));
  model->ResetAndPrewarm(kModelRate, kBlockSize);
  std::vector<float> in = input;
  std::vector<float> expected(input.size());
  for (std::size_t pos = 0; pos < in.size(); pos += kBlockSize)
  {
    const int n = static_cast<int>(std::min<std::size_t>(kBlockSize, in.size() - pos));
    float* inPtr = in.data() + pos;
    float* outPtr = expected.data() + pos;
    model->process(&inPtr, &outPtr, n);
  }
  EXPECT_EQ(output, expected);
}

class NamHostRateTest : public ::testing::TestWithParam<double>
{
};

// A 48 kHz model run at another host rate must sound as it does at 48 kHz:
// the same fundamental and harmonic levels, delayed by the reported latency.
TEST_P(NamHostRateTest, SoundsAsItDoesAtTheModelsRate)
{
  const double hostRate = GetParam();
  const auto hostLength = static_cast<std::size_t>(hostRate);
  const std::size_t referenceFrom = 24000;
  const auto hostFrom = static_cast<std::size_t>(hostRate / 2);

  // Not a divisor of 48 kHz, so harmonics the model aliases internally land
  // between the true harmonics instead of on them
  constexpr double kTone = 1031.0;
  const auto reference = renderAt(kModelRate, kModel48k, sine(kTone, 0.1, kModelRate, 48000));
  NamProcessor processor;
  prepare(processor, hostRate);
  load(processor, kModel48k);
  const auto actual = render(processor, sine(kTone, 0.1, hostRate, hostLength));

  for (int harmonic = 1; harmonic <= 3; ++harmonic)
  {
    const double frequency = kTone * harmonic;
    const double expectedDb = toneLevelDb(reference, frequency, kModelRate, referenceFrom);
    if (expectedDb < -80.0)
      continue;
    EXPECT_NEAR(toneLevelDb(actual, frequency, hostRate, hostFrom), expectedDb, 0.05)
        << "harmonic " << harmonic;
  }

  constexpr double kDelayProbe = 100.0;
  const auto probeReference =
      renderAt(kModelRate, kModel48k, sine(kDelayProbe, 0.05, kModelRate, 48000));
  processor.reset();
  const auto probe = render(processor, sine(kDelayProbe, 0.05, hostRate, hostLength));
  EXPECT_NEAR(phaseDelaySamples(probeReference, kModelRate, referenceFrom, probe, hostRate,
                                hostFrom, kDelayProbe),
              processor.getLatencySamples(), 1.0);
  EXPECT_GT(processor.getLatencySamples(), 0);
}

INSTANTIATE_TEST_SUITE_P(CommonRates, NamHostRateTest,
                         ::testing::Values(22050.0, 32000.0, 44100.0, 88200.0, 96000.0, 192000.0),
                         [](const auto& info)
                         { return std::to_string(static_cast<int>(info.param)) + "Hz"; });

TEST(NamSampleRateTest, UltrasonicInputDoesNotAliasAtHighHostRates)
{
  constexpr double kHostRate = 96000.0;
  constexpr double kUltrasonicTone = 30000.0;
  const auto input = sine(kUltrasonicTone, 0.3, kHostRate, 96000);
  const auto output = renderAt(kHostRate, kIdentity48k, input);
  EXPECT_LE(toneLevelDb(output, kModelRate - kUltrasonicTone, kHostRate, 48000),
            toneLevelDb(input, kUltrasonicTone, kHostRate, 48000) - 70.0);
}

TEST(NamSampleRateTest, HarmonicsAboveHostNyquistDoNotFoldBack)
{
  constexpr double kHostRate = 44100.0;
  constexpr double kTone = 7500.0;
  const auto output = renderAt(kHostRate, kModel48k, sine(kTone, 0.3, kHostRate, 44100));
  EXPECT_LE(toneLevelDb(output, kHostRate - 3.0 * kTone, kHostRate, 22050),
            toneLevelDb(output, kTone, kHostRate, 22050) - 70.0);
}

TEST(NamSampleRateTest, LatencyFollowsTheLoadedModelsRate)
{
  NamProcessor processor;
  prepare(processor, 44100.0);
  EXPECT_EQ(processor.getLatencySamples(), 0);

  load(processor, kModel48k);
  const int resamplingLatency = processor.getLatencySamples();
  EXPECT_GT(resamplingLatency, 0);

  load(processor, kModel44k);
  EXPECT_EQ(processor.getLatencySamples(), 0);

  load(processor, kModel48k);
  EXPECT_EQ(processor.getLatencySamples(), resamplingLatency);

  processor.clearModel();
  EXPECT_EQ(processor.getLatencySamples(), 0);
}

TEST(NamSampleRateTest, SwitchedOffSlotKeepsItsLatency)
{
  NamProcessor processor;
  prepare(processor, 44100.0);
  load(processor, kModel48k);
  processor.setEnabled(false);
  processor.reset();

  const auto input = sine(440.0, 0.3, 44100.0, 8192);
  const auto output = render(processor, input);
  const auto latency = static_cast<std::size_t>(processor.getLatencySamples());
  ASSERT_GT(latency, 0u);
  for (std::size_t i = latency; i < input.size(); ++i)
    ASSERT_FLOAT_EQ(output[i], input[i - latency]) << "at sample " << i;
}

TEST(NamSampleRateTest, SwitchingOffAndOnWhileResamplingStaysAligned)
{
  NamProcessor processor;
  prepare(processor, 44100.0);
  load(processor, kIdentity48k);

  const auto input = sine(220.0, 0.3, 44100.0, 32 * kBlockSize);
  std::vector<float> output(input.size());
  for (std::size_t block = 0; block < 32; ++block)
  {
    if (block == 8)
      processor.setEnabled(false);
    if (block == 20)
      processor.setEnabled(true);
    const std::size_t pos = block * kBlockSize;
    processor.process(input.data() + pos, output.data() + pos, kBlockSize);
  }

  // The identity model and the delayed dry signal are the same sound, so the
  // fades between them must leave the delayed input untouched
  const auto latency = static_cast<std::size_t>(processor.getLatencySamples());
  ASSERT_GT(latency, 0u);
  std::vector<float> delayedInput(input.size(), 0.0f);
  std::copy(input.begin(), input.end() - static_cast<std::ptrdiff_t>(latency),
            delayedInput.begin() + static_cast<std::ptrdiff_t>(latency));
  EXPECT_LE(errorToSignalRatio(delayedInput, output, 4 * kBlockSize), 1e-4);
}

TEST(NamSampleRateTest, RendersIdenticallyAfterEveryResetWhileResampling)
{
  NamProcessor processor;
  prepare(processor, 44100.0);
  load(processor, kModel48k);
  const auto input = sine(1031.0, 0.3, 44100.0, 22050);

  processor.reset();
  const auto first = render(processor, input);
  render(processor, sine(333.0, 0.2, 44100.0, 1237));
  processor.reset();
  const auto second = render(processor, input);

  EXPECT_EQ(first, second);
}

TEST(NamSampleRateTest, ProcessDoesNotAllocateWhileResampling)
{
  if (!allocationTrackingAvailable())
    GTEST_SKIP() << "Allocation tracking needs ASan";

  for (double sampleRate : {44100.0, 96000.0})
  {
    NamProcessor processor;
    prepare(processor, sampleRate);
    load(processor, kModel48k);
    std::vector<float> block = sine(440.0, 0.3, sampleRate, kBlockSize);
    processor.process(block.data(), block.data(), kBlockSize);

    load(processor, kIdentity48k);
    resetTrackedAllocationCount();
    {
      ScopedAllocationTracking tracking;
      for (int i = 0; i < 32; ++i)
      {
        processor.setEnabled(i % 8 < 4);
        processor.process(block.data(), block.data(), kBlockSize);
        processor.process(block.data(), block.data(), kBlockSize / 3);
      }
    }
    EXPECT_EQ(trackedAllocationCount(), 0u) << "at " << sampleRate << " Hz";
  }
}
