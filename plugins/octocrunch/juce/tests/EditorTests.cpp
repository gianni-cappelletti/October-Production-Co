#include <gtest/gtest.h>

#include <cmath>
#include <initializer_list>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "CrunchKnob.h"
#include "CrunchPalette.h"
#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{

template <typename ComponentType>
std::vector<ComponentType*> visibleDescendantsOfType(juce::Component& parent)
{
  std::vector<ComponentType*> matches;
  for (auto* child : parent.getChildren())
  {
    if (!child->isVisible())
      continue;
    if (auto* match = dynamic_cast<ComponentType*>(child))
      matches.push_back(match);
    for (auto* nested : visibleDescendantsOfType<ComponentType>(*child))
      matches.push_back(nested);
  }
  return matches;
}

class OctoCrunchEditorTest : public ::testing::Test
{
 protected:
  OctoCrunchEditorTest() : editor_(dynamic_cast<OctoCrunchEditor*>(processor_.createEditor())) {}

  ~OctoCrunchEditorTest() override { editor_.reset(); }

  juce::Slider& knobTitled(const juce::String& title)
  {
    for (auto* slider : visibleDescendantsOfType<juce::Slider>(*editor_))
      if (slider->getTitle() == title)
        return *slider;
    throw std::runtime_error("no visible knob titled " + title.toStdString());
  }

  juce::Slider& knob() { return knobTitled("Gain"); }

  juce::ToggleButton& autoLevelSwitch()
  {
    for (auto* button : visibleDescendantsOfType<juce::ToggleButton>(*editor_))
      if (button->getTitle() == "Auto Level")
        return *button;
    throw std::runtime_error("no visible Auto Level switch");
  }

  float parameterValue(const char* id) const
  {
    const auto* value = processor_.getAPVTS().getRawParameterValue(id);
    return value != nullptr ? value->load() : std::numeric_limits<float>::quiet_NaN();
  }

  float gain() const { return parameterValue(OctoCrunchProcessor::kGainId); }

  OctoCrunchProcessor processor_;
  std::unique_ptr<OctoCrunchEditor> editor_;
};

}  // namespace

TEST_F(OctoCrunchEditorTest, OpensAsASmallWindow)
{
  ASSERT_NE(editor_, nullptr);
  EXPECT_LE(editor_->getWidth(), 320);
  EXPECT_LE(editor_->getHeight(), 360);
  EXPECT_GE(editor_->getWidth(), 160);
  EXPECT_GE(editor_->getHeight(), 160);
}

TEST_F(OctoCrunchEditorTest, HasAGainKnobAndTwoTrimKnobs)
{
  EXPECT_EQ(visibleDescendantsOfType<juce::Slider>(*editor_).size(), 3u);
}

TEST_F(OctoCrunchEditorTest, HasARotaryGainKnob)
{
  auto& gainKnob = knob();
  EXPECT_EQ(gainKnob.getSliderStyle(), juce::Slider::RotaryVerticalDrag);
  EXPECT_EQ(gainKnob.getTitle(), "Gain");
  EXPECT_DOUBLE_EQ(gainKnob.getMinimum(), 1.0);
  EXPECT_DOUBLE_EQ(gainKnob.getMaximum(), 10.0);
}

TEST_F(OctoCrunchEditorTest, GainKnobShowsNoNumbers)
{
  EXPECT_EQ(knob().getTextBoxPosition(), juce::Slider::NoTextBox);
}

TEST_F(OctoCrunchEditorTest, ScreenReadersHearTheGainAsANumber)
{
  const auto handler = knob().createAccessibilityHandler();
  ASSERT_NE(handler, nullptr);
  ASSERT_NE(handler->getValueInterface(), nullptr);
  EXPECT_EQ(handler->getValueInterface()->getCurrentValueAsString(), "2.0");
}

TEST_F(OctoCrunchEditorTest, TurningTheKnobSetsTheGain)
{
  knob().setValue(6.5, juce::sendNotificationSync);
  EXPECT_NEAR(gain(), 6.5f, 1e-4f);
}

TEST_F(OctoCrunchEditorTest, KnobFollowsAutomation)
{
  auto* parameter = processor_.getAPVTS().getParameter(OctoCrunchProcessor::kGainId);
  ASSERT_NE(parameter, nullptr);
  parameter->setValueNotifyingHost(parameter->convertTo0to1(8.0f));
  EXPECT_NEAR(knob().getValue(), 8.0, 1e-4);
}

