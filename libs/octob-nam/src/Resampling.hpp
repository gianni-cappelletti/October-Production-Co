#pragma once

// LanczosResampler.h reports misuse on std::cerr without including <iostream>
#include <iostream>

// AudioDSPTools' resampler comes from iPlug2 and expects this iPlug
// definition to be provided by the including project.
namespace iplug
{
inline constexpr double PI = 3.14159265358979323846;
}

#include <LanczosResampler.h>

namespace octob
{
using LanczosResampler = dsp::LanczosResampler<float, 1, 12>;
}
