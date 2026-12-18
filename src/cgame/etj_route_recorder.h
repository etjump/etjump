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

#include <optional>

#include "etj_route_system_types.h"

namespace ETJump {
class RouteRecorder {
public:
  struct RecorderStatus {
    std::string name;
    int32_t startTime;
    int32_t numPoints;
    int32_t numMarkers;
    int32_t segments;
  };

  RouteRecorder()  = default;
  ~RouteRecorder() = default;

  void start(std::string_view name, const RouteSystem::RecorderInput &input);
  std::optional<RouteSystem::Route> stop(const RouteSystem::RecorderInput &input);
  void cancel();

  void point(const RouteSystem::RecorderInput &input);
  void jump(const RouteSystem::RecorderInput &input);
  // terminates the current segment at the teleport source and starts a new
  // segment at the destination, adding a teleport marker to both ends
  void teleport(const RouteSystem::RecorderInput &source, const RouteSystem::RecorderInput &destination);

  [[nodiscard]] const RecorderStatus &getStatus() const;

  [[nodiscard]] bool isRecording() const;
  // true if timeout between points has passed
  [[nodiscard]] bool isReady(int32_t time) const;

private:
  void recordPoint(const RouteSystem::RecorderInput &input);
  void recordMarker(const RouteSystem::RecorderInput &input, RouteSystem::MarkerType type);

  [[nodiscard]] RouteSystem::RouteSegment &currentSegment();
  static RouteSystem::PointType getPointType(const RouteSystem::RecorderInput &input);

  bool recording{};
  int32_t nextNodeTime{};
  RecorderStatus status{};

  RouteSystem::Route currentRoute{};
};
} // namespace ETJump
