#include "octobass-core/NamProcessor.hpp"

#include <NAM/dsp.h>
#include <NAM/get_dsp.h>
#include <NAM/slimmable.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <json.hpp>
#include <mutex>
#include <set>
#include <stdexcept>
#include <type_traits>
#include <vector>

#include "octob-nam/ModelRateBridge.hpp"
#include "octob-nam/NamModelLoader.hpp"
#include "octobass-core/Types.hpp"

namespace
{
// NAM core does not expose the granularity of SetSlimmableSize through the
// SlimmableModel interface, so the level count is recovered from the model
// file's JSON config using the same rules the architectures apply:
//  - SlimmableContainer activates one of its submodels, so the level count is
//    the submodel count (container.cpp, SetSlimmableSize).
//  - A slimmable WaveNet maps quality to floor(quality * N) over each layer
//    array's N allowed channel counts (wavenet/slimmable.cpp,
//    ratio_to_channels), so the levels are the union of the i/N breakpoints
//    across arrays, plus one.
int countSlimmableWavenetLevels(const nlohmann::json& config)
{
  // IEEE-754 division is correctly rounded, so equal fractions from different
  // arrays (1/2 and 2/4) collapse to the same breakpoint
  std::set<double> breakpoints;

  if (!config.contains("layers") || !config["layers"].is_array())
    return 1;

  for (const auto& layer : config["layers"])
  {
    if (!layer.contains("slimmable") || !layer["slimmable"].is_object())
      continue;

    const auto& slim = layer["slimmable"];
    std::size_t numAllowed = 0;
    if (slim.contains("kwargs") && slim["kwargs"].contains("allowed_channels"))
      numAllowed = slim["kwargs"]["allowed_channels"].size();
    else if (layer.contains("channels"))
      // SlimmableWavenetConfig::create assumes [1..channels] when the
      // allowed_channels list is missing
      numAllowed = layer["channels"].get<std::size_t>();

    for (std::size_t i = 1; i < numAllowed; ++i)
      breakpoints.insert(static_cast<double>(i) / static_cast<double>(numAllowed));
  }

  return static_cast<int>(breakpoints.size()) + 1;
}

int countQualityLevels(const std::string& filepath)
{
  try
  {
    std::ifstream stream(filepath);
    const auto json = nlohmann::json::parse(stream);
    const auto architecture = json.value("architecture", std::string{});

    if (architecture == "SlimmableContainer")
      return static_cast<int>(json.at("config").at("submodels").size());
    if (architecture == "WaveNet")
      return countSlimmableWavenetLevels(json.at("config"));
    return 1;
  }
  catch (const std::exception&)
  {
    // The model itself loaded, so it has at least the slim/full distinction
    // that made it a SlimmableModel
    return 2;
  }
}
}  // namespace

namespace octob
{

namespace
{
// Same 5ms one-pole constant BassProcessor uses for its makeup gain; keeps
// calibration steps (model swap, mode change) click-free
float gainSmoothingCoeff(double sampleRate)
{
  constexpr float kSmoothMs = 5.0f;
  return 1.0f - std::exp(-1.0f / (static_cast<float>(sampleRate) * kSmoothMs * 0.001f));
}

float onOffFadeStep(double sampleRate)
{
  constexpr float kOnOffFadeMs = 10.0f;
  return 1.0f / (static_cast<float>(sampleRate) * kOnOffFadeMs * 0.001f);
}

// Rate assumed for models whose file does not record one, as in the NAM plugin
constexpr double kDefaultModelRate = 48000.0;

NamModelMetadata readModelMetadata(nam::DSP* model)
{
  NamModelMetadata metadata;
  if (model == nullptr)
    return metadata;

  metadata.hasInputLevel = model->HasInputLevel();
  if (metadata.hasInputLevel)
    metadata.inputLevelDbu = model->GetInputLevel();
  metadata.hasOutputLevel = model->HasOutputLevel();
  if (metadata.hasOutputLevel)
    metadata.outputLevelDbu = model->GetOutputLevel();
  // GetLoudness throws when the model has no loudness, so the guard is load-bearing
  metadata.hasLoudness = model->HasLoudness();
  if (metadata.hasLoudness)
    metadata.loudnessDb = model->GetLoudness();
  return metadata;
}
// A model together with what it needs to run at the host rate: the bridge to
// its training rate, and a delay line that keeps the dry signal aligned with
// the bridge's latency for the on/off fade.
struct NamEngine
{
  std::unique_ptr<nam::DSP> model;
  ModelRateBridge bridge;
  double modelRate = kDefaultModelRate;
  int latencySamples = 0;
  std::vector<float> modelInput;
  std::vector<float> warmUpOutput;
  std::vector<float> dryDelay;
  size_t dryWritePos = 0;

