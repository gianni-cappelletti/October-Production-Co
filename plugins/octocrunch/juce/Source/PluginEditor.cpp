#include "PluginEditor.h"

#include <BinaryData.h>

#include "CrunchPalette.h"
#include "PanelPainting.h"
#include "PluginProcessor.h"

namespace
{

constexpr float kRotaryStart = juce::MathConstants<float>::pi * (7.0f / 6.0f);
constexpr float kRotaryEnd = juce::MathConstants<float>::pi * (17.0f / 6.0f);
constexpr int kKnobSize = 170;
constexpr int kTitleHeight = 30;
constexpr float kTrimRotaryStart = juce::MathConstants<float>::pi * 1.25f;
constexpr float kTrimRotaryEnd = juce::MathConstants<float>::pi * 2.75f;
constexpr int kTrimKnobSize = 28;
constexpr int kTrimCaptionHeight = 14;
constexpr int kTrimCaptionWidth = 60;
constexpr int kTrimColumnInset = 50;
constexpr int kGainLabelClearance = 12;
constexpr int kSwitchWidth = 60;
constexpr int kSwitchHeight = 26;

}  // namespace

OctoCrunchEditor::OctoCrunchEditor(OctoCrunchProcessor& crunchProcessor)
    : AudioProcessorEditor(crunchProcessor), processor_(crunchProcessor)
{
  setLookAndFeel(&knobLookAndFeel_);

  gainKnob_.setSliderStyle(juce::Slider::RotaryVerticalDrag);
  gainKnob_.setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
  gainKnob_.setRotaryParameters(kRotaryStart, kRotaryEnd, true);
  gainKnob_.setTitle("Gain");
  gainKnob_.setDescription("Preamp gain, 1 to 10");
  gainKnob_.setComponentID(CrunchKnob::kGainKnobId);
  gainKnob_.setWantsKeyboardFocus(true);
  gainKnob_.setMouseClickGrabsKeyboardFocus(false);
  gainKnob_.setMouseDragSensitivity(300);
  addAndMakeVisible(gainKnob_);

  gainAttachment_ = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
      processor_.getAPVTS(), OctoCrunchProcessor::kGainId, gainKnob_);

  const auto* gainParameter = processor_.getAPVTS().getParameter(OctoCrunchProcessor::kGainId);
  gainKnob_.setDoubleClickReturnValue(
      true, gainParameter->convertFrom0to1(gainParameter->getDefaultValue()));

  setUpTrimKnob(inputTrimKnob_, OctoCrunchProcessor::kInputTrimId, "Input Trim",
                "Clean gain into the preamp, -24 to +24 dB", inputTrimAttachment_);
  setUpTrimKnob(outputTrimKnob_, OctoCrunchProcessor::kOutputTrimId, "Output Trim",
                "Clean gain after the preamp, -24 to +24 dB", outputTrimAttachment_);

  autoLevelSwitch_.setTitle("Auto Level");
  autoLevelSwitch_.setDescription("Keeps every gain position at the level of gain 2");
  autoLevelSwitch_.setButtonText("AUTO");
  autoLevelSwitch_.setPaintingIsUnclipped(true);
  autoLevelSwitch_.setWantsKeyboardFocus(true);
  autoLevelSwitch_.setMouseClickGrabsKeyboardFocus(false);
  autoLevelSwitch_.setClickingTogglesState(true);
  addAndMakeVisible(autoLevelSwitch_);
  autoLevelAttachment_ = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
      processor_.getAPVTS(), OctoCrunchProcessor::kAutoLevelId, autoLevelSwitch_);

  logo_ =
      juce::ImageCache::getFromMemory(BinaryData::OctoberLogo_png, BinaryData::OctoberLogo_pngSize);

  setSize(kWidth, kHeight);
}

void OctoCrunchEditor::setUpTrimKnob(
    juce::Slider& knob, const char* parameterId, const juce::String& title,
    const juce::String& description,
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>& attachment)
{
  knob.setSliderStyle(juce::Slider::RotaryVerticalDrag);
  knob.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
  knob.setPopupDisplayEnabled(true, true, nullptr);
  knob.setRotaryParameters(kTrimRotaryStart, kTrimRotaryEnd, true);
  knob.setTitle(title);
  knob.setDescription(description);
  knob.setWantsKeyboardFocus(true);
  knob.setMouseClickGrabsKeyboardFocus(false);
  addAndMakeVisible(knob);

  attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
      processor_.getAPVTS(), parameterId, knob);

  const auto* parameter = processor_.getAPVTS().getParameter(parameterId);
  knob.setDoubleClickReturnValue(true, parameter->convertFrom0to1(parameter->getDefaultValue()));
}

