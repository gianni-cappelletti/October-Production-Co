#include "octobass-core/BassProcessor.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <utility>

namespace octob
{

namespace
{

constexpr float kLevelSmoothingSeconds = 0.005f;

void applyGain(LinearSmoother& gain, Sample* samples, FrameCount numFrames)
{
  if (!gain.isRamping())
  {
    const float constantGain = gain.target();
    for (FrameCount i = 0; i < numFrames; ++i)
      samples[i] *= constantGain;
    return;
  }

  for (FrameCount i = 0; i < numFrames; ++i)
    samples[i] *= gain.next();
}

// Bit test instead of std::isfinite, which -ffinite-math-only may fold to true
bool isFiniteSample(Sample sample)
{
  uint32_t bits = 0;
  std::memcpy(&bits, &sample, sizeof(bits));
  constexpr uint32_t exponentMask = 0x7f800000u;
  return (bits & exponentMask) != exponentMask;
}

void copyFiniteSamples(const Sample* input, Sample* output, FrameCount numFrames)
{
  for (FrameCount i = 0; i < numFrames; ++i)
    output[i] = isFiniteSample(input[i]) ? input[i] : 0.0f;
}

void crossfade(LinearSmoother& wetMix, const Sample* dry, const Sample* wet, Sample* output,
               FrameCount numFrames)
{
  if (!wetMix.isRamping())
  {
    const float wetGain = wetMix.target();
    const float dryGain = 1.0f - wetGain;
    for (FrameCount i = 0; i < numFrames; ++i)
      output[i] = dry[i] * dryGain + wet[i] * wetGain;
    return;
  }

  for (FrameCount i = 0; i < numFrames; ++i)
  {
    const float wetGain = wetMix.next();
    output[i] = dry[i] * (1.0f - wetGain) + wet[i] * wetGain;
  }
}

}  // namespace

BassProcessor::BassProcessor()
    : lowBandLevelDb_(DefaultBandLevelDb),
      highInputGainDb_(DefaultHighInputGainDb),
      highOutputGainDb_(DefaultHighOutputGainDb),
      outputGainDb_(DefaultOutputGainDb),
      lowBandSolo_(false),
      highBandSolo_(false),
      currentMakeupLinear_(1.0f),
      makeupSmoothCoeff_(0.0f),
      lowBandLevelGain_(dbToLinear(DefaultBandLevelDb)),
      highInputGain_(dbToLinear(DefaultHighInputGainDb)),
      highOutputGain_(dbToLinear(DefaultHighOutputGainDb)),
      outputGain_(dbToLinear(DefaultOutputGainDb)),
      dryWetMix_(DefaultDryWetMix),
      highBandMix_(DefaultHighBandMix)
{
  // Configure IRProcessor for single-slot operation
  irProcessor_.setIRAEnabled(true);
  irProcessor_.setIRBEnabled(false);
  irProcessor_.setBlend(-1.0f);  // 100% IR A
  irProcessor_.setDynamicModeEnabled(false);
  irProcessor_.setOutputGain(0.0f);
}

BassProcessor::~BassProcessor() = default;

void BassProcessor::setSampleRate(SampleRate sampleRate)
{
  graphicEQ_.setSampleRate(sampleRate);
  crossover_.setSampleRate(sampleRate);
  compressor_.setSampleRate(sampleRate);
  for (auto& nam : namSlots_)
    nam.setSampleRate(sampleRate);
  irProcessor_.setSampleRate(sampleRate);
  noiseGate_.setSampleRate(sampleRate);

  // 5ms smoothing on static makeup gain to prevent clicks during parameter changes
  constexpr float kMakeupSmoothMs = 5.0f;
  float srFloat = static_cast<float>(sampleRate);
  makeupSmoothCoeff_ = 1.0f - std::exp(-1.0f / (srFloat * kMakeupSmoothMs * 0.001f));

  for (auto* smoother : levelSmoothers())
    smoother->setRampLength(sampleRate, kLevelSmoothingSeconds);
  snapSmoothersOnNextBlock_ = true;
  allocateDelays();
}

void BassProcessor::setMaxBlockSize(FrameCount maxBlockSize)
{
  eqBuffer_.resize(maxBlockSize, 0.0f);
  lowBandBuffer_.resize(maxBlockSize, 0.0f);
  highBandBuffer_.resize(maxBlockSize, 0.0f);
  dryBuffer_.resize(maxBlockSize, 0.0f);
  dryHighBandBuffer_.resize(maxBlockSize, 0.0f);
  maxBlockSize_ = maxBlockSize;
  for (auto& nam : namSlots_)
    nam.setMaxBlockSize(maxBlockSize);
  irProcessor_.setMaxBlockSize(maxBlockSize);
  allocateDelays();
}

bool BassProcessor::loadImpulseResponse(const std::string& filepath, std::string& errorMessage)
{
  if (irProcessor_.loadImpulseResponse1(filepath, errorMessage))
  {
    setCurrentIRPath(filepath);
    stageDelaysIfTooSmall();
    return true;
  }
  return false;
}

void BassProcessor::clearImpulseResponse()
{
  irProcessor_.clearImpulseResponse1();
  setCurrentIRPath({});
}

bool BassProcessor::isIRLoaded() const
{
  return irProcessor_.isIR1Loaded();
}

std::string BassProcessor::getCurrentIRPath() const
{
  const std::lock_guard<std::mutex> lock(irPathMutex_);
  return currentIRPath_;
}

void BassProcessor::setCurrentIRPath(std::string path)
{
  const std::lock_guard<std::mutex> lock(irPathMutex_);
  currentIRPath_ = std::move(path);
}

bool BassProcessor::loadNamModel(NamSlot slot, const std::string& filepath,
                                 std::string& errorMessage)
{
  if (!namSlot(slot).loadModel(filepath, errorMessage))
    return false;
  stageDelaysIfTooSmall();
  return true;
}

void BassProcessor::clearNamModel(NamSlot slot)
{
  namSlot(slot).clearModel();
}

bool BassProcessor::isNamModelLoaded(NamSlot slot) const
{
  return namSlot(slot).isModelLoaded();
}

std::string BassProcessor::getCurrentNamModelPath(NamSlot slot) const
{
  return namSlot(slot).getCurrentModelPath();
}

void BassProcessor::setNamQuality(NamSlot slot, float quality)
{
  namSlot(slot).setQuality(static_cast<double>(quality));
}

int BassProcessor::getNamQualityLevels(NamSlot slot) const
{
  return namSlot(slot).getNumQualityLevels();
}

void BassProcessor::setNamCalibrateInput(NamSlot slot, bool enabled)
{
  namSlot(slot).setCalibrateInput(enabled);
}

void BassProcessor::setNamInputCalibrationLevel(NamSlot slot, float levelDbu)
{
  namSlot(slot).setInputCalibrationLevel(levelDbu);
}

void BassProcessor::setNamOutputMode(NamSlot slot, int mode)
{
  mode = std::clamp(mode, static_cast<int>(NamOutputMode::Raw),
                    static_cast<int>(NamOutputMode::Calibrated));
  namSlot(slot).setOutputMode(static_cast<NamOutputMode>(mode));
}

NamModelMetadata BassProcessor::getNamModelMetadata(NamSlot slot) const
{
  return namSlot(slot).getModelMetadata();
}

void BassProcessor::setNamEnabled(NamSlot slot, bool enabled)
{
  namSlot(slot).setEnabled(enabled);
}

bool BassProcessor::isNamEnabled(NamSlot slot) const
{
  return namSlot(slot).isEnabled();
}

void BassProcessor::setGraphicEQNode(int slot, bool active, float freqHz, float gainDb)
{
  graphicEQ_.setNode(slot, active, freqHz, gainDb);
}

void BassProcessor::setGraphicEQLowCut(bool active, float freqHz)
{
  graphicEQ_.setLowCut(active, freqHz);
}

void BassProcessor::setGraphicEQHighCut(bool active, float freqHz)
{
  graphicEQ_.setHighCut(active, freqHz);
}

void BassProcessor::setCrossoverFrequency(float frequencyHz)
{
  crossover_.setFrequency(frequencyHz);
}

void BassProcessor::setSquash(float amount)
{
  compressor_.setSquash(amount);
}

void BassProcessor::setCompressionMode(int mode)
{
  compressor_.setMode(mode);
}

void BassProcessor::setLowBandLevel(float levelDb)
{
  levelDb = std::clamp(levelDb, MinBandLevelDb, MaxBandLevelDb);
  if (lowBandLevelDb_ == levelDb)
    return;
  lowBandLevelDb_ = levelDb;
  lowBandLevelGain_.setTarget(dbToLinear(levelDb));
}

void BassProcessor::setHighInputGain(float gainDb)
{
  gainDb = std::clamp(gainDb, MinHighInputGainDb, MaxHighInputGainDb);
  if (highInputGainDb_ == gainDb)
    return;
  highInputGainDb_ = gainDb;
  highInputGain_.setTarget(dbToLinear(gainDb));
}

void BassProcessor::setHighOutputGain(float gainDb)
{
  gainDb = std::clamp(gainDb, MinHighOutputGainDb, MaxHighOutputGainDb);
  if (highOutputGainDb_ == gainDb)
    return;
  highOutputGainDb_ = gainDb;
  highOutputGain_.setTarget(dbToLinear(gainDb));
}

void BassProcessor::setOutputGain(float gainDb)
{
  gainDb = std::clamp(gainDb, MinOutputGainDb, MaxOutputGainDb);
  if (outputGainDb_ == gainDb)
    return;
  outputGainDb_ = gainDb;
  outputGain_.setTarget(dbToLinear(gainDb));
}

void BassProcessor::setDryWetMix(float mix)
{
  dryWetMix_.setTarget(std::clamp(mix, 0.0f, 1.0f));
}

void BassProcessor::setGateThreshold(float thresholdDb)
{
  noiseGate_.setThresholdDb(thresholdDb);
}

void BassProcessor::setHighBandMix(float mix)
{
  highBandMix_.setTarget(std::clamp(mix, 0.0f, 1.0f));
}

void BassProcessor::setLowBandSolo(bool solo)
{
  lowBandSolo_ = solo;
}

void BassProcessor::setHighBandSolo(bool solo)
{
  highBandSolo_ = solo;
}

void BassProcessor::processMono(const Sample* input, Sample* output, FrameCount numFrames)
{
  if (numFrames == 0)
    return;

  snapSmoothersIfPending();

  copyFiniteSamples(input, dryBuffer_.data(), numFrames);

  // Apply graphic EQ before crossover
  graphicEQ_.process(dryBuffer_.data(), eqBuffer_.data(), numFrames);

  // Split into low and high bands
  crossover_.process(eqBuffer_.data(), lowBandBuffer_.data(), highBandBuffer_.data(), numFrames);

  pickUpStagedDelays();
  const bool compensating = delays_.capacity() > 0;

  // Save dry high band for wet/dry blend before any processing
  const bool blendHighBand = highBandMix_.isRamping() || highBandMix_.target() < 1.0f;
  if (blendHighBand || compensating)
    std::copy(highBandBuffer_.data(), highBandBuffer_.data() + numFrames,
              dryHighBandBuffer_.data());

  // 1. Apply input gain to high band
  applyGain(highInputGain_, highBandBuffer_.data(), numFrames);

  for (auto& nam : namSlots_)
    nam.process(highBandBuffer_.data(), highBandBuffer_.data(), numFrames);

  // 3. Convolve high band through IR
  irProcessor_.processMono(highBandBuffer_.data(), highBandBuffer_.data(), numFrames);

  // 4. Apply output gain to high band
  applyGain(highOutputGain_, highBandBuffer_.data(), numFrames);

  if (compensating)
    compensateLatency(numFrames);

  // 5. High band wet/dry blend
  if (blendHighBand)
    crossfade(highBandMix_, dryHighBandBuffer_.data(), highBandBuffer_.data(),
              highBandBuffer_.data(), numFrames);

  // Apply compression to low band (skip entirely when squash is off)
  if (compressor_.getSquash() > 0.0f)
  {
    compressor_.process(lowBandBuffer_.data(), lowBandBuffer_.data(), numFrames);

    // Static makeup gain: compensate level based on compressor parameters, not signal.
    // Smoothed over 5ms to prevent clicks during parameter changes.
    float targetMakeupLinear = dbToLinear(compressor_.getStaticMakeupDb());
    for (FrameCount i = 0; i < numFrames; ++i)
    {
      currentMakeupLinear_ += (targetMakeupLinear - currentMakeupLinear_) * makeupSmoothCoeff_;
      lowBandBuffer_[i] *= currentMakeupLinear_;
    }
  }

  // Apply band levels, sum, and output gain into highBandBuffer_ (reused as scratch)
  // Solo: include a band if it's soloed, or if the other band is NOT soloed (normal mode)
  bool includeLow = lowBandSolo_ || !highBandSolo_;
  bool includeHigh = highBandSolo_ || !lowBandSolo_;
  if (!lowBandLevelGain_.isRamping() && !outputGain_.isRamping())
  {
    const float lowBandLevel = lowBandLevelGain_.target();
    const float outputGain = outputGain_.target();
    for (FrameCount i = 0; i < numFrames; ++i)
    {
      float low = includeLow ? lowBandBuffer_[i] * lowBandLevel : 0.0f;
      float high = includeHigh ? highBandBuffer_[i] : 0.0f;
      highBandBuffer_[i] = (low + high) * outputGain;
    }
  }
  else
  {
    for (FrameCount i = 0; i < numFrames; ++i)
    {
      const float lowBandLevel = lowBandLevelGain_.next();
      const float outputGain = outputGain_.next();
      float low = includeLow ? lowBandBuffer_[i] * lowBandLevel : 0.0f;
      float high = includeHigh ? highBandBuffer_[i] : 0.0f;
      highBandBuffer_[i] = (low + high) * outputGain;
    }
  }

  // Noise gate: key signal is the clean pre-split input, applied to the wet sum
  noiseGate_.process(dryBuffer_.data(), highBandBuffer_.data(), highBandBuffer_.data(), numFrames);

  // Dry/wet blend
  crossfade(dryWetMix_, dryBuffer_.data(), highBandBuffer_.data(), output, numFrames);
}

void BassProcessor::snapSmoothersIfPending()
{
  if (!snapSmoothersOnNextBlock_)
    return;
  for (auto* smoother : levelSmoothers())
    smoother->snapToTarget();
  snapSmoothersOnNextBlock_ = false;
}

void BassProcessor::reset()
{
  graphicEQ_.reset();
  crossover_.reset();
  compressor_.reset();
  for (auto& nam : namSlots_)
    nam.reset();
  irProcessor_.reset();
  noiseGate_.reset();
  currentMakeupLinear_ = 1.0f;
  snapSmoothersOnNextBlock_ = true;

  std::fill(eqBuffer_.begin(), eqBuffer_.end(), 0.0f);
  std::fill(lowBandBuffer_.begin(), lowBandBuffer_.end(), 0.0f);
  std::fill(highBandBuffer_.begin(), highBandBuffer_.end(), 0.0f);
  std::fill(dryBuffer_.begin(), dryBuffer_.end(), 0.0f);
  std::fill(dryHighBandBuffer_.begin(), dryHighBandBuffer_.end(), 0.0f);
  delays_.clear();
}

int BassProcessor::getLatencySamples() const
{
  int latency = irProcessor_.getLatencySamples();
  for (const auto& nam : namSlots_)
    latency += nam.getLatencySamples();
  return latency;
}

int BassProcessor::activeLatencySamples() const
{
  int latency = irProcessor_.getLatencySamples();
  for (const auto& nam : namSlots_)
    latency += nam.getActiveLatencySamples();
  return latency;
}

void BassProcessor::CompensationDelays::allocate(size_t capacity)
{
  lowBand.assign(capacity, 0.0f);
  dryHighBand.assign(capacity, 0.0f);
  dry.assign(capacity, 0.0f);
  writePos = 0;
}

void BassProcessor::CompensationDelays::clear()
{
  std::fill(lowBand.begin(), lowBand.end(), 0.0f);
  std::fill(dryHighBand.begin(), dryHighBand.end(), 0.0f);
  std::fill(dry.begin(), dry.end(), 0.0f);
  writePos = 0;
}

size_t BassProcessor::requiredDelayCapacity() const
{
  const int latency = getLatencySamples();
  return latency > 0 ? static_cast<size_t>(latency) + maxBlockSize_ : 0;
}

void BassProcessor::allocateDelays()
{
  // Prepare-time call with no concurrent audio: size the delays directly and
  // drop any staged buffers, which were sized for the old configuration
  const std::lock_guard<std::mutex> lock(delaySwapMutex_);
  hasPendingDelays_.store(false, std::memory_order_release);
  pendingDelays_ = CompensationDelays();
  retiredDelays_ = CompensationDelays();
  const size_t capacity = requiredDelayCapacity();
  if (capacity == 0)
    delays_ = CompensationDelays();
  else
    delays_.allocate(capacity);
  delayCapacity_.store(capacity, std::memory_order_release);
}

void BassProcessor::stageDelaysIfTooSmall()
{
  const std::lock_guard<std::mutex> lock(delaySwapMutex_);
  retiredDelays_ = CompensationDelays();
  const size_t required = requiredDelayCapacity();
  if (required <= delayCapacity_.load(std::memory_order_acquire))
    return;

  pendingDelays_.allocate(required);
  delayCapacity_.store(required, std::memory_order_release);
  hasPendingDelays_.store(true, std::memory_order_release);
}

void BassProcessor::pickUpStagedDelays()
{
  // try_lock keeps this non-blocking: a missed swap is retried next block
  if (!hasPendingDelays_.load(std::memory_order_acquire))
    return;
  std::unique_lock<std::mutex> lock(delaySwapMutex_, std::try_to_lock);
  if (!lock.owns_lock())
    return;
  retiredDelays_ = std::move(delays_);
  delays_ = std::move(pendingDelays_);
  pendingDelays_ = CompensationDelays();
  hasPendingDelays_.store(false, std::memory_order_release);
}

void BassProcessor::compensateLatency(FrameCount numFrames)
{
  const size_t capacity = delays_.capacity();
  const int latency = activeLatencySamples();
  const size_t writePos = delays_.writePos;
  for (FrameCount i = 0; i < numFrames; ++i)
  {
    const size_t pos = (writePos + i) % capacity;
    delays_.lowBand[pos] = lowBandBuffer_[i];
    delays_.dryHighBand[pos] = dryHighBandBuffer_[i];
    delays_.dry[pos] = dryBuffer_[i];
  }
  delays_.writePos = (writePos + numFrames) % capacity;

  // A load can raise the latency a block before its larger buffer is swapped in
  if (static_cast<size_t>(latency) + numFrames > capacity)
    return;

  size_t readPos = (writePos + capacity - static_cast<size_t>(latency)) % capacity;
  for (FrameCount i = 0; i < numFrames; ++i)
  {
    lowBandBuffer_[i] = delays_.lowBand[readPos];
    dryHighBandBuffer_[i] = delays_.dryHighBand[readPos];
    dryBuffer_[i] = delays_.dry[readPos];
    readPos = readPos + 1 == capacity ? 0 : readPos + 1;
  }
}

}  // namespace octob