  explicit NamEngine(std::unique_ptr<nam::DSP> loaded) : model(std::move(loaded))
  {
    const double expectedRate = model->GetExpectedSampleRate();
    modelRate = expectedRate > 0.0 ? expectedRate : kDefaultModelRate;
  }

  void prepare(double hostRate, int maxBlockSize)
  {
    bridge.prepare(hostRate, modelRate, maxBlockSize,
                   [this](float* input, float* output, int numFrames)
                   { runModel(input, output, numFrames); });
    modelInput.assign(static_cast<size_t>(bridge.getMaxModelBlockSize()), 0.0f);
    warmUpOutput.assign(modelInput.size(), 0.0f);
    latencySamples = bridge.getLatencySamples();
    dryDelay.assign(latencySamples > 0 ? static_cast<size_t>(latencySamples + maxBlockSize) : 0,
                    0.0f);
    reset();
  }

  void runModel(const float* input, float* output, int numFrames)
  {
    std::copy(input, input + numFrames, modelInput.begin());
    float* modelIn = modelInput.data();
    model->process(&modelIn, &output, numFrames);
  }

  void reset()
  {
    const int maxModelBlock = bridge.getMaxModelBlockSize();
    model->ResetAndPrewarm(modelRate, maxModelBlock);
    // NAM's buffer-based architectures grow their buffers on the first block
    // larger than any seen so far; a silent full-size block here keeps that
    // allocation off the audio thread
    std::fill(modelInput.begin(), modelInput.end(), 0.0f);
    runModel(modelInput.data(), warmUpOutput.data(), maxModelBlock);
    bridge.reset();
    std::fill(dryDelay.begin(), dryDelay.end(), 0.0f);
    dryWritePos = 0;
  }

  void delayDry(const float* input, float* delayed, size_t numFrames)
  {
    const size_t size = dryDelay.size();
    size_t readPos = (dryWritePos + size - static_cast<size_t>(latencySamples)) % size;
    for (size_t i = 0; i < numFrames; ++i)
    {
      dryDelay[dryWritePos] = input[i];
      delayed[i] = dryDelay[readPos];
      dryWritePos = dryWritePos + 1 == size ? 0 : dryWritePos + 1;
      readPos = readPos + 1 == size ? 0 : readPos + 1;
    }
  }
};

}  // namespace

static_assert(std::is_same_v<NAM_SAMPLE, float>, "NamProcessor runs NAM on float samples");

struct NamProcessor::Impl
{
  // Active engine, only touched by the audio thread (after initial setup)
  std::unique_ptr<NamEngine> engine;
  std::string modelPath;
  double sampleRate = 44100.0;
  int maxBlockSize = 0;

  // Latency of the most recently loaded model, for the host. Written on the
  // message thread, read from any thread.
  std::atomic<int> reportedLatency{0};

  // Thread-safe model swap: message thread stages a fully-prepared engine here,
  // audio thread picks it up at the start of the next process() call. The
  // mutex guards the unique_ptr handoff itself (pendingEngine, the paths, and
  // the move into engine); the atomics let the audio thread skip the lock
  // entirely when nothing is staged.
  std::mutex swapMutex;
  std::unique_ptr<NamEngine> pendingEngine;
  std::string pendingModelPath;
  std::atomic<bool> hasPendingModel{false};
  std::atomic<bool> pendingClear{false};

