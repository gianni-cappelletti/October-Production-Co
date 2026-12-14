#include "PluginProcessor.h"

#include <OctoCrunchModel.h>

#include <cmath>
#include <string_view>

#include "PluginEditor.h"

namespace
{

std::string_view embeddedModel()
{
  return {OctoCrunchModel::OctoCRUNCH_nam,
          static_cast<std::size_t>(OctoCrunchModel::OctoCRUNCH_namSize)};
}

juce::String decibelText(float decibels)
{
  const auto rounded = juce::String(decibels, 1);
  const bool showPlus = decibels > 0.0f && rounded != "0.0";
  return (showPlus ? "+" : "") + (rounded == "-0.0" ? juce::String("0.0") : rounded) + " dB";
}

juce::NormalisableRange<float> trimRange()
{
  juce::NormalisableRange<float> range(
      octob::kCrunchTrimMinDb, octob::kCrunchTrimMaxDb, [](float start, float end, float proportion)
      { return start + proportion * (end - start); }, [](float start, float end, float value)
      { return (value - start) / (end - start); }, [](float start, float end, float value)
      { return juce::jlimit(start, end, std::round(value * 10.0f) / 10.0f); });
  range.interval = 0.1f;
  return range;
}

std::unique_ptr<juce::AudioParameterFloat> trimParameter(const char* id, const char* name)
{
  return std::make_unique<juce::AudioParameterFloat>(
      juce::ParameterID{id, 1}, name, trimRange(), octob::kCrunchTrimDefaultDb,
      juce::AudioParameterFloatAttributes()
          .withStringFromValueFunction([](float value, int) { return decibelText(value); })
          .withValueFromStringFunction(
              [](const juce::String& text)
              { return text.retainCharacters("+-.0123456789").getFloatValue(); }));
}

}  // namespace

OctoCrunchProcessor::OctoCrunchProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts_(*this, nullptr, "Parameters", createParameterLayout()),
      gain_(apvts_.getRawParameterValue(kGainId)),
      inputTrimDb_(apvts_.getRawParameterValue(kInputTrimId)),
      outputTrimDb_(apvts_.getRawParameterValue(kOutputTrimId)),
      autoLevel_(apvts_.getRawParameterValue(kAutoLevelId)),
      crunch_(embeddedModel())
{
}

OctoCrunchProcessor::~OctoCrunchProcessor() = default;

juce::AudioProcessorValueTreeState::ParameterLayout OctoCrunchProcessor::createParameterLayout()
{
  juce::AudioProcessorValueTreeState::ParameterLayout layout;
  layout.add(std::make_unique<juce::AudioParameterFloat>(
      juce::ParameterID{kGainId, 1}, "Gain",
      juce::NormalisableRange<float>(octob::kCrunchGainMin, octob::kCrunchGainMax, 0.01f),
      octob::kCrunchGainDefault,
      juce::AudioParameterFloatAttributes()
          .withStringFromValueFunction([](float value, int) { return juce::String(value, 1); })
          .withValueFromStringFunction([](const juce::String& text)
                                       { return text.getFloatValue(); })));
  layout.add(trimParameter(kInputTrimId, "Input Trim"));
  layout.add(trimParameter(kOutputTrimId, "Output Trim"));
  layout.add(std::make_unique<juce::AudioParameterBool>(
      juce::ParameterID{kAutoLevelId, 1}, "Auto Level", octob::kCrunchAutoLevelDefault));
  return layout;
}

const juce::String OctoCrunchProcessor::getName() const
{
  return JucePlugin_Name;
}

bool OctoCrunchProcessor::acceptsMidi() const
{
  return false;
}

bool OctoCrunchProcessor::producesMidi() const
{
  return false;
}

bool OctoCrunchProcessor::isMidiEffect() const
{
  return false;
}

double OctoCrunchProcessor::getTailLengthSeconds() const
{
  return 0.0;
}

int OctoCrunchProcessor::getNumPrograms()
{
  return 1;
}

int OctoCrunchProcessor::getCurrentProgram()
{
  return 0;
}

void OctoCrunchProcessor::setCurrentProgram(int index)
{
  juce::ignoreUnused(index);
}

const juce::String OctoCrunchProcessor::getProgramName(int index)
{
  juce::ignoreUnused(index);
  return {};
}

void OctoCrunchProcessor::changeProgramName(int index, const juce::String& newName)
{
  juce::ignoreUnused(index, newName);
}

void OctoCrunchProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
  const int numChannels = getMainBusNumInputChannels();
  pushParametersToCore();
  crunch_.prepare(sampleRate, samplesPerBlock, numChannels);
  setLatencySamples(crunch_.getLatencySamples());
  DBG("OctoCRUNCH prepared: " + juce::String(sampleRate) + " Hz, " + juce::String(samplesPerBlock) +
      " samples, " + juce::String(numChannels) + " channel(s), latency " +
      juce::String(getLatencySamples()) + " samples");
}

void OctoCrunchProcessor::releaseResources()
{
  crunch_.reset();
}

void OctoCrunchProcessor::reset()
{
  pushParametersToCore();
  crunch_.reset();
}

void OctoCrunchProcessor::pushParametersToCore()
{
  crunch_.setGain(gain_->load());
  crunch_.setInputTrimDb(inputTrimDb_->load());
  crunch_.setAutoLevel(autoLevel_->load() >= 0.5f);
  crunch_.setOutputTrimDb(outputTrimDb_->load());
}

bool OctoCrunchProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
  const auto input = layouts.getMainInputChannelSet();
  const auto output = layouts.getMainOutputChannelSet();
  const bool monoOrStereo =
      output == juce::AudioChannelSet::mono() || output == juce::AudioChannelSet::stereo();
  return monoOrStereo && input == output;
}

void OctoCrunchProcessor::processBlock(juce::AudioBuffer<float>& buffer,
                                       juce::MidiBuffer& midiMessages)
{
  juce::ignoreUnused(midiMessages);
  juce::ScopedNoDenormals noDenormals;

  pushParametersToCore();
  const int numChannels = std::min(getMainBusNumInputChannels(), buffer.getNumChannels());
  crunch_.process(buffer.getArrayOfWritePointers(), numChannels, buffer.getNumSamples());
}

juce::AudioProcessorEditor* OctoCrunchProcessor::createEditor()
{
  return new OctoCrunchEditor(*this);
}

bool OctoCrunchProcessor::hasEditor() const
{
  return true;
}

void OctoCrunchProcessor::getStateInformation(juce::MemoryBlock& destData)
{
  const auto state = apvts_.copyState();
  const std::unique_ptr<juce::XmlElement> xml(state.createXml());
  copyXmlToBinary(*xml, destData);
}

void OctoCrunchProcessor::setStateInformation(const void* data, int sizeInBytes)
{
  const std::unique_ptr<juce::XmlElement> xml(getXmlFromBinary(data, sizeInBytes));
  if (xml == nullptr || !xml->hasTagName(apvts_.state.getType()))
  {
    DBG("Ignoring OctoCRUNCH state that is not a saved parameter tree");
    return;
  }
  apvts_.replaceState(juce::ValueTree::fromXml(*xml));
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
  return new OctoCrunchProcessor();
}
