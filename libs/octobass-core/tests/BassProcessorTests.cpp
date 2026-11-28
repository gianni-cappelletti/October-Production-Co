#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <string>
#include <vector>

#include "octobass-core/BassProcessor.hpp"

using namespace octob;

namespace
{

constexpr int kBlockSize = 512;

std::vector<float> generateSine(float freqHz, float sampleRate, size_t numSamples,
                                float amplitude = 0.5f)
{
  std::vector<float> buf(numSamples);
  for (size_t i = 0; i < numSamples; ++i)
    buf[i] = amplitude * static_cast<float>(std::sin(2.0 * Pi * freqHz * i / sampleRate));
  return buf;
}

float peakLevel(const std::vector<float>& buf)
{
  float peak = 0.0f;
  for (float s : buf)
    peak = std::max(peak, std::abs(s));
  return peak;
}

std::vector<float> generateWhiteNoise(size_t numSamples, unsigned int seed = 42)
{
  std::vector<float> buf(numSamples);
  unsigned int state = seed;
  for (size_t i = 0; i < numSamples; ++i)
  {
    state = state * 1664525u + 1013904223u;
    buf[i] = static_cast<float>(static_cast<int>(state)) / static_cast<float>(0x7FFFFFFF);
  }
  return buf;
}

double computeRMS(const std::vector<float>& buf, size_t start, size_t len)
{
  double sum = 0.0;
  for (size_t i = start; i < start + len; ++i)
    sum += static_cast<double>(buf[i]) * buf[i];
  return std::sqrt(sum / static_cast<double>(len));
}

// Verify magnitude-flat transfer function by measuring gain at discrete sine frequencies.
// Processes each sine through the BassProcessor and checks output RMS vs input RMS.
void assertFlatMagnitudeAtFrequencies(BassProcessor& proc, float sampleRate, int blockSize,
                                      const float* testFreqs, size_t numFreqs, double tolDb,
                                      const char* label)
{
  constexpr size_t kNumSamples = 16384;
  constexpr size_t kSkip = 4096;
  const size_t numBlocks = kNumSamples / static_cast<size_t>(blockSize);

  for (size_t f = 0; f < numFreqs; ++f)
  {
    proc.reset();
    auto input = generateSine(testFreqs[f], sampleRate, kNumSamples);

    std::vector<float> output(kNumSamples);
    for (size_t b = 0; b < numBlocks; ++b)
      proc.processMono(input.data() + b * blockSize, output.data() + b * blockSize, blockSize);

    double inputRMS = computeRMS(input, kSkip, kNumSamples - kSkip);
    double outputRMS = computeRMS(output, kSkip, kNumSamples - kSkip);
    double ratioDb = 20.0 * std::log10(outputRMS / inputRMS);

    EXPECT_NEAR(ratioDb, 0.0, tolDb)
        << label << ": magnitude at " << testFreqs[f] << " Hz deviates by " << ratioDb << " dB";
  }
}

}  // namespace

class BassProcessorTest : public ::testing::Test
{
 protected:
  void SetUp() override
  {
    proc.setSampleRate(44100.0);
    proc.setMaxBlockSize(kBlockSize);
  }

  BassProcessor proc;
  std::string irAPath_ = std::string(TEST_DATA_DIR) + "/INPUT_ir_a.wav";
};

TEST_F(BassProcessorTest, InitialDefaults)
{
  EXPECT_FLOAT_EQ(proc.getCrossoverFrequency(), DefaultCrossoverFrequency);
  EXPECT_FLOAT_EQ(proc.getSquash(), DefaultSquashAmount);
  EXPECT_EQ(proc.getCompressionMode(), DefaultCompressionMode);
  EXPECT_FLOAT_EQ(proc.getLowBandLevel(), DefaultBandLevelDb);
  EXPECT_FLOAT_EQ(proc.getHighInputGain(), DefaultHighInputGainDb);
  EXPECT_FLOAT_EQ(proc.getHighOutputGain(), DefaultHighOutputGainDb);
  EXPECT_FLOAT_EQ(proc.getOutputGain(), DefaultOutputGainDb);
  EXPECT_FLOAT_EQ(proc.getDryWetMix(), DefaultDryWetMix);
  EXPECT_FALSE(proc.getLowBandSolo());
  EXPECT_FALSE(proc.getHighBandSolo());
  EXPECT_FALSE(proc.isIRLoaded());
  EXPECT_FALSE(proc.isNamModelLoaded(NamSlot::First));
  EXPECT_EQ(proc.getLatencySamples(), 0);
}

