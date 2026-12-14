#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "AudioAnalysis.hpp"
#include "DiscreteReference.hpp"
#include "PluginProcessor.h"
#include "octocrunch-core/CrunchProcessor.hpp"

using namespace octob::test;

namespace
{

constexpr int kBlockSize = 512;

juce::AudioProcessor::BusesLayout layoutOf(const juce::AudioChannelSet& input,
                                           const juce::AudioChannelSet& output)
{
  juce::AudioProcessor::BusesLayout layout;
  layout.inputBuses.add(input);
  layout.outputBuses.add(output);
  return layout;
}

void setParameter(OctoCrunchProcessor& processor, const char* id, float value)
{
  auto* parameter = processor.getAPVTS().getParameter(id);
  ASSERT_NE(parameter, nullptr) << id;
  parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
}

float parameterValue(OctoCrunchProcessor& processor, const char* id)
{
  const auto* value = processor.getAPVTS().getRawParameterValue(id);
  return value != nullptr ? value->load() : std::numeric_limits<float>::quiet_NaN();
}

void setGain(OctoCrunchProcessor& processor, float gain)
{
  setParameter(processor, OctoCrunchProcessor::kGainId, gain);
}

float gainOf(OctoCrunchProcessor& processor)
{
  return parameterValue(processor, OctoCrunchProcessor::kGainId);
}

void prepare(OctoCrunchProcessor& processor, double sampleRate, int numChannels)
{
  const auto set =
      numChannels == 1 ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo();
  ASSERT_TRUE(processor.setBusesLayout(layoutOf(set, set)));
  processor.prepareToPlay(sampleRate, kBlockSize);
}

std::vector<std::vector<float>> renderThroughPlugin(OctoCrunchProcessor& processor,
                                                    const std::vector<std::vector<float>>& input)
{
  const int numChannels = static_cast<int>(input.size());
  const int numFrames = static_cast<int>(input.front().size());
  juce::AudioBuffer<float> block(numChannels, kBlockSize);
  juce::MidiBuffer midi;
  std::vector<std::vector<float>> output(input.size(), std::vector<float>(input.front().size()));
  for (int pos = 0; pos < numFrames; pos += kBlockSize)
  {
    const int n = std::min(kBlockSize, numFrames - pos);
    block.setSize(numChannels, n, false, false, true);
    for (int ch = 0; ch < numChannels; ++ch)
      block.copyFrom(ch, 0, input[static_cast<std::size_t>(ch)].data() + pos, n);
    processor.processBlock(block, midi);
    for (int ch = 0; ch < numChannels; ++ch)
      std::copy_n(block.getReadPointer(ch), n, output[static_cast<std::size_t>(ch)].begin() + pos);
  }
  return output;
}

std::vector<float> withSettingOneMakeup(int setting, std::vector<float> discrete)
{
  if (setting == 1)
  {
    const float makeup = std::pow(10.0f, octob::kCrunchSettingOneMakeupDb / 20.0f);
    for (auto& sample : discrete)
      sample *= makeup;
  }
  return discrete;
}

std::vector<std::vector<float>> renderCore(float gain, bool autoLevel,
                                           const std::vector<std::vector<float>>& input)
{
  octob::CrunchProcessor reference(shippedModelJson());
  reference.prepare(kModelRate, kBlockSize, 2);
  reference.setGain(gain);
  reference.setAutoLevel(autoLevel);
  reference.reset();
  auto output = input;
  const auto length = input.front().size();
  for (std::size_t pos = 0; pos < length; pos += kBlockSize)
  {
    const int n = static_cast<int>(std::min<std::size_t>(kBlockSize, length - pos));
    float* channels[2] = {output[0].data() + pos, output[1].data() + pos};
    reference.process(channels, 2, n);
  }
  return output;
}

}  // namespace

TEST(OctoCrunchProcessorTest, AutoLevelIsOnByDefault)
{
  OctoCrunchProcessor processor;
  auto* parameter = processor.getAPVTS().getParameter(OctoCrunchProcessor::kAutoLevelId);
  ASSERT_NE(parameter, nullptr);
  EXPECT_EQ(parameter->getName(32), "Auto Level");
  EXPECT_FLOAT_EQ(parameter->getDefaultValue(), 1.0f);
  EXPECT_FLOAT_EQ(parameterValue(processor, OctoCrunchProcessor::kAutoLevelId), 1.0f);
  EXPECT_EQ(parameter->getText(1.0f, 16), "On");
  EXPECT_EQ(parameter->getText(0.0f, 16), "Off");
}

