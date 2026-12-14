#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "CrunchKnob.h"

class OctoCrunchProcessor;

class OctoCrunchEditor : public juce::AudioProcessorEditor
{
 public:
  static constexpr int kWidth = 220;
  static constexpr int kHeight = 320;

  explicit OctoCrunchEditor(OctoCrunchProcessor& crunchProcessor);
  ~OctoCrunchEditor() override;

  void paint(juce::Graphics& g) override;
  void resized() override;

 private:
  void setUpTrimKnob(
      juce::Slider& knob, const char* parameterId, const juce::String& title,
      const juce::String& description,
      std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>& attachment);

  OctoCrunchProcessor& processor_;
  CrunchKnobLookAndFeel knobLookAndFeel_;
  juce::Slider gainKnob_;
  juce::Slider inputTrimKnob_;
  juce::Slider outputTrimKnob_;
  juce::ToggleButton autoLevelSwitch_;
  std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> gainAttachment_;
  std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> inputTrimAttachment_;
  std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> outputTrimAttachment_;
  std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> autoLevelAttachment_;
  juce::Image logo_;

  JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OctoCrunchEditor)
};