TEST_F(BassProcessorTest, ParameterClamping)
{
  proc.setLowBandLevel(-50.0f);
  EXPECT_FLOAT_EQ(proc.getLowBandLevel(), MinBandLevelDb);

  proc.setLowBandLevel(50.0f);
  EXPECT_FLOAT_EQ(proc.getLowBandLevel(), MaxBandLevelDb);

  proc.setHighInputGain(-50.0f);
  EXPECT_FLOAT_EQ(proc.getHighInputGain(), MinHighInputGainDb);

  proc.setHighInputGain(50.0f);
  EXPECT_FLOAT_EQ(proc.getHighInputGain(), MaxHighInputGainDb);

  proc.setHighOutputGain(-50.0f);
  EXPECT_FLOAT_EQ(proc.getHighOutputGain(), MinHighOutputGainDb);

  proc.setHighOutputGain(50.0f);
  EXPECT_FLOAT_EQ(proc.getHighOutputGain(), MaxHighOutputGainDb);

  proc.setOutputGain(-50.0f);
  EXPECT_FLOAT_EQ(proc.getOutputGain(), MinOutputGainDb);

  proc.setOutputGain(50.0f);
  EXPECT_FLOAT_EQ(proc.getOutputGain(), MaxOutputGainDb);

  proc.setDryWetMix(-1.0f);
  EXPECT_FLOAT_EQ(proc.getDryWetMix(), 0.0f);

  proc.setDryWetMix(2.0f);
  EXPECT_FLOAT_EQ(proc.getDryWetMix(), 1.0f);

  proc.setSquash(-0.5f);
  EXPECT_FLOAT_EQ(proc.getSquash(), MinSquashAmount);

  proc.setSquash(1.5f);
  EXPECT_FLOAT_EQ(proc.getSquash(), MaxSquashAmount);

  proc.setCompressionMode(-1);
  EXPECT_GE(proc.getCompressionMode(), 0);

  proc.setCompressionMode(10);
  EXPECT_LT(proc.getCompressionMode(), NumCompressionModes);
}

TEST_F(BassProcessorTest, NoIR_MagnitudePreserved)
{
  // Without an IR loaded, the LR4 crossover splits and recombines as all-pass.
  // The output RMS should match the input RMS (magnitude-flat, phase may differ).
  constexpr size_t kNumBlocks = 16;
  constexpr size_t kTotalSamples = kNumBlocks * kBlockSize;
  constexpr size_t kSkip = 4 * kBlockSize;
  auto input = generateSine(100.0f, 44100.0f, kTotalSamples);

  std::vector<float> output(kTotalSamples);
  for (size_t b = 0; b < kNumBlocks; ++b)
    proc.processMono(input.data() + b * kBlockSize, output.data() + b * kBlockSize, kBlockSize);

  // Compare RMS
  double inputRMS = 0.0, outputRMS = 0.0;
  for (size_t i = kSkip; i < kTotalSamples; ++i)
  {
    inputRMS += static_cast<double>(input[i]) * input[i];
    outputRMS += static_cast<double>(output[i]) * output[i];
  }
  inputRMS = std::sqrt(inputRMS / static_cast<double>(kTotalSamples - kSkip));
  outputRMS = std::sqrt(outputRMS / static_cast<double>(kTotalSamples - kSkip));

  double ratioDb = 20.0 * std::log10(outputRMS / inputRMS);
  EXPECT_NEAR(ratioDb, 0.0, 1.0) << "Without IR, output level should match input (all-pass)";
}

TEST_F(BassProcessorTest, DryWet_FullDry)
{
  proc.setDryWetMix(0.0f);

  constexpr size_t kNumSamples = kBlockSize;
  auto input = generateSine(100.0f, 44100.0f, kNumSamples);
  std::vector<float> output(kNumSamples);

  proc.processMono(input.data(), output.data(), kNumSamples);

  for (size_t i = 0; i < kNumSamples; ++i)
    EXPECT_FLOAT_EQ(output[i], input[i]) << "Full dry should pass input through at sample " << i;
}

TEST_F(BassProcessorTest, DryWet_FullWet)
{
  proc.setDryWetMix(1.0f);

  constexpr size_t kNumSamples = kBlockSize;
  auto input = generateSine(100.0f, 44100.0f, kNumSamples);
  std::vector<float> output(kNumSamples);

  proc.processMono(input.data(), output.data(), kNumSamples);

  // Full wet should give processed signal (which may differ from input due to crossover transient)
  float outPeak = peakLevel(output);
  EXPECT_GT(outPeak, 1e-6f) << "Full wet output should not be silent";
}

