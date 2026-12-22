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

#include <string>

#include "etj_scoreboard_layout.h"

#include "../game/q_shared.h"

namespace ETJump {
struct ScoreboardFont {
  fontInfo_t *font;
  float scaleX;
  float scaleY;
  int32_t style;
};

// takes 640x480 coordinates, applies the fade and the scale of the scoreboard
class ScoreboardCanvas {
  float fade;
  ScoreboardLayout::Transform transform;

  void applyFade(const vec4_t in, vec4_t out) const;
  [[nodiscard]] float scaledX(float x) const;
  [[nodiscard]] float scaledY(float y) const;

public:
  enum class Align {
    Left,
    Center,
    Right,
  };

  ScoreboardCanvas(float fade, const ScoreboardLayout::Transform &transform);

  void fillRect(float x, float y, float w, float h, const vec4_t color) const;
  void drawBorder(float x, float y, float w, float h, const vec4_t color) const;
  void drawBox(float x, float y, float w, float h, const vec4_t color, const vec4_t borderColor) const;
  void drawIcon(float x, float y, float size, qhandle_t shader) const;

  void drawText(float x, float y, const ScoreboardFont &font, const vec4_t color, const std::string &text,
                Align align = Align::Left, int32_t limit = 0) const;
  // every character is as wide as the next one, y is the top of the text
  void drawFixedWidthText(float x, float y, int32_t charHeight, const std::string &text, int32_t limit = 0) const;

  [[nodiscard]] static int32_t textWidth(const ScoreboardFont &font, const std::string &text);
  [[nodiscard]] static int32_t textHeight(const ScoreboardFont &font, const std::string &text);
};
} // namespace ETJump
