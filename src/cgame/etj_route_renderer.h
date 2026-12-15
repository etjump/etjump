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

#include <cstddef>
#include <memory>

#include "etj_route_system_types.h"
#include "tr_types.h"

#include "../game/etj_shared.h"

namespace ETJump {
class CvarUpdateHandler;

class RouteRenderer {
public:
  explicit RouteRenderer(const std::shared_ptr<CvarUpdateHandler> &cvarUpdate);
  ~RouteRenderer();

  void buildSegments(const std::vector<RouteSystem::RouteSegmentView> &segments);

private:
  static constexpr int32_t QUAD_VERTS    = 4;
  static constexpr int32_t QUAD_INDICIES = 6;

  enum class LabelRenderBits {
    START    = 1 << 0,
    END      = 1 << 1,
    JUMP     = 1 << 2,
    TELEPORT = 1 << 3,
  };

  void registerShaders();
  void startListeners();
  static void parseLineColor(const vmCvar_t *cvar, vec4_t &out);
  static void parseMarkerColor(const vmCvar_t *cvar, vec4_t &out);
  void setLineThickness(const vmCvar_t *cvar);
  void setMarkerSize(const vmCvar_t *cvar);

  void buildSegment(const RouteSystem::RouteSegmentView &view);
  void buildRouteLine(const RouteSystem::Point &point, const RouteSystem::Point &next, float minSpeed, float maxSpeed,
                      float fadeAlpha);
  void buildRouteMarker(const RouteSystem::Marker &marker, float fadeAlpha);
  void buildRouteMarkerLabel(const RouteSystem::Route &route, const RouteSystem::Marker &marker, size_t segmentIndex);

  bool addQuad(qhandle_t shader, const std::array<polyVert_t, QUAD_VERTS> &verts);

  int32_t nextBufferExhaustWarnTime{};

  float lineThickness{};
  float markerRadius{};

  vec4_t lineColorAir{};
  vec4_t lineColorGround{};

  vec4_t markerColorStart{};
  vec4_t markerColorEnd{};
  vec4_t markerColorJump{};
  vec4_t markerColorTeleport{};

  qhandle_t routeLine{};
  qhandle_t routeMarker{};

  EnumBitset<LabelRenderBits> labelRenderBits;

  std::shared_ptr<CvarUpdateHandler> cvarUpdate;
};
} // namespace ETJump
