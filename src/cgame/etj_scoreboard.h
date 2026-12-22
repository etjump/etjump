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
#include <memory>
#include <optional>

#include "etj_cvar_parser.h"

namespace ETJump {
class CvarUpdateHandler;
class IScoreboard;
struct ScoreboardData;

class Scoreboard {
  // indexed by 'etj_altScoreboard'
  std::array<std::unique_ptr<IScoreboard>, 4> boards;
  CvarValue::Scale scale{};

  std::shared_ptr<CvarUpdateHandler> cvarUpdate;

  void startListeners();
  void setScale(const vmCvar_t &cvar);

  static std::optional<float> getFade();
  static ScoreboardData getData();

public:
  explicit Scoreboard(const std::shared_ptr<CvarUpdateHandler> &cvarUpdate);
  ~Scoreboard();

  // returns false if the scoreboard isn't up and the rest of the HUD should be drawn
  [[nodiscard]] bool draw() const;
};
} // namespace ETJump
