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

#pragma once

#include <array>
#include <string>
#include <vector>

namespace ETJump::MapSounds {
inline constexpr char MAP_SOUNDS_FILE[]   = "maps/%s_sounds.toml";
inline constexpr char FOOTSTEPS_SECTION[] = "footsteps";
inline constexpr char STEP_KEY_PREFIX[]   = "step";
inline constexpr char JUMP_KEY[]          = "jump";

inline constexpr int NUM_STEP_SOUNDS = 4;

// same order as footstep_t
inline constexpr std::array<const char *, 9> FOOTSTEP_SURFACES = {"stone", "metal", "wood", "grass", "gravel",
                                                                  "water", "roof",  "snow", "carpet"};

struct FootstepSounds {
  std::array<std::string, NUM_STEP_SOUNDS> steps;
  std::string jump;
};

struct Overrides {
  std::array<FootstepSounds, FOOTSTEP_SURFACES.size()> footsteps;
  std::vector<std::string> warnings;
};

[[nodiscard]] Overrides parse(const std::string &content);
} // namespace ETJump::MapSounds