TEST(OctoCrunchProcessorTest, AutoLevelSurvivesASaveAndReload)
{
  juce::MemoryBlock state;
  {
    OctoCrunchProcessor processor;
    setParameter(processor, OctoCrunchProcessor::kAutoLevelId, 0.0f);
    processor.getStateInformation(state);
  }
  OctoCrunchProcessor restored;
  restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
  EXPECT_FLOAT_EQ(parameterValue(restored, OctoCrunchProcessor::kAutoLevelId), 0.0f);
}

TEST(OctoCrunchProcessorTest, AppliesAutoLevelToEveryChannel)
{
  const auto stimulus = loadStimulus();
  const std::vector<std::vector<float>> input(2, stimulus);
  for (const bool autoLevel : {true, false})
  {
    const auto expected = renderCore(8.0f, autoLevel, input);
    OctoCrunchProcessor processor;
    prepare(processor, kModelRate, 2);
    setGain(processor, 8.0f);
    setParameter(processor, OctoCrunchProcessor::kAutoLevelId, autoLevel ? 1.0f : 0.0f);
    processor.reset();
    const auto output = renderThroughPlugin(processor, input);
    for (std::size_t ch = 0; ch < 2; ++ch)
      EXPECT_LE(errorToSignalRatio(expected[ch], output[ch], 0), 1e-10)
          << "channel " << ch << (autoLevel ? ", Auto Level on" : ", Auto Level off");
  }
}

TEST(OctoCrunchProcessorTest, IsNamedOctoCRUNCH)
{
  OctoCrunchProcessor processor;
  EXPECT_EQ(processor.getName(), "OctoCRUNCH");
  EXPECT_TRUE(processor.hasEditor());
  EXPECT_FALSE(processor.acceptsMidi());
  EXPECT_FALSE(processor.producesMidi());
}

TEST(OctoCrunchProcessorTest, GainParameterSpansOneToTenAndDefaultsToTwo)
{
  OctoCrunchProcessor processor;
  auto* parameter = dynamic_cast<juce::RangedAudioParameter*>(
      processor.getAPVTS().getParameter(OctoCrunchProcessor::kGainId));
  ASSERT_NE(parameter, nullptr);

  EXPECT_EQ(parameter->getName(32), "Gain");
  EXPECT_FLOAT_EQ(parameter->getNormalisableRange().start, 1.0f);
  EXPECT_FLOAT_EQ(parameter->getNormalisableRange().end, 10.0f);
  EXPECT_FLOAT_EQ(parameter->convertFrom0to1(parameter->getDefaultValue()), 2.0f);
  EXPECT_FLOAT_EQ(gainOf(processor), 2.0f);
}

TEST(OctoCrunchProcessorTest, GainIsAutomatableAndReadsAsANumber)
{
  OctoCrunchProcessor processor;
  auto* parameter = processor.getAPVTS().getParameter(OctoCrunchProcessor::kGainId);
  ASSERT_NE(parameter, nullptr);

  EXPECT_TRUE(parameter->isAutomatable());
  EXPECT_EQ(parameter->getText(parameter->convertTo0to1(7.5f), 16), "7.5");
  EXPECT_FLOAT_EQ(parameter->convertFrom0to1(parameter->getValueForText("4.2")), 4.2f);
}

class TrimParameterTest : public ::testing::TestWithParam<std::pair<const char*, const char*>>
{
};

TEST_P(TrimParameterTest, SpansPlusMinus24DbAndDefaultsToZero)
{
  const auto [id, name] = GetParam();
  OctoCrunchProcessor processor;
  auto* parameter =
      dynamic_cast<juce::RangedAudioParameter*>(processor.getAPVTS().getParameter(id));
  ASSERT_NE(parameter, nullptr);

  EXPECT_EQ(parameter->getName(32), name);
  EXPECT_FLOAT_EQ(parameter->getNormalisableRange().start, -24.0f);
  EXPECT_FLOAT_EQ(parameter->getNormalisableRange().end, 24.0f);
  EXPECT_FLOAT_EQ(parameter->getNormalisableRange().interval, 0.1f);
  EXPECT_FLOAT_EQ(parameter->convertFrom0to1(parameter->getDefaultValue()), 0.0f);
  EXPECT_TRUE(parameter->isAutomatable());
}

