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

#include <algorithm>
#include <cmath>

#include "cg_local.h"

namespace ETJump {
ScoreboardCanvas::ScoreboardCanvas(const float fade, const ScoreboardLayout::Transform &transform)
  : fade(fade), transform(transform) {}

void ScoreboardCanvas::applyFade(const vec4_t in, vec4_t out) const {
  Vector4Copy(in, out);
  out[3] *= fade;
}

float ScoreboardCanvas::scaledX(const float x) const {
  return x * transform.scaleX + transform.offsetX;
}

float ScoreboardCanvas::scaledY(const float y) const {
  return y * transform.scaleY + transform.offsetY;
}

void ScoreboardCanvas::fillRect(const float x, const float y, const float w, const float h, const vec4_t color) const {
  vec4_t faded;
  applyFade(color, faded);

  // lines thinner than a pixel would only be drawn on some rows
  const float width  = std::max(w * transform.scaleX, 1.0f / cgs.screenXScale);
  const float height = std::max(h * transform.scaleY, 1.0f / cgs.screenYScale);
  CG_FillRect(scaledX(x), scaledY(y), width, height, faded);
}

void ScoreboardCanvas::drawBorder(const float x, const float y, const float w, const float h,
                                  const vec4_t color) const {
  vec4_t faded;
  applyFade(color, faded);
  CG_DrawRect_FixedBorder(scaledX(x), scaledY(y), w * transform.scaleX, h * transform.scaleY, 1, faded);
}

void ScoreboardCanvas::drawBox(const float x, const float y, const float w, const float h, const vec4_t color,
                               const vec4_t borderColor) const {
  fillRect(x, y, w, h, color);
  drawBorder(x, y, w, h, borderColor);
}

void ScoreboardCanvas::drawIcon(const float x, const float y, const float size, const qhandle_t shader) const {
  vec4_t faded;
  applyFade(colorWhite, faded);
  drawPic(scaledX(x), scaledY(y), size * transform.scaleX, size * transform.scaleY, shader, faded);
}

void ScoreboardCanvas::drawText(float x, const float y, const ScoreboardFont &font, const vec4_t color,
                                const std::string &text, const Align align, const int32_t limit) const {
  vec4_t faded;
  applyFade(color, faded);

  if (align != Align::Left) {
    const auto width  = static_cast<float>(CG_Text_Width_Ext(text, font.scaleX, limit, font.font));
    x                -= align == Align::Center ? width * 0.5f : width;
  }

  CG_Text_Paint_Ext(scaledX(x), scaledY(y), font.scaleX * transform.scaleX, font.scaleY * transform.scaleY, faded, text,
                    0, limit, font.style, font.font);
}

// same look as 'CG_DrawStringExt', which can't be scaled as it only takes integers
void ScoreboardCanvas::drawFixedWidthText(float x, float y, const int32_t charHeight, const std::string &text,
                                          const int32_t limit) const {
  const auto *const font = &cgs.media.limboFont2;
  const float scale      = static_cast<float>(charHeight) / 65.0f * font->glyphScale;
  int32_t count          = 0;
  vec4_t color;

  x = std::trunc(x) + 1;
  y = std::trunc(y) + static_cast<float>(charHeight);

  applyFade(colorWhite, color);
  trap_R_SetColor(color);

  for (const char *s = text.c_str(); *s && (limit <= 0 || count < limit); s++) {
    if (Q_IsColorString(s)) {
      s++;
      applyFade(*s == COLOR_NULL ? colorWhite : g_color_table[ColorIndex(*s)], color);
      trap_R_SetColor(color);
      continue;
    }

    if (*s != ' ') {
      const auto &glyph = font->glyphs[static_cast<unsigned char>(*s)];
      const float top   = scale * static_cast<float>(glyph.top) + 2;
      CG_Text_PaintChar_Ext(scaledX(x), scaledY(y - top), glyph.imageWidth, glyph.imageHeight, scale * transform.scaleX,
                            scale * transform.scaleY, glyph.s, glyph.t, glyph.s2, glyph.t2, glyph.glyph);
    }

    x += SMALLCHAR_WIDTH;
    count++;
  }

  trap_R_SetColor(nullptr);
}

int32_t ScoreboardCanvas::textWidth(const ScoreboardFont &font, const std::string &text) {
  return CG_Text_Width_Ext(text, font.scaleX, 0, font.font);
}

int32_t ScoreboardCanvas::textHeight(const ScoreboardFont &font, const std::string &text) {
  return CG_Text_Height_Ext(text, font.scaleY, 0, font.font);
}
} // namespace ETJump
