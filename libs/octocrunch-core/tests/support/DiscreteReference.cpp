#include "DiscreteReference.hpp"

#include <NAM/dsp.h>
#include <NAM/get_dsp.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "dr_wav.h"
#include "octob-nam/NamModelLoader.hpp"
#include "octocrunch-core/DcBlocker.hpp"

namespace octob::test
{

std::string readFile(const std::string& path)
{
  std::ifstream stream(path, std::ios::binary);
  std::stringstream contents;
  contents << stream.rdbuf();
  return contents.str();
}

const std::string& shippedModelJson()
{
  static const std::string json = readFile(OCTOCRUNCH_MODEL_PATH);
  return json;
}

std::string discreteModelPath(int setting)
{
  char name[64];
  std::snprintf(name, sizeof(name), "/INPUT_octocrunch_G%02d.nam", setting);
  return std::string(TEST_DATA_DIR) + name;
}

std::vector<float> loadStimulus()
{
  unsigned int channels = 0;
  unsigned int sampleRate = 0;
  drwav_uint64 frames = 0;
  float* raw = drwav_open_file_and_read_pcm_frames_f32(
      (std::string(TEST_DATA_DIR) + "/INPUT_octocrunch_stimulus_48k.wav").c_str(), &channels,
      &sampleRate, &frames, nullptr);
  std::vector<float> mono(raw, raw + frames);
  drwav_free(raw, nullptr);
  return mono;
}

std::vector<float> renderDiscrete(int setting, const std::vector<float>& input)
{
  constexpr int kBlockSize = 256;
  ensureNamArchitecturesRegistered();
  auto model = nam::get_dsp(std::filesystem::path(discreteModelPath(setting)));
  model->Reset(kModelRate, kBlockSize);
  std::vector<float> in = input;
  std::vector<float> out(input.size());
  for (std::size_t pos = 0; pos < in.size(); pos += kBlockSize)
  {
    const int n = static_cast<int>(std::min<std::size_t>(kBlockSize, in.size() - pos));
    float* inPtr = in.data() + pos;
    float* outPtr = out.data() + pos;
    model->process(&inPtr, &outPtr, n);
  }
  DcBlocker dcBlocker;
  dcBlocker.prepare(kModelRate);
  dcBlocker.settleAt(out.front());
  dcBlocker.process(out.data(), static_cast<int>(out.size()));
  return out;
}

}  // namespace octob::test
