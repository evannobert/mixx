#pragma once

// Designed channel pages of FL engines that kept the plain knob grid until round 168q (group D of
// docs/analise/REA_rodada168n.md §1.3): Kepler, Kepler Exo, Transistor Bass, Sawer, BeepMap, mixx Granulizer and the
// Wasp / Wasp XT placeholder. mixx's arrangement and control set (read from the plugins' own editor forms, REA round 168q)
// drawn in mixx's style; value items name the engine's parameters (core/ModelParams.h tables), option values are 0…1 over
// the parameter's range.

#include "core/PluginLayout.h"

namespace mixx::plugui
{
Layout keplerLayout();
Layout keplerExoLayout();
Layout transistorBassLayout();
Layout transistorBassMobileLayout(); // (a channel imported from a .flm)
Layout sawerLayout();
Layout beepMapLayout();
Layout granulizerLayout();
Layout waspLayout();
} // namespace mixx::plugui
