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

#include "etj_route_renderer.h"

#include "cg_local.h"
#include "etj_color_parser.h"
#include "etj_cvar_update_handler.h"
#include "etj_onscreen_text.h"

#include "../game/etj_string_utilities.h"

namespace ETJump {
namespace {
float speedToT(const float speed, const float minSpeed, const float maxSpeed) {
  if (maxSpeed <= minSpeed) {
    return 1.0f;
  }

  return std::clamp((speed - minSpeed) / (maxSpeed - minSpeed), 0.0f, 1.0f);
}

void speedColor(const float t, const float alpha, vec4_t &out) {
  vec4_t hsv{120.0f * t, 100.0f, 100.0f, alpha};
  BG_HSVtoRGB(hsv, out, true);
}
} // namespace

RouteRenderer::RouteRenderer(const std::shared_ptr<CvarUpdateHandler> &cvarUpdate) : cvarUpdate(cvarUpdate) {
  registerShaders();

  parseLineColor(&etj_routes_lineColorAir, lineColorAir);
  parseLineColor(&etj_routes_lineColorGround, lineColorGround);

  parseMarkerColor(&etj_routes_markerColorStart, markerColorStart);
  parseMarkerColor(&etj_routes_markerColorEnd, markerColorEnd);
  parseMarkerColor(&etj_routes_markerColorJump, markerColorJump);
  parseMarkerColor(&etj_routes_markerColorTeleport, markerColorTeleport);

  setLineThickness(&etj_routes_lineThickness);
  setMarkerSize(&etj_routes_markerSize);

  startListeners();
}

RouteRenderer::~RouteRenderer() {
  cvarUpdate->unsubscribe(&etj_routes_lineColorAir);
  cvarUpdate->unsubscribe(&etj_routes_lineColorGround);

  cvarUpdate->unsubscribe(&etj_routes_markerColorStart);
  cvarUpdate->unsubscribe(&etj_routes_markerColorEnd);
  cvarUpdate->unsubscribe(&etj_routes_markerColorJump);
  cvarUpdate->unsubscribe(&etj_routes_markerColorTeleport);

  cvarUpdate->unsubscribe(&etj_routes_lineThickness);
  cvarUpdate->unsubscribe(&etj_routes_markerSize);
}

void RouteRenderer::registerShaders() {
  routeLine   = trap_R_RegisterShader("gfx/misc/route_line");
  routeMarker = trap_R_RegisterShader("gfx/misc/route_marker");
}

void RouteRenderer::startListeners() {
  cvarUpdate->subscribe(&etj_routes_lineColorAir, [this](const vmCvar_t *cvar) {
    parseLineColor(cvar, lineColorAir);
  });

  cvarUpdate->subscribe(&etj_routes_lineColorGround, [this](const vmCvar_t *cvar) {
    parseLineColor(cvar, lineColorGround);
  });

  cvarUpdate->subscribe(&etj_routes_markerColorStart, [this](const vmCvar_t *cvar) {
    parseMarkerColor(cvar, markerColorStart);
  });

  cvarUpdate->subscribe(&etj_routes_markerColorEnd, [this](const vmCvar_t *cvar) {
    parseMarkerColor(cvar, markerColorEnd);
  });

  cvarUpdate->subscribe(&etj_routes_markerColorJump, [this](const vmCvar_t *cvar) {
    parseMarkerColor(cvar, markerColorJump);
  });

  cvarUpdate->subscribe(&etj_routes_markerColorTeleport, [this](const vmCvar_t *cvar) {
    parseMarkerColor(cvar, markerColorTeleport);
  });

  cvarUpdate->subscribe(&etj_routes_lineThickness, [this](const vmCvar_t *cvar) {
    setLineThickness(cvar);
  });

  cvarUpdate->subscribe(&etj_routes_markerSize, [this](const vmCvar_t *cvar) {
    setMarkerSize(cvar);
  });
}

void RouteRenderer::parseLineColor(const vmCvar_t *cvar, vec4_t &out) {
  cgame.utils.colorParser->parseColorString(cvar->string, out);
  // line alpha is taken from separate line alpha cvar, so it can be applied to speed-based coloring too
  // we don't need to actually monitor the changes to this cvar as it is directly read by the renderer,
  // we just need to set it here so that the alpha component of the color cvar is ignored
  out[3] = std::clamp(etj_routes_lineAlpha.value, 0.0f, 1.0f);
}

void RouteRenderer::parseMarkerColor(const vmCvar_t *cvar, vec4_t &out) {
  cgame.utils.colorParser->parseColorString(cvar->string, out);
}

void RouteRenderer::setLineThickness(const vmCvar_t *cvar) {
  static constexpr float LINE_THICKNESS_MIN = 1.0f;
  static constexpr float LINE_THICKNESS_MAX = 32.0f;

  lineThickness = std::clamp(cvar->value, LINE_THICKNESS_MIN, LINE_THICKNESS_MAX);
}

void RouteRenderer::setMarkerSize(const vmCvar_t *cvar) {
  static constexpr float MARKER_SIZE_MIN = 4.0f;
  static constexpr float MARKER_SIZE_MAX = 32.0f;

  // halve the cvar value, since the user want to set the size, not radius
  markerRadius = std::clamp(cvar->value * 0.5f, MARKER_SIZE_MIN, MARKER_SIZE_MAX);
}

void RouteRenderer::buildSegments(const std::vector<RouteSystem::RouteSegmentView> &segments) {
  for (const auto &segment : segments) {
    buildSegment(segment);
  }
}

void RouteRenderer::buildSegment(const RouteSystem::RouteSegmentView &view) {
  const auto *segment   = view.segment;
  const float fadeAlpha = view.route->fadeAlpha;

  if (etj_routes_drawLine.integer) {
    for (size_t i = 0; i + 1 < segment->points.size(); i++) {
      buildRouteLine(segment->points[i], segment->points[i + 1], segment->minSpeed, segment->maxSpeed, fadeAlpha);
    }
  }

  if (etj_routes_drawMarkers.integer) {
    for (const auto &marker : segment->markers) {
      buildRouteMarker(marker, fadeAlpha);
      buildRouteMarkerLabel(*view.route, marker, view.segmentIndex);
    }
  }
}

void RouteRenderer::buildRouteLine(const RouteSystem::Point &point, const RouteSystem::Point &next,
                                   const float minSpeed, const float maxSpeed, const float fadeAlpha) {
  // zero-length segments produce a degenerate quad (zero 'up' vector)
  if (DistanceSquared(point.pos, next.pos) < 1.0f) {
    return;
  }

  vec3_t up{};
  vec3_t pDraw{};
  std::array<polyVert_t, 4> verts{};
  int32_t colorIndex = 0;

  const float lineAlpha = std::clamp(etj_routes_lineAlpha.value, 0.0f, 1.0f) * std::clamp(fadeAlpha, 0.0f, 1.0f);
  vec4_t startColor{};
  vec4_t endColor{};

  if (etj_routes_lineColorFromSpeed.integer) {
    const float startT = speedToT(VectorLength2(point.velocity), minSpeed, maxSpeed);
    const float endT   = speedToT(VectorLength2(next.velocity), minSpeed, maxSpeed);
    speedColor(startT, lineAlpha, startColor);
    speedColor(endT, lineAlpha, endColor);
  } else {
    vec4_t baseColor{};

    if (point.type == RouteSystem::PointType::AIR) {
      Vector4Copy(lineColorAir, baseColor);
    } else {
      Vector4Copy(lineColorGround, baseColor);
    }

    baseColor[3] = lineAlpha;
    Vector4Copy(baseColor, startColor);
    Vector4Copy(baseColor, endColor);
  }

  const auto modulate = [&verts](const int32_t idx, const vec4_t &color) {
    for (int32_t i = 0; i < 4; i++) {
      verts[idx].modulate[i] = static_cast<byte>(color[i] * 255.0f);
    }
  };

  GetPerpendicularViewVector(cg.refdef_current->vieworg, point.pos, next.pos, up);

  // vertex #1
  VectorMA(point.pos, 0.5f * lineThickness, up, pDraw);
  VectorCopy(pDraw, verts[colorIndex].xyz);
  verts[colorIndex].st[0] = 0.0f;
  verts[colorIndex].st[1] = 1.0f;

  modulate(colorIndex, startColor);
  colorIndex++;

  // vertex #2
  VectorMA(pDraw, -1.0 * lineThickness, up, pDraw);
  VectorCopy(pDraw, verts[colorIndex].xyz);
  verts[colorIndex].st[0] = 0.0f;
  verts[colorIndex].st[1] = 0.0f;

  modulate(colorIndex, startColor);
  colorIndex++;

  // vertex #3
  VectorMA(next.pos, -0.5f * lineThickness, up, pDraw);
  VectorCopy(pDraw, verts[colorIndex].xyz);
  verts[colorIndex].st[0] = 1.0f;
  verts[colorIndex].st[1] = 0.0f;

  modulate(colorIndex, endColor);
  colorIndex++;

  // vertex #4
  VectorMA(pDraw, lineThickness, up, pDraw);
  VectorCopy(pDraw, verts[colorIndex].xyz);
  verts[colorIndex].st[0] = 1.0;
  verts[colorIndex].st[1] = 1.0;

  modulate(colorIndex, endColor);

  addQuad(routeLine, verts);
}

void RouteRenderer::buildRouteMarker(const RouteSystem::Marker &marker, const float fadeAlpha) {
  // lift the quad off the surface it sits on to avoid z-fighting
  static constexpr float PLANE_OFFSET      = 0.25f;
  static constexpr float MIN_NORMAL_LENGTH = 0.001f;
  vec3_t normal{};

  // fall back to facing up on a degenerate normal
  if (VectorNormalize2(marker.normal, normal) < MIN_NORMAL_LENGTH) {
    VectorSet(normal, 0.0f, 0.0f, 1.0f);
  }

  // 'normal' is the quad's facing direction, these span its plane
  vec3_t right{};
  vec3_t up{};
  MakeNormalVectors(normal, right, up);

  vec3_t center{};
  VectorMA(marker.pos, PLANE_OFFSET, normal, center);

  std::array<polyVert_t, QUAD_VERTS> polyVerts{};
  vec4_t color{};

  switch (marker.type) {
    case RouteSystem::MarkerType::START:
      Vector4Copy(markerColorStart, color);
      break;
    case RouteSystem::MarkerType::END:
      Vector4Copy(markerColorEnd, color);
      break;
    case RouteSystem::MarkerType::JUMP:
      Vector4Copy(markerColorJump, color);
      break;
    case RouteSystem::MarkerType::TELEPORT_IN:
    case RouteSystem::MarkerType::TELEPORT_OUT:
      Vector4Copy(markerColorTeleport, color);
      break;
    default:
      Vector4Copy(colorWhite, color);
      break;
  }

  color[3] *= std::clamp(fadeAlpha, 0.0f, 1.0f);

  for (auto &vert : polyVerts) {
    for (int32_t i = 0; i < 4; i++) {
      vert.modulate[i] = static_cast<byte>(color[i] * 255.0f);
    }
  }

  for (int32_t i = 0; i < 3; i++) {
    const float c = center[i];

    polyVerts[0].xyz[i] = c - (markerRadius * right[i]) + (markerRadius * up[i]); // top-left
    polyVerts[1].xyz[i] = c - (markerRadius * right[i]) - (markerRadius * up[i]); // bottom-left
    polyVerts[2].xyz[i] = c + (markerRadius * right[i]) - (markerRadius * up[i]); // bottom-right
    polyVerts[3].xyz[i] = c + (markerRadius * right[i]) + (markerRadius * up[i]); // top-right
  }

  // top-left
  polyVerts[0].st[0] = 0;
  polyVerts[0].st[1] = 0;

  // bottom-left
  polyVerts[1].st[0] = 0;
  polyVerts[1].st[1] = 1;

  // bottom-right
  polyVerts[2].st[0] = 1;
  polyVerts[2].st[1] = 1;

  // top-right
  polyVerts[3].st[0] = 1;
  polyVerts[3].st[1] = 0;

  addQuad(routeMarker, polyVerts);
}

void RouteRenderer::buildRouteMarkerLabel(const RouteSystem::Route &route, const RouteSystem::Marker &marker,
                                          const size_t segmentIndex) {
  static constexpr float LABEL_OFFSET_START_END_Z     = 80.0f;
  static constexpr float LABEL_OFFSET_JUMP_TELEPORT_Z = 16.0f;

  vec3_t pos{};
  VectorCopy(marker.pos, pos);

  vec4_t labelColor;
  Vector4Copy(colorWhite, labelColor);
  labelColor[3] = std::clamp(route.fadeAlpha, 0.0f, 1.0f);

  labelRenderBits.reset();
  labelRenderBits.set(static_cast<LabelRenderBits>(etj_routes_markerDrawLabels.integer));

  switch (marker.type) {
    case RouteSystem::MarkerType::START:
      if (labelRenderBits & LabelRenderBits::START) {
        pos[2] += LABEL_OFFSET_START_END_Z;
        OnScreenTextRenderer::add(route.name, pos, labelColor);
      }

      break;
    case RouteSystem::MarkerType::END:
      if (labelRenderBits & LabelRenderBits::END) {
        pos[2] += LABEL_OFFSET_START_END_Z;
        OnScreenTextRenderer::add(StringUtils::format("^9%s (end)", route.name), pos, labelColor);
      }

      break;
    case RouteSystem::MarkerType::JUMP:
      if (labelRenderBits & LabelRenderBits::JUMP) {
        pos[2] += LABEL_OFFSET_JUMP_TELEPORT_Z;
        OnScreenTextRenderer::add(StringUtils::format("%.0f", VectorLength2(marker.velocity)), pos, labelColor);
      }

      break;
    case RouteSystem::MarkerType::TELEPORT_IN:
      if (labelRenderBits & LabelRenderBits::TELEPORT) {
        pos[2] += LABEL_OFFSET_JUMP_TELEPORT_Z;
        // "teleport in" is part of the current segment (+1 for user facing counter)
        OnScreenTextRenderer::add(StringUtils::format("[%ia]", static_cast<int32_t>(segmentIndex + 1)), pos,
                                  labelColor);
      }

      break;
    case RouteSystem::MarkerType::TELEPORT_OUT:
      if (labelRenderBits & LabelRenderBits::TELEPORT) {
        pos[2] += LABEL_OFFSET_JUMP_TELEPORT_Z;
        // "teleport out" is paired with a "teleport in" of the previous segment, so take the 0-based segment index
        OnScreenTextRenderer::add(StringUtils::format("[%ib]", static_cast<int32_t>(segmentIndex)), pos, labelColor);
      }

      break;
    default:
      break;
  }
}

bool RouteRenderer::addQuad(qhandle_t shader, const std::array<polyVert_t, QUAD_VERTS> &verts) {
  polyBuffer_t *pb = CG_PB_FindFreePolyBuffer(shader, QUAD_VERTS, QUAD_INDICIES);

  if (!pb) {
    if (cg.time > nextBufferExhaustWarnTime) {
      CG_Printf(
        S_COLOR_YELLOW
        "WARNING: could not acquire polygon buffer for a route quad, some parts of the route(s) will not render!\n"
        "This is a rendering limitation, not an error with your routes or the map.\n");
      nextBufferExhaustWarnTime = cg.time + 1000;
    }

    return false;
  }

  const int32_t v = pb->numVerts;
  const int32_t i = pb->numIndicies;

  for (size_t n = 0; n < verts.size(); n++) {
    VectorCopy(verts[n].xyz, pb->xyz[v + n]); // w is padding in ET's backend
    pb->st[v + n][0] = verts[n].st[0];
    pb->st[v + n][1] = verts[n].st[1];

    for (int32_t c = 0; c < 4; c++) {
      pb->color[v + n][c] = verts[n].modulate[c];
    }
  }

  // fan order matching 'trap_R_AddPolyToScene' quads
  pb->indicies[i + 0] = v + 0;
  pb->indicies[i + 1] = v + 1;
  pb->indicies[i + 2] = v + 2;
  pb->indicies[i + 3] = v + 0;
  pb->indicies[i + 4] = v + 2;
  pb->indicies[i + 5] = v + 3;

  pb->numVerts    += QUAD_VERTS;
  pb->numIndicies += QUAD_INDICIES;
  return true;
}
} // namespace ETJump