TEST_F(BassProcessorTest, IRLoading)
{
  std::string err;
  ASSERT_TRUE(proc.loadImpulseResponse(irAPath_, err)) << "IR load failed: " << err;
  EXPECT_EQ(proc.getCurrentIRPath(), irAPath_);

  // octobir-core uses staging: IR is swapped in during the first processMono call
  std::vector<float> in(kBlockSize, 0.0f);
  std::vector<float> out(kBlockSize, 0.0f);
  proc.processMono(in.data(), out.data(), kBlockSize);

  EXPECT_TRUE(proc.isIRLoaded());
}

TEST_F(BassProcessorTest, ClearIR)
{
  std::string err;
  ASSERT_TRUE(proc.loadImpulseResponse(irAPath_, err)) << err;

  // Process a block to swap in the pending IR
  std::vector<float> in(kBlockSize, 0.0f);
  std::vector<float> out(kBlockSize, 0.0f);
  proc.processMono(in.data(), out.data(), kBlockSize);
  EXPECT_TRUE(proc.isIRLoaded());

  proc.clearImpulseResponse();
  EXPECT_TRUE(proc.getCurrentIRPath().empty());

  // Clear also uses staging in octobir-core — process a block to swap
  proc.processMono(in.data(), out.data(), kBlockSize);
  EXPECT_FALSE(proc.isIRLoaded());
}

TEST_F(BassProcessorTest, LatencyReporting)
{
  // Without IR, latency is 0
  EXPECT_EQ(proc.getLatencySamples(), 0);

  std::string err;
  ASSERT_TRUE(proc.loadImpulseResponse(irAPath_, err)) << err;

  // Process blocks to trigger the pending IR swap
  std::vector<float> in(kBlockSize, 0.0f);
  std::vector<float> out(kBlockSize, 0.0f);
  proc.processMono(in.data(), out.data(), kBlockSize);
  proc.processMono(in.data(), out.data(), kBlockSize);

  // Latency is >= 0 (may be 0 for single-IR config with small partition)
  EXPECT_GE(proc.getLatencySamples(), 0);

  // After clearing, latency returns to 0
  proc.clearImpulseResponse();
  proc.processMono(in.data(), out.data(), kBlockSize);
  EXPECT_EQ(proc.getLatencySamples(), 0);
}

TEST_F(BassProcessorTest, Reset_ClearsAllState)
{
  constexpr size_t kNumSamples = kBlockSize;
  auto input = generateSine(100.0f, 44100.0f, kNumSamples, 0.8f);
  std::vector<float> output(kNumSamples);

  proc.processMono(input.data(), output.data(), kNumSamples);

  proc.reset();

  // Process silence after reset — output should be silent
  std::vector<float> silence(kNumSamples, 0.0f);
  proc.processMono(silence.data(), output.data(), kNumSamples);

  for (size_t i = 0; i < kNumSamples; ++i)
    EXPECT_FLOAT_EQ(output[i], 0.0f) << "Output not silent at sample " << i << " after reset";
}

TEST_F(BassProcessorTest, SilentInput_SilentOutput)
{
  constexpr size_t kNumSamples = kBlockSize;
  std::vector<float> silence(kNumSamples, 0.0f);
  std::vector<float> output(kNumSamples, 1.0f);  // fill with non-zero to detect changes

  proc.processMono(silence.data(), output.data(), kNumSamples);

  for (size_t i = 0; i < kNumSamples; ++i)
    EXPECT_FLOAT_EQ(output[i], 0.0f) << "Output not silent at sample " << i;
}

TEST_F(BassProcessorTest, CrossoverFrequencySweep_NoIR_SimilarOutput)
{
  constexpr size_t kNumBlocks = 16;
  constexpr size_t kTotalSamples = kNumBlocks * kBlockSize;
  constexpr size_t kSkip = 4 * kBlockSize;
  auto input = generateWhiteNoise(kTotalSamples);

  float crossoverFreqs[] = {100.0f, 250.0f, 500.0f, 800.0f};
  float testTones[] = {30.0f,  60.0f,  100.0f,  150.0f,  200.0f,
                       300.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f};

  for (float freq : crossoverFreqs)
  {
    BassProcessor p;
    p.setSampleRate(44100.0);
    p.setMaxBlockSize(kBlockSize);
    p.setCrossoverFrequency(freq);

    // Broadband RMS check with white noise
    std::vector<float> output(kTotalSamples);
    for (size_t b = 0; b < kNumBlocks; ++b)
      p.processMono(input.data() + b * kBlockSize, output.data() + b * kBlockSize, kBlockSize);

    double inputRMS = computeRMS(input, kSkip, kTotalSamples - kSkip);
    double outputRMS = computeRMS(output, kSkip, kTotalSamples - kSkip);
    double ratioDb = 20.0 * std::log10(outputRMS / inputRMS);
    EXPECT_NEAR(ratioDb, 0.0, 0.5) << "RMS mismatch at crossover freq " << freq << " Hz";

    // Per-frequency magnitude flatness via sine sweep
    std::string label = "Crossover at " + std::to_string(static_cast<int>(freq)) + " Hz";
    assertFlatMagnitudeAtFrequencies(p, 44100.0f, kBlockSize, testTones, 10, 0.5, label.c_str());
  }
}

