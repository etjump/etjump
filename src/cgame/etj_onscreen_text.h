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
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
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

#include "../game/q_shared.h"

namespace ETJump {
class OnScreenTextRenderer {
public:
  // Adds a world space label for the current frame. Labels are projected to the
  // screen and scaled down with distance. The alpha in 'color' is the base
  // alpha of the label, and is multiplied by the renderer's fade alpha.
  // 'fade' fades labels in and out when they become (un)occluded by world
  // geometry. 'scale' <= 0 uses a distance based default scale.
  static void add(std::string_view text, const vec3_t origin, const vec4_t color = nullptr, bool fade = true,
                  float scale = 0.0f);

  // Draws all labels and fades out labels that were not added this frame.
  static void draw();

  // Marks all labels as not added for the new frame. Must be called before
  // adding labels.
  static void reset();
};
} // namespace ETJump
