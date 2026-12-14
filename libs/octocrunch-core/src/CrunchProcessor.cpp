#include "octocrunch-core/CrunchProcessor.hpp"

#include <NAM/dsp.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cmath>
#include <json.hpp>
#include <stdexcept>
#include <vector>

#include "octob-nam/ModelRateBridge.hpp"
#include "octob-nam/NamModelLoader.hpp"
#include "octocrunch-core/DcBlocker.hpp"

namespace octob
{

namespace
{
constexpr double kFallbackModelRate = 48000.0;
constexpr float kRampSeconds = 0.05f;
constexpr float kCrossfadeTopGain = 2.0f;
// Level of capture G02 above G01 over the NAM v3 input signal.
constexpr float kSettingTwoAboveSettingOneDb = 12.3f;

float decibelsToGain(float decibels)
{
  return std::pow(10.0f, decibels / 20.0f);
}

float knobToCondition(float gain)
{
  return (gain - kCrunchGainMin) / (kCrunchGainMax - kCrunchGainMin);
}

// The model has no training data between settings 1 and 2, where the deck's
// level rises by about 12 dB. Below setting 2 the output blends the model at
// settings 1 and 2 with a weight that makes the level rise evenly in dB.
float settingTwoWeight(float gain)
{
  if (gain >= kCrossfadeTopGain)
    return 1.0f;
  static const float levelRatio = std::pow(10.0f, kSettingTwoAboveSettingOneDb / 20.0f);
  const float position = (gain - kCrunchGainMin) / (kCrossfadeTopGain - kCrunchGainMin);
  return (std::pow(levelRatio, position) - 1.0f) / (levelRatio - 1.0f);
}

float makeupDb(float gain)
{
  return gain >= kCrossfadeTopGain ? 0.0f
                                   : kCrunchSettingOneMakeupDb * (kCrossfadeTopGain - gain) /
                                         (kCrossfadeTopGain - kCrunchGainMin);
}

// Model loudness at evenly spaced knob positions, from metadata.octocrunch
class KnobLoudness
{
 public:
  static KnobLoudness fromModelJson(std::string_view modelJson)
  {
    KnobLoudness loudness;
    const auto parsed = nlohmann::json::parse(modelJson, nullptr, false);
    if (parsed.is_discarded() || !parsed.contains("metadata"))
      return loudness;
    const auto& metadata = parsed["metadata"];
    if (!metadata.contains("octocrunch"))
      return loudness;
    const auto& octocrunch = metadata["octocrunch"];
    if (!octocrunch.contains("loudness_db") || !octocrunch.contains("loudness_step"))
      return loudness;
    loudness.step_ = octocrunch["loudness_step"].get<float>();
    loudness.decibels_ = octocrunch["loudness_db"].get<std::vector<float>>();
    const auto expected =
        static_cast<size_t>(std::lround((kCrunchGainMax - kCrunchGainMin) / loudness.step_)) + 1;
    if (loudness.step_ <= 0.0f || loudness.decibels_.size() != expected)
      loudness.decibels_.clear();
    return loudness;
  }

  bool empty() const { return decibels_.empty(); }

  // Gain that brings the output at this knob position to the level at
  // kCrossfadeTopGain. Below it the output is a blend of settings 1 and 2 plus
  // the setting-1 makeup, whose level moves evenly in dB between the two.
  float levellingDb(float gain) const
  {
    if (empty())
      return 0.0f;
    const float reference = at(kCrossfadeTopGain);
    if (gain >= kCrossfadeTopGain)
      return reference - at(gain);
    const float settingOneShortfall = reference - at(kCrunchGainMin) - kCrunchSettingOneMakeupDb;
    return settingOneShortfall * (kCrossfadeTopGain - gain) / (kCrossfadeTopGain - kCrunchGainMin);
  }

 private:
  float at(float gain) const
  {
    const float position = (gain - kCrunchGainMin) / step_;
    const auto last = decibels_.size() - 1;
    const auto index = std::min(static_cast<size_t>(position), last - 1);
    const float fraction = std::min(position - static_cast<float>(index), 1.0f);
    return decibels_[index] + fraction * (decibels_[index + 1] - decibels_[index]);
  }

  float step_ = 0.0f;
  std::vector<float> decibels_;
};

class LinearRamp
{
 public:
  void configure(double sampleRate, float value)
  {
    rampSamples_ = std::max(1, static_cast<int>(std::lround(sampleRate * kRampSeconds)));
    snapTo(value);
  }

  void snapTo(float value)
  {
    current_ = target_ = value;
    remaining_ = 0;
  }

  void setTarget(float value)
  {
    if (value == target_)
      return;
    target_ = value;
    remaining_ = rampSamples_;
    step_ = (target_ - current_) / static_cast<float>(rampSamples_);
  }

