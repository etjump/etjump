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

#include "etj_onscreen_text.h"

#include <algorithm>
#include <cmath>

#include "cg_local.h"
#include "etj_trace_utils.h"

namespace ETJump {
namespace {
// labels closer than this are drawn at the maximum scale, and then scaled down
// linearly with distance until they reach the minimum scale
constexpr float LABEL_REFERENCE_DISTANCE = 384.0f;
constexpr float LABEL_MAX_SCALE          = 0.3f;
constexpr float LABEL_MIN_SCALE          = 0.1f;

// how long it takes for a label to fade in or out when it becomes (un)occluded
constexpr float LABEL_FADE_TIME_MS = 300.0f;

// size of the box used for the occlusion trace
constexpr float LABEL_TRACE_HALF_SIZE = 1.0f;

// labels whose origins are close together are stacked vertically so they don't overlap
constexpr float LABEL_STACK_CUBE_SIZE = 8.0f;
constexpr float LABEL_STACK_OFFSET_Z  = 24.0f;

constexpr float MIN_VIEW_DEPTH  = 0.1f;
constexpr float MIN_LABEL_ALPHA = 0.001f;

bool originsWithinStackCube(const vec3_t a, const vec3_t b) {
  return std::fabs(a[0] - b[0]) <= LABEL_STACK_CUBE_SIZE && std::fabs(a[1] - b[1]) <= LABEL_STACK_CUBE_SIZE &&
         std::fabs(a[2] - b[2]) <= LABEL_STACK_CUBE_SIZE;
}

bool worldToScreen(const vec3_t origin, float &x, float &y) {
  const refdef_t *refdef = cg.refdef_current;

  if (!refdef) {
    return false;
  }

  vec3_t trans{};
  VectorSubtract(origin, refdef->vieworg, trans);

  const float depth = DotProduct(trans, refdef->viewaxis[0]);

  if (depth < MIN_VIEW_DEPTH) {
    return false;
  }

  const auto tanHalfFovX = static_cast<float>(std::tan(DEG2RAD(refdef->fov_x * 0.5f)));
  const auto tanHalfFovY = static_cast<float>(std::tan(DEG2RAD(refdef->fov_y * 0.5f)));

  if (tanHalfFovX <= 0.0f || tanHalfFovY <= 0.0f) {
    return false;
  }

  const float halfWidth  = SCREEN_WIDTH * 0.5f;
  const float halfHeight = SCREEN_HEIGHT * 0.5f;

  x = halfWidth - ((DotProduct(trans, refdef->viewaxis[1]) * halfWidth) / (tanHalfFovX * depth));
  y = halfHeight - ((DotProduct(trans, refdef->viewaxis[2]) * halfHeight) / (tanHalfFovY * depth));

  return true;
}

float defaultScale(const vec3_t origin) {
  const float dist  = VectorDistance(origin, cg.refdef_current->vieworg);
  const float scale = LABEL_MAX_SCALE * LABEL_REFERENCE_DISTANCE / std::max(dist, LABEL_REFERENCE_DISTANCE);

  return std::clamp(scale, LABEL_MIN_SCALE, LABEL_MAX_SCALE);
}

float fadeStep() {
  return static_cast<float>(std::max(cg.frametime, 1)) / LABEL_FADE_TIME_MS;
}
} // namespace

void OnScreenTextRenderer::add(const std::string_view text, const vec3_t origin, const vec4_t color, const bool fade,
                               const float scale) {
  if (text.empty()) {
    return;
  }

  size_t stackIndex = 0;

  for (size_t i = 0; i < cgame.numOnScreenTexts; i++) {
    const auto &label = cgame.onScreenTexts[i];

    if (label.refreshed && originsWithinStackCube(origin, label.origin)) {
      stackIndex++;
    }
  }

  vec3_t drawOrigin{};
  VectorCopy(origin, drawOrigin);
  drawOrigin[2] += static_cast<float>(stackIndex) * LABEL_STACK_OFFSET_Z;

  float x{};
  float y{};

  if (!worldToScreen(drawOrigin, x, y)) {
    return;
  }

  // labels persist across frames for fading, so try to refresh an existing,
  // un-refreshed label with the same text and origin instead of adding a new one
  OnScreenText *target = nullptr;

  for (size_t i = 0; i < cgame.numOnScreenTexts; i++) {
    auto &label = cgame.onScreenTexts[i];

    if (!label.refreshed && label.text == text && VectorCompare(label.origin, origin)) {
      target = &label;
      break;
    }
  }

  if (!target) {
    // fall back to matching by origin so labels whose text changed
    // update in place instead of fading out and back in
    for (size_t i = 0; i < cgame.numOnScreenTexts; i++) {
      auto &label = cgame.onScreenTexts[i];

      if (!label.refreshed && VectorCompare(label.origin, origin)) {
        target = &label;
        break;
      }
    }
  }

  // still no match, add a new one
  if (!target) {
    if (cgame.numOnScreenTexts >= MAX_ONSCREEN_TEXTS) {
      return;
    }

    target                 = &cgame.onScreenTexts[cgame.numOnScreenTexts++];
    target->occlusionAlpha = 0.0f;
  }

  auto &label = *target;

  label.refreshed = true;
  label.text      = text;
  VectorCopy(origin, label.origin);

  if (!color) {
    Vector4Copy(colorWhite, label.color);
  } else {
    Vector4Copy(color, label.color);
  }

  label.x      = x;
  label.y      = y;
  label.scale  = scale > 0.0f ? scale : defaultScale(drawOrigin);
  label.width  = static_cast<float>(CG_Text_Width_Ext(label.text, label.scale, 0, &cgs.media.limboFont2));
  label.height = static_cast<float>(CG_Text_Height_Ext(label.text, label.scale, 0, &cgs.media.limboFont2));
  label.fade   = fade;

  if (!fade) {
    label.occlusionAlpha = 1.0f;
  }
}

void OnScreenTextRenderer::draw() {
  size_t aliveCount = 0;

  for (size_t i = 0; i < cgame.numOnScreenTexts; i++) {
    auto &label          = cgame.onScreenTexts[i];
    const bool refreshed = label.refreshed;

    if (!refreshed) {
      // the label was not added this frame, fade it out
      label.occlusionAlpha = std::max(0.0f, label.occlusionAlpha - fadeStep());

      if (label.occlusionAlpha <= MIN_LABEL_ALPHA) {
        continue;
      }
    } else if (label.fade) {
      trace_t trace{};
      vec3_t mins{-LABEL_TRACE_HALF_SIZE, -LABEL_TRACE_HALF_SIZE, -LABEL_TRACE_HALF_SIZE};
      vec3_t maxs{LABEL_TRACE_HALF_SIZE, LABEL_TRACE_HALF_SIZE, LABEL_TRACE_HALF_SIZE};

      cgame.utils.trace->filteredTrace(cg.snap->ps.clientNum, &trace, cg.refdef_current->vieworg, mins, maxs,
                                       label.origin, -1, CONTENTS_SOLID);

      const float target = trace.fraction < 1.0f ? 0.0f : 1.0f;
      const float step   = fadeStep();

      if (label.occlusionAlpha < target) {
        label.occlusionAlpha = std::min(target, label.occlusionAlpha + step);
      } else if (label.occlusionAlpha > target) {
        label.occlusionAlpha = std::max(target, label.occlusionAlpha - step);
      }
    } else {
      label.occlusionAlpha = 1.0f;
    }

    const float alpha = label.color[3] * label.occlusionAlpha;

    if (!label.text.empty() && alpha > MIN_LABEL_ALPHA) {
      vec4_t color;
      Vector4Copy(label.color, color);
      color[3] = alpha;

      CG_Text_Paint_Ext(label.x - (label.width * 0.5f), label.y - (label.height * 0.5f), label.scale, label.scale,
                        color, label.text, 0, 0, ITEM_TEXTSTYLE_SHADOWED, &cgs.media.limboFont2);
    }

    if (aliveCount != i) {
      cgame.onScreenTexts[aliveCount] = std::move(label);
    }

    aliveCount++;
  }

  cgame.numOnScreenTexts = aliveCount;
}

void OnScreenTextRenderer::reset() {
  for (size_t i = 0; i < cgame.numOnScreenTexts; i++) {
    cgame.onScreenTexts[i].refreshed = false;
  }
}
} // namespace ETJump