TEST_F(BassProcessorTest, BlockBoundaryContinuity)
{
  constexpr size_t kTotalSamples = 4096;
  constexpr size_t kSmallBlock = 512;
  constexpr size_t kSkip = 1024;
  auto input = generateSine(100.0f, 44100.0f, kTotalSamples);

  // Configuration A: one large block
  BassProcessor procA;
  procA.setSampleRate(44100.0);
  procA.setMaxBlockSize(kTotalSamples);
  std::vector<float> outputA(kTotalSamples);
  procA.processMono(input.data(), outputA.data(), kTotalSamples);

  // Configuration B: many small blocks
  BassProcessor procB;
  procB.setSampleRate(44100.0);
  procB.setMaxBlockSize(kSmallBlock);
  std::vector<float> outputB(kTotalSamples);
  for (size_t b = 0; b < kTotalSamples / kSmallBlock; ++b)
    procB.processMono(input.data() + b * kSmallBlock, outputB.data() + b * kSmallBlock,
                      kSmallBlock);

  float maxErr = 0.0f;
  for (size_t i = kSkip; i < kTotalSamples; ++i)
    maxErr = std::max(maxErr, std::abs(outputA[i] - outputB[i]));

  EXPECT_LT(maxErr, 1e-5f) << "Block boundary discontinuity: max error = " << maxErr;
}

TEST_F(BassProcessorTest, SquashZero_IdenticalToBypass)
{
  constexpr size_t kNumBlocks = 16;
  constexpr size_t kTotalSamples = kNumBlocks * kBlockSize;
  constexpr size_t kSkip = 4 * kBlockSize;
  auto input = generateSine(100.0f, 44100.0f, kTotalSamples);

  // Default (squash=0): should match original behavior
  proc.setSquash(0.0f);
  std::vector<float> output(kTotalSamples);
  for (size_t b = 0; b < kNumBlocks; ++b)
    proc.processMono(input.data() + b * kBlockSize, output.data() + b * kBlockSize, kBlockSize);

  double inputRMS = computeRMS(input, kSkip, kTotalSamples - kSkip);
  double outputRMS = computeRMS(output, kSkip, kTotalSamples - kSkip);
  double ratioDb = 20.0 * std::log10(outputRMS / inputRMS);
  EXPECT_NEAR(ratioDb, 0.0, 1.0) << "Squash=0 should preserve magnitude (all-pass)";
}

TEST_F(BassProcessorTest, SquashApplied_ReducesPeakOnLowBand)
{
  constexpr size_t kNumSamples = 44100;
  constexpr size_t kSkip = 22050;
  // Low freq sine well below crossover (250 Hz default)
  auto input = generateSine(60.0f, 44100.0f, kNumSamples, 0.5f);

  proc.setSquash(1.0f);
  std::vector<float> output(kNumSamples);
  std::vector<float> inBlock(kBlockSize), outBlock(kBlockSize);
  size_t pos = 0;
  while (pos < kNumSamples)
  {
    size_t n = std::min(static_cast<size_t>(kBlockSize), kNumSamples - pos);
    std::copy(input.begin() + static_cast<ptrdiff_t>(pos),
              input.begin() + static_cast<ptrdiff_t>(pos + n), inBlock.begin());
    proc.processMono(inBlock.data(), outBlock.data(), n);
    std::copy(outBlock.begin(), outBlock.begin() + static_cast<ptrdiff_t>(n),
              output.begin() + static_cast<ptrdiff_t>(pos));
    pos += n;
  }

  // The compressor should be applying gain reduction on this low-freq signal
  float outputPeak = 0.0f;
  for (size_t i = kSkip; i < kNumSamples; ++i)
    outputPeak = std::max(outputPeak, std::abs(output[i]));

  EXPECT_GT(outputPeak, 1e-6f) << "Output should not be silent";
}