  float next()
  {
    if (remaining_ > 0)
      current_ = --remaining_ == 0 ? target_ : current_ + step_;
    return current_;
  }

  void apply(float* audio, int numFrames)
  {
    for (int i = 0; i < numFrames; ++i)
      audio[i] *= next();
  }

 private:
  float current_ = 0.0f;
  float target_ = 0.0f;
  float step_ = 0.0f;
  int rampSamples_ = 1;
  int remaining_ = 0;
};

struct Channel
{
  const KnobLoudness* loudness = nullptr;
  std::unique_ptr<nam::DSP> model;
  std::unique_ptr<nam::DSP> settingOneModel;
  ModelRateBridge bridge;
  DcBlocker dcBlocker;
  LinearRamp knob;
  LinearRamp inputTrim;
  LinearRamp outputTrim;
  LinearRamp autoLevel;
  std::vector<float> condition;
  std::vector<float> settingOneCondition;
  std::vector<float> settingTwoWeights;
  std::vector<float> levelGains;
  std::vector<float> settingOneOutput;
  std::vector<float> modelOutput;

  void runModel(float* audio, float* output, int numFrames)
  {
    for (int i = 0; i < numFrames; ++i)
    {
      const float gain = knob.next();
      const auto n = static_cast<size_t>(i);
      condition[n] = knobToCondition(std::max(gain, kCrossfadeTopGain));
      settingTwoWeights[n] = settingTwoWeight(gain);
      levelGains[n] =
          decibelsToGain(makeupDb(gain) + autoLevel.next() * loudness->levellingDb(gain));
    }
    float* settingOneInputs[2] = {audio, settingOneCondition.data()};
    float* settingOneOut = settingOneOutput.data();
    settingOneModel->process(settingOneInputs, &settingOneOut, numFrames);
    float* inputs[2] = {audio, condition.data()};
    model->process(inputs, &output, numFrames);
    for (int i = 0; i < numFrames; ++i)
    {
      const auto n = static_cast<size_t>(i);
      output[i] = levelGains[n] *
                  (settingOneOutput[n] + settingTwoWeights[n] * (output[i] - settingOneOutput[n]));
    }
  }
};
}  // namespace

struct CrunchProcessor::Impl
{
  KnobLoudness loudness;
  std::array<Channel, kMaxChannels> channels;
  double modelRate = kFallbackModelRate;
  int maxHostBlock = 0;
  int maxModelBlock = 0;
  int preparedChannels = 0;
  std::atomic<float> gainTarget{kCrunchGainDefault};
  std::atomic<float> inputTrimDb{kCrunchTrimDefaultDb};
  std::atomic<float> outputTrimDb{kCrunchTrimDefaultDb};
  std::atomic<bool> autoLevel{kCrunchAutoLevelDefault};

  float autoLevelTarget() const { return autoLevel.load(std::memory_order_relaxed) ? 1.0f : 0.0f; }