TEST_P(TrimParameterTest, ReadsInDecibels)
{
  const auto [id, name] = GetParam();
  OctoCrunchProcessor processor;
  auto* parameter = processor.getAPVTS().getParameter(id);
  ASSERT_NE(parameter, nullptr);

  EXPECT_EQ(parameter->getText(parameter->convertTo0to1(0.0f), 16), "0.0 dB");
  EXPECT_EQ(parameter->getText(parameter->convertTo0to1(6.5f), 16), "+6.5 dB");
  EXPECT_EQ(parameter->getText(parameter->convertTo0to1(-12.0f), 16), "-12.0 dB");
  EXPECT_NEAR(parameter->convertFrom0to1(parameter->getValueForText("-3.5 dB")), -3.5f, 1e-4f);
}

TEST_P(TrimParameterTest, SurvivesASaveAndReload)
{
  const auto [id, name] = GetParam();
  juce::MemoryBlock state;
  {
    OctoCrunchProcessor processor;
    setParameter(processor, id, -7.4f);
    processor.getStateInformation(state);
  }
  OctoCrunchProcessor restored;
  restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
  EXPECT_NEAR(parameterValue(restored, id), -7.4f, 1e-4f);
}

INSTANTIATE_TEST_SUITE_P(
    InputAndOutput, TrimParameterTest,
    ::testing::Values(std::pair{OctoCrunchProcessor::kInputTrimId, "Input Trim"},
                      std::pair{OctoCrunchProcessor::kOutputTrimId, "Output Trim"}),
    [](const auto& info) { return std::string(info.param.first); });

TEST(OctoCrunchProcessorTest, AcceptsMatchingMonoOrStereoOnly)
{
  OctoCrunchProcessor processor;
  const auto mono = juce::AudioChannelSet::mono();
  const auto stereo = juce::AudioChannelSet::stereo();

  EXPECT_TRUE(processor.checkBusesLayoutSupported(layoutOf(mono, mono)));
  EXPECT_TRUE(processor.checkBusesLayoutSupported(layoutOf(stereo, stereo)));
  EXPECT_FALSE(processor.checkBusesLayoutSupported(layoutOf(mono, stereo)));
  EXPECT_FALSE(processor.checkBusesLayoutSupported(layoutOf(stereo, mono)));
  EXPECT_FALSE(processor.checkBusesLayoutSupported(
      layoutOf(juce::AudioChannelSet::create5point1(), juce::AudioChannelSet::create5point1())));
}

TEST(OctoCrunchProcessorTest, ReportsTheResamplingLatencyToTheHost)
{
  for (const double sampleRate : {44100.0, 48000.0, 96000.0})
  {
    OctoCrunchProcessor processor;
    prepare(processor, sampleRate, 2);

    octob::CrunchProcessor reference(shippedModelJson());
    reference.prepare(sampleRate, kBlockSize, 2);
    EXPECT_EQ(processor.getLatencySamples(), reference.getLatencySamples())
        << "at " << sampleRate << " Hz";
  }
}

TEST(OctoCrunchProcessorTest, GainSurvivesASaveAndReload)
{
  juce::MemoryBlock state;
  {
    OctoCrunchProcessor processor;
    setGain(processor, 7.3f);
    processor.getStateInformation(state);
  }
  OctoCrunchProcessor restored;
  restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
  EXPECT_NEAR(gainOf(restored), 7.3f, 1e-4f);
}

TEST(OctoCrunchProcessorTest, IgnoresCorruptState)
{
  OctoCrunchProcessor processor;
  setGain(processor, 4.0f);
  const char garbage[] = "not a plugin state";
  processor.setStateInformation(garbage, sizeof(garbage));
  EXPECT_FLOAT_EQ(gainOf(processor), 4.0f);
}

struct ChannelCase
{
  int setting;
  int numChannels;
};

class PluginMatchesDiscreteCaptureTest : public ::testing::TestWithParam<ChannelCase>
{
};

