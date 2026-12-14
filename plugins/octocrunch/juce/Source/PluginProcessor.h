#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <memory>
#include <octocrunch-core/CrunchProcessor.hpp>

class OctoCrunchProcessor : public juce::AudioProcessor
{
 public:
  static constexpr const char* kGainId = "gain";
  static constexpr const char* kInputTrimId = "inputTrim";
  static constexpr const char* kOutputTrimId = "outputTrim";
  static constexpr const char* kAutoLevelId = "autoLevel";

  OctoCrunchProcessor();
  ~OctoCrunchProcessor() override;

  void prepareToPlay(double sampleRate, int samplesPerBlock) override;
  void releaseResources() override;
  void reset() override;

  bool isBusesLayoutSupported(const BusesLayout& layouts) const override;

  void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;
  using juce::AudioProcessor::processBlock;

  juce::AudioProcessorEditor* createEditor() override;
  bool hasEditor() const override;

  const juce::String getName() const override;

  bool acceptsMidi() const override;
  bool producesMidi() const override;
  bool isMidiEffect() const override;
  double getTailLengthSeconds() const override;

  int getNumPrograms() override;
  int getCurrentProgram() override;
  void setCurrentProgram(int index) override;
  const juce::String getProgramName(int index) override;
  void changeProgramName(int index, const juce::String& newName) override;

  void getStateInformation(juce::MemoryBlock& destData) override;
  void setStateInformation(const void* data, int sizeInBytes) override;

  juce::AudioProcessorValueTreeState& getAPVTS() { return apvts_; }
  const juce::AudioProcessorValueTreeState& getAPVTS() const { return apvts_; }

 private:
  static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
  void pushParametersToCore();

  juce::AudioProcessorValueTreeState apvts_;
  std::atomic<float>* gain_ = nullptr;
  std::atomic<float>* inputTrimDb_ = nullptr;
  std::atomic<float>* outputTrimDb_ = nullptr;
  std::atomic<float>* autoLevel_ = nullptr;
  octob::CrunchProcessor crunch_;

  JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OctoCrunchProcessor)
};
