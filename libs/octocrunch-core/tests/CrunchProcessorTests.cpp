#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

#include "AllocationTracker.hpp"
#include "AudioAnalysis.hpp"
#include "DiscreteReference.hpp"
#include "octob-nam/NamModelLoader.hpp"
#include "octocrunch-core/CrunchProcessor.hpp"

using namespace octob;
using namespace octob::test;

namespace
{

constexpr int kBlockSize = 256;

const std::string& shippedModel()
{
  return shippedModelJson();
}

std::vector<float> render(CrunchProcessor& processor, const std::vector<float>& input)
{
  std::vector<float> buffer = input;
  for (std::size_t pos = 0; pos < buffer.size(); pos += kBlockSize)
  {
    float* channel = buffer.data() + pos;
    processor.process(&channel, 1,
                      static_cast<int>(std::min<std::size_t>(kBlockSize, buffer.size() - pos)));
  }
  return buffer;
}

std::vector<float> renderAtGain(float gain, const std::vector<float>& input,
                                double sampleRate = kModelRate, bool autoLevel = false)
{
  CrunchProcessor processor(shippedModel());
  processor.prepare(sampleRate, kBlockSize, 1);
  processor.setGain(gain);
  processor.setAutoLevel(autoLevel);
  processor.reset();
  return render(processor, input);
}

std::vector<float> renderWithAutoLevel(float gain, const std::vector<float>& input)
{
  return renderAtGain(gain, input, kModelRate, true);
}

std::vector<float> renderWithTrims(float inputTrimDb, float outputTrimDb,
                                   const std::vector<float>& input)
{
  CrunchProcessor processor(shippedModel());
  processor.prepare(kModelRate, kBlockSize, 1);
  processor.setGain(4.0f);
  processor.setAutoLevel(false);
  processor.setInputTrimDb(inputTrimDb);
  processor.setOutputTrimDb(outputTrimDb);
  processor.reset();
  return render(processor, input);
}

std::string withoutLoudnessTable(const std::string& modelJson)
{
  const std::string key = "\"loudness_db\": [";
  const auto start = modelJson.find(key);
  if (start == std::string::npos)
    return modelJson;
  const auto end = modelJson.find(']', start);
  return modelJson.substr(0, start) + "\"unused\": [" + modelJson.substr(end);
}

std::vector<float> scaled(const std::vector<float>& signal, float decibels)
{
  const float gain = std::pow(10.0f, decibels / 20.0f);
  std::vector<float> result(signal.size());
  std::transform(signal.begin(), signal.end(), result.begin(),
                 [gain](float sample) { return sample * gain; });
  return result;
}

}  // namespace

TEST(CrunchModelTest, ShippedModelTakesAudioAndKnobAt48k)
{
  ensureNamArchitecturesRegistered();
  const auto model = loadNamModelFromJson(shippedModel());
  EXPECT_EQ(model->NumInputChannels(), 2);
  EXPECT_EQ(model->NumOutputChannels(), 1);
  EXPECT_DOUBLE_EQ(model->GetExpectedSampleRate(), kModelRate);
}

TEST(CrunchProcessorTest, RejectsModelWithoutKnobInput)
{
  const std::string singleInputModel = readFile(discreteModelPath(5));
  EXPECT_ANY_THROW(CrunchProcessor processor(singleInputModel));
}

TEST(CrunchProcessorTest, RejectsMalformedModel)
{
  EXPECT_ANY_THROW(CrunchProcessor processor("{ not a model"));
}

TEST(CrunchProcessorTest, DefaultsToGainTwo)
{
  CrunchProcessor processor(shippedModel());
  EXPECT_FLOAT_EQ(processor.getGain(), 2.0f);
}

TEST(CrunchProcessorTest, ClampsGainToKnobRange)
{
  CrunchProcessor processor(shippedModel());
  processor.setGain(0.0f);
  EXPECT_FLOAT_EQ(processor.getGain(), kCrunchGainMin);
  processor.setGain(12.0f);
  EXPECT_FLOAT_EQ(processor.getGain(), kCrunchGainMax);
}

