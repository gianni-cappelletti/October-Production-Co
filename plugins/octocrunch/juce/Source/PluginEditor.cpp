#include "PluginEditor.h"

#include <BinaryData.h>

#include "PanelPainting.h"
#include "PluginProcessor.h"

namespace
{

constexpr float kRotaryStart = juce::MathConstants<float>::pi * (7.0f / 6.0f);
constexpr float kRotaryEnd = juce::MathConstants<float>::pi * (17.0f / 6.0f);
constexpr int kKnobSize = 170;
constexpr int kTitleHeight = 30;
constexpr int kTrimKnobSize = 52;
constexpr int kTrimTextHeight = 16;
constexpr int kTrimCaptionHeight = 14;
constexpr int kTrimTextWidth = 72;
constexpr int kTrimMargin = 14;
constexpr int kGainLabelClearance = 12;
constexpr int kTrimTicks = 3;

const juce::Colour kPanelTop(0xff2e2f31);
const juce::Colour kPanelBottom(0xff1f2022);
const juce::Colour kPanelText(0xffe6e4de);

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
  gainKnob_.setWantsKeyboardFocus(true);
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
  knob.setTextBoxStyle(juce::Slider::TextBoxBelow, false, kTrimTextWidth, kTrimTextHeight);
  knob.setRotaryParameters(kRotaryStart, kRotaryEnd, true);
  knob.getProperties().set(CrunchKnob::kTickCountProperty, kTrimTicks);
  knob.setTitle(title);
  knob.setDescription(description);
  knob.setWantsKeyboardFocus(true);
  knob.setMouseDragSensitivity(250);
  addAndMakeVisible(knob);

  attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
      processor_.getAPVTS(), parameterId, knob);

  const auto* parameter = processor_.getAPVTS().getParameter(parameterId);
  knob.setDoubleClickReturnValue(true, parameter->convertFrom0to1(parameter->getDefaultValue()));
}

OctoCrunchEditor::~OctoCrunchEditor()
{
  inputTrimAttachment_.reset();
  outputTrimAttachment_.reset();
  gainAttachment_.reset();
  setLookAndFeel(nullptr);
}

void OctoCrunchEditor::paint(juce::Graphics& g)
{
  const auto bounds = getLocalBounds().toFloat();
  g.setGradientFill(
      juce::ColourGradient(kPanelTop, 0.0f, 0.0f, kPanelBottom, 0.0f, bounds.getHeight(), false));
  g.fillAll();

  for (float lineY = 0.0f; lineY < bounds.getHeight(); lineY += 2.0f)
  {
    g.setColour(juce::Colour(0xffffffff).withAlpha(std::fmod(lineY * 0.37f, 1.0f) * 0.025f));
    g.drawHorizontalLine(static_cast<int>(lineY), 0.0f, bounds.getWidth());
  }

  drawPanelScrew(g, 12.0f, 12.0f);
  drawPanelScrew(g, bounds.getWidth() - 12.0f, 12.0f);
  drawPanelScrew(g, 12.0f, bounds.getHeight() - 12.0f);
  drawPanelScrew(g, bounds.getWidth() - 12.0f, bounds.getHeight() - 12.0f);

  g.setColour(kPanelText);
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
  for (const auto& [text, trimKnob] :
       {std::pair{"INPUT", &inputTrimKnob_}, std::pair{"OUTPUT", &outputTrimKnob_}})
    g.drawText(
        text,
        trimKnob->getBounds().withHeight(kTrimCaptionHeight).translated(0, -kTrimCaptionHeight),
        juce::Justification::centred);

  if (logo_.isValid())
  {
    const float logoHeight = 22.0f;
    const float logoWidth =
        logoHeight * static_cast<float>(logo_.getWidth()) / static_cast<float>(logo_.getHeight());
    g.setOpacity(0.85f);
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

  const int trimWidth = kTrimTextWidth;
  const int trimTop = gainKnob_.getBottom() + kGainLabelClearance + kTrimCaptionHeight;
  const int trimHeight = kTrimKnobSize + kTrimTextHeight;
  inputTrimKnob_.setBounds(kTrimMargin, trimTop, trimWidth, trimHeight);
  outputTrimKnob_.setBounds(bounds.getRight() - kTrimMargin - trimWidth, trimTop, trimWidth,
                            trimHeight);
}
