#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <vector>

#include "OctoberLookAndFeel.h"

namespace CrunchKnob
{

inline constexpr int kNumTicks = 10;
inline constexpr const char* kTickCountProperty = "tickCount";

// Panel angles of evenly spaced ticks across the knob's travel; by default one
// for each whole gain position, 1 through 10.
std::vector<float> tickAngles(const juce::Slider::RotaryParameters& rotary,
                              int numTicks = kNumTicks);

}  // namespace CrunchKnob

// Knurled aluminium record-level knob on a tick-marked scale, after the
// Akai 4000DS front panel. The scale carries no numerals.
class CrunchKnobLookAndFeel : public OctoberLookAndFeel
{
 public:
  void drawRotarySlider(juce::Graphics& g, int x, int y, int width, int height, float sliderPos,
                        float rotaryStartAngle, float rotaryEndAngle,
                        juce::Slider& slider) override;

  // Drawn as a slide switch: the thumb sits right and the track fills when on
  void drawToggleButton(juce::Graphics& g, juce::ToggleButton& button,
                        bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) override;
};