TEST_P(PluginMatchesDiscreteCaptureTest, IntegerKnobPositionMatchesItsDiscreteModel)
{
  const auto [setting, numChannels] = GetParam();
  const auto stimulus = loadStimulus();
  const auto expected = withSettingOneMakeup(setting, renderDiscrete(setting, stimulus));

  OctoCrunchProcessor processor;
  prepare(processor, kModelRate, numChannels);
  setGain(processor, static_cast<float>(setting));
  setParameter(processor, OctoCrunchProcessor::kAutoLevelId, 0.0f);
  processor.reset();

  std::vector<std::vector<float>> input(static_cast<std::size_t>(numChannels), stimulus);
  if (numChannels == 2)
    std::reverse(input[1].begin(), input[1].end());
  const auto output = renderThroughPlugin(processor, input);

  const auto& left = output.front();
  EXPECT_LE(errorToSignalRatio(expected, left, kSettle),
            kMaxEsrVsDiscrete[static_cast<std::size_t>(setting)]);
  EXPECT_NEAR(rmsDb(left, kSettle), rmsDb(expected, kSettle), kMaxLevelDifferenceDb);
  EXPECT_EQ(bestLag(expected, left, 32, kSettle), 0);

  if (numChannels == 2)
  {
    const auto expectedRight = withSettingOneMakeup(setting, renderDiscrete(setting, input[1]));
    EXPECT_LE(errorToSignalRatio(expectedRight, output[1], kSettle),
              kMaxEsrVsDiscrete[static_cast<std::size_t>(setting)]);
  }
}

INSTANTIATE_TEST_SUITE_P(AllSettings, PluginMatchesDiscreteCaptureTest,
                         ::testing::Values(ChannelCase{1, 1}, ChannelCase{2, 1}, ChannelCase{3, 1},
                                           ChannelCase{4, 1}, ChannelCase{5, 1}, ChannelCase{6, 1},
                                           ChannelCase{7, 1}, ChannelCase{8, 1}, ChannelCase{9, 1},
                                           ChannelCase{10, 1}, ChannelCase{1, 2}, ChannelCase{2, 2},
                                           ChannelCase{6, 2}, ChannelCase{10, 2}),
                         [](const auto& info)
                         {
                           return "G" + std::to_string(info.param.setting) +
                                  (info.param.numChannels == 1 ? "_mono" : "_stereo");
                         });

TEST(OctoCrunchProcessorTest, AutomationIsFollowedWithinABlock)
{
  const auto stimulus = loadStimulus();
  const std::vector<std::vector<float>> input{
      std::vector<float>(stimulus.begin(), stimulus.begin() + 4 * kBlockSize)};

  OctoCrunchProcessor processor;
  prepare(processor, kModelRate, 1);
  setGain(processor, 1.0f);
  setParameter(processor, OctoCrunchProcessor::kAutoLevelId, 0.0f);
  processor.reset();
  const auto quiet = renderThroughPlugin(processor, input).front();

  setGain(processor, 10.0f);
  const auto loud = renderThroughPlugin(processor, input).front();

  const std::size_t afterRamp = static_cast<std::size_t>(3 * kBlockSize);
  EXPECT_GT(rmsDb(loud, afterRamp), rmsDb(quiet, afterRamp) + 6.0);
}

TEST(OctoCrunchProcessorTest, AppliesBothTrimsToEveryChannel)
{
  const auto stimulus = loadStimulus();
  const std::vector<std::vector<float>> input(2, stimulus);

  octob::CrunchProcessor reference(shippedModelJson());
  reference.prepare(kModelRate, kBlockSize, 2);
  reference.setGain(5.0f);
  reference.setInputTrimDb(4.5f);
  reference.setOutputTrimDb(-9.0f);
  reference.reset();
  auto expected = input;
  for (std::size_t pos = 0; pos < stimulus.size(); pos += kBlockSize)
  {
    const int n = static_cast<int>(std::min<std::size_t>(kBlockSize, stimulus.size() - pos));
    float* channels[2] = {expected[0].data() + pos, expected[1].data() + pos};
    reference.process(channels, 2, n);
  }

  OctoCrunchProcessor processor;
  prepare(processor, kModelRate, 2);
  setGain(processor, 5.0f);
  setParameter(processor, OctoCrunchProcessor::kInputTrimId, 4.5f);
  setParameter(processor, OctoCrunchProcessor::kOutputTrimId, -9.0f);
  processor.reset();
  const auto output = renderThroughPlugin(processor, input);

  for (std::size_t ch = 0; ch < 2; ++ch)
    EXPECT_LE(errorToSignalRatio(expected[ch], output[ch], 0), 1e-10) << "channel " << ch;
}

TEST(OctoCrunchProcessorTest, SilenceInGivesSilenceOut)
{
  OctoCrunchProcessor processor;
  prepare(processor, 44100.0, 2);
  setGain(processor, 10.0f);
  processor.reset();

  const std::vector<std::vector<float>> silence(2, std::vector<float>(44100, 0.0f));
  const auto output = renderThroughPlugin(processor, silence);
  for (const auto& channel : output)
    EXPECT_LT(rmsDb(channel, 22050), -90.0);
}
