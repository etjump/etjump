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

#include "etj_scoreboard_canvas.h"

#include "cg_local.h"

namespace ETJump {
ScoreboardCanvas::ScoreboardCanvas(const float fade) : fade(fade) {}

void ScoreboardCanvas::applyFade(const vec4_t in, vec4_t out) const {
  Vector4Copy(in, out);
  out[3] *= fade;
}

void ScoreboardCanvas::fillRect(const float x, const float y, const float w, const float h, const vec4_t color) const {
  vec4_t faded;
  applyFade(color, faded);
  CG_FillRect(x, y, w, h, faded);
}

void ScoreboardCanvas::drawBorder(const float x, const float y, const float w, const float h,
                                  const vec4_t color) const {
  vec4_t faded;
  applyFade(color, faded);
  CG_DrawRect_FixedBorder(x, y, w, h, 1, faded);
}

void ScoreboardCanvas::drawBox(const float x, const float y, const float w, const float h, const vec4_t color,
                               const vec4_t borderColor) const {
  fillRect(x, y, w, h, color);
  drawBorder(x, y, w, h, borderColor);
}

void ScoreboardCanvas::drawIcon(const float x, const float y, const float size, const qhandle_t shader) const {
  vec4_t faded;
  applyFade(colorWhite, faded);
  drawPic(x, y, size, size, shader, faded);
}

void ScoreboardCanvas::drawText(float x, const float y, const ScoreboardFont &font, const vec4_t color,
                                const std::string &text, const Align align, const int32_t limit) const {
  vec4_t faded;
  applyFade(color, faded);

  if (align != Align::Left) {
    const auto width  = static_cast<float>(CG_Text_Width_Ext(text, font.scaleX, limit, font.font));
    x                -= align == Align::Center ? width * 0.5f : width;
  }

  CG_Text_Paint_Ext(x, y, font.scaleX, font.scaleY, faded, text, 0, limit, font.style, font.font);
}

void ScoreboardCanvas::drawFixedWidthText(const float x, const float y, const int32_t charHeight,
                                          const std::string &text, const int32_t limit) const {
  vec4_t faded;
  applyFade(colorWhite, faded);
  CG_DrawStringExt(static_cast<int>(x), static_cast<int>(y), text.c_str(), faded, qfalse, qfalse, SMALLCHAR_WIDTH,
                   charHeight, limit);
}

int32_t ScoreboardCanvas::textWidth(const ScoreboardFont &font, const std::string &text) {
  return CG_Text_Width_Ext(text, font.scaleX, 0, font.font);
}

int32_t ScoreboardCanvas::textHeight(const ScoreboardFont &font, const std::string &text) {
  return CG_Text_Height_Ext(text, font.scaleY, 0, font.font);
}
} // namespace ETJump
