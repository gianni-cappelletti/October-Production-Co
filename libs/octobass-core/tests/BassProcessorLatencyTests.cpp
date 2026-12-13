#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

#include "AudioAnalysis.hpp"
#include "octobass-core/BassProcessor.hpp"
#include "octobass-core/NamProcessor.hpp"

using namespace octob;
using namespace octob::test;

namespace
{

constexpr double kHostRate = 44100.0;
constexpr int kBlockSize = 256;
constexpr std::size_t kLength = 44100;
constexpr std::size_t kSettle = 8192;

const std::string kModel48k = std::string(TEST_DATA_DIR) + "/INPUT_octobass_hm2_a1.nam";
const std::string kIdentity48k = std::string(TEST_DATA_DIR) + "/INPUT_identity_48k.nam";
const std::string kIr = std::string(TEST_DATA_DIR) + "/INPUT_ir_a.wav";

void prepare(BassProcessor& processor)
{
  processor.setSampleRate(kHostRate);
  processor.setMaxBlockSize(kBlockSize);
}

void loadNam(BassProcessor& processor, NamSlot slot, const std::string& path)
{
  std::string error;
  ASSERT_TRUE(processor.loadNamModel(slot, path, error)) << error;
}

void loadIr(BassProcessor& processor)
{
  std::string error;
  ASSERT_TRUE(processor.loadImpulseResponse(kIr, error)) << error;
}

int slotResamplingLatency()
{
  NamProcessor slot;
  slot.setSampleRate(kHostRate);
  slot.setMaxBlockSize(kBlockSize);
  std::string error;
  EXPECT_TRUE(slot.loadModel(kModel48k, error)) << error;
  return slot.getLatencySamples();
}

std::vector<float> testSignal()
{
  auto signal = sine(80.0, 0.2, kHostRate, kLength);
  const auto mid = sine(700.0, 0.1, kHostRate, kLength);
  const auto high = sine(3000.0, 0.05, kHostRate, kLength);
  for (std::size_t i = 0; i < kLength; ++i)
    signal[i] += mid[i] + high[i];
  return signal;
}

std::vector<float> render(BassProcessor& processor, const std::vector<float>& input)
{
  std::vector<float> output(input.size());
  for (std::size_t pos = 0; pos < input.size(); pos += kBlockSize)
  {
    const auto n = static_cast<FrameCount>(std::min<std::size_t>(kBlockSize, input.size() - pos));
    processor.processMono(input.data() + pos, output.data() + pos, n);
  }
  return output;
}

std::vector<float> delayed(const std::vector<float>& signal, int delaySamples)
{
  std::vector<float> result(signal.size(), 0.0f);
  const auto delay = static_cast<std::ptrdiff_t>(delaySamples);
  std::copy(signal.begin(), signal.end() - delay, result.begin() + delay);
  return result;
}

}  // namespace

TEST(BassProcessorLatencyTest, LatencyAddsUpTheResamplingSlotsAndTheIr)
{
  const int slotLatency = slotResamplingLatency();
  ASSERT_GT(slotLatency, 0);

  BassProcessor irOnly;
  prepare(irOnly);
  loadIr(irOnly);
  const int irLatency = irOnly.getLatencySamples();

  BassProcessor processor;
  prepare(processor);
  loadNam(processor, NamSlot::First, kModel48k);
  EXPECT_EQ(processor.getLatencySamples(), slotLatency);
  loadNam(processor, NamSlot::Second, kModel48k);
  EXPECT_EQ(processor.getLatencySamples(), 2 * slotLatency);
  loadIr(processor);
  EXPECT_EQ(processor.getLatencySamples(), irLatency + 2 * slotLatency);

  processor.clearNamModel(NamSlot::First);
  EXPECT_EQ(processor.getLatencySamples(), irLatency + slotLatency);
}

TEST(BassProcessorLatencyTest, SwitchingASlotOffKeepsTheLatency)
{
  BassProcessor processor;
  prepare(processor);
  loadNam(processor, NamSlot::First, kModel48k);
  const int latency = processor.getLatencySamples();
  processor.setNamEnabled(NamSlot::First, false);
  EXPECT_EQ(processor.getLatencySamples(), latency);
}

struct LatencySource
{
  const char* name;
  bool resampledNam;
  bool ir;
};

class FullyDryOutputTest : public ::testing::TestWithParam<LatencySource>
{
};

TEST_P(FullyDryOutputTest, IsTheInputDelayedByTheReportedLatency)
{
  BassProcessor processor;
  prepare(processor);
  if (GetParam().resampledNam)
    loadNam(processor, NamSlot::First, kModel48k);
  if (GetParam().ir)
    loadIr(processor);
  processor.setDryWetMix(0.0f);
  processor.reset();

  const auto input = testSignal();
  const auto output = render(processor, input);
  const int latency = processor.getLatencySamples();
  ASSERT_GT(latency, 0);
  EXPECT_LE(errorToSignalRatio(delayed(input, latency), output, kSettle), 1e-10);
}

INSTANTIATE_TEST_SUITE_P(Sources, FullyDryOutputTest,
                         ::testing::Values(LatencySource{"ResampledNam", true, false},
                                           LatencySource{"ResampledNamAndIr", true, true}),
                         [](const auto& info) { return std::string(info.param.name); });

struct MixSetting
{
  const char* name;
  float dryWet;
  float highBandMix;
};

class ResampledIdentitySlotTest : public ::testing::TestWithParam<MixSetting>
{
};

// An identity model sounds like no model at all, so resampling it may only add
// the reported delay, whatever the blend controls are set to
TEST_P(ResampledIdentitySlotTest, AddsOnlyTheReportedDelay)
{
  const auto [name, dryWet, highBandMix] = GetParam();
  const auto input = testSignal();

  BassProcessor withoutModel;
  prepare(withoutModel);
  withoutModel.setDryWetMix(dryWet);
  withoutModel.setHighBandMix(highBandMix);
  withoutModel.reset();
  const auto reference = render(withoutModel, input);

  BassProcessor withIdentity;
  prepare(withIdentity);
  loadNam(withIdentity, NamSlot::First, kIdentity48k);
  withIdentity.setDryWetMix(dryWet);
  withIdentity.setHighBandMix(highBandMix);
  withIdentity.reset();
  const auto output = render(withIdentity, input);

  const int latency = withIdentity.getLatencySamples();
  ASSERT_GT(latency, 0);
  EXPECT_LE(errorToSignalRatio(delayed(reference, latency), output, kSettle), 1e-4) << name;
}

INSTANTIATE_TEST_SUITE_P(Blends, ResampledIdentitySlotTest,
                         ::testing::Values(MixSetting{"FullyWet", 1.0f, 1.0f},
                                           MixSetting{"HalfDryWet", 0.5f, 1.0f},
                                           MixSetting{"HalfHighBandMix", 1.0f, 0.5f}),
                         [](const auto& info) { return std::string(info.param.name); });