  // The audio thread parks the displaced engine here instead of destroying it
  // (destruction allocates/frees, which is not real-time safe); the next
  // message-thread call that takes swapMutex releases it. The message thread
  // always empties this slot before staging new work, so the audio thread
  // never overwrites a still-parked model.
  std::unique_ptr<NamEngine> retiredEngine;

  double quality = 1.0;
  // Message-thread only, like the load/clear calls that update it
  int numQualityLevels = 0;

  // Calibration controls: written by the host wrapper's per-block setters,
  // read on the audio thread. Raw/off defaults keep the processor neutral
  // until the wrapper forwards its parameters.
  std::atomic<bool> calibrateInput{false};
  std::atomic<float> inputCalibrationLevelDbu{DefaultNamInputCalibrationLevelDbu};
  std::atomic<int> outputMode{static_cast<int>(NamOutputMode::Raw)};

  // Smoothed calibration gains, audio thread only
  float currentInputGainLinear = 1.0f;
  float currentOutputGainLinear = 1.0f;
  float gainSmoothCoeff = gainSmoothingCoeff(44100.0);

  std::atomic<bool> enabled{true};

  float currentWetMix = 1.0f;
  float wetMixStep = onOffFadeStep(44100.0);
  std::vector<float> dryBuffer;

  // Both target computations require a loaded model (audio thread, post-swap)
  float calibrationInputTargetLinear()
  {
    const auto& model = engine->model;
    if (!calibrateInput.load(std::memory_order_relaxed) || !model->HasInputLevel())
      return 1.0f;
    return dbToLinear(inputCalibrationLevelDbu.load(std::memory_order_relaxed) -
                      static_cast<float>(model->GetInputLevel()));
  }

  float calibrationOutputTargetLinear()
  {
    const auto& model = engine->model;
    switch (static_cast<NamOutputMode>(outputMode.load(std::memory_order_relaxed)))
    {
      case NamOutputMode::Normalized:
        if (model->HasLoudness())
          return dbToLinear(
              static_cast<float>(NamNormalizedTargetLoudnessDb - model->GetLoudness()));
        break;
      case NamOutputMode::Calibrated:
        if (model->HasOutputLevel())
          return dbToLinear(static_cast<float>(model->GetOutputLevel()) -
                            inputCalibrationLevelDbu.load(std::memory_order_relaxed));
        break;
      case NamOutputMode::Raw:
        break;
    }
    return 1.0f;
  }

  void applyQuality(nam::DSP* target) const
  {
    if (auto* slimmable = dynamic_cast<nam::SlimmableModel*>(target))
      slimmable->SetSlimmableSize(quality);
  }

  bool isPrepared() const { return maxBlockSize > 0; }

  // Prepare-time call with no concurrent audio
  void prepareEngines()
  {
    if (!isPrepared())
      return;

    const std::lock_guard<std::mutex> lock(swapMutex);
    if (engine)
      engine->prepare(sampleRate, maxBlockSize);
    if (hasPendingModel.load(std::memory_order_acquire) && pendingEngine)
      pendingEngine->prepare(sampleRate, maxBlockSize);
    publishLatencyLocked();
  }

  void resetEngines()
  {
    if (!isPrepared())
      return;

    if (engine)
      engine->reset();
    const std::lock_guard<std::mutex> lock(swapMutex);
    if (hasPendingModel.load(std::memory_order_acquire) && pendingEngine)
      pendingEngine->reset();
  }

  // Requires swapMutex
  void publishLatencyLocked()
  {
    int latency = 0;
    if (pendingClear.load(std::memory_order_acquire))
      latency = 0;
    else if (hasPendingModel.load(std::memory_order_acquire) && pendingEngine)
      latency = pendingEngine->latencySamples;
    else if (engine)
      latency = engine->latencySamples;
    reportedLatency.store(latency, std::memory_order_release);
  }

