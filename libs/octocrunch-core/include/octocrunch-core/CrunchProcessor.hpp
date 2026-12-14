#pragma once

#include <memory>
#include <string_view>

namespace octob
{

inline constexpr float kCrunchGainMin = 1.0f;
inline constexpr float kCrunchGainMax = 10.0f;
inline constexpr float kCrunchGainDefault = 2.0f;
inline constexpr float kCrunchTrimMinDb = -24.0f;
inline constexpr float kCrunchTrimMaxDb = 24.0f;
inline constexpr float kCrunchTrimDefaultDb = 0.0f;
inline constexpr bool kCrunchAutoLevelDefault = true;
// With Auto Level off, setting 1 is this much louder than on the hardware, so
// it sits about 6 dB under setting 2 instead of about 12 dB.
inline constexpr float kCrunchSettingOneMakeupDb = 6.3f;

// Runs the knob-conditioned NAM model of the preamp on up to two independent
// channels. The host may run at any sample rate; audio is resampled to the
// model's training rate when they differ.
class CrunchProcessor
{
 public:
  static constexpr int kMaxChannels = 2;

  // Throws std::exception subclasses when the model cannot be loaded or does
  // not take the audio + knob input pair.
  explicit CrunchProcessor(std::string_view modelJson);
  ~CrunchProcessor();

  CrunchProcessor(const CrunchProcessor&) = delete;
  CrunchProcessor& operator=(const CrunchProcessor&) = delete;
  CrunchProcessor(CrunchProcessor&&) noexcept;
  CrunchProcessor& operator=(CrunchProcessor&&) noexcept;

  // Allocates; call outside the audio thread.
  void prepare(double sampleRate, int maxBlockSize, int numChannels);

  // Real-time safe. Values outside [kCrunchGainMin, kCrunchGainMax] are clamped.
  void setGain(float gain);
  float getGain() const;

  // Real-time safe. Clean gain before and after the model; values outside
  // [kCrunchTrimMinDb, kCrunchTrimMaxDb] are clamped.
  void setInputTrimDb(float decibels);
  float getInputTrimDb() const;
  void setOutputTrimDb(float decibels);
  float getOutputTrimDb() const;

  // Real-time safe. When on, every knob position plays at the level of gain 2,
  // using the per-knob loudness table in the model's metadata. Has no effect
  // with a model that has no table.
  void setAutoLevel(bool enabled);
  bool getAutoLevel() const;

  // Real-time safe, in place. numChannels and numFrames must not exceed the
  // prepared values.
  void process(float* const* channels, int numChannels, int numFrames);

  // Clears all signal history; the gain is snapped to its target.
  void reset();

  int getLatencySamples() const;
  double getModelSampleRate() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace octob