TEST(CrunchProcessorTest, TrimsDefaultToZeroDb)
{
  CrunchProcessor processor(shippedModel());
  EXPECT_FLOAT_EQ(processor.getInputTrimDb(), 0.0f);
  EXPECT_FLOAT_EQ(processor.getOutputTrimDb(), 0.0f);
}

TEST(CrunchProcessorTest, ClampsTrimsToPlusMinus24Db)
{
  CrunchProcessor processor(shippedModel());
  processor.setInputTrimDb(-30.0f);
  processor.setOutputTrimDb(30.0f);
  EXPECT_FLOAT_EQ(processor.getInputTrimDb(), kCrunchTrimMinDb);
  EXPECT_FLOAT_EQ(processor.getOutputTrimDb(), kCrunchTrimMaxDb);
  EXPECT_FLOAT_EQ(kCrunchTrimMinDb, -24.0f);
  EXPECT_FLOAT_EQ(kCrunchTrimMaxDb, 24.0f);
}

TEST(CrunchProcessorTest, InputTrimDrivesTheModelLikeALouderInput)
{
  const auto input = loadStimulus();
  for (const float trimDb : {-12.0f, 6.0f})
  {
    const auto trimmed = renderWithTrims(trimDb, 0.0f, input);
    const auto louderInput = renderWithTrims(0.0f, 0.0f, scaled(input, trimDb));
    EXPECT_LE(errorToSignalRatio(louderInput, trimmed, 0), 1e-10) << trimDb << " dB";
  }
}

TEST(CrunchProcessorTest, OutputTrimIsACleanGainAfterTheModel)
{
  const auto input = loadStimulus();
  const auto untrimmed = renderWithTrims(0.0f, 0.0f, input);
  for (const float trimDb : {-18.0f, 9.5f})
  {
    const auto trimmed = renderWithTrims(0.0f, trimDb, input);
    EXPECT_LE(errorToSignalRatio(scaled(untrimmed, trimDb), trimmed, 0), 1e-10) << trimDb << " dB";
  }
}

TEST(CrunchProcessorTest, TrimJumpsDoNotClick)
{
  const auto input = sine(220.0, 0.1, kModelRate, 3 * 48000);
  for (const bool jumpInput : {true, false})
  {
    CrunchProcessor processor(shippedModel());
    processor.prepare(kModelRate, kBlockSize, 1);
    processor.reset();

    std::vector<float> buffer = input;
    const std::size_t jumpAt = 48000;
    for (std::size_t pos = 0; pos < buffer.size(); pos += kBlockSize)
    {
      if (pos == jumpAt)
        jumpInput ? processor.setInputTrimDb(kCrunchTrimMaxDb)
                  : processor.setOutputTrimDb(kCrunchTrimMaxDb);
      float* channel = buffer.data() + pos;
      processor.process(&channel, 1,
                        static_cast<int>(std::min<std::size_t>(kBlockSize, buffer.size() - pos)));
    }

    const double steadyLow = maxSecondDifference(buffer, kSettle, jumpAt);
    const double steadyHigh = maxSecondDifference(buffer, buffer.size() - 48000, buffer.size());
    const double transition = maxSecondDifference(buffer, jumpAt, jumpAt + 24000);
    EXPECT_LE(transition, 1.5 * std::max(steadyLow, steadyHigh))
        << (jumpInput ? "input" : "output") << " trim";
  }
}

TEST(CrunchProcessorTest, AutoLevelDefaultsOn)
{
  CrunchProcessor processor(shippedModel());
  EXPECT_TRUE(processor.getAutoLevel());
}

TEST(CrunchModelTest, ShippedModelCarriesAKnobLoudnessTable)
{
  EXPECT_NE(shippedModel().find("\"loudness_db\": ["), std::string::npos);
}

TEST(CrunchProcessorTest, WithoutAutoLevelSettingOneSitsAboutSixDbUnderSettingTwo)
{
  const auto input = loadStimulus();
  const double hardwareDropDb =
      rmsDb(renderDiscrete(2, input), kSettle) - rmsDb(renderDiscrete(1, input), kSettle);
  const double pluginDropDb =
      rmsDb(renderAtGain(2.0f, input), kSettle) - rmsDb(renderAtGain(1.0f, input), kSettle);
  EXPECT_NEAR(hardwareDropDb - pluginDropDb, kCrunchSettingOneMakeupDb, 0.3);
}