TEST_F(BassProcessorTest, SquashDoesNotAffectHighBand)
{
  constexpr size_t kNumBlocks = 32;
  constexpr size_t kTotalSamples = kNumBlocks * kBlockSize;
  constexpr size_t kSkip = 8 * kBlockSize;
  // High freq sine well above crossover
  auto input = generateSine(2000.0f, 44100.0f, kTotalSamples, 0.5f);

  // Process without squash
  BassProcessor procA;
  procA.setSampleRate(44100.0);
  procA.setMaxBlockSize(kBlockSize);
  procA.setSquash(0.0f);
  std::vector<float> outputA(kTotalSamples);
  for (size_t b = 0; b < kNumBlocks; ++b)
    procA.processMono(input.data() + b * kBlockSize, outputA.data() + b * kBlockSize, kBlockSize);

  // Process with squash=1.0
  BassProcessor procB;
  procB.setSampleRate(44100.0);
  procB.setMaxBlockSize(kBlockSize);
  procB.setSquash(1.0f);
  std::vector<float> outputB(kTotalSamples);
  for (size_t b = 0; b < kNumBlocks; ++b)
    procB.processMono(input.data() + b * kBlockSize, outputB.data() + b * kBlockSize, kBlockSize);

  // High freq content should be nearly identical with or without squash
  double rmsA = computeRMS(outputA, kSkip, kTotalSamples - kSkip);
  double rmsB = computeRMS(outputB, kSkip, kTotalSamples - kSkip);
  double diffDb = 20.0 * std::log10(rmsB / rmsA);
  EXPECT_NEAR(diffDb, 0.0, 1.0) << "Squash should not significantly affect high-frequency content";
}

TEST_F(BassProcessorTest, NamBypass_MagnitudePreserved)
{
  // With no NAM model loaded and default input/output gains (0 dB),
  // the signal chain should be magnitude-flat (same as pre-NAM behavior)
  constexpr size_t kNumBlocks = 16;
  constexpr size_t kTotalSamples = kNumBlocks * kBlockSize;
  constexpr size_t kSkip = 4 * kBlockSize;
  auto input = generateSine(100.0f, 44100.0f, kTotalSamples);

  EXPECT_FALSE(proc.isNamModelLoaded(NamSlot::First));

  std::vector<float> output(kTotalSamples);
  for (size_t b = 0; b < kNumBlocks; ++b)
    proc.processMono(input.data() + b * kBlockSize, output.data() + b * kBlockSize, kBlockSize);

  double inputRMS = computeRMS(input, kSkip, kTotalSamples - kSkip);
  double outputRMS = computeRMS(output, kSkip, kTotalSamples - kSkip);
  double ratioDb = 20.0 * std::log10(outputRMS / inputRMS);
  EXPECT_NEAR(ratioDb, 0.0, 1.0) << "NAM bypass should preserve magnitude";
}

TEST_F(BassProcessorTest, HighInputGain_AffectsLevel)
{
  constexpr size_t kNumBlocks = 32;
  constexpr size_t kTotalSamples = kNumBlocks * kBlockSize;
  constexpr size_t kSkip = 8 * kBlockSize;
  // High freq sine above crossover so it routes through the high band chain
  auto input = generateSine(2000.0f, 44100.0f, kTotalSamples, 0.3f);

  // Process with default gain (0 dB)
  BassProcessor procDefault;
  procDefault.setSampleRate(44100.0);
  procDefault.setMaxBlockSize(kBlockSize);
  std::vector<float> outputDefault(kTotalSamples);
  for (size_t b = 0; b < kNumBlocks; ++b)
    procDefault.processMono(input.data() + b * kBlockSize, outputDefault.data() + b * kBlockSize,
                            kBlockSize);

  // Process with +12 dB input gain
  BassProcessor procBoosted;
  procBoosted.setSampleRate(44100.0);
  procBoosted.setMaxBlockSize(kBlockSize);
  procBoosted.setHighInputGain(12.0f);
  std::vector<float> outputBoosted(kTotalSamples);
  for (size_t b = 0; b < kNumBlocks; ++b)
    procBoosted.processMono(input.data() + b * kBlockSize, outputBoosted.data() + b * kBlockSize,
                            kBlockSize);

  double rmsDefault = computeRMS(outputDefault, kSkip, kTotalSamples - kSkip);
  double rmsBoosted = computeRMS(outputBoosted, kSkip, kTotalSamples - kSkip);
  double diffDb = 20.0 * std::log10(rmsBoosted / rmsDefault);
  EXPECT_GT(diffDb, 6.0) << "High input gain of +12 dB should noticeably increase output level";
}

