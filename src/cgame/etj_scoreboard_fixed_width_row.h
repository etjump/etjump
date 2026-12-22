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

#include <vector>

#include "../game/q_shared.h"

namespace ETJump {
class ScoreboardCanvas;
struct ScoreboardRow;

// client rows of alt scoreboards 1 and 2
struct FixedWidthRow {
  static constexpr float HEIGHT     = 13.0f;
  static constexpr float FPS_WIDTH  = 36.0f;
  static constexpr float PING_WIDTH = 40.0f;

  float nameWidth;
  int32_t nameLimit;
  int32_t iconNameLimit; // characters taken from the name by each icon
  float followedOffset;  // from the arrow to the name of the followed client

  void draw(const ScoreboardCanvas &canvas, float x, float y, const ScoreboardRow &row) const;
  void drawRows(const ScoreboardCanvas &canvas, float x, float y, const std::vector<ScoreboardRow> &rows) const;
  static void drawTitles(const ScoreboardCanvas &canvas, float x, float y, float nameWidth);
};
} // namespace ETJump
