#include "octob-nam/ModelRateBridge.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <mutex>
#include <new>
#include <vector>

#include "FirLowpass.hpp"
#include "Resampling.hpp"

namespace octob
{

namespace
{

constexpr double kAudiblePassbandEdgeHz = 20000.0;
// Leaves 44.1 kHz and above at the full audible passband
constexpr double kMaxPassbandFractionOfNyquist = 0.91;
constexpr double kAntiAliasAttenuationDb = 90.0;
constexpr double kWholeSampleTolerance = 1.0e-3;

// The Lanczos kernel tables are statics initialised by the first constructor
// without synchronisation, so resamplers are first built under this lock.
// Rebuilding one in place later only reads the tables.
std::mutex& resamplerConstructionMutex()
{
  static std::mutex mutex;
  return mutex;
}

}  // namespace

// The two Lanczos stages of a round trip through the model rate, driven the
// way AudioDSPTools' ResamplingContainer drives them, but reset by rebuilding
// each stage in place: that restores its phase as well as its samples, so
// every reset renders identically, and it does not allocate.
class RoundTrip
{
 public:
  RoundTrip(double hostRate, double modelRate, int maxHostBlock)
      : hostRate_(static_cast<float>(hostRate)), modelRate_(static_cast<float>(modelRate))
  {
    {
      const std::lock_guard<std::mutex> lock(resamplerConstructionMutex());
      toModel_ = std::make_unique<LanczosResampler>(hostRate_, modelRate_);
      toHost_ = std::make_unique<LanczosResampler>(modelRate_, hostRate_);
    }
    const auto primingModelSamples = toHost_->GetNumSamplesRequiredFor(1);
    primingHostSamples_ = toModel_->GetNumSamplesRequiredFor(primingModelSamples);
    maxModelBlock_ = static_cast<int>(std::ceil(maxHostBlock * modelRate / hostRate));
    const size_t modelBufferSize =
        std::max(static_cast<size_t>(maxModelBlock_), primingModelSamples);
    modelInput_.assign(modelBufferSize, 0.0f);
    modelOutput_.assign(modelBufferSize, 0.0f);
    primingSilence_.assign(primingHostSamples_, 0.0f);
    reset();
  }

  int maxModelBlock() const { return maxModelBlock_; }

  void reset()
  {
    rebuildInPlace(toModel_, hostRate_, modelRate_);
    rebuildInPlace(toHost_, modelRate_, hostRate_);

    float* silence = primingSilence_.data();
    toModel_->PushBlock(&silence, primingHostSamples_);
    const auto primingModelSamples = toHost_->GetNumSamplesRequiredFor(1);
    float* modelInput = modelInput_.data();
    const size_t populated = toModel_->PopBlock(&modelInput, primingModelSamples);
    std::fill(modelOutput_.begin(), modelOutput_.end(), 0.0f);
    float* modelOutput = modelOutput_.data();
    toHost_->PushBlock(&modelOutput, populated);
  }

  template <typename AtModelRate>
  void process(float* input, float* output, int numFrames, AtModelRate&& atModelRate)
  {
    toModel_->PushBlock(&input, static_cast<size_t>(numFrames));
    float* modelInput = modelInput_.data();
    float* modelOutput = modelOutput_.data();
    while (toModel_->GetNumSamplesRequiredFor(1) == 0)
    {
      const size_t populated = toModel_->PopBlock(&modelInput, static_cast<size_t>(maxModelBlock_));
      atModelRate(modelInput, modelOutput, static_cast<int>(populated));
      toHost_->PushBlock(&modelOutput, populated);
    }

    const auto produced =
        static_cast<int>(toHost_->PopBlock(&output, static_cast<size_t>(numFrames)));
    const float hold = produced > 0 ? output[produced - 1] : 0.0f;
    std::fill(output + produced, output + numFrames, hold);

    toModel_->RenormalizePhases();
    toHost_->RenormalizePhases();
  }

 private:
  static void rebuildInPlace(std::unique_ptr<LanczosResampler>& stage, float inputRate,
                             float outputRate)
  {
    LanczosResampler* storage = stage.release();
    storage->~LanczosResampler();
    stage.reset(new (storage) LanczosResampler(inputRate, outputRate));
  }

  float hostRate_;
  float modelRate_;
  std::unique_ptr<LanczosResampler> toModel_;
  std::unique_ptr<LanczosResampler> toHost_;
  size_t primingHostSamples_ = 0;
  int maxModelBlock_ = 0;
  std::vector<float> modelInput_;
  std::vector<float> modelOutput_;
  std::vector<float> primingSilence_;
};

struct ModelRateBridge::Impl
{
  ModelRateProcess process;
  std::unique_ptr<RoundTrip> roundTrip;
  FirLowpass hostInputFilter;
  FirLowpass modelOutputFilter;
  std::vector<float> hostScratch;
  double hostRate = 0.0;
  int maxHostBlock = 0;
  int maxModelBlock = 0;
  int latencySamples = 0;
  bool filterHostInput = false;
  bool filterModelOutput = false;

  void convert(float* audio, int numFrames)
  {
    std::copy(audio, audio + numFrames, hostScratch.begin());
    if (filterHostInput)
      hostInputFilter.process(hostScratch.data(), numFrames);
    roundTrip->process(hostScratch.data(), audio, numFrames,
                       [this](float* input, float* output, int modelFrames)
                       {
                         process(input, output, modelFrames);
                         if (filterModelOutput)
                           modelOutputFilter.process(output, modelFrames);
                       });
  }

  void clear()
  {
    hostInputFilter.clear();
    modelOutputFilter.clear();
    if (roundTrip)
      roundTrip->reset();
  }

