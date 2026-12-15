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
#include <optional>
#include <string_view>

#include "etj_route_system_types.h"

namespace ETJump {
class RouteStore {
public:
  struct RenameResult {
    std::optional<RouteSystem::Route> route;
    std::string oldName;
  };

  [[nodiscard]] const std::vector<RouteSystem::Route> &getRoutes() const;
  [[nodiscard]] std::vector<RouteSystem::Route> &getRoutes();
  [[nodiscard]] size_t getLocalRouteCount() const;

  // local overrides are added in place of the bundled route, they are never loaded simultaneously
  void addRoute(RouteSystem::Route route);

  // If targeting a bundled route, these functions don't mutate the store, but still return the targeted route.
  // The caller is responsible for checking this and acting accordingly, if trying to delete a bundled route.
  std::optional<RouteSystem::Route> deleteRouteByName(std::string_view name);
  std::optional<RouteSystem::Route> deleteRouteByIndex(size_t index);

  // If targeting a bundled route, these functions don't mutate the store, but still return the targeted route.
  // The caller is responsible for checking this and acting accordingly, if trying to rename a bundled route.
  RenameResult renameRouteByName(std::string_view oldName, std::string_view newName);
  RenameResult renameRouteByIndex(size_t index, std::string_view newName);

  // true if a local route (including a local override) with the given name exists
  [[nodiscard]] bool localRouteExists(std::string_view name) const;

  // true if any route with the given name exists, bundled routes included,
  // used to keep auto-generated names from accidentally shadowing a bundled route
  [[nodiscard]] bool routeExists(std::string_view name) const;

private:
  // computes bounds and speed range for each segment of the route
  static void processRoute(RouteSystem::Route &route);

  [[nodiscard]] std::optional<size_t> findByName(std::string_view name) const;
  [[nodiscard]] std::optional<size_t> findByIndex(size_t index) const;

  std::optional<RouteSystem::Route> eraseAt(size_t pos);
  RenameResult renameAt(size_t pos, std::string_view newName);

  std::vector<RouteSystem::Route> routes;
};
} // namespace ETJump
