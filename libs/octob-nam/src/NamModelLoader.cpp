#include "octob-nam/NamModelLoader.hpp"

#include <NAM/container.h>
#include <NAM/convnet.h>
#include <NAM/get_dsp.h>
#include <NAM/linear.h>
#include <NAM/lstm.h>
#include <NAM/wavenet/model.h>

#include <cstddef>
#include <json.hpp>

namespace octob
{

// Each NAM architecture .cpp registers its parser from a file-scope static
// constructor, but the linker only pulls an object file out of a static
// archive when something references one of its symbols. Reading each
// create_config address through a volatile sink keeps those references alive
// through the optimizer and LTO, so the parsers are always linked in.
void ensureNamArchitecturesRegistered()
{
  using CreateConfigFn = std::unique_ptr<nam::ModelConfig> (*)(const nlohmann::json&, double);

  static CreateConfigFn const kArchitectures[] = {
      &nam::linear::create_config,  &nam::lstm::create_config,      &nam::wavenet::create_config,
      &nam::convnet::create_config, &nam::container::create_config,
  };

  for (std::size_t i = 0; i < sizeof(kArchitectures) / sizeof(kArchitectures[0]); ++i)
  {
    CreateConfigFn volatile sink = kArchitectures[i];
    (void)sink;
  }
}

std::unique_ptr<nam::DSP> loadNamModelFromJson(std::string_view modelJson)
{
  ensureNamArchitecturesRegistered();
  return nam::get_dsp(nlohmann::json::parse(modelJson));
}

}  // namespace octob