  void runThrough(std::vector<float>& signal)
  {
    const int length = static_cast<int>(signal.size());
    for (int pos = 0; pos < length; pos += maxHostBlock)
      convert(signal.data() + pos, std::min(maxHostBlock, length - pos));
  }

  // Group delay of the chain in host samples, with the model replaced by a
  // wire. Every stage has a constant group delay, so the energy centroid of the
  // impulse response gives it to within a sample, and the phase of a tone with
  // a whole number of samples per period refines it to a fraction of one.
  double measureDelay()
  {
    ModelRateProcess modelProcess = std::move(process);
    process = [](float* input, float* output, int numFrames)
    { std::copy(input, input + numFrames, output); };

    const int settle = 4 * maxHostBlock + static_cast<int>(hostRate / 50.0);
    std::vector<float> impulse(static_cast<size_t>(settle), 0.0f);
    impulse[0] = 1.0f;
    runThrough(impulse);
    clear();
    double weightedSum = 0.0;
    double energy = 0.0;
    for (size_t n = 0; n < impulse.size(); ++n)
    {
      const double power = static_cast<double>(impulse[n]) * impulse[n];
      weightedSum += power * static_cast<double>(n);
      energy += power;
    }
    const double coarseDelay = weightedSum / energy;

    constexpr int kProbePeriod = 64;
    constexpr int kProbePeriods = 64;
    std::vector<float> tone(static_cast<size_t>(settle + kProbePeriod * kProbePeriods));
    for (size_t n = 0; n < tone.size(); ++n)
      tone[n] = 0.5f * static_cast<float>(
                           std::sin(2.0 * FirLowpass::kPi * static_cast<double>(n) / kProbePeriod));
    runThrough(tone);
    clear();
    process = std::move(modelProcess);

    double inPhase = 0.0;
    double quadrature = 0.0;
    for (size_t n = static_cast<size_t>(settle); n < tone.size(); ++n)
    {
      const double angle = 2.0 * FirLowpass::kPi * static_cast<double>(n) / kProbePeriod;
      inPhase += tone[n] * std::sin(angle);
      quadrature += tone[n] * std::cos(angle);
    }
    const double phaseDelay =
        -std::atan2(quadrature, inPhase) / (2.0 * FirLowpass::kPi) * kProbePeriod;
    return coarseDelay + std::remainder(phaseDelay - coarseDelay, kProbePeriod);
  }
};

ModelRateBridge::ModelRateBridge() : impl_(std::make_unique<Impl>()) {}
ModelRateBridge::~ModelRateBridge() = default;
ModelRateBridge::ModelRateBridge(ModelRateBridge&&) noexcept = default;
ModelRateBridge& ModelRateBridge::operator=(ModelRateBridge&&) noexcept = default;

void ModelRateBridge::prepare(double hostRate, double modelRate, int maxHostBlockSize,
                              ModelRateProcess process)
{
  auto& impl = *impl_;
  impl.process = std::move(process);
  impl.hostRate = hostRate;
  impl.maxHostBlock = maxHostBlockSize;
  impl.latencySamples = 0;

  if (hostRate == modelRate)
  {
    impl.roundTrip.reset();
    impl.maxModelBlock = maxHostBlockSize;
    impl.filterHostInput = impl.filterModelOutput = false;
    impl.hostScratch.clear();
    return;
  }

  impl.roundTrip = std::make_unique<RoundTrip>(hostRate, modelRate, maxHostBlockSize);
  impl.maxModelBlock = impl.roundTrip->maxModelBlock();
  impl.hostScratch.assign(static_cast<size_t>(maxHostBlockSize), 0.0f);

  impl.filterHostInput = hostRate > modelRate;
  impl.filterModelOutput = hostRate < modelRate;
  const double stopbandEdgeHz = 0.5 * std::min(hostRate, modelRate);
  const double passbandEdgeHz =
      std::min(kAudiblePassbandEdgeHz, kMaxPassbandFractionOfNyquist * stopbandEdgeHz);
  const auto designFilters =
      [&impl, hostRate, modelRate, passbandEdgeHz, stopbandEdgeHz](double extraHostDelay)
  {
    if (impl.filterHostInput)
      impl.hostInputFilter.design(passbandEdgeHz, stopbandEdgeHz, hostRate, kAntiAliasAttenuationDb,
                                  extraHostDelay);
    if (impl.filterModelOutput)
      impl.modelOutputFilter.design(passbandEdgeHz, stopbandEdgeHz, modelRate,
                                    kAntiAliasAttenuationDb, extraHostDelay * modelRate / hostRate);
  };
  designFilters(0.0);

  // The resamplers' delay is rarely a whole number of host samples, and a
  // dry path can only be delayed by whole samples, so the anti-alias filter
  // makes up the remaining fraction
  const double delay = impl.measureDelay();
  const double shortfall = std::ceil(delay - kWholeSampleTolerance) - delay;
  if (shortfall > kWholeSampleTolerance)
  {
    designFilters(shortfall);
    impl.latencySamples = static_cast<int>(std::lround(impl.measureDelay()));
  }
  else
  {
    impl.latencySamples = static_cast<int>(std::lround(delay));
  }
}

void ModelRateBridge::process(float* audio, int numFrames)
{
  auto& impl = *impl_;
  if (impl.roundTrip)
    impl.convert(audio, numFrames);
  else
    impl.process(audio, audio, numFrames);
}

void ModelRateBridge::reset()
{
  impl_->clear();
}

bool ModelRateBridge::isResampling() const
{
  return impl_->roundTrip != nullptr;
}

int ModelRateBridge::getMaxModelBlockSize() const
{
  return impl_->maxModelBlock;
}

int ModelRateBridge::getLatencySamples() const
{
  return impl_->latencySamples;
}

}  // namespace octob