TEST_F(OctoCrunchEditorTest, DoubleClickReturnsToTheDefault)
{
  EXPECT_TRUE(knob().isDoubleClickReturnEnabled());
  EXPECT_DOUBLE_EQ(knob().getDoubleClickReturnValue(), 2.0);
}

TEST_F(OctoCrunchEditorTest, KnobIsReachableFromTheKeyboard)
{
  EXPECT_TRUE(knob().getWantsKeyboardFocus());
}

TEST_F(OctoCrunchEditorTest, TickMarksSitAtEachWholeKnobPosition)
{
  auto& gainKnob = knob();
  const auto rotary = gainKnob.getRotaryParameters();
  const auto ticks = CrunchKnob::tickAngles(rotary);

  ASSERT_EQ(ticks.size(), 10u);
  for (int setting = 1; setting <= 10; ++setting)
  {
    const double proportion = gainKnob.valueToProportionOfLength(setting);
    const double angle =
        rotary.startAngleRadians + proportion * (rotary.endAngleRadians - rotary.startAngleRadians);
    EXPECT_NEAR(ticks[static_cast<std::size_t>(setting - 1)], angle, 1e-5) << "tick " << setting;
  }
}

class TrimKnobTest : public OctoCrunchEditorTest,
                     public ::testing::WithParamInterface<std::pair<const char*, const char*>>
{
 protected:
  juce::Slider& trim() { return knobTitled(GetParam().second); }
  const char* parameterId() const { return GetParam().first; }
};

TEST_P(TrimKnobTest, IsARotaryKnobBelowTheGainKnob)
{
  auto& trimKnob = trim();
  EXPECT_EQ(trimKnob.getSliderStyle(), juce::Slider::RotaryVerticalDrag);
  EXPECT_DOUBLE_EQ(trimKnob.getMinimum(), -24.0);
  EXPECT_DOUBLE_EQ(trimKnob.getMaximum(), 24.0);
  EXPECT_GE(trimKnob.getY(), knob().getBottom() - 4);
  EXPECT_LT(trimKnob.getWidth(), knob().getWidth());
}

TEST_P(TrimKnobTest, IsTheCompactTrimKnobOfTheOtherPlugins)
{
  auto& trimKnob = trim();
  EXPECT_EQ(trimKnob.getTextBoxPosition(), juce::Slider::NoTextBox);
  EXPECT_EQ(trimKnob.getWidth(), 28);
  EXPECT_EQ(trimKnob.getHeight(), 28);
}

TEST_P(TrimKnobTest, ShowsItsValueInDecibels)
{
  auto& trimKnob = trim();
  EXPECT_EQ(trimKnob.getTextFromValue(0.0), "0.0 dB");
  EXPECT_EQ(trimKnob.getTextFromValue(-6.5), "-6.5 dB");
}

TEST_P(TrimKnobTest, ScreenReadersHearDecibels)
{
  const auto handler = trim().createAccessibilityHandler();
  ASSERT_NE(handler, nullptr);
  ASSERT_NE(handler->getValueInterface(), nullptr);
  EXPECT_EQ(handler->getValueInterface()->getCurrentValueAsString(), "0.0 dB");
}

TEST_P(TrimKnobTest, TurningItSetsItsParameter)
{
  trim().setValue(-4.2, juce::sendNotificationSync);
  EXPECT_NEAR(parameterValue(parameterId()), -4.2f, 1e-4f);
}

TEST_P(TrimKnobTest, DoubleClickReturnsToZero)
{
  EXPECT_TRUE(trim().isDoubleClickReturnEnabled());
  EXPECT_DOUBLE_EQ(trim().getDoubleClickReturnValue(), 0.0);
}

TEST_P(TrimKnobTest, IsReachableFromTheKeyboard)
{
  EXPECT_TRUE(trim().getWantsKeyboardFocus());
}

INSTANTIATE_TEST_SUITE_P(
    InputAndOutput, TrimKnobTest,
    ::testing::Values(std::pair{OctoCrunchProcessor::kInputTrimId, "Input Trim"},
                      std::pair{OctoCrunchProcessor::kOutputTrimId, "Output Trim"}),
    [](const auto& info) { return std::string(info.param.first); });