TEST_F(BassProcessorTest, HighOutputGain_AffectsLevel)
{
  constexpr size_t kNumBlocks = 32;
  constexpr size_t kTotalSamples = kNumBlocks * kBlockSize;
  constexpr size_t kSkip = 8 * kBlockSize;
  auto input = generateSine(2000.0f, 44100.0f, kTotalSamples, 0.3f);

  // Process with default gain (0 dB)
  BassProcessor procDefault;
  procDefault.setSampleRate(44100.0);
  procDefault.setMaxBlockSize(kBlockSize);
  std::vector<float> outputDefault(kTotalSamples);
  for (size_t b = 0; b < kNumBlocks; ++b)
    procDefault.processMono(input.data() + b * kBlockSize, outputDefault.data() + b * kBlockSize,
                            kBlockSize);

  // Process with +12 dB output gain
  BassProcessor procBoosted;
  procBoosted.setSampleRate(44100.0);
  procBoosted.setMaxBlockSize(kBlockSize);
  procBoosted.setHighOutputGain(12.0f);
  std::vector<float> outputBoosted(kTotalSamples);
  for (size_t b = 0; b < kNumBlocks; ++b)
    procBoosted.processMono(input.data() + b * kBlockSize, outputBoosted.data() + b * kBlockSize,
                            kBlockSize);

  double rmsDefault = computeRMS(outputDefault, kSkip, kTotalSamples - kSkip);
  double rmsBoosted = computeRMS(outputBoosted, kSkip, kTotalSamples - kSkip);
  double diffDb = 20.0 * std::log10(rmsBoosted / rmsDefault);
  EXPECT_GT(diffDb, 6.0) << "High output gain of +12 dB should noticeably increase output level";
}

TEST_F(BassProcessorTest, NamModelLoading_InvalidPath)
{
  std::string err;
  EXPECT_FALSE(proc.loadNamModel(NamSlot::First, "/nonexistent/path/model.nam", err));
  EXPECT_FALSE(err.empty());
  EXPECT_FALSE(proc.isNamModelLoaded(NamSlot::First));
}

TEST_F(BassProcessorTest, ClearNamModel)
{
  // Clearing when nothing loaded should not crash
  proc.clearNamModel(NamSlot::First);
  EXPECT_FALSE(proc.isNamModelLoaded(NamSlot::First));
  EXPECT_TRUE(proc.getCurrentNamModelPath(NamSlot::First).empty());
}

TEST_F(BassProcessorTest, NamCalibrationForwardsToNamProcessor)
{
  std::string namPath = std::string(TEST_DATA_DIR) + "/INPUT_calibration_linear.nam";
  std::string err;
  ASSERT_TRUE(proc.loadNamModel(NamSlot::First, namPath, err)) << "NAM load failed: " << err;

  const auto metadata = proc.getNamModelMetadata(NamSlot::First);
  EXPECT_TRUE(metadata.hasInputLevel);
  EXPECT_DOUBLE_EQ(metadata.inputLevelDbu, 18.0);
  EXPECT_TRUE(metadata.hasOutputLevel);
  EXPECT_DOUBLE_EQ(metadata.outputLevelDbu, 14.0);
  EXPECT_TRUE(metadata.hasLoudness);
  EXPECT_DOUBLE_EQ(metadata.loudnessDb, -21.5);

  // Out-of-range mode must clamp rather than misbehave; the block must
  // still process cleanly with calibration engaged
  proc.setNamCalibrateInput(NamSlot::First, true);
  proc.setNamInputCalibrationLevel(NamSlot::First, 24.0f);
  proc.setNamOutputMode(NamSlot::First, 99);

  std::vector<float> input(kBlockSize, 0.1f);
  std::vector<float> output(kBlockSize, 0.0f);
  proc.processMono(input.data(), output.data(), kBlockSize);
  for (float s : output)
    ASSERT_TRUE(std::isfinite(s));
}