TEST(CrunchProcessorTest, AutoLevelLeavesGainTwoUnchanged)
{
  const auto input = loadStimulus();
  EXPECT_LE(errorToSignalRatio(renderAtGain(2.0f, input), renderWithAutoLevel(2.0f, input), 0),
            1e-10);
}

// The loudness table is measured on the NAM v3 input at the level the
// captures were reamped at, so the stimulus is played at that level here. How
// much the knob raises the level depends on the material, so on this stimulus
// the static table holds within 2 dB rather than exactly.
TEST(CrunchProcessorTest, AutoLevelHoldsEveryKnobPositionAtTheLevelOfGainTwo)
{
  constexpr double kReampLevelDb = -32.2;
  const auto stimulus = loadStimulus();
  const auto input = scaled(stimulus, static_cast<float>(kReampLevelDb - rmsDb(stimulus)));
  const double referenceDb = rmsDb(renderWithAutoLevel(2.0f, input), kSettle);
  for (int tenth = 10; tenth <= 100; tenth += 5)
  {
    const float gain = static_cast<float>(tenth) / 10.0f;
    EXPECT_NEAR(rmsDb(renderWithAutoLevel(gain, input), kSettle), referenceDb, 2.0)
        << "gain " << gain;
  }
}

TEST(CrunchProcessorTest, AutoLevelChangesOnlyTheLevel)
{
  const auto input = loadStimulus();
  for (float gain : {1.0f, 1.5f, 6.0f, 10.0f})
  {
    const auto off = renderAtGain(gain, input);
    const auto on = renderWithAutoLevel(gain, input);
    const auto levelledOff =
        scaled(off, static_cast<float>(rmsDb(on, kSettle) - rmsDb(off, kSettle)));
    EXPECT_LE(errorToSignalRatio(levelledOff, on, kSettle), 1e-8) << "gain " << gain;
  }
}

TEST(CrunchProcessorTest, AutoLevelHasNoEffectWithoutALoudnessTable)
{
  const auto input = loadStimulus();
  const auto model = withoutLoudnessTable(shippedModel());
  ASSERT_EQ(model.find("\"loudness_db\""), std::string::npos);
  std::array<std::vector<float>, 2> outputs;
  for (bool autoLevel : {false, true})
  {
    CrunchProcessor processor(model);
    processor.prepare(kModelRate, kBlockSize, 1);
    processor.setGain(8.0f);
    processor.setAutoLevel(autoLevel);
    processor.reset();
    outputs[autoLevel ? 1 : 0] = render(processor, input);
  }
  EXPECT_LE(errorToSignalRatio(outputs[0], outputs[1], 0), 1e-10);
}

TEST(CrunchProcessorTest, TogglingAutoLevelDoesNotClick)
{
  const auto input = sine(220.0, 0.3, kModelRate, 3 * 48000);
  const std::size_t toggleAt = kBlockSize * 188;
  CrunchProcessor processor(shippedModel());
  processor.prepare(kModelRate, kBlockSize, 1);
  processor.setGain(1.0f);
  processor.setAutoLevel(false);
  processor.reset();
  std::vector<float> buffer = input;
  for (std::size_t pos = 0; pos < buffer.size(); pos += kBlockSize)
  {
    if (pos == toggleAt)
      processor.setAutoLevel(true);
    float* channel = buffer.data() + pos;
    processor.process(&channel, 1,
                      static_cast<int>(std::min<std::size_t>(kBlockSize, buffer.size() - pos)));
  }
  const double steadyOff = maxSecondDifference(buffer, kSettle, toggleAt);
  const double steadyOn = maxSecondDifference(buffer, buffer.size() - 48000, buffer.size());
  EXPECT_GT(steadyOn, 2.0 * steadyOff);
  EXPECT_LE(maxSecondDifference(buffer, toggleAt, toggleAt + 24000),
            1.5 * std::max(steadyOff, steadyOn));
}

class MatchesDiscreteCaptureTest : public ::testing::TestWithParam<int>
{
};

