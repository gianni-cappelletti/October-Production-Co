#pragma once

#include <functional>
#include <memory>

namespace octob
{

// Runs a process written for a model's training sample rate on audio at the
// host's rate, as the NAM plugin does: Lanczos resampling to the model rate
// and back, with linear-phase anti-alias filtering on whichever side runs
// faster. When the rates match, the process is called directly.
class ModelRateBridge
{
 public:
  // Called on the audio thread with model-rate audio. input and output may be
  // the same buffer.
  using ModelRateProcess = std::function<void(float* input, float* output, int numFrames)>;

  ModelRateBridge();
  ~ModelRateBridge();

  ModelRateBridge(const ModelRateBridge&) = delete;
  ModelRateBridge& operator=(const ModelRateBridge&) = delete;
  ModelRateBridge(ModelRateBridge&&) noexcept;
  ModelRateBridge& operator=(ModelRateBridge&&) noexcept;

  // Allocates; call outside the audio thread.
  void prepare(double hostRate, double modelRate, int maxHostBlockSize, ModelRateProcess process);

  // Real-time safe, in place. numFrames must not exceed the prepared block size.
  void process(float* audio, int numFrames);

  // Clears the filter and resampler history. Real-time safe.
  void reset();

  bool isResampling() const;
  int getMaxModelBlockSize() const;

  // Delay the conversion adds at the host rate; 0 when the rates match.
  int getLatencySamples() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace octob
