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

#include "etj_map_sounds.h"

#include <algorithm>
#include <toml.hpp>

namespace ETJump::MapSounds {
static std::string *soundForKey(FootstepSounds &sounds, const std::string &key) {
  if (key == JUMP_KEY) {
    return &sounds.jump;
  }

  for (int i = 0; i < NUM_STEP_SOUNDS; i++) {
    if (key == STEP_KEY_PREFIX + std::to_string(i + 1)) {
      return &sounds.steps[i];
    }
  }

  return nullptr;
}

static void parseSurface(const std::string &surface, const toml::value &sounds, FootstepSounds &target,
                         std::vector<std::string> &warnings) {
  for (const auto &[key, path] : sounds.as_table()) {
    std::string *sound = soundForKey(target, key);

    if (!sound || !path.is_string()) {
      warnings.emplace_back("invalid key '" + std::string(FOOTSTEPS_SECTION) + "." + surface + "." + key + "'");
      continue;
    }

    *sound = path.as_string();
  }
}

static void parseFootsteps(const toml::value &surfaces, Overrides &result) {
  for (const auto &[surface, sounds] : surfaces.as_table()) {
    const auto it = std::find(FOOTSTEP_SURFACES.cbegin(), FOOTSTEP_SURFACES.cend(), surface);

    if (it == FOOTSTEP_SURFACES.cend() || !sounds.is_table()) {
      result.warnings.emplace_back("unknown footstep surface '" + surface + "'");
      continue;
    }

    const auto index = std::distance(FOOTSTEP_SURFACES.cbegin(), it);
    parseSurface(surface, sounds, result.footsteps[index], result.warnings);
  }
}

Overrides parse(const std::string &content) {
  Overrides result;
  toml::value root;

  try {
    root = toml::parse_str(content);
  } catch (const toml::syntax_error &e) {
    result.warnings.emplace_back(e.what());
    return result;
  }

  for (const auto &[section, value] : root.as_table()) {
    if (section == FOOTSTEPS_SECTION && value.is_table()) {
      parseFootsteps(value, result);
    } else {
      result.warnings.emplace_back("unknown section '" + section + "'");
    }
  }

  return result;
}
} // namespace ETJump::MapSounds