  void consumePending()
  {
    if (!pendingClear.load(std::memory_order_acquire) &&
        !hasPendingModel.load(std::memory_order_acquire))
      return;

    // try_lock keeps the audio thread non-blocking: if the message thread is
    // mid-stage, the swap is simply picked up on the next block
    std::unique_lock<std::mutex> lock(swapMutex, std::try_to_lock);
    if (!lock.owns_lock())
      return;

    if (pendingClear.load(std::memory_order_acquire))
    {
      if (engine)
        retiredEngine = std::move(engine);
      modelPath.clear();
      pendingClear.store(false, std::memory_order_release);
    }
    if (hasPendingModel.load(std::memory_order_acquire))
    {
      if (engine)
        retiredEngine = std::move(engine);
      engine = std::move(pendingEngine);
      // swap, not move: the old path's heap allocation is then freed by the
      // message thread when pendingModelPath is next reassigned
      modelPath.swap(pendingModelPath);
      hasPendingModel.store(false, std::memory_order_release);
    }
  }

  void runModel(const float* input, float* output, size_t numFrames)
  {
    const float inputTarget = calibrationInputTargetLinear();
    const float outputTarget = calibrationOutputTargetLinear();
    float inputGain = currentInputGainLinear;
    float outputGain = currentOutputGainLinear;
    const float coeff = gainSmoothCoeff;

    if (inputTarget == 1.0f && inputGain == 1.0f)
    {
      if (input != output)
        std::copy(input, input + numFrames, output);
    }
    else
    {
      for (size_t i = 0; i < numFrames; ++i)
      {
        inputGain += (inputTarget - inputGain) * coeff;
        output[i] = input[i] * inputGain;
      }
    }

    engine->bridge.process(output, static_cast<int>(numFrames));

    if (outputTarget != 1.0f || outputGain != 1.0f)
    {
      for (size_t i = 0; i < numFrames; ++i)
      {
        outputGain += (outputTarget - outputGain) * coeff;
        output[i] *= outputGain;
      }
    }

    constexpr float kSnapEpsilon = 1.0e-6f;
    if (std::abs(inputGain - inputTarget) < kSnapEpsilon)
      inputGain = inputTarget;
    if (std::abs(outputGain - outputTarget) < kSnapEpsilon)
      outputGain = outputTarget;
    currentInputGainLinear = inputGain;
    currentOutputGainLinear = outputGain;
  }

