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

#include <vector>

#include "../game/bg_public.h"
#include "../game/q_shared.h"

namespace ETJump::RouteSystem {
inline constexpr const char *ROUTE_DIR_LOCAL   = "routes/local/";
inline constexpr const char *ROUTE_DIR_BUNDLED = "routes/bundled/";

inline constexpr size_t MAX_BUNDLED_ROUTES = 128;
inline constexpr size_t MAX_LOCAL_ROUTES   = 128;

// cap to a reasonable length so we don't exceed 'MAX_QPATH'
inline constexpr size_t MAX_ROUTE_NAME_LEN = 32;

enum class Source {
  BUNDLED        = 0,
  LOCAL          = 1,
  LOCAL_OVERRIDE = 2,
};

enum class PointType {
  AIR    = 0,
  GROUND = 1,

  NUM_POINT_TYPES = 2,
};

enum class MarkerType {
  START        = 0,
  END          = 1,
  JUMP         = 2,
  TELEPORT_IN  = 3,
  TELEPORT_OUT = 4,

  NUM_MARKER_TYPES = 5,
};

struct Point {
  PointType type{};
  vec3_t pos{};
  vec3_t velocity{};
  PlayerStance stance{};
};

struct Marker {
  MarkerType type{};
  vec3_t pos{};
  vec3_t velocity{};
  // the plane normal where the marker sits, so we can align it on render
  vec3_t normal{};
};

// a continuous section of a route, split whenever the player teleports or
// respawns so that we never draw a line across the discontinuity
struct RouteSegment {
  std::vector<Point> points;
  std::vector<Marker> markers;
  vec3_t mins{};
  vec3_t maxs{};
  // derived from point velocities, not serialized
  // used for rendering speed-based route color
  float minSpeed{};
  float maxSpeed{};
};

struct Route {
  std::string name;
  std::vector<RouteSegment> segments;
  // routes are local unless they were loaded from a bundled route file
  Source source{Source::LOCAL};
  // runtime fade state, not serialized
  float fadeAlpha{};
};

struct RouteSegmentView {
  const Route *route;
  const RouteSegment *segment;
  size_t segmentIndex;
};

struct RecorderInput {
  int32_t time{};
  bool inAir{};
  vec3_t pos{};
  vec3_t velocity{};
  PlayerStance stance{};
  vec3_t normal{};
};
} // namespace ETJump::RouteSystem
