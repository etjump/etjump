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

#include "etj_scoreboard_layout.h"

#include <algorithm>

namespace ETJump::ScoreboardLayout {
static float getOffset(const float pos, const float size, const float scale, const float screenSize) {
  const float scaledSize = size * scale;
  const float maxPos     = std::max(screenSize - scaledSize, 0.0f);
  const float scaledPos  = std::clamp(pos + size / 2 - scaledSize / 2, 0.0f, maxPos);
  return scaledPos - pos * scale;
}

Transform fitToScreen(const Rect &board, const float screenWidth, const float screenHeight, float scaleX,
                      float scaleY) {
  const float maxScaleX = screenWidth / board.w;
  const float maxScaleY = screenHeight / board.h;
  const float maxScale  = std::min(maxScaleX, maxScaleY);

  if (scaleX == scaleY) {
    scaleX = std::min(scaleX, maxScale);
    scaleY = scaleX;
  } else {
    // a board that doesn't fit unscaled still needs to shrink evenly, only stretching is limited per axis
    const float shrink = std::min(1.0f, maxScale / std::min({scaleX, scaleY, 1.0f}));
    scaleX             = std::min(scaleX * shrink, maxScaleX);
    scaleY             = std::min(scaleY * shrink, maxScaleY);
  }

  return {scaleX, scaleY, getOffset(board.x, board.w, scaleX, screenWidth),
          getOffset(board.y, board.h, scaleY, screenHeight)};
}
} // namespace ETJump::ScoreboardLayout
