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

#include "etj_route_io.h"

#include <algorithm>
#include <initializer_list>
#include <memory>
#include <string_view>

#include "cg_local.h"

#include "../game/etj_file.h"
#include "../game/etj_filesystem.h"
#include "../game/etj_json_utilities.h"
#include "../game/etj_string_utilities.h"
#include "../game/etj_time_utilities.h"

namespace ETJump {
namespace {
// in case we make incompatible changes to the format and need to parse old versions differently
constexpr int32_t ROUTE_FILE_VERSION = 1;

std::string routeFilePath(const char *dir, const std::string &mapName) {
  return StringUtils::format("%sroutes_%s.dat", dir, FileSystem::Path::sanitizeFile(mapName));
}

void warn(const std::string &file, const std::string &message) {
  CG_Printf("^3WARNING: ^7route file ^3'%s'^7: %s\n", file.c_str(), message.c_str());
}

bool readJsonFile(const std::string &file, Json::Value &root) {
  if (!FileSystem::exists(file)) {
    return false;
  }

  std::vector<char> contents;

  try {
    const File f(file, File::Mode::Read);
    contents = f.read();
  } catch (const File::FileIOException &e) {
    warn(file, StringUtils::format("failed to read file: %s", e.what()));
    return false;
  }

  if (contents.empty()) {
    warn(file, "file is empty");
    return false;
  }

  Json::CharReaderBuilder builder;
  builder["strictRoot"] = true;

  const std::unique_ptr<Json::CharReader> reader(builder.newCharReader());
  std::string errors;

  // the parser throws if the values are nested too deep
  try {
    if (!reader->parse(contents.data(), contents.data() + contents.size(), &root, &errors)) {
      warn(file, StringUtils::format("failed to parse JSON:\n%s", errors));
      return false;
    }
  } catch (const Json::Exception &e) {
    warn(file, StringUtils::format("failed to parse JSON:\n%s", e.what()));
    return false;
  }

  if (!root.isObject()) {
    warn(file, "invalid route file format:\nJSON root is not an object.");
    return false;
  }

  return true;
}

bool requireMembers(const Json::Value &value, const std::initializer_list<const char *> &members, std::string *errors) {
  if (!value.isObject()) {
    *errors = "expected an object";
    return false;
  }

  for (const auto *member : members) {
    if (!value.isMember(member)) {
      *errors = StringUtils::format("missing required member '%s'", member);
      return false;
    }
  }

  return true;
}

bool parseVec3(const Json::Value &value, vec3_t out, std::string *errors, const std::string &field) {
  if (!value.isArray() || value.size() != 3) {
    *errors = StringUtils::format("'%s' must be an array of 3 numbers", field);
    return false;
  }

  for (int32_t i = 0; i < 3; i++) {
    if (!JsonUtils::parseValue(out[i], value[static_cast<Json::ArrayIndex>(i)], errors,
                               StringUtils::format("%s[%i]", field, i))) {
      return false;
    }
  }

  return true;
}

template <typename T>
bool parseEnumValue(const Json::Value &value, T &out, const int32_t maxValue, std::string *errors,
                    const std::string &field) {
  int32_t parsed = 0;

  if (!JsonUtils::parseValue(parsed, value, errors, field)) {
    return false;
  }

  if (parsed < 0 || parsed > maxValue) {
    *errors = StringUtils::format("'%s' must be in range 0-%i, got %i", field, maxValue, parsed);
    return false;
  }

  out = static_cast<T>(parsed);
  return true;
}

bool parsePoint(const Json::Value &value, RouteSystem::Point &point, std::string *errors) {
  if (!requireMembers(value, {"type", "pos", "velocity", "stance"}, errors)) {
    return false;
  }

  if (!parseEnumValue(value["type"], point.type, static_cast<int32_t>(RouteSystem::PointType::NUM_POINT_TYPES) - 1,
                      errors, "type")) {
    return false;
  }

  if (!parseEnumValue(value["stance"], point.stance, static_cast<int32_t>(PlayerStance::NUM_PLAYER_STANCES) - 1, errors,
                      "stance")) {
    return false;
  }

  return parseVec3(value["pos"], point.pos, errors, "pos") &&
         parseVec3(value["velocity"], point.velocity, errors, "velocity");
}

bool parseMarker(const Json::Value &value, RouteSystem::Marker &marker, std::string *errors) {
  if (!requireMembers(value, {"type", "pos", "velocity", "normal"}, errors)) {
    return false;
  }

  if (!parseEnumValue(value["type"], marker.type, static_cast<int32_t>(RouteSystem::MarkerType::NUM_MARKER_TYPES) - 1,
                      errors, "type")) {
    return false;
  }

  return parseVec3(value["pos"], marker.pos, errors, "pos") &&
         parseVec3(value["velocity"], marker.velocity, errors, "velocity") &&
         parseVec3(value["normal"], marker.normal, errors, "normal");
}

bool parseSegment(const Json::Value &value, RouteSystem::RouteSegment &segment, std::string *errors) {
  if (!requireMembers(value, {"points", "markers"}, errors)) {
    return false;
  }

  const Json::Value &points  = value["points"];
  const Json::Value &markers = value["markers"];

  if (!points.isArray()) {
    *errors = "'points' must be an array";
    return false;
  }

  if (!markers.isArray()) {
    *errors = "'markers' must be an array";
    return false;
  }

  segment.points.reserve(points.size());

  for (Json::ArrayIndex i = 0; i < points.size(); i++) {
    RouteSystem::Point point{};

    if (!parsePoint(points[i], point, errors)) {
      *errors = StringUtils::format("point %u: %s", i, *errors);
      return false;
    }

    segment.points.push_back(point);
  }

  segment.markers.reserve(markers.size());

  for (Json::ArrayIndex i = 0; i < markers.size(); i++) {
    RouteSystem::Marker marker{};

    if (!parseMarker(markers[i], marker, errors)) {
      *errors = StringUtils::format("marker %u: %s", i, *errors);
      return false;
    }

    segment.markers.push_back(marker);
  }

  return true;
}

bool parseRoute(const Json::Value &value, RouteSystem::Route &route, std::string *errors) {
  if (!requireMembers(value, {"name", "segments"}, errors)) {
    return false;
  }

  if (!JsonUtils::parseValue(route.name, value["name"], errors, "name")) {
    return false;
  }

  route.name = StringUtils::sanitize(route.name);

  if (route.name.empty()) {
    *errors = "'name' must not be empty";
    return false;
  }

  if (route.name.length() > RouteSystem::MAX_ROUTE_NAME_LEN) {
    CG_Printf(S_COLOR_YELLOW "WARNING: route name '%s' too long, truncating\n", route.name.c_str());
    route.name.resize(RouteSystem::MAX_ROUTE_NAME_LEN);
  }

  const Json::Value &segments = value["segments"];

  if (!segments.isArray()) {
    *errors = "'segments' must be an array";
    return false;
  }

  if (segments.empty()) {
    *errors = "'segments' must not be empty";
    return false;
  }

  route.segments.reserve(segments.size());

  for (Json::ArrayIndex i = 0; i < segments.size(); i++) {
    RouteSystem::RouteSegment segment{};

    if (!parseSegment(segments[i], segment, errors)) {
      *errors = StringUtils::format("route '%s', segment %u: %s", route.name, i, *errors);
      return false;
    }

    route.segments.push_back(std::move(segment));
  }

  return true;
}

bool nameExists(const std::vector<RouteSystem::Route> &routes, const std::string_view name) {
  const auto it = std::find_if(routes.cbegin(), routes.cend(), [name](const auto &route) {
    return StringUtils::iEqual(route.name, name);
  });

  return it != routes.cend();
}

bool backupUnreadableRouteFile(const std::string &file) {
  const TimeUtils::Time tm = TimeUtils::getCurrentTime(true);
  const std::string backup = StringUtils::format("%s.bak.%i-%02i-%02i_%02i-%02i-%02i", file, tm.date.year, tm.date.mon,
                                                 tm.date.day, tm.clock.hours, tm.clock.min, tm.clock.sec);

  if (!FileSystem::safeCopy(file, backup)) {
    CG_Printf("^1ERROR: ^7failed to backup route file ^3'%s'^7, refusing to overwrite it\n"
              "Your previous route recording was not saved!\n",
              file.c_str());
    return false;
  }

  CG_Printf("^3WARNING: ^7existing route file is not a valid JSON file!\n"
            "A backup was saved to ^3'%s'\n",
            backup.c_str());
  return true;
}

bool routeFileIsValid(const std::string &file) {
  if (!FileSystem::exists(file)) {
    return true;
  }

  Json::Value root;
  return readJsonFile(file, root);
}

std::vector<RouteSystem::Route> readRouteFile(const std::string &file, const RouteSystem::Source source,
                                              const size_t maxRoutes) {
  std::vector<RouteSystem::Route> routes;

  Json::Value root;

  if (!readJsonFile(file, root)) {
    return routes;
  }

  if (root.isMember("version")) {
    int32_t version = ROUTE_FILE_VERSION;
    std::string errors;

    if (!JsonUtils::parseValue(version, root["version"], &errors, "version")) {
      warn(file, errors);
      return routes;
    }

    if (version > ROUTE_FILE_VERSION) {
      warn(file, StringUtils::format("file version %i is newer than the supported version %i, ignoring file", version,
                                     ROUTE_FILE_VERSION));
      return routes;
    }
  }

  if (!root.isMember("routes") || !root["routes"].isArray()) {
    warn(file, "missing 'routes' array");
    return routes;
  }

  const Json::Value &jsonRoutes = root["routes"];

  if (jsonRoutes.size() > maxRoutes) {
    warn(file, StringUtils::format("file has %i routes, only the first %i will be loaded",
                                   static_cast<int32_t>(jsonRoutes.size()), static_cast<int32_t>(maxRoutes)));
  }

  for (Json::ArrayIndex i = 0; i < jsonRoutes.size(); i++) {
    if (routes.size() >= maxRoutes) {
      break;
    }

    RouteSystem::Route route{};
    route.source = source;

    std::string errors;

    if (!parseRoute(jsonRoutes[i], route, &errors)) {
      warn(file, StringUtils::format("failed to parse route %u: %s", i, errors));
      continue;
    }

    if (nameExists(routes, route.name)) {
      warn(file, StringUtils::format("duplicate route name '%s', skipping route %u", route.name, i));
      continue;
    }

    routes.push_back(std::move(route));
  }

  return routes;
}

Json::Value vec3ToJson(const vec3_t v) {
  Json::Value value(Json::arrayValue);

  for (int32_t i = 0; i < 3; i++) {
    value.append(v[i]);
  }

  return value;
}

Json::Value routeToJson(const RouteSystem::Route &route) {
  Json::Value jsonRoute;

  jsonRoute["name"]     = route.name;
  jsonRoute["segments"] = Json::arrayValue;

  for (const auto &segment : route.segments) {
    Json::Value jsonSegment;

    jsonSegment["points"] = Json::arrayValue;

    for (const auto &point : segment.points) {
      Json::Value jsonPoint;

      jsonPoint["type"]     = static_cast<int32_t>(point.type);
      jsonPoint["pos"]      = vec3ToJson(point.pos);
      jsonPoint["velocity"] = vec3ToJson(point.velocity);
      jsonPoint["stance"]   = static_cast<int32_t>(point.stance);

      jsonSegment["points"].append(std::move(jsonPoint));
    }

    jsonSegment["markers"] = Json::arrayValue;

    for (const auto &marker : segment.markers) {
      Json::Value jsonMarker;

      jsonMarker["type"]     = static_cast<int32_t>(marker.type);
      jsonMarker["pos"]      = vec3ToJson(marker.pos);
      jsonMarker["velocity"] = vec3ToJson(marker.velocity);
      jsonMarker["normal"]   = vec3ToJson(marker.normal);

      jsonSegment["markers"].append(std::move(jsonMarker));
    }

    jsonRoute["segments"].append(std::move(jsonSegment));
  }

  return jsonRoute;
}
} // namespace

// just a convenience toggle macro for development,
// so there's no need to create a pk3 including a route file
// #define BUNDLED_ROUTE_DEBUG

std::vector<RouteSystem::Route> RouteIO::loadRoutes(const std::string &mapName) {
  const std::string bundledPath = routeFilePath(RouteSystem::ROUTE_DIR_BUNDLED, mapName);
  const std::string localPath   = routeFilePath(RouteSystem::ROUTE_DIR_LOCAL, mapName);
  std::vector<RouteSystem::Route> routes;

  // nothing stops the user from putting creating a "local bundled" file by placing a file with the correct name
  // inside 'routes/bundled' as a local file, but refuse to load it in that case
#ifndef BUNDLED_ROUTE_DEBUG
  if (FileSystem::isLocalFile(bundledPath)) {
    CG_Printf(S_COLOR_YELLOW "Refusing to load local route file '%s'\n"
                             "Remove the file or move it to '%s' directory to load it as local override\n"
                             "and execute 'route_reload' in order to load bundled route files for this map.\n",
              bundledPath.c_str(), RouteSystem::ROUTE_DIR_LOCAL);
  } else
#endif
  {
    routes = readRouteFile(bundledPath, RouteSystem::Source::BUNDLED, RouteSystem::MAX_BUNDLED_ROUTES);
  }

  for (auto &localRoute : readRouteFile(localPath, RouteSystem::Source::LOCAL, RouteSystem::MAX_LOCAL_ROUTES)) {
    const auto it = std::find_if(routes.begin(), routes.end(), [&localRoute](const auto &route) {
      return StringUtils::iEqual(route.name, localRoute.name);
    });

    // a local route takes precedence over a bundled route with the same name,
    // but keeps the bundled route's position so the map's ordering is preserved
    if (it != routes.end()) {
      localRoute.source = RouteSystem::Source::LOCAL_OVERRIDE; // mark as override
      *it               = std::move(localRoute);
      continue;
    }

    routes.push_back(std::move(localRoute));
  }

  return routes;
}

bool RouteIO::saveRoutes(const std::string &mapName, const std::vector<RouteSystem::Route> &routes) {
  Json::Value root;

  root["version"] = ROUTE_FILE_VERSION;
  root["map"]     = mapName;
  root["routes"]  = Json::arrayValue;

  size_t count = 0;

  for (const auto &route : routes) {
    if (route.source == RouteSystem::Source::BUNDLED) {
      continue;
    }

    if (count >= RouteSystem::MAX_LOCAL_ROUTES) {
      CG_Printf("^3WARNING: ^7can only save up to %i local routes, dropping the rest.\n",
                static_cast<int32_t>(RouteSystem::MAX_LOCAL_ROUTES));
      break;
    }

    root["routes"].append(routeToJson(route));
    count++;
  }

  const std::string file = routeFilePath(RouteSystem::ROUTE_DIR_LOCAL, mapName);
  std::string errors;

  // do not let the user nuke their own route file, if it is not a valid JSON file
  if (!routeFileIsValid(file)) {
    if (!backupUnreadableRouteFile(file)) {
      return false;
    }
  }

  if (!JsonUtils::writeFile(file, root, &errors)) {
    CG_Printf("^1ERROR: ^7failed to save routes to ^3'%s'^7: %s\n", file.c_str(), errors.c_str());
    return false;
  }

  return true;
}
} // namespace ETJump