OctoCrunchEditor::~OctoCrunchEditor()
{
  autoLevelAttachment_.reset();
  inputTrimAttachment_.reset();
  outputTrimAttachment_.reset();
  gainAttachment_.reset();
  setLookAndFeel(nullptr);
}

void OctoCrunchEditor::paint(juce::Graphics& g)
{
  const auto bounds = getLocalBounds().toFloat();
  g.setGradientFill(juce::ColourGradient(CrunchPalette::kPanelTop, 0.0f, 0.0f,
                                         CrunchPalette::kPanelBottom, 0.0f, bounds.getHeight(),
                                         false));
  g.fillAll();

  for (float lineY = 0.0f; lineY < bounds.getHeight(); lineY += 2.0f)
  {
    g.setColour(juce::Colour(0xff000000).withAlpha(std::fmod(lineY * 0.37f, 1.0f) * 0.03f));
    g.drawHorizontalLine(static_cast<int>(lineY), 0.0f, bounds.getWidth());
  }

  drawPanelScrew(g, 12.0f, 12.0f);
  drawPanelScrew(g, bounds.getWidth() - 12.0f, 12.0f);
  drawPanelScrew(g, 12.0f, bounds.getHeight() - 12.0f);
  drawPanelScrew(g, bounds.getWidth() - 12.0f, bounds.getHeight() - 12.0f);

  g.setColour(CrunchPalette::kPanelText);
  g.setFont(juce::FontOptions(15.0f, juce::Font::bold));
  g.drawText("OctoCRUNCH", getLocalBounds().removeFromTop(kTitleHeight).withTrimmedTop(8),
             juce::Justification::centred);

  const auto knob = gainKnob_.getBounds().toFloat();
  const auto rotary = gainKnob_.getRotaryParameters();
  const float labelRadius = knob.getWidth() * 0.5f - 2.0f;
  g.setFont(juce::FontOptions(11.0f));
  for (const auto& [text, angle] :
       {std::pair{"MIN", rotary.startAngleRadians}, std::pair{"MAX", rotary.endAngleRadians}})
  {
    const auto anchor = knob.getCentre().getPointOnCircumference(labelRadius, angle);
    g.drawText(text,
               juce::Rectangle<float>(32.0f, 14.0f).withCentre(anchor.translated(0.0f, 12.0f)),
               juce::Justification::centred);
  }

  g.setFont(juce::FontOptions(11.0f));
  for (const auto& [text, control] :
       {std::pair<const char*, juce::Component*>{"INPUT", &inputTrimKnob_},
        std::pair<const char*, juce::Component*>{"OUTPUT", &outputTrimKnob_}})
    g.drawText(text,
               juce::Rectangle<int>(kTrimCaptionWidth, kTrimCaptionHeight)
                   .withCentre({control->getBounds().getCentreX(),
                                control->getY() - kTrimCaptionHeight / 2}),
               juce::Justification::centred);

  if (logo_.isValid())
  {
    const float logoHeight = 22.0f;
    const float logoWidth =
        logoHeight * static_cast<float>(logo_.getWidth()) / static_cast<float>(logo_.getHeight());
    g.setOpacity(1.0f);
    g.drawImage(logo_,
                juce::Rectangle<float>(logoWidth, logoHeight)
                    .withCentre({bounds.getCentreX(), bounds.getBottom() - 17.0f}),
                juce::RectanglePlacement::centred);
  }
}

void OctoCrunchEditor::resized()
{
  const auto bounds = getLocalBounds();
  gainKnob_.setBounds(juce::Rectangle<int>(kKnobSize, kKnobSize)
                          .withCentre({bounds.getCentreX(), kTitleHeight + kKnobSize / 2}));

  const int trimCentreY =
      gainKnob_.getBottom() + kGainLabelClearance + kTrimCaptionHeight + kTrimKnobSize / 2;
  const auto trimAt = [trimCentreY](int centreX)
  { return juce::Rectangle<int>(kTrimKnobSize, kTrimKnobSize).withCentre({centreX, trimCentreY}); };
  inputTrimKnob_.setBounds(trimAt(kTrimColumnInset));
  outputTrimKnob_.setBounds(trimAt(bounds.getRight() - kTrimColumnInset));
  autoLevelSwitch_.setBounds(juce::Rectangle<int>(kSwitchWidth, kSwitchHeight)
                                 .withCentre({bounds.getCentreX(), trimCentreY}));
}