TEST_F(OctoCrunchEditorTest, InputTrimSitsLeftOfOutputTrim)
{
  EXPECT_LT(knobTitled("Input Trim").getRight(), knobTitled("Output Trim").getX());
}

TEST_F(OctoCrunchEditorTest, HasAnAutoLevelSwitchBetweenTheTrimKnobs)
{
  auto& autoLevel = autoLevelSwitch();
  EXPECT_GE(autoLevel.getX(), knobTitled("Input Trim").getRight());
  EXPECT_LE(autoLevel.getRight(), knobTitled("Output Trim").getX());
  EXPECT_GE(autoLevel.getY(), knob().getBottom());
  EXPECT_TRUE(autoLevel.getWantsKeyboardFocus());
  EXPECT_FALSE(autoLevel.getDescription().isEmpty());
}

TEST_F(OctoCrunchEditorTest, AutoLevelSwitchIsTheLedToggleOfTheOtherPlugins)
{
  auto& autoLevel = autoLevelSwitch();
  EXPECT_EQ(autoLevel.getButtonText(), "AUTO");
  EXPECT_TRUE(autoLevel.getComponentID().isEmpty());
  EXPECT_TRUE(autoLevel.isPaintingUnclipped());
  EXPECT_EQ(autoLevel.getHeight(), 26);
}

TEST_F(OctoCrunchEditorTest, ClickingAControlDoesNotHighlightIt)
{
  for (juce::Component* control : std::initializer_list<juce::Component*>{
           &knob(), &knobTitled("Input Trim"), &knobTitled("Output Trim"), &autoLevelSwitch()})
    EXPECT_FALSE(control->getMouseClickGrabsKeyboardFocus()) << control->getTitle();
}

TEST_F(OctoCrunchEditorTest, AutoLevelSwitchFollowsItsParameter)
{
  auto& autoLevel = autoLevelSwitch();
  EXPECT_TRUE(autoLevel.getToggleState());
  autoLevel.setToggleState(false, juce::sendNotificationSync);
  EXPECT_FLOAT_EQ(parameterValue(OctoCrunchProcessor::kAutoLevelId), 0.0f);
  autoLevel.setToggleState(true, juce::sendNotificationSync);
  EXPECT_FLOAT_EQ(parameterValue(OctoCrunchProcessor::kAutoLevelId), 1.0f);
}

namespace
{

// WCAG 2.1 relative luminance and contrast ratio
double relativeLuminance(juce::Colour colour)
{
  const auto channel = [](juce::uint8 value)
  {
    const double c = value / 255.0;
    return c <= 0.03928 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
  };
  return 0.2126 * channel(colour.getRed()) + 0.7152 * channel(colour.getGreen()) +
         0.0722 * channel(colour.getBlue());
}

double contrastRatio(juce::Colour a, juce::Colour b)
{
  const double la = relativeLuminance(a);
  const double lb = relativeLuminance(b);
  return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

}  // namespace

TEST(CrunchPaletteTest, PanelIsLight)
{
  EXPECT_GT(relativeLuminance(CrunchPalette::kPanelTop), 0.5);
  EXPECT_GT(relativeLuminance(CrunchPalette::kPanelBottom), 0.5);
}

TEST(CrunchPaletteTest, PanelTextMeetsWcagAaContrast)
{
  for (const auto panel : {CrunchPalette::kPanelTop, CrunchPalette::kPanelBottom})
    EXPECT_GE(contrastRatio(CrunchPalette::kPanelText, panel), 4.5);
}

TEST(CrunchPaletteTest, TicksAndKeyboardFocusRingMeetNonTextContrast)
{
  for (const auto panel : {CrunchPalette::kPanelTop, CrunchPalette::kPanelBottom})
  {
    EXPECT_GE(contrastRatio(CrunchPalette::kTick, panel), 3.0);
    EXPECT_GE(contrastRatio(CrunchPalette::kFocus, panel), 3.0);
  }
}

TEST(CrunchPaletteTest, KeyboardFocusRingIsNotAnAccentColour)
{
  EXPECT_LT(CrunchPalette::kFocus.getSaturation(), 0.1f);
}
