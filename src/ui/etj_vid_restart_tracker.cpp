/*
 * MIT License
 *
 * Copyright (c) 2026 ETJump team <zero@etjump.com>
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include "etj_vid_restart_tracker.h"

#include <array>
#include <cmath>
#include <cstdlib>

#include "etj_local.h"
#include "ui_local.h"

#include "../cgame/etj_color_parser.h"
#include "../game/etj_string_utilities.h"

namespace ETJump {
namespace {
enum class Scope {
  // read by cgame on init, a vid_restart in the main menu can't apply these
  InGame,
  // read by ui when the main menu loads, no visible effect while in game
  MainMenu,
};

struct TrackedCvar {
  const char *name;
  Scope scope;
  bool (*requiresRestart)(const std::string &from, const std::string &to);
};

// compared like the engine's cvar value, sliders write '1.000000' for '1'
bool numbersDiffer(const std::string &from, const std::string &to) {
  return std::strtof(from.c_str(), nullptr) != std::strtof(to.c_str(), nullptr);
}

// the renderer looks up shaders case insensitively
bool shaderNamesDiffer(const std::string &from, const std::string &to) {
  return !StringUtils::iEqual(from, to);
}

// the renderer only builds the 'temperature' lightmaps (> 1) on world load,
// switching between 0 and 1 is applied immediately
bool lightmapRequiresRestart(const std::string &from, const std::string &to) {
  return numbersDiffer(from, to) && (Q_atoi(from.c_str()) > 1 || Q_atoi(to.c_str()) > 1);
}

// the color picker rewrites the value as '%f %f %f %f', so compare the parsed
// color at the 8-bit precision the renderer stores 'rgbGen const' in,
// alpha is ignored as the console takes it from etj_consoleAlpha
bool consoleColorRequiresRestart(const std::string &from, const std::string &to) {
  if (from == to) {
    return false;
  }

  vec4_t fromColor;
  vec4_t toColor;
  ui.colorParser->parseColorString(from, fromColor);
  ui.colorParser->parseColorString(to, toColor);

  for (int i = 0; i < 3; i++) {
    if (std::lround(fromColor[i] * 255.0f) != std::lround(toColor[i] * 255.0f)) {
      return true;
    }
  }

  return false;
}

constexpr std::array trackedCvars{
  TrackedCvar{"etj_consoleAlpha",         Scope::InGame,   numbersDiffer              },
  TrackedCvar{"etj_consoleShader",        Scope::InGame,   numbersDiffer              },
  TrackedCvar{"etj_consoleColor",         Scope::InGame,   consoleColorRequiresRestart},
  TrackedCvar{"etj_playerBBoxShader",     Scope::InGame,   shaderNamesDiffer          },
  TrackedCvar{"etj_fixedCompassShader",   Scope::InGame,   numbersDiffer              },
  TrackedCvar{"etj_CGazOnTop",            Scope::InGame,   numbersDiffer              },
  TrackedCvar{"etj_lightmap",             Scope::InGame,   lightmapRequiresRestart    },
  // ETe only, the menu items for these are only built on ETe
  TrackedCvar{"r_drawClipsShader",        Scope::InGame,   shaderNamesDiffer          },
  TrackedCvar{"r_drawTriggersShader",     Scope::InGame,   shaderNamesDiffer          },
  TrackedCvar{"r_drawSlicksShader",       Scope::InGame,   shaderNamesDiffer          },
  TrackedCvar{"etj_noMenuFlashing",       Scope::MainMenu, numbersDiffer              },
  TrackedCvar{"etj_drawQuickConnectMenu", Scope::MainMenu, numbersDiffer              },
};

// a 'set' from console latches CVAR_LATCH cvars instead of changing them
std::string getCvarValue(const char *name) {
  char buf[MAX_CVAR_VALUE_STRING];
  trap_Cvar_LatchedVariableStringBuffer(name, buf, sizeof(buf));
  return buf;
}

bool isInScope(const Scope scope, const connstate_t connState) {
  switch (scope) {
    case Scope::InGame:
      return connState == CA_ACTIVE;
    case Scope::MainMenu:
      return connState <= CA_DISCONNECTED;
  }

  return false;
}
} // namespace

void VidRestartTracker::snapshot() {
  snapshotValues.clear();

  for (const auto &cvar : trackedCvars) {
    snapshotValues.emplace_back(getCvarValue(cvar.name));
  }
}

bool VidRestartTracker::isRestartRequired() const {
  if (snapshotValues.size() != trackedCvars.size()) {
    return false;
  }

  uiClientState_t cstate;
  trap_GetClientState(&cstate);

  for (size_t i = 0; i < trackedCvars.size(); i++) {
    const auto &cvar = trackedCvars[i];

    if (isInScope(cvar.scope, cstate.connState) && cvar.requiresRestart(snapshotValues[i], getCvarValue(cvar.name))) {
      return true;
    }
  }

  return false;
}
} // namespace ETJump