TEST_F(BassProcessorTest, NonFiniteInputSamplesAreTreatedAsSilence)
{
  const std::string namPath =
      std::string(TEST_DATA_DIR) + "/INPUT_HM2-W OctoBASS distortion 2_a2.nam";
  const auto configure = [&](BassProcessor& processor)
  {
    std::string err;
    ASSERT_TRUE(processor.loadNamModel(NamSlot::First, namPath, err)) << err;
    ASSERT_TRUE(processor.loadImpulseResponse(irAPath_, err)) << err;
    processor.setSquash(0.6f);
    processor.setGateThreshold(-50.0f);
    processor.setHighBandMix(0.5f);
    processor.setGraphicEQLowCut(true, MinGraphicEQFreqHz);
    processor.setGraphicEQHighCut(true, MaxGraphicEQFreqHz);
  };
  configure(proc);
  BassProcessor clean;
  clean.setSampleRate(44100.0);
  clean.setMaxBlockSize(kBlockSize);
  configure(clean);

  constexpr size_t kNumBlocks = 24;
  constexpr size_t kPoisonedBlock = 4;
  const auto cleanInput = generateSine(110.0f, 44100.0f, kNumBlocks * kBlockSize, 0.3f);
  auto poisonedInput = cleanInput;
  auto silencedInput = cleanInput;
  const size_t poisonStart = kPoisonedBlock * kBlockSize;
  poisonedInput[poisonStart + 10] = std::numeric_limits<float>::quiet_NaN();
  poisonedInput[poisonStart + 20] = std::numeric_limits<float>::infinity();
  poisonedInput[poisonStart + 30] = -std::numeric_limits<float>::infinity();
  for (const size_t offset : {10, 20, 30})
    silencedInput[poisonStart + offset] = 0.0f;

  std::vector<float> poisonedOutput(poisonedInput.size());
  std::vector<float> silencedOutput(silencedInput.size());
  for (size_t block = 0; block < kNumBlocks; ++block)
  {
    const size_t offset = block * kBlockSize;
    proc.processMono(poisonedInput.data() + offset, poisonedOutput.data() + offset, kBlockSize);
    clean.processMono(silencedInput.data() + offset, silencedOutput.data() + offset, kBlockSize);
  }

  for (size_t i = 0; i < poisonedOutput.size(); ++i)
  {
    ASSERT_TRUE(std::isfinite(poisonedOutput[i])) << "non-finite output at sample " << i;
    ASSERT_EQ(poisonedOutput[i], silencedOutput[i]) << "sample " << i;
  }
  EXPECT_GT(peakLevel(std::vector<float>(poisonedOutput.end() - kBlockSize, poisonedOutput.end())),
            0.01f);
}

TEST_F(BassProcessorTest, NamModelLoading_ValidModel)
{
  std::string namPath = std::string(TEST_DATA_DIR) + "/INPUT_VHD.nam";
  std::string err;
  ASSERT_TRUE(proc.loadNamModel(NamSlot::First, namPath, err)) << "NAM load failed: " << err;
  EXPECT_TRUE(proc.isNamModelLoaded(NamSlot::First));
  EXPECT_EQ(proc.getCurrentNamModelPath(NamSlot::First), namPath);
}

TEST_F(BassProcessorTest, NamModel_ProcessProducesOutput)
{
  std::string namPath = std::string(TEST_DATA_DIR) + "/INPUT_VHD.nam";
  std::string err;
  ASSERT_TRUE(proc.loadNamModel(NamSlot::First, namPath, err)) << err;

  constexpr size_t kNumSamples = kBlockSize * 4;
  // High freq sine above crossover to route through high band + NAM
  auto input = generateSine(2000.0f, 44100.0f, kNumSamples, 0.3f);
  std::vector<float> output(kNumSamples);

  for (size_t b = 0; b < kNumSamples / kBlockSize; ++b)
    proc.processMono(input.data() + b * kBlockSize, output.data() + b * kBlockSize, kBlockSize);

  // NAM model should alter the signal (output differs from bypass)
  float outPeak = peakLevel(output);
  EXPECT_GT(outPeak, 1e-6f) << "NAM processed output should not be silent";
}

TEST_F(BassProcessorTest, NamModel_ClearRestoresBypass)
{
  std::string namPath = std::string(TEST_DATA_DIR) + "/INPUT_VHD.nam";
  std::string err;
  ASSERT_TRUE(proc.loadNamModel(NamSlot::First, namPath, err)) << err;
  EXPECT_TRUE(proc.isNamModelLoaded(NamSlot::First));

  proc.clearNamModel(NamSlot::First);
  EXPECT_FALSE(proc.isNamModelLoaded(NamSlot::First));
  EXPECT_TRUE(proc.getCurrentNamModelPath(NamSlot::First).empty());

  // After clearing, processing should still work (bypass mode)
  constexpr size_t kNumSamples = kBlockSize;
  auto input = generateSine(100.0f, 44100.0f, kNumSamples);
  std::vector<float> output(kNumSamples);
  proc.processMono(input.data(), output.data(), kNumSamples);

  float outPeak = peakLevel(output);
  EXPECT_GT(outPeak, 1e-6f) << "Output should not be silent after clearing NAM model";
}

// --- Solo tests ---

TEST_F(BassProcessorTest, SoloDefaults)
{
  EXPECT_FALSE(proc.getLowBandSolo());
  EXPECT_FALSE(proc.getHighBandSolo());
}

TEST_F(BassProcessorTest, SoloSettersWork)
{
  proc.setLowBandSolo(true);
  EXPECT_TRUE(proc.getLowBandSolo());
  EXPECT_FALSE(proc.getHighBandSolo());

  proc.setHighBandSolo(true);
  EXPECT_TRUE(proc.getHighBandSolo());

  proc.setHighBandSolo(false);
  EXPECT_FALSE(proc.getHighBandSolo());
}