  void blendWithDry(float* output, size_t numFrames, float wetTarget)
  {
    if (currentWetMix == wetTarget && wetTarget == 0.0f)
    {
      std::copy(dryBuffer.begin(), dryBuffer.begin() + static_cast<std::ptrdiff_t>(numFrames),
                output);
      return;
    }

    float wetMix = currentWetMix;
    for (size_t i = 0; i < numFrames; ++i)
    {
      wetMix = wetTarget > wetMix ? std::min(wetTarget, wetMix + wetMixStep)
                                  : std::max(wetTarget, wetMix - wetMixStep);
      output[i] = dryBuffer[i] + (output[i] - dryBuffer[i]) * wetMix;
    }
    currentWetMix = wetMix;
  }
};

NamProcessor::NamProcessor() : impl_(std::make_unique<Impl>()) {}

NamProcessor::~NamProcessor() = default;

NamProcessor::NamProcessor(NamProcessor&&) noexcept = default;
NamProcessor& NamProcessor::operator=(NamProcessor&&) noexcept = default;

bool NamProcessor::loadModel(const std::string& filepath, std::string& errorMessage)
{
  ensureNamArchitecturesRegistered();

  const std::string filename = std::filesystem::path(filepath).filename().string();

  // nam::get_dsp indexes the top-level keys with json::operator[], which
  // asserts in debug builds and is undefined on missing keys in release, so
  // the file is validated before it reaches the NAM parser
  {
    std::ifstream stream(filepath);
    if (!stream)
    {
      errorMessage = "Cannot open NAM model file: " + filename;
      return false;
    }

    const auto json = nlohmann::json::parse(stream, nullptr, /*allow_exceptions=*/false);
    if (json.is_discarded() || !json.is_object() || !json.contains("version") ||
        !json["version"].is_string() || !json.contains("architecture") || !json.contains("config"))
    {
      errorMessage = "Invalid NAM model file (not a parseable .nam): " + filename;
      return false;
    }
  }

  try
  {
    auto newModel = nam::get_dsp(std::filesystem::path(filepath));
    if (!newModel)
    {
      // Filename only: the full path may end up in user-facing dialogs
      errorMessage = "Failed to create NAM model from file: " + filename;
      return false;
    }

    const bool isSlimmable = dynamic_cast<nam::SlimmableModel*>(newModel.get()) != nullptr;
    impl_->numQualityLevels = isSlimmable ? countQualityLevels(filepath) : 1;

    impl_->applyQuality(newModel.get());

    auto newEngine = std::make_unique<NamEngine>(std::move(newModel));
    if (impl_->isPrepared())
      newEngine->prepare(impl_->sampleRate, impl_->maxBlockSize);

    {
      const std::lock_guard<std::mutex> lock(impl_->swapMutex);
      impl_->retiredEngine.reset();
      impl_->pendingEngine = std::move(newEngine);
      impl_->pendingModelPath = filepath;
      impl_->pendingClear.store(false, std::memory_order_release);
      impl_->hasPendingModel.store(true, std::memory_order_release);
      impl_->publishLatencyLocked();
    }

    return true;
  }
  catch (const std::exception& e)
  {
    // e.what() can embed the full filesystem path (e.g. filesystem_error) and
    // this message surfaces in user-facing dialogs; reduce any occurrence to
    // the filename while keeping the rest of the diagnostic
    std::string detail = e.what();
    for (size_t pos = detail.find(filepath); pos != std::string::npos;
         pos = detail.find(filepath, pos + filename.length()))
      detail.replace(pos, filepath.length(), filename);

    errorMessage = "NAM model load error: " + detail;
    return false;
  }
}

void NamProcessor::clearModel()
{
  const std::lock_guard<std::mutex> lock(impl_->swapMutex);
  impl_->retiredEngine.reset();
  impl_->hasPendingModel.store(false, std::memory_order_release);
  impl_->pendingEngine.reset();
  impl_->pendingModelPath.clear();
  impl_->pendingClear.store(true, std::memory_order_release);
  impl_->publishLatencyLocked();
  impl_->numQualityLevels = 0;
}

bool NamProcessor::isModelLoaded() const
{
  const std::lock_guard<std::mutex> lock(impl_->swapMutex);
  if (impl_->pendingClear.load(std::memory_order_acquire))
    return false;
  if (impl_->hasPendingModel.load(std::memory_order_acquire))
    return true;
  return impl_->engine != nullptr;
}

std::string NamProcessor::getCurrentModelPath() const
{
  const std::lock_guard<std::mutex> lock(impl_->swapMutex);
  if (impl_->pendingClear.load(std::memory_order_acquire))
    return {};
  if (impl_->hasPendingModel.load(std::memory_order_acquire))
    return impl_->pendingModelPath;
  return impl_->modelPath;
}

void NamProcessor::setQuality(double quality)
{
  quality = std::clamp(quality, 0.0, 1.0);

  // Apply to the staged model if one is waiting, otherwise the active one.
  // The lock pins both unique_ptrs against a concurrent audio-thread swap and
  // covers the quality compare/write so a violation of the message-thread-only
  // contract cannot race it; SetSlimmableSize is internally synchronized
  // against concurrent process().
  const std::lock_guard<std::mutex> lock(impl_->swapMutex);
  if (impl_->quality == quality)
    return;

  impl_->quality = quality;
  impl_->retiredEngine.reset();

  if (impl_->hasPendingModel.load(std::memory_order_acquire) && impl_->pendingEngine)
    impl_->applyQuality(impl_->pendingEngine->model.get());
  else if (impl_->engine)
    impl_->applyQuality(impl_->engine->model.get());
}

double NamProcessor::getQuality() const
{
  return impl_->quality;
}

int NamProcessor::getNumQualityLevels() const
{
  return impl_->numQualityLevels;
}

NamModelMetadata NamProcessor::getModelMetadata() const
{
  // Same pinning as getExpectedSampleRate: the lock holds both unique_ptrs
  // against the audio-thread swap while the metadata fields are read
  const std::lock_guard<std::mutex> lock(impl_->swapMutex);
  if (impl_->pendingClear.load(std::memory_order_acquire))
    return {};
  if (impl_->hasPendingModel.load(std::memory_order_acquire) && impl_->pendingEngine)
    return readModelMetadata(impl_->pendingEngine->model.get());
  return readModelMetadata(impl_->engine ? impl_->engine->model.get() : nullptr);
}

void NamProcessor::setCalibrateInput(bool enabled)
{
  impl_->calibrateInput.store(enabled, std::memory_order_relaxed);
}

void NamProcessor::setInputCalibrationLevel(float levelDbu)
{
  levelDbu = std::clamp(levelDbu, MinNamInputCalibrationLevelDbu, MaxNamInputCalibrationLevelDbu);
  impl_->inputCalibrationLevelDbu.store(levelDbu, std::memory_order_relaxed);
}

void NamProcessor::setOutputMode(NamOutputMode mode)
{
  impl_->outputMode.store(static_cast<int>(mode), std::memory_order_relaxed);
}

void NamProcessor::setEnabled(bool enabled)
{
  impl_->enabled.store(enabled, std::memory_order_relaxed);
}

bool NamProcessor::isEnabled() const
{
  return impl_->enabled.load(std::memory_order_relaxed);
}

void NamProcessor::setSampleRate(double sampleRate)
{
  impl_->sampleRate = sampleRate;
  impl_->gainSmoothCoeff = gainSmoothingCoeff(sampleRate);
  impl_->wetMixStep = onOffFadeStep(sampleRate);
  impl_->prepareEngines();
}

void NamProcessor::setMaxBlockSize(size_t maxBlockSize)
{
  impl_->maxBlockSize = static_cast<int>(maxBlockSize);
  impl_->dryBuffer.resize(maxBlockSize);
  impl_->prepareEngines();
}

void NamProcessor::process(const float* input, float* output, size_t numFrames)
{
  impl_->consumePending();

  if (numFrames == 0)
    return;

  const float wetTarget = impl_->enabled.load(std::memory_order_relaxed) ? 1.0f : 0.0f;

  NamEngine* engine = impl_->engine.get();
  if (engine == nullptr)
  {
    impl_->currentWetMix = wetTarget;
    if (input != output)
    {
      std::copy(input, input + numFrames, output);
    }
    return;
  }

  const bool fullyOn = impl_->currentWetMix == 1.0f && wetTarget == 1.0f;
  if (engine->latencySamples > 0)
    engine->delayDry(input, impl_->dryBuffer.data(), numFrames);
  else if (!fullyOn)
    std::copy(input, input + numFrames, impl_->dryBuffer.begin());

  impl_->runModel(input, output, numFrames);

  if (!fullyOn)
    impl_->blendWithDry(output, numFrames, wetTarget);
}

void NamProcessor::reset()
{
  impl_->resetEngines();
  impl_->currentInputGainLinear = 1.0f;
  impl_->currentOutputGainLinear = 1.0f;
  impl_->currentWetMix = impl_->enabled.load(std::memory_order_relaxed) ? 1.0f : 0.0f;
}

int NamProcessor::getLatencySamples() const
{
  return impl_->reportedLatency.load(std::memory_order_acquire);
}

int NamProcessor::getActiveLatencySamples() const
{
  return impl_->engine ? impl_->engine->latencySamples : 0;
}

double NamProcessor::getExpectedSampleRate() const
{
  const std::lock_guard<std::mutex> lock(impl_->swapMutex);
  if (impl_->hasPendingModel.load(std::memory_order_acquire) && impl_->pendingEngine)
    return impl_->pendingEngine->model->GetExpectedSampleRate();
  if (impl_->engine)
    return impl_->engine->model->GetExpectedSampleRate();
  return 0.0;
}

}  // namespace octob
