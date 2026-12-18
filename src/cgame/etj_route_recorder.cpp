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

#include "etj_route_recorder.h"

namespace ETJump {
namespace {
// gives us ~13s recording buffer before we have to reallocate more memory
constexpr size_t ROUTE_BASE_POINTS  = 256;
constexpr size_t ROUTE_BASE_MARKERS = 32;

// how often (ms) we record a node - jumps bypass checking this completely for maximum accuracy
constexpr int32_t NODE_RECORD_STEP = 50;

template <typename Node, typename Type> Node makeNode(const RouteSystem::RecorderInput &input, const Type type) {
  Node node{};
  node.type = type;

  VectorCopy(input.pos, node.pos);
  VectorCopy(input.velocity, node.velocity);

  // only points carry stance
  if constexpr (std::is_same_v<RouteSystem::Point, Node>) {
    node.stance = input.stance;
  } else if constexpr (std::is_same_v<RouteSystem::Marker, Node>) { // only markers carry normal
    VectorCopy(input.normal, node.normal);
  }

  return node;
}
} // namespace

void RouteRecorder::start(std::string_view name, const RouteSystem::RecorderInput &input) {
  recording           = true;
  currentRoute        = {};
  currentRoute.name   = name;
  currentRoute.source = RouteSystem::Source::LOCAL;
  currentRoute.segments.emplace_back();

  auto &segment = currentSegment();
  segment.points.reserve(ROUTE_BASE_POINTS);
  segment.markers.reserve(ROUTE_BASE_MARKERS);

  recordMarker(input, RouteSystem::MarkerType::START);
  recordPoint(input);
  nextNodeTime = input.time + NODE_RECORD_STEP;

  status.name      = name;
  status.startTime = input.time;
  status.segments++;
}

std::optional<RouteSystem::Route> RouteRecorder::stop(const RouteSystem::RecorderInput &input) {
  if (!recording) {
    return std::nullopt;
  }

  recordPoint(input);
  recordMarker(input, RouteSystem::MarkerType::END);

  recording    = false;
  nextNodeTime = 0;
  status       = {};

  return std::move(currentRoute);
}

void RouteRecorder::cancel() {
  if (recording) {
    recording    = false;
    nextNodeTime = 0;
    currentRoute = {};
    status       = {};
  }
}

void RouteRecorder::point(const RouteSystem::RecorderInput &input) {
  if (!recording || nextNodeTime > input.time) {
    return;
  }

  // if we haven't moved from last point, skip recording
  const auto &points = currentSegment().points;

  if (!points.empty() && VectorCompare(input.pos, points.back().pos)) {
    return;
  }

  recordPoint(input);
  nextNodeTime = input.time + NODE_RECORD_STEP;
}

void RouteRecorder::jump(const RouteSystem::RecorderInput &input) {
  if (!recording) {
    return;
  }

  recordMarker(input, RouteSystem::MarkerType::JUMP);
  recordPoint(input);
  nextNodeTime = input.time + NODE_RECORD_STEP;
}

void RouteRecorder::teleport(const RouteSystem::RecorderInput &source, const RouteSystem::RecorderInput &destination) {
  if (!recording) {
    return;
  }

  // terminate the current segment at the source position
  recordPoint(source);
  recordMarker(source, RouteSystem::MarkerType::TELEPORT_IN);

  currentRoute.segments.emplace_back();
  recordMarker(destination, RouteSystem::MarkerType::TELEPORT_OUT);
  recordPoint(destination);
  nextNodeTime = destination.time + NODE_RECORD_STEP;

  status.segments++;
}

const RouteRecorder::RecorderStatus &RouteRecorder::getStatus() const {
  return status;
}

void RouteRecorder::recordPoint(const RouteSystem::RecorderInput &input) {
  currentSegment().points.push_back(makeNode<RouteSystem::Point>(input, getPointType(input)));
  status.numPoints++;
}

void RouteRecorder::recordMarker(const RouteSystem::RecorderInput &input, RouteSystem::MarkerType type) {
  currentSegment().markers.push_back(makeNode<RouteSystem::Marker>(input, type));
  status.numMarkers++;
}

RouteSystem::RouteSegment &RouteRecorder::currentSegment() {
  return currentRoute.segments.back();
}

bool RouteRecorder::isRecording() const {
  return recording;
}

bool RouteRecorder::isReady(const int32_t time) const {
  return nextNodeTime <= time;
}

RouteSystem::PointType RouteRecorder::getPointType(const RouteSystem::RecorderInput &input) {
  return input.inAir ? RouteSystem::PointType::AIR : RouteSystem::PointType::GROUND;
}
} // namespace ETJump