TEST_P(MatchesDiscreteCaptureTest, IntegerSettingMatchesItsDiscreteModel)
{
  const int setting = GetParam();
  const auto input = loadStimulus();
  const auto discrete = renderDiscrete(setting, input);
  const auto expected = setting == 1 ? scaled(discrete, kCrunchSettingOneMakeupDb) : discrete;
  const auto actual = renderAtGain(static_cast<float>(setting), input);

  EXPECT_LE(errorToSignalRatio(expected, actual, kSettle),
            kMaxEsrVsDiscrete[static_cast<std::size_t>(setting)]);
  EXPECT_NEAR(rmsDb(actual, kSettle), rmsDb(expected, kSettle), kMaxLevelDifferenceDb);
  EXPECT_EQ(bestLag(expected, actual, 32, kSettle), 0);
}

INSTANTIATE_TEST_SUITE_P(AllSettings, MatchesDiscreteCaptureTest, ::testing::Range(1, 11),
                         [](const auto& info) { return "G" + std::to_string(info.param); });

TEST(CrunchProcessorTest, LevelNeverDropsAsGainRises)
{
  const auto input = loadStimulus();
  double previousDb = -1e9;
  for (float gain = 1.0f; gain <= 10.0f; gain += 0.5f)
  {
    const double levelDb = rmsDb(renderAtGain(gain, input), kSettle);
    EXPECT_GE(levelDb, previousDb - 0.1) << "at gain " << gain;
    previousDb = levelDb;
  }
}

TEST(CrunchProcessorTest, HalfStepsLieBetweenTheirNeighbours)
{
  const auto input = loadStimulus();
  for (int setting = 1; setting < 10; ++setting)
  {
    const double below = rmsDb(renderAtGain(static_cast<float>(setting), input), kSettle);
    const double between = rmsDb(renderAtGain(static_cast<float>(setting) + 0.5f, input), kSettle);
    const double above = rmsDb(renderAtGain(static_cast<float>(setting) + 1.0f, input), kSettle);
    EXPECT_GE(between, std::min(below, above) - 0.1)
        << "between " << setting << " and " << setting + 1;
    EXPECT_LE(between, std::max(below, above) + 0.1)
        << "between " << setting << " and " << setting + 1;
  }
}

// The knob must behave like a continuous control everywhere, including the
// gaps between captured settings where the model has no training data.
TEST(CrunchProcessorTest, EveryTenthOfAStepChangesTheSoundGradually)
{
  const auto stimulus = loadStimulus();
  const std::vector<float> input(stimulus.begin(), stimulus.begin() + 48000 + kSettle);
  auto previous = renderAtGain(kCrunchGainMin, input);
  for (int tenth = 11; tenth <= 100; ++tenth)
  {
    const float gain = static_cast<float>(tenth) / 10.0f;
    const auto current = renderAtGain(gain, input);
    EXPECT_LE(std::abs(rmsDb(current, kSettle) - rmsDb(previous, kSettle)), 1.5)
        << "level step into gain " << gain;
    EXPECT_LE(errorToSignalRatio(previous, current, kSettle), 0.05)
        << "waveform step into gain " << gain;
    previous = current;
  }
}

TEST(CrunchProcessorTest, FromSettingOneToTwoTheLevelRisesEvenlyInDb)
{
  const auto stimulus = loadStimulus();
  const std::vector<float> input(stimulus.begin(), stimulus.begin() + 48000 + kSettle);
  std::vector<double> levelsDb;
  for (int tenth = 10; tenth <= 20; ++tenth)
    levelsDb.push_back(rmsDb(renderAtGain(static_cast<float>(tenth) / 10.0f, input), kSettle));

  const double evenStepDb = (levelsDb.back() - levelsDb.front()) / 10.0;
  for (std::size_t i = 1; i < levelsDb.size(); ++i)
  {
    const double stepDb = levelsDb[i] - levelsDb[i - 1];
    EXPECT_GE(stepDb, 0.6 * evenStepDb) << "tenth " << i << " of 10";
    EXPECT_LE(stepDb, 1.4 * evenStepDb) << "tenth " << i << " of 10";
  }
}