  void prewarm(Channel& channel)
  {
    channel.model->Reset(modelRate, maxModelBlock);
    channel.settingOneModel->Reset(modelRate, maxModelBlock);
    std::vector<float> silence(static_cast<size_t>(maxModelBlock), 0.0f);
    int remaining = std::max(channel.model->GetPrewarmSamples(), maxModelBlock);
    while (remaining > 0)
    {
      const int n = std::min(remaining, maxModelBlock);
      std::fill(silence.begin(), silence.begin() + n, 0.0f);
      channel.runModel(silence.data(), channel.modelOutput.data(), n);
      remaining -= n;
    }
    channel.dcBlocker.settleAt(channel.modelOutput[0]);
    channel.bridge.reset();
  }
};

CrunchProcessor::CrunchProcessor(std::string_view modelJson) : impl_(std::make_unique<Impl>())
{
  impl_->loudness = KnobLoudness::fromModelJson(modelJson);
  for (auto& channel : impl_->channels)
  {
    channel.loudness = &impl_->loudness;
    channel.model = loadNamModelFromJson(modelJson);
    if (channel.model->NumInputChannels() != 2 || channel.model->NumOutputChannels() != 1)
      throw std::invalid_argument(
          "OctoCRUNCH model must take audio and knob inputs and give one output");
    channel.settingOneModel = loadNamModelFromJson(modelJson);
  }
  const double expectedRate = impl_->channels[0].model->GetExpectedSampleRate();
  impl_->modelRate = expectedRate > 0.0 ? expectedRate : kFallbackModelRate;
}

CrunchProcessor::~CrunchProcessor() = default;
CrunchProcessor::CrunchProcessor(CrunchProcessor&&) noexcept = default;
CrunchProcessor& CrunchProcessor::operator=(CrunchProcessor&&) noexcept = default;

void CrunchProcessor::prepare(double sampleRate, int maxBlockSize, int numChannels)
{
  auto& impl = *impl_;
  impl.maxHostBlock = maxBlockSize;
  impl.preparedChannels = std::clamp(numChannels, 1, kMaxChannels);

  for (auto& channel : impl.channels)
  {
    Channel* target = &channel;
    channel.bridge.prepare(sampleRate, impl.modelRate, maxBlockSize,
                           [target](float* input, float* output, int numFrames)
                           { target->runModel(input, output, numFrames); });
    impl.maxModelBlock = channel.bridge.getMaxModelBlockSize();
    const auto modelBlock = static_cast<size_t>(impl.maxModelBlock);
    channel.condition.assign(modelBlock, 0.0f);
    channel.settingOneCondition.assign(modelBlock, knobToCondition(kCrunchGainMin));
    channel.settingTwoWeights.assign(modelBlock, 1.0f);
    channel.levelGains.assign(modelBlock, 1.0f);
    channel.settingOneOutput.assign(modelBlock, 0.0f);
    channel.modelOutput.assign(modelBlock, 0.0f);
    channel.knob.configure(impl.modelRate, getGain());
    channel.autoLevel.configure(impl.modelRate, impl.autoLevelTarget());
    channel.inputTrim.configure(sampleRate, decibelsToGain(getInputTrimDb()));
    channel.outputTrim.configure(sampleRate, decibelsToGain(getOutputTrimDb()));
    channel.dcBlocker.prepare(sampleRate);
  }

  reset();
}

void CrunchProcessor::setGain(float gain)
{
  impl_->gainTarget.store(std::clamp(gain, kCrunchGainMin, kCrunchGainMax),
                          std::memory_order_relaxed);
}

float CrunchProcessor::getGain() const
{
  return impl_->gainTarget.load(std::memory_order_relaxed);
}

void CrunchProcessor::setInputTrimDb(float decibels)
{
  impl_->inputTrimDb.store(std::clamp(decibels, kCrunchTrimMinDb, kCrunchTrimMaxDb),
                           std::memory_order_relaxed);
}

float CrunchProcessor::getInputTrimDb() const
{
  return impl_->inputTrimDb.load(std::memory_order_relaxed);
}

void CrunchProcessor::setOutputTrimDb(float decibels)
{
  impl_->outputTrimDb.store(std::clamp(decibels, kCrunchTrimMinDb, kCrunchTrimMaxDb),
                            std::memory_order_relaxed);
}

float CrunchProcessor::getOutputTrimDb() const
{
  return impl_->outputTrimDb.load(std::memory_order_relaxed);
}

void CrunchProcessor::process(float* const* channels, int numChannels, int numFrames)
{
  auto& impl = *impl_;
  assert(numFrames <= impl.maxHostBlock && numChannels <= impl.preparedChannels);
  const float gain = getGain();
  const float inputTrim = decibelsToGain(getInputTrimDb());
  const float outputTrim = decibelsToGain(getOutputTrimDb());

  for (int c = 0; c < std::min(numChannels, impl.preparedChannels); ++c)
  {
    auto& channel = impl.channels[static_cast<size_t>(c)];
    channel.knob.setTarget(gain);
    channel.autoLevel.setTarget(impl.autoLevelTarget());
    channel.inputTrim.setTarget(inputTrim);
    channel.outputTrim.setTarget(outputTrim);
    float* audio = channels[c];
    channel.inputTrim.apply(audio, numFrames);
    channel.bridge.process(audio, numFrames);
    channel.dcBlocker.process(audio, numFrames);
    channel.outputTrim.apply(audio, numFrames);
  }
}

void CrunchProcessor::reset()
{
  auto& impl = *impl_;
  if (impl.maxHostBlock <= 0)
    return;
  const float gain = getGain();
  for (int c = 0; c < impl.preparedChannels; ++c)
  {
    auto& channel = impl.channels[static_cast<size_t>(c)];
    channel.knob.snapTo(gain);
    channel.autoLevel.snapTo(impl.autoLevelTarget());
    channel.inputTrim.snapTo(decibelsToGain(getInputTrimDb()));
    channel.outputTrim.snapTo(decibelsToGain(getOutputTrimDb()));
    impl.prewarm(channel);
  }
}

void CrunchProcessor::setAutoLevel(bool enabled)
{
  impl_->autoLevel.store(enabled, std::memory_order_relaxed);
}

bool CrunchProcessor::getAutoLevel() const
{
  return impl_->autoLevel.load(std::memory_order_relaxed);
}

int CrunchProcessor::getLatencySamples() const
{
  return impl_->channels[0].bridge.getLatencySamples();
}

double CrunchProcessor::getModelSampleRate() const
{
  return impl_->modelRate;
}

}  // namespace octob