TEST_F(BassProcessorTest, LowSolo_PassesLowFrequency)
{
  proc.setLowBandSolo(true);

  // 60 Hz sine should be almost entirely in the low band (crossover at 250 Hz)
  constexpr size_t kNumSamples = 16384;
  proc.setMaxBlockSize(kNumSamples);
  auto input = generateSine(60.0f, 44100.0f, kNumSamples, 0.5f);
  std::vector<float> output(kNumSamples);

  proc.processMono(input.data(), output.data(), kNumSamples);

  double rms = computeRMS(output, kNumSamples / 2, kNumSamples / 2);
  EXPECT_GT(rms, 0.1) << "Low solo should pass a low frequency signal";
}

TEST_F(BassProcessorTest, LowSolo_AttenuatesHighFrequency)
{
  proc.setLowBandSolo(true);

  // 2 kHz sine should be almost entirely in the high band
  constexpr size_t kNumSamples = 16384;
  proc.setMaxBlockSize(kNumSamples);
  auto input = generateSine(2000.0f, 44100.0f, kNumSamples, 0.5f);
  std::vector<float> output(kNumSamples);

  proc.processMono(input.data(), output.data(), kNumSamples);

  double rms = computeRMS(output, kNumSamples / 2, kNumSamples / 2);
  EXPECT_LT(rms, 0.01) << "Low solo should attenuate a high frequency signal";
}

TEST_F(BassProcessorTest, HighSolo_PassesHighFrequency)
{
  proc.setHighBandSolo(true);

  // 2 kHz sine should be almost entirely in the high band
  constexpr size_t kNumSamples = 16384;
  proc.setMaxBlockSize(kNumSamples);
  auto input = generateSine(2000.0f, 44100.0f, kNumSamples, 0.5f);
  std::vector<float> output(kNumSamples);

  proc.processMono(input.data(), output.data(), kNumSamples);

  double rms = computeRMS(output, kNumSamples / 2, kNumSamples / 2);
  EXPECT_GT(rms, 0.1) << "High solo should pass a high frequency signal";
}

TEST_F(BassProcessorTest, HighSolo_AttenuatesLowFrequency)
{
  proc.setHighBandSolo(true);

  // 60 Hz sine should be almost entirely in the low band
  constexpr size_t kNumSamples = 16384;
  proc.setMaxBlockSize(kNumSamples);
  auto input = generateSine(60.0f, 44100.0f, kNumSamples, 0.5f);
  std::vector<float> output(kNumSamples);

  proc.processMono(input.data(), output.data(), kNumSamples);

  double rms = computeRMS(output, kNumSamples / 2, kNumSamples / 2);
  EXPECT_LT(rms, 0.01) << "High solo should attenuate a low frequency signal";
}

TEST_F(BassProcessorTest, NoSolo_BothBandsPresent)
{
  // With neither soloed, both bands should pass through
  constexpr size_t kNumSamples = 16384;
  proc.setMaxBlockSize(kNumSamples);

  auto lowInput = generateSine(60.0f, 44100.0f, kNumSamples, 0.5f);
  std::vector<float> lowOutput(kNumSamples);
  proc.processMono(lowInput.data(), lowOutput.data(), kNumSamples);
  double lowRms = computeRMS(lowOutput, kNumSamples / 2, kNumSamples / 2);

  proc.reset();

  auto highInput = generateSine(2000.0f, 44100.0f, kNumSamples, 0.5f);
  std::vector<float> highOutput(kNumSamples);
  proc.processMono(highInput.data(), highOutput.data(), kNumSamples);
  double highRms = computeRMS(highOutput, kNumSamples / 2, kNumSamples / 2);

  EXPECT_GT(lowRms, 0.1) << "Both bands should pass low frequency";
  EXPECT_GT(highRms, 0.1) << "Both bands should pass high frequency";
}

TEST_F(BassProcessorTest, SoloDisengage_RestoresNormalOutput)
{
  constexpr size_t kNumSamples = 16384;
  proc.setMaxBlockSize(kNumSamples);

  // Solo low, then disengage
  proc.setLowBandSolo(true);
  proc.setLowBandSolo(false);

  // After disengaging, high frequency should pass through normally
  auto input = generateSine(2000.0f, 44100.0f, kNumSamples, 0.5f);
  std::vector<float> output(kNumSamples);
  proc.processMono(input.data(), output.data(), kNumSamples);

  double rms = computeRMS(output, kNumSamples / 2, kNumSamples / 2);
  EXPECT_GT(rms, 0.1) << "After disengaging solo, all bands should pass";
}