TEST(CrunchProcessorTest, GainJumpDoesNotClick)
{
  const auto input = sine(220.0, 0.3, kModelRate, 3 * 48000);
  CrunchProcessor processor(shippedModel());
  processor.prepare(kModelRate, kBlockSize, 1);
  processor.setGain(kCrunchGainMin);
  processor.reset();

  std::vector<float> buffer = input;
  const std::size_t jumpAt = 48000;
  for (std::size_t pos = 0; pos < buffer.size(); pos += kBlockSize)
  {
    if (pos == jumpAt)
      processor.setGain(kCrunchGainMax);
    float* channel = buffer.data() + pos;
    processor.process(&channel, 1,
                      static_cast<int>(std::min<std::size_t>(kBlockSize, buffer.size() - pos)));
  }

  const double steadyLow = maxSecondDifference(buffer, kSettle, jumpAt);
  const double steadyHigh = maxSecondDifference(buffer, buffer.size() - 48000, buffer.size());
  const double transition = maxSecondDifference(buffer, jumpAt, jumpAt + 24000);
  EXPECT_LE(transition, 1.5 * std::max(steadyLow, steadyHigh));
}

TEST(CrunchProcessorTest, StereoChannelsAreIndependent)
{
  const auto input = loadStimulus();
  CrunchProcessor processor(shippedModel());
  processor.prepare(kModelRate, kBlockSize, 2);
  processor.setGain(6.0f);
  processor.setAutoLevel(false);
  processor.reset();

  std::vector<float> left = input;
  std::vector<float> right(input.size(), 0.0f);
  for (std::size_t pos = 0; pos < left.size(); pos += kBlockSize)
  {
    const int n = static_cast<int>(std::min<std::size_t>(kBlockSize, left.size() - pos));
    float* channels[2] = {left.data() + pos, right.data() + pos};
    processor.process(channels, 2, n);
  }

  const auto mono = renderAtGain(6.0f, input);
  EXPECT_LE(errorToSignalRatio(mono, left, 0), 1e-10);
  EXPECT_LE(rmsDb(right, kSettle), rmsDb(left, kSettle) - 60.0);
}

TEST(CrunchProcessorTest, ResetMatchesAFreshProcessor)
{
  const auto input = loadStimulus();
  CrunchProcessor processor(shippedModel());
  processor.prepare(kModelRate, kBlockSize, 1);
  processor.setGain(4.0f);
  processor.setAutoLevel(false);
  processor.reset();
  render(processor, input);
  processor.reset();
  const auto afterReset = render(processor, input);
  EXPECT_LE(errorToSignalRatio(renderAtGain(4.0f, input), afterReset, 0), 1e-10);
}

TEST(CrunchProcessorTest, ReportsNoLatencyAtModelRate)
{
  CrunchProcessor processor(shippedModel());
  processor.prepare(kModelRate, kBlockSize, 2);
  EXPECT_EQ(processor.getLatencySamples(), 0);
}

TEST(CrunchProcessorTest, ProcessDoesNotAllocate)
{
  if (!allocationTrackingAvailable())
    GTEST_SKIP() << "Allocation tracking needs ASan";
  for (double sampleRate : {48000.0, 44100.0, 96000.0})
  {
    CrunchProcessor processor(shippedModel());
    processor.prepare(sampleRate, kBlockSize, 2);
    std::vector<float> left = sine(440.0, 0.3, sampleRate, kBlockSize);
    std::vector<float> right = left;
    float* channels[2] = {left.data(), right.data()};
    processor.process(channels, 2, kBlockSize);

    resetTrackedAllocationCount();
    {
      ScopedAllocationTracking tracking;
      for (int block = 0; block < 64; ++block)
      {
        processor.setGain(1.0f + static_cast<float>(block % 10));
        processor.setInputTrimDb(static_cast<float>(block % 7) - 3.0f);
        processor.setOutputTrimDb(3.0f - static_cast<float>(block % 5));
        processor.setAutoLevel(block % 3 != 0);
        processor.process(channels, 2, kBlockSize);
        processor.process(channels, 2, kBlockSize / 3);
      }
    }
    EXPECT_EQ(trackedAllocationCount(), 0u) << "at " << sampleRate << " Hz";
  }
}

class HostSampleRateTest : public ::testing::TestWithParam<double>
{
};

