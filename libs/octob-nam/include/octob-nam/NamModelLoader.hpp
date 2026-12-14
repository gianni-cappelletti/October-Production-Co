#pragma once

#include <NAM/dsp.h>

#include <memory>
#include <string_view>

namespace octob
{

// Call before nam::get_dsp when linking octob-nam as a static archive: it keeps
// every NAM architecture's self-registering parser in the final link.
void ensureNamArchitecturesRegistered();

// Parses a .nam document held in memory. Throws std::exception subclasses on
// malformed JSON or an unsupported model, like nam::get_dsp.
std::unique_ptr<nam::DSP> loadNamModelFromJson(std::string_view modelJson);

}  // namespace octob
