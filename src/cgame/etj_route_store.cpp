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

#include "etj_route_store.h"

#include <algorithm>

#include "../game/etj_string_utilities.h"

namespace ETJump {
const std::vector<RouteSystem::Route> &RouteStore::getRoutes() const {
  return routes;
}

std::vector<RouteSystem::Route> &RouteStore::getRoutes() {
  return routes;
}

size_t RouteStore::getLocalRouteCount() const {
  size_t count = 0;

  for (const auto &route : routes) {
    if (route.source != RouteSystem::Source::BUNDLED) {
      count++;
    }
  }

  return count;
}

void RouteStore::addRoute(RouteSystem::Route route) {
  processRoute(route);

  const auto pos = findByName(route.name);

  if (!pos.has_value()) {
    routes.push_back(std::move(route));
    return;
  }

  // replacing an existing route keeps its position, so the map's route
  // ordering is preserved, just like when loading local overrides
  auto &existing = routes[pos.value()];

  if (existing.source != RouteSystem::Source::LOCAL) {
    route.source = RouteSystem::Source::LOCAL_OVERRIDE;
  }

  existing = std::move(route);
}

std::optional<RouteSystem::Route> RouteStore::deleteRouteByName(const std::string_view name) {
  const auto pos = findByName(name);

  if (!pos.has_value()) {
    return std::nullopt;
  }

  return eraseAt(pos.value());
}

RouteStore::DeleteResult RouteStore::deleteRoutesByIndices(const std::vector<size_t> &indices) {
  DeleteResult result{};

  // mask indices by the original route positions
  // duplicate indices simply mark the same position twice
  std::vector<int8_t> removeMask(routes.size(), 0);

  for (const auto index : indices) {
    const auto pos = findByIndex(index);

    if (!pos.has_value()) {
      result.error    = DeleteResult::Error::OUT_OF_RANGE;
      result.badIndex = index;
      return result;
    }

    if (routes[pos.value()].source == RouteSystem::Source::BUNDLED) {
      result.error    = DeleteResult::Error::BUNDLED;
      result.badIndex = index;
      return result;
    }

    removeMask[pos.value()] = 1;
  }

  result.removed.reserve(indices.size());

  // Compact kept routes in place: 'readPos' scans the original positions while 'writePos'
  // is the destination for the next kept route. 'writePos' trails 'readPos' by the number of
  // removed routes so far, so moving a kept route down never overwrites an entry that has not been read yet.
  // After the loop, the final size of the vector is the size of 'writePos',
  // as it only gets incremented when we read an index we are going to keep.
  size_t writePos = 0;

  for (size_t readPos = 0; readPos < routes.size(); readPos++) {
    if (removeMask[readPos] != 0) {
      result.removed.push_back(std::move(routes[readPos]));
      continue;
    }

    if (writePos != readPos) {
      routes[writePos] = std::move(routes[readPos]);
    }

    writePos++;
  }

  routes.resize(writePos);
  return result;
}

RouteStore::RenameResult RouteStore::renameRouteByName(const std::string_view oldName, const std::string_view newName) {
  auto pos = findByName(oldName);

  if (!pos.has_value()) {
    return {};
  }

  return renameAt(pos.value(), newName);
}

RouteStore::RenameResult RouteStore::renameRouteByIndex(const size_t index, const std::string_view newName) {
  auto pos = findByIndex(index);

  if (!pos.has_value()) {
    return {};
  }

  return renameAt(pos.value(), newName);
}

bool RouteStore::localRouteExists(std::string_view name) const {
  const auto it = std::find_if(routes.cbegin(), routes.cend(), [name](const auto &route) {
    return route.source != RouteSystem::Source::BUNDLED && StringUtils::iEqual(route.name, name);
  });

  return it != routes.cend();
}

bool RouteStore::routeExists(std::string_view name) const {
  return findByName(name).has_value();
}

std::optional<RouteSystem::Route> RouteStore::eraseAt(const size_t pos) {
  if (pos >= routes.size()) {
    return std::nullopt;
  }

  RouteSystem::Route removed;

  // don't allow removing bundled routes, but return the route so caller can check it
  if (routes[pos].source != RouteSystem::Source::BUNDLED) {
    removed = std::move(routes[pos]);
    routes.erase(routes.cbegin() + static_cast<std::ptrdiff_t>(pos));
  } else {
    removed = routes[pos];
  }

  return removed;
}

RouteStore::RenameResult RouteStore::renameAt(const size_t pos, const std::string_view newName) {
  if (pos >= routes.size()) {
    return {};
  }

  RenameResult result;
  auto &route = routes[pos];

  // don't allow rename if the route is bundled, but return the route so caller can check it
  if (route.source != RouteSystem::Source::BUNDLED) {
    result.oldName = route.name;
    route.name     = newName;
  }

  result.route = route;
  return result;
}

std::optional<size_t> RouteStore::findByName(const std::string_view name) const {
  const auto it = std::find_if(routes.cbegin(), routes.cend(), [name](const auto &route) {
    // TODO: maybe support partial name matching some day,
    // not a priority though since index can be used for easy route matching
    return StringUtils::iEqual(route.name, name);
  });

  if (it == routes.cend()) {
    return std::nullopt;
  }

  return static_cast<size_t>(it - routes.cbegin());
}

std::optional<size_t> RouteStore::findByIndex(size_t index) const {
  // user facing index is 1-based
  if (index == 0 || index > routes.size()) {
    return std::nullopt;
  }

  return index - 1;
}

void RouteStore::processRoute(RouteSystem::Route &route) {
  for (auto &segment : route.segments) {
    if (segment.points.empty()) {
      continue;
    }

    vec3_t mins{};
    vec3_t maxs{};
    VectorCopy(segment.points.front().pos, mins);
    VectorCopy(segment.points.front().pos, maxs);

    const float firstSpeed = VectorLength2(segment.points.front().velocity);
    float minSpeed         = firstSpeed;
    float maxSpeed         = firstSpeed;

    // iterating just the points is fine for this, they all intersect with any markers on the route
    for (size_t i = 1; i < segment.points.size(); i++) {
      const auto &point = segment.points[i];

      for (int32_t j = 0; j < 3; j++) {
        if (mins[j] > point.pos[j]) {
          mins[j] = point.pos[j];
        }

        if (maxs[j] < point.pos[j]) {
          maxs[j] = point.pos[j];
        }
      }

      const float speed = VectorLength2(point.velocity);
      minSpeed          = std::min(minSpeed, speed);
      maxSpeed          = std::max(maxSpeed, speed);
    }

    VectorCopy(mins, segment.mins);
    VectorCopy(maxs, segment.maxs);
    segment.minSpeed = minSpeed;
    segment.maxSpeed = maxSpeed;
  }
}
} // namespace ETJump