// Running at another host rate must sound like running at 48 kHz: the same
// fundamental and harmonic levels, delayed by exactly the reported latency.
TEST_P(HostSampleRateTest, SoundsTheSameAsAtModelRate)
{
  const double hostRate = GetParam();
  // Not a divisor of 48 kHz, so harmonics the model aliases internally land
  // between the true harmonics instead of on them
  constexpr double kTone = 1031.0;
  constexpr float kGain = 5.0f;
  const auto reference = renderAtGain(kGain, sine(kTone, 0.1, kModelRate, 48000), kModelRate);
  const auto hostLength = static_cast<std::size_t>(hostRate);

  CrunchProcessor processor(shippedModel());
  processor.prepare(hostRate, kBlockSize, 1);
  processor.setGain(kGain);
  processor.setAutoLevel(false);
  processor.reset();
  const auto actual = render(processor, sine(kTone, 0.1, hostRate, hostLength));

  const std::size_t referenceFrom = 24000;
  const auto hostFrom = static_cast<std::size_t>(hostRate / 2);
  for (int harmonic = 1; harmonic <= 3; ++harmonic)
  {
    const double frequency = kTone * harmonic;
    const double expectedDb = toneLevelDb(reference, frequency, kModelRate, referenceFrom);
    if (expectedDb < -80.0)
      continue;
    EXPECT_NEAR(toneLevelDb(actual, frequency, hostRate, hostFrom), expectedDb, 0.05)
        << "harmonic " << harmonic;
  }

  // A 100 Hz period outlasts any plausible latency, so its phase lag is unambiguous
  constexpr double kDelayProbe = 100.0;
  const auto probeReference =
      renderAtGain(kGain, sine(kDelayProbe, 0.05, kModelRate, 48000), kModelRate);
  processor.reset();
  const auto probe = render(processor, sine(kDelayProbe, 0.05, hostRate, hostLength));
  const double phaseLag = std::remainder(
      std::arg(toneAmplitude(probeReference, kDelayProbe, kModelRate, referenceFrom)) -
          std::arg(toneAmplitude(probe, kDelayProbe, hostRate, hostFrom)),
      2.0 * std::numbers::pi);
  const double measuredDelaySamples = phaseLag / (2.0 * std::numbers::pi * kDelayProbe) * hostRate;
  EXPECT_NEAR(measuredDelaySamples, processor.getLatencySamples(), 1.0);
}

INSTANTIATE_TEST_SUITE_P(CommonRates, HostSampleRateTest,
                         ::testing::Values(22050.0, 32000.0, 44100.0, 88200.0, 96000.0, 192000.0),
                         [](const auto& info)
                         { return std::to_string(static_cast<int>(info.param)) + "Hz"; });

TEST(CrunchProcessorTest, UltrasonicInputDoesNotAliasAtHighHostRates)
{
  constexpr double kHostRate = 96000.0;
  constexpr double kUltrasonicTone = 30000.0;
  const double aliasFrequency = kModelRate - kUltrasonicTone;
  CrunchProcessor processor(shippedModel());
  processor.prepare(kHostRate, kBlockSize, 1);
  processor.setGain(kCrunchGainMax);
  processor.reset();
  const auto output = render(processor, sine(kUltrasonicTone, 0.3, kHostRate, 96000));

  processor.reset();
  const double quietAmplitude = 0.3 * std::pow(10.0, -70.0 / 20.0);
  const auto inBandOutput =
      render(processor, sine(aliasFrequency, quietAmplitude, kHostRate, 96000));

  EXPECT_LE(toneLevelDb(output, aliasFrequency, kHostRate, 48000),
            toneLevelDb(inBandOutput, aliasFrequency, kHostRate, 48000));
}

TEST(CrunchProcessorTest, HarmonicsAboveHostNyquistDoNotFoldBack)
{
  constexpr double kHostRate = 44100.0;
  constexpr double kTone = 7500.0;
  const double foldedThirdHarmonic = kHostRate - 3.0 * kTone;
  CrunchProcessor processor(shippedModel());
  processor.prepare(kHostRate, kBlockSize, 1);
  processor.setGain(kCrunchGainMax);
  processor.reset();
  const auto output = render(processor, sine(kTone, 0.3, kHostRate, 44100));
  EXPECT_LE(toneLevelDb(output, foldedThirdHarmonic, kHostRate, 22050),
            toneLevelDb(output, kTone, kHostRate, 22050) - 70.0);
}
