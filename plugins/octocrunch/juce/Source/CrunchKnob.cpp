#include "CrunchKnob.h"

#include <cmath>

#include "CrunchPalette.h"

namespace
{

juce::Point<float> polar(juce::Point<float> centre, float radius, float angle)
{
  return centre.getPointOnCircumference(radius, angle);
}

void drawScale(juce::Graphics& g, juce::Point<float> centre, float innerRadius, float outerRadius,
               const juce::Slider::RotaryParameters& rotary, int numTicks)
{
  const auto angles = CrunchKnob::tickAngles(rotary, numTicks);
  g.setColour(CrunchPalette::kTick);
  for (std::size_t i = 0; i < angles.size(); ++i)
  {
    const bool isEnd = i == 0 || i + 1 == angles.size();
    const float tickOuter = isEnd ? outerRadius + 3.0f : outerRadius;
    g.drawLine(juce::Line<float>(polar(centre, innerRadius, angles[i]),
                                 polar(centre, tickOuter, angles[i])),
               isEnd ? 2.0f : 1.5f);
  }
}

void drawKnurledSkirt(juce::Graphics& g, juce::Point<float> centre, float radius, float angle)
{
  juce::ColourGradient body(juce::Colour(0xffd9d9d6), centre.translated(-radius, -radius),
                            juce::Colour(0xff7d7d7a), centre.translated(radius, radius), false);
  g.setGradientFill(body);
  g.fillEllipse(juce::Rectangle<float>(radius * 2.0f, radius * 2.0f).withCentre(centre));

  constexpr int kRidges = 72;
  const float ridgeInner = radius * 0.86f;
  for (int i = 0; i < kRidges; ++i)
  {
    const float ridgeAngle = angle + juce::MathConstants<float>::twoPi * static_cast<float>(i) /
                                         static_cast<float>(kRidges);
    const float light = 0.5f + 0.5f * std::cos(ridgeAngle + juce::MathConstants<float>::pi * 0.25f);
    g.setColour(juce::Colour(0xff000000).withAlpha(0.18f + 0.22f * (1.0f - light)));
    g.drawLine(juce::Line<float>(polar(centre, ridgeInner, ridgeAngle),
                                 polar(centre, radius - 0.5f, ridgeAngle)),
               1.0f);
  }

  g.setColour(juce::Colour(0xff3a3a38));
  g.drawEllipse(juce::Rectangle<float>(radius * 2.0f, radius * 2.0f).withCentre(centre), 1.0f);
}

void drawBrushedCap(juce::Graphics& g, juce::Point<float> centre, float radius)
{
  const auto cap = juce::Rectangle<float>(radius * 2.0f, radius * 2.0f).withCentre(centre);
  juce::ColourGradient face(juce::Colour(0xfff4f4f1), centre.translated(-radius * 0.5f, -radius),
                            juce::Colour(0xffa9a9a5), centre.translated(radius * 0.5f, radius),
                            false);
  g.setGradientFill(face);
  g.fillEllipse(cap);

  for (float ring = radius * 0.12f; ring < radius; ring += 1.5f)
  {
    const float shade = std::fmod(ring * 7.31f, 1.0f);
    g.setColour(juce::Colour(shade > 0.5f ? 0xffffffff : 0xff000000).withAlpha(0.035f));
    g.drawEllipse(juce::Rectangle<float>(ring * 2.0f, ring * 2.0f).withCentre(centre), 0.8f);
  }

  g.setColour(juce::Colour(0xff5e5e5b));
  g.drawEllipse(cap, 1.0f);
}

void drawFocusRing(juce::Graphics& g, const juce::Rectangle<float>& area, float cornerSize)
{
  g.setColour(CrunchPalette::kFocus);
  g.drawRoundedRectangle(area, cornerSize, 1.5f);
}

}  // namespace

std::vector<float> CrunchKnob::tickAngles(const juce::Slider::RotaryParameters& rotary,
                                          int numTicks)
{
  std::vector<float> angles;
  angles.reserve(static_cast<std::size_t>(numTicks));
  const float span = rotary.endAngleRadians - rotary.startAngleRadians;
  for (int tick = 0; tick < numTicks; ++tick)
    angles.push_back(rotary.startAngleRadians +
                     span * static_cast<float>(tick) / static_cast<float>(numTicks - 1));
  return angles;
}

void CrunchKnobLookAndFeel::drawRotarySlider(juce::Graphics& g, int x, int y, int width, int height,
                                             float sliderPos, float rotaryStartAngle,
                                             float rotaryEndAngle, juce::Slider& slider)
{
  if (slider.getComponentID() != CrunchKnob::kGainKnobId)
  {
    OctoberLookAndFeel::drawRotarySlider(g, x, y, width, height, sliderPos, rotaryStartAngle,
                                         rotaryEndAngle, slider);
    if (slider.hasKeyboardFocus(false))
    {
      const auto ring = juce::Rectangle<int>(x, y, width, height).toFloat().reduced(0.75f);
      drawFocusRing(g, ring, ring.getWidth() * 0.5f);
    }
    return;
  }

  const auto bounds = juce::Rectangle<int>(x, y, width, height).toFloat();
  const auto centre = bounds.getCentre();
  const float scaleOuter = juce::jmin(bounds.getWidth(), bounds.getHeight()) * 0.5f - 4.0f;
  const float scaleLength = juce::jlimit(4.0f, 8.0f, scaleOuter * 0.1f);
  const float scaleInner = scaleOuter - scaleLength;
  const float skirtRadius = scaleInner - scaleLength * 0.75f;
  const float capRadius = skirtRadius * 0.78f;
  const float angle = rotaryStartAngle + sliderPos * (rotaryEndAngle - rotaryStartAngle);

  drawScale(g, centre, scaleInner, scaleOuter, slider.getRotaryParameters(), CrunchKnob::kNumTicks);

  g.setColour(juce::Colour(0xff000000).withAlpha(0.3f));
  g.fillEllipse(juce::Rectangle<float>(skirtRadius * 2.0f + 4.0f, skirtRadius * 2.0f + 4.0f)
                    .withCentre(centre.translated(1.0f, 3.0f)));

  drawKnurledSkirt(g, centre, skirtRadius, angle);
  drawBrushedCap(g, centre, capRadius);

  g.setColour(CrunchPalette::kPointer);
  g.drawLine(juce::Line<float>(polar(centre, capRadius * 0.25f, angle),
                               polar(centre, capRadius * 0.92f, angle)),
             juce::jlimit(2.0f, 3.0f, capRadius * 0.06f));

  if (slider.hasKeyboardFocus(false))
  {
    const float ringSize = scaleOuter * 2.0f + 6.0f;
    drawFocusRing(g, juce::Rectangle<float>(ringSize, ringSize).withCentre(centre),
                  ringSize * 0.5f);
  }
}

void CrunchKnobLookAndFeel::drawToggleButton(juce::Graphics& g, juce::ToggleButton& button,
                                             bool shouldDrawButtonAsHighlighted,
                                             bool shouldDrawButtonAsDown)
{
  OctoberLookAndFeel::drawToggleButton(g, button, shouldDrawButtonAsHighlighted,
                                       shouldDrawButtonAsDown);
  if (button.hasKeyboardFocus(false))
    drawFocusRing(g, button.getLocalBounds().toFloat().expanded(2.5f), 6.0f);
}
