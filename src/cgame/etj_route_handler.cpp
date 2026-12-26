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

#include "etj_route_handler.h"

#include <algorithm>
#include <cstddef>
#include <optional>

#include "etj_client_commands_handler.h"
#include "etj_cvar_update_handler.h"
#include "etj_entity_events_handler.h"
#include "etj_player_events_handler.h"
#include "etj_route_io.h"
#include "etj_route_recorder.h"
#include "etj_route_renderer.h"
#include "etj_route_store.h"
#include "etj_utilities.h"

#include "../game/etj_container_utilities.h"
#include "../game/etj_entity_utilities_shared.h"
#include "../game/etj_string_utilities.h"
#include "../game/etj_time_utilities.h"

namespace ETJump {
namespace {
constexpr float ROUTE_RENDER_MIN_DIST = 128;
constexpr float ROUTE_RENDER_MAX_DIST = 8192;

// should be enough to find a plane, even on steep slopes or weird teleport angles
constexpr float MARKER_TRACE_DISTANCE = 128.0f;

// how long it takes for a route to fade in/out once it comes into view or exits
constexpr float ROUTE_FADE_TIME_MS = 300.0f;

bool isNumber(const std::string_view arg) {
  return std::all_of(arg.cbegin(), arg.cend(), [](unsigned char c) {
    return std::isdigit(c);
  });
}
} // namespace

RouteHandler::RouteHandler(const std::shared_ptr<CvarUpdateHandler> &cvarUpdate,
                           const std::shared_ptr<ClientCommandsHandler> &consoleCommands,
                           const std::shared_ptr<EntityEventsHandler> &entityEvents,
                           const std::shared_ptr<PlayerEventsHandler> &playerEvents)
  : cvarUpdate(cvarUpdate), consoleCommands(consoleCommands), entityEvents(entityEvents), playerEvents(playerEvents) {
  recorder = std::make_unique<RouteRecorder>();
  renderer = std::make_unique<RouteRenderer>(cvarUpdate);
  store    = std::make_unique<RouteStore>();

  renderMode.set(static_cast<RouteRenderMode>(etj_drawRoutes.integer));

  // should be fine in most cases without having to immediately realloc
  activeSegments.reserve(8);

  loadRoutes(false);
  setRenderDistance(&etj_routes_drawDistance);
  startListeners();
}

RouteHandler::~RouteHandler() {
  recorder = nullptr;
  renderer = nullptr;
  store    = nullptr;

  cvarUpdate->unsubscribe(&etj_drawRoutes);
  cvarUpdate->unsubscribe(&etj_routes_drawDistance);

  consoleCommands->unsubscribe("route_record");
  consoleCommands->unsubscribe("route_stoprecord");
  consoleCommands->unsubscribe("route_cancel");
  consoleCommands->unsubscribe("route_delete");
  consoleCommands->unsubscribe("route_rename");
  consoleCommands->unsubscribe("route_list");
  consoleCommands->unsubscribe("route_reload");
  consoleCommands->unsubscribe("route_help");

  entityEvents->unsubscribe(EV_JUMP);
  entityEvents->unsubscribe(EV_LOAD_TELEPORT);

  playerEvents->unsubscribe("respawn");
}

void RouteHandler::runFrame() {
  activeSegments.clear();
  ps = getValidPlayerState();

  if (recorder->isRecording()) {
    if (!validStateForRecording()) {
      recorder->cancel();
    } else {
      RouteSystem::RecorderInput input = buildInput();

      if (!splitRecordingOnTeleport(input) && recorder->isReady(cg.time)) {
        recorder->point(input);
      }

      previousInput = input;
    }
  }

  auto &routes = store->getRoutes();

  for (auto &route : routes) {
    const bool visible = route.source == RouteSystem::Source::BUNDLED ? (renderMode & RouteRenderMode::BUNDLED)
                                                                      : (renderMode & RouteRenderMode::LOCAL);

    // if any segment of the route is in range, render the whole route so
    // teleports don't hide the part of the route we're being taken to
    const bool routeInRange =
      visible && std::any_of(route.segments.cbegin(), route.segments.cend(), [&](const auto &segment) {
        return segmentInRange(segment, ps->origin, renderDistance);
      });

    const float fadeStep = static_cast<float>(std::max(cg.frametime, 1)) / ROUTE_FADE_TIME_MS;

    if (routeInRange) {
      route.fadeAlpha = std::min(1.0f, route.fadeAlpha + fadeStep);
    } else {
      route.fadeAlpha = std::max(0.0f, route.fadeAlpha - fadeStep);
    }

    if (route.fadeAlpha <= 0.0f) {
      continue;
    }

    for (size_t i = 0; i < route.segments.size(); i++) {
      activeSegments.emplace_back(RouteSystem::RouteSegmentView{&route, &route.segments[i], i});
    }
  }

  if (!activeSegments.empty()) {
    renderer->buildSegments(activeSegments);
  }
}

void RouteHandler::startListeners() {
  cvarUpdate->subscribe(&etj_drawRoutes, [this](const vmCvar_t *cvar) {
    renderMode.reset();
    renderMode.set(static_cast<RouteRenderMode>(cvar->integer));
  });

  cvarUpdate->subscribe(&etj_routes_drawDistance, [this](const vmCvar_t *cvar) {
    setRenderDistance(cvar);
  });

  consoleCommands->subscribe("route_record", [this](const std::vector<std::string> &args) {
    record(args);
  });

  consoleCommands->subscribe("route_stoprecord", [this](const std::vector<std::string> &) {
    stopRecord();
  });

  consoleCommands->subscribe("route_cancel", [this](const std::vector<std::string> &) {
    cancelRecord();
  });

  consoleCommands->subscribe("route_delete", [this](const std::vector<std::string> &args) {
    deleteRoute(args);
    reloadRoutes(true);
  });

  consoleCommands->subscribe("route_rename", [this](const std::vector<std::string> &args) {
    renameRoute(args);
    reloadRoutes(true);
  });

  consoleCommands->subscribe("route_list", [this](const std::vector<std::string> &args) {
    listRoutes(args);
  });

  consoleCommands->subscribe("route_reload", [this](const std::vector<std::string> &) {
    reloadRoutes(false);
  });

  consoleCommands->subscribe("route_help", [](const std::vector<std::string> &args) {
    printHelp(args);
  });

  entityEvents->subscribe(EV_JUMP, [this](centity_t *) {
    jumpEvent();
  });

  entityEvents->subscribe(EV_LOAD_TELEPORT, [this](centity_t *) {
    // ignore spectators here, so a followed player loading doesn't trigger this
    if (isPlaying(cg.clientNum)) {
      checkAutoRecord(AutoRecordMode::LOAD);
    }
  });

  playerEvents->subscribe("respawn", [this](const std::vector<std::string> &args) {
    // only fresh spawns, no revives
    // ignore spectators here, so team switches to spectators don't trigger this
    if (Q_atoi(args[0]) == 0 && isPlaying(cg.clientNum)) {
      checkAutoRecord(AutoRecordMode::RESPAWN);
    }
  });
}

void RouteHandler::setRenderDistance(const vmCvar_t *cvar) {
  renderDistance = std::clamp(cvar->value, ROUTE_RENDER_MIN_DIST, ROUTE_RENDER_MAX_DIST);
}

void RouteHandler::checkAutoRecord(const AutoRecordMode event) {
  const EnumBitset<AutoRecordMode> autoRecordMode(etj_routes_autoRecordMode.integer);
  bool restart = false;

  switch (event) {
    case AutoRecordMode::LOAD:
      restart = (autoRecordMode & AutoRecordMode::LOAD);
      break;
    case AutoRecordMode::RESPAWN:
      restart = (autoRecordMode & AutoRecordMode::RESPAWN);
      break;
    default:
      break;
  }

  if (restart) {
    recorder->cancel();
    record({});
  }
}

void RouteHandler::drawStatus() const {
  if (!recorder->isRecording() || !etj_routes_drawRecordingStatus.integer) {
    return;
  }

  static constexpr float TEXT_SIZE = 0.2f;

  const auto &status = recorder->getStatus();

  const float x = ETJump_AdjustPosition(std::clamp(etj_routes_recordingStatusX.value, 0.0f, 640.0f));
  const float y = std::clamp(etj_routes_recordingStatusY.value, 0.0f, static_cast<float>(SCREEN_HEIGHT));

  std::string line1 = StringUtils::format("RECORDING route %s", status.name);
  CG_Text_Paint_Ext(x, y, TEXT_SIZE, TEXT_SIZE, colorWhite, line1, 0, 0, ITEM_TEXTSTYLE_SHADOWED,
                    &cgs.media.limboFont2);

  if (static_cast<StatusStyle>(etj_routes_drawRecordingStatus.integer) == StatusStyle::DETAILED) {
    const auto elapsed = TimeUtils::toClock(cg.time - status.startTime, false);
    std::string line2  = StringUtils::format("Elapsed: %02i:%02i Points: %i Markers: %i Segments: %i", elapsed.min,
                                             elapsed.sec, status.numPoints, status.numMarkers, status.segments);

    CG_Text_Paint_Ext(x, y + 10, TEXT_SIZE, TEXT_SIZE, colorWhite, line2, 0, 0, ITEM_TEXTSTYLE_SHADOWED,
                      &cgs.media.limboFont2);
  }
}

void RouteHandler::loadRoutes(const bool silent) {
  auto routes = RouteIO::loadRoutes(cgs.rawmapname);

  for (auto &route : routes) {
    store->addRoute(std::move(route));
  }

  if (!silent && !routes.empty()) {
    CG_Printf("Loaded ^3%i ^7route%s for map ^3'%s'\n", static_cast<int32_t>(routes.size()),
              routes.size() == 1 ? "" : "s", cgs.rawmapname);
  }
}

bool RouteHandler::saveRoutes() const {
  return RouteIO::saveRoutes(cgs.rawmapname, store->getRoutes());
}

void RouteHandler::jumpEvent() {
  if (!recorder->isRecording()) {
    return;
  }

  RouteSystem::RecorderInput input = buildInput();

  if (!splitRecordingOnTeleport(input)) {
    setMarkerNormal(input);
  }

  recorder->jump(input);
  previousInput = input;
}

RouteSystem::RecorderInput RouteHandler::buildInput() {
  ps = getValidPlayerState();
  RouteSystem::RecorderInput input{};

  input.time  = cg.time;
  input.inAir = ps->groundEntityNum == ENTITYNUM_NONE;

  VectorCopy(ps->origin, input.pos);
  input.pos[2] += ps->mins[2];

  VectorCopy(ps->velocity, input.velocity);

  input.stance = EntityUtilsShared::getPlayerStance(*ps);

  return input;
}

void RouteHandler::setMarkerNormal(RouteSystem::RecorderInput &input) const {
  trace_t trace{};
  vec3_t end{};

  VectorCopy(input.pos, end);
  end[2] -= MARKER_TRACE_DISTANCE;

  CG_Trace(&trace, input.pos, nullptr, nullptr, end, ps->clientNum, MASK_DEADSOLID);

  if (trace.fraction != 1.0f) {
    VectorCopy(trace.plane.normal, input.normal);
  } else {
    // default to facing up, if trace missed (e.g. recording starts/stops mid-air)
    VectorSet(input.normal, 0.0f, 0.0f, 1.0f);
  }
}

void RouteHandler::setTeleportMarkerNormal(RouteSystem::RecorderInput &input, const bool in) {
  vec3_t dir{};
  VectorCopy(input.velocity, dir);

  // trace along the velocity for the "in" marker, and against it for the "out" marker
  if (!in) {
    VectorScale(dir, -1.0f, dir);
  }

  if (VectorNormalize(dir) < 0.001f) {
    // no velocity to trace along, fall back to a ground trace
    setMarkerNormal(input);
    return;
  }

  vec3_t end{};
  VectorMA(input.pos, MARKER_TRACE_DISTANCE, dir, end);

  trace_t trace{};
  CG_Trace(&trace, input.pos, nullptr, nullptr, end, ps->clientNum, MASK_DEADSOLID);

  if (trace.fraction != 1.0f) {
    VectorCopy(trace.plane.normal, input.normal);
  } else {
    // align the marker perpendicular to the direction of travel
    VectorCopy(dir, input.normal);
  }
}

bool RouteHandler::splitRecordingOnTeleport(RouteSystem::RecorderInput &input) {
  if (!recorder->isRecording()) {
    return false;
  }

  // a teleport (or respawn) toggles the teleport bit,
  // start a new segment so we don't draw a line across the discontinuity
  const int32_t teleportBit = ps->eFlags & EF_TELEPORT_BIT;

  if (teleportBit == lastTeleportBit) {
    return false;
  }

  // 'in' marker sits at the teleport source (entering the teleport),
  // 'out' marker at the destination (exiting the teleport)
  setTeleportMarkerNormal(previousInput, true);
  setTeleportMarkerNormal(input, false);

  recorder->teleport(previousInput, input);
  lastTeleportBit = teleportBit;
  previousInput   = input;

  return true;
}

bool RouteHandler::segmentInRange(const RouteSystem::RouteSegment &segment, const vec3_t pos, float radius) {
  if (segment.points.empty()) {
    return false;
  }

  for (int32_t i = 0; i < 3; i++) {
    if (pos[i] < segment.mins[i] - radius || pos[i] > segment.maxs[i] + radius) {
      return false;
    }
  }

  return true;
}

void RouteHandler::record(const std::vector<std::string> &args) {
  if (!canStartRecording(ps)) {
    return;
  }

  std::string name;
  bool overwrite = false;

  if (!args.empty()) {
    name = StringUtils::sanitize(StringUtils::join(args, " "));

    // can happen if name is just color codes
    if (name.empty()) {
      CG_Printf("Route name cannot be empty\n");
      return;
    }

    if (name.length() > RouteSystem::MAX_ROUTE_NAME_LEN) {
      CG_Printf("Route name is too long (max %i characters)\n", static_cast<int32_t>(RouteSystem::MAX_ROUTE_NAME_LEN));
      return;
    }

    // Warn the user if they are about to overwrite their own local route.
    // Recording over a bundled route creates a local override instead,
    // which does not overwrite anything in the local file.
    if (store->localRouteExists(name)) {
      CG_Printf("^3WARNING: ^7saving this recording will overwrite an existing route!\n"
                "Use ^3'route_cancel' ^7to cancel the recording if you wish to avoid this.\n");
      overwrite = true;
    }
  } else {
    // routes are replaced by name, so make sure an auto-generated name does not
    // collide with an existing route after deletions
    int32_t index = static_cast<int32_t>(store->getRoutes().size()) + 1;

    name = StringUtils::format("route_%03i", index);

    while (store->routeExists(name)) {
      name = StringUtils::format("route_%03i", ++index);
    }
  }

  if (!overwrite && store->getLocalRouteCount() + 1 > RouteSystem::MAX_LOCAL_ROUTES) {
    CG_Printf("Maximum number of local routes reached (%i).\n", static_cast<int32_t>(RouteSystem::MAX_LOCAL_ROUTES));
    return;
  }

  RouteSystem::RecorderInput input = buildInput();
  setMarkerNormal(input);

  recorder->start(name, input);
  lastTeleportBit = ps->eFlags & EF_TELEPORT_BIT;
  team            = cgs.clientinfo[cg.clientNum].team;
  previousInput   = input;
}

void RouteHandler::stopRecord() {
  if (!recorder->isRecording()) {
    CG_Printf("Not recording a route.\n");
    return;
  }

  RouteSystem::RecorderInput input = buildInput();

  if (!splitRecordingOnTeleport(input)) {
    setMarkerNormal(input);
  }

  auto route = recorder->stop(input);

  if (route.has_value()) {
    const std::string name = route.value().name;
    store->addRoute(std::move(route.value()));

    if (saveRoutes()) {
      CG_Printf("Saved new route ^3'%s'\n", name.c_str());
    } else {
      CG_Printf(S_COLOR_YELLOW "WARNING: could not save route ^3'%s' to file\n", name.c_str());
      // reload on failure only so the route doesn't stay in memory
      reloadRoutes(true);
    }
  }
}

void RouteHandler::cancelRecord() {
  if (!recorder->isRecording()) {
    CG_Printf("Not recording a route.\n");
    return;
  }

  recorder->cancel();
  CG_Printf("Canceled current route recording.\n");
}

void RouteHandler::deleteRoute(const std::vector<std::string> &args) {
  if (args.empty()) {
    CG_Printf("No name or index given.\nSee ^3'route_help delete' ^7for usage.\n");
    return;
  }

  // negative numbers are not numbers according to this but whatever, good enough
  if (std::all_of(args.cbegin(), args.cend(), [](const std::string_view arg) {
        return isNumber(arg);
      })) {
    std::vector<size_t> indices;
    indices.reserve(args.size());

    for (const auto &arg : args) {
      indices.push_back(static_cast<size_t>(Q_atoi(arg)));
    }

    const auto result = store->deleteRoutesByIndices(indices);

    if (result.error == RouteStore::DeleteResult::Error::OUT_OF_RANGE) {
      CG_Printf("No route found by index ^3'%u'\n", static_cast<uint32_t>(result.badIndex));

      if (args.size() > 1) {
        CG_Printf("No routes were deleted, re-run the command with only valid indices\n");
      }

      return;
    }

    if (result.error == RouteStore::DeleteResult::Error::BUNDLED) {
      const auto &route = store->getRoutes()[result.badIndex - 1];
      CG_Printf("Route ^3'%s' ^7is a bundled route and cannot be deleted\n", route.name.c_str());

      if (args.size() > 1) {
        CG_Printf("No routes were deleted, re-run the command and target only local routes\n");
      }

      return;
    }

    if (saveRoutes()) {
      for (const auto &route : result.removed) {
        CG_Printf("Deleted route ^3'%s'\n", route.name.c_str());
      }
    } else {
      CG_Printf(S_COLOR_YELLOW "WARNING: could not save changes to route file, rolling back the changes\n");
    }

    return;
  }

  const std::string name = StringUtils::join(args, " ");
  const auto removed     = store->deleteRouteByName(name);

  if (!removed.has_value()) {
    CG_Printf("No route found by name ^3'%s'\n", name.c_str());
    return;
  }

  if (removed.value().source == RouteSystem::Source::BUNDLED) {
    CG_Printf("Route ^3'%s' ^7is a bundled route and cannot be deleted\n", removed.value().name.c_str());
    return;
  }

  if (saveRoutes()) {
    CG_Printf("Deleted route ^3'%s'\n", removed.value().name.c_str());
  } else {
    CG_Printf(S_COLOR_YELLOW "WARNING: could not save changes to route file, rolling back the changes\n");
  }
}

void RouteHandler::renameRoute(const std::vector<std::string> &args) {
  if (args.size() < 2) {
    CG_Printf("Not enough arguments to rename a route.\nSee ^3'route_help rename' ^7for usage.\n");
    return;
  }

  const std::string newName = StringUtils::sanitize(StringUtils::join(Container::skipFirstN(args, 1), " "));

  if (newName.empty()) {
    CG_Printf("Route name cannot be empty\n");
    return;
  }

  if (newName.length() > RouteSystem::MAX_ROUTE_NAME_LEN) {
    CG_Printf("Route name is too long (max %i characters)\n", static_cast<int32_t>(RouteSystem::MAX_ROUTE_NAME_LEN));
    return;
  }

  const auto &routes = store->getRoutes();
  std::optional<size_t> pos;

  // since we check for a number first, you cannot target a route which has a purely numeric name
  // by it's name, but that's fine, unlikely to ever really matter
  if (isNumber(args[0])) {
    const auto index = static_cast<size_t>(Q_atoi(args[0]));

    if (index == 0 || index > routes.size()) {
      CG_Printf("No route found by index ^3'%s'\n", args[0].c_str());
      return;
    }

    pos = index - 1;
  } else {
    const auto it = std::find_if(routes.cbegin(), routes.cend(), [&args](const auto &route) {
      return StringUtils::iEqual(route.name, args[0]);
    });

    if (it == routes.cend()) {
      CG_Printf("No route found by name ^3'%s'\n", args[0].c_str());
      return;
    }

    pos = static_cast<size_t>(it - routes.cbegin());
  }

  const auto &route = routes[pos.value()];

  if (route.source == RouteSystem::Source::BUNDLED) {
    CG_Printf("Route ^3'%s' ^7is a bundled route and cannot be renamed\n", route.name.c_str());
    return;
  }

  // only check other local routes here, so a route can be renamed to be an override for a bundled route,
  // and renaming to the same name with different capitalization is allowed
  for (size_t i = 0; i < routes.size(); i++) {
    if (i == pos.value()) {
      // renaming targeted route to it's current name is a no-op
      if (routes[i].name == newName) {
        CG_Printf("Targeted route is already named ^3'%s'\n", routes[i].name.c_str());
        return;
      }

      continue;
    }

    const auto &other = routes[i];

    if (other.source != RouteSystem::Source::BUNDLED && StringUtils::iEqual(other.name, newName)) {
      CG_Printf("Route with the requested name ^3'%s' ^7already exists\n", newName.c_str());
      return;
    }
  }

  RouteStore::RenameResult result = store->renameRouteByIndex(pos.value() + 1, newName);

  // we should not reach this point without a route value
  assert(result.route.has_value());

  if (saveRoutes()) {
    CG_Printf("Renamed route ^3'%s' ^7to ^3'%s'\n", result.oldName.c_str(), result.route.value().name.c_str());
  } else {
    CG_Printf(S_COLOR_YELLOW "WARNING: could not save changes to route file, rolling back the changes\n");
  }
}

void RouteHandler::listRoutes(const std::vector<std::string> &args) {
  const auto &routes = store->getRoutes();

  if (routes.empty()) {
    CG_Printf("No routes saved for the current map.\n");
    return;
  }

  std::string msg;
  std::optional<RouteSystem::Source> printSource{};

  if (args.empty()) {
    msg = "Routes for the current map\n\n";
  } else if (StringUtils::iEqual(args[0], "bundled") || StringUtils::iEqual(args[0], "b")) {
    printSource = RouteSystem::Source::BUNDLED;
    msg         = "Bundled routes for the current map\n\n";
  } else if (StringUtils::iEqual(args[0], "local") || StringUtils::iEqual(args[0], "l")) {
    printSource = RouteSystem::Source::LOCAL;
    msg         = "Local routes for the current map\n\n";
  }

  msg += StringUtils::format(" ^2%s ^g| ^2%-*s ^g| ^2%s\n", "Idx", RouteSystem::MAX_ROUTE_NAME_LEN, "Name", "Source");
  msg += "^g--------------------------------------------------------\n";

  CG_Printf("%s", msg.c_str());

  const auto routeSourceStr = [](const RouteSystem::Source source) {
    switch (source) {
      case RouteSystem::Source::BUNDLED:
        return "Bundled";
      case RouteSystem::Source::LOCAL:
        return "Local";
      case RouteSystem::Source::LOCAL_OVERRIDE:
        return "Local override";
      default:
        return "Unknown";
    }
  };

  static constexpr auto NAME_PAD = static_cast<int32_t>(RouteSystem::MAX_ROUTE_NAME_LEN);

  for (size_t i = 0; i < routes.size(); i++) {
    const auto &route = routes[i];

    if (printSource.has_value()) {
      if (route.source == RouteSystem::Source::BUNDLED) {
        if (printSource.value() != RouteSystem::Source::BUNDLED) {
          continue;
        }
      } else if (printSource.value() == RouteSystem::Source::BUNDLED) {
        continue;
      }
    }

    msg =
      StringUtils::format(" ^7%3i ^g| ^7%-*s ^g| ^7%s\n", i + 1, NAME_PAD, route.name, routeSourceStr(route.source));
    CG_Printf("%s", msg.c_str());
  }
}

void RouteHandler::reloadRoutes(const bool silent) {
  // preserve fade state so renaming/deleting a route doesn't make
  // the remaining visible routes fade in again when the store is recreated
  std::vector<std::pair<std::string, float>> fadeAlphas;

  for (const auto &route : store->getRoutes()) {
    if (route.fadeAlpha > 0.0f) {
      fadeAlphas.emplace_back(route.name, route.fadeAlpha);
    }
  }

  store = std::make_unique<RouteStore>();
  loadRoutes(silent);

  for (auto &route : store->getRoutes()) {
    for (const auto &[name, alpha] : fadeAlphas) {
      if (StringUtils::iEqual(route.name, name)) {
        route.fadeAlpha = alpha;
        break;
      }
    }
  }
}

void RouteHandler::printHelp(const std::vector<std::string> &args) {
  if (args.empty()) {
    CG_Printf("Available commands for managing routes\n\n"
              " ^3route_record [name]                   ^7- starts recording a route, optionally with a specific name\n"
              " ^3route_stoprecord                      ^7- stops and saves current active route recording to a file\n"
              " ^3route_cancel                          ^7- stops current route recording without saving\n"
              " ^3route_delete <name|index> [index ...] ^7- deletes a route by name, or one or more routes by index\n"
              " ^3route_rename <name|index> <new name>  ^7- renames a route to a given name\n"
              " ^3route_list [b|bundled|l|local]        ^7- list all saved routes for the current map\n"
              " ^3route_reload                          ^7- reload routes from a file\n\n"
              "See detailed help for a command with ^3'route_help [command]'\n"
              "^7You may omit the ^3'route_' ^7prefix when doing this (e.g. ^3'route_help record'^7)\n");

    return;
  }

  const auto &arg = args[0];

  if (StringUtils::iEqual(arg, "route_record") || StringUtils::iEqual(arg, "record")) {
    constexpr auto numLocalRoutes    = static_cast<int32_t>(RouteSystem::MAX_LOCAL_ROUTES);
    constexpr auto numBundledRoutes  = static_cast<int32_t>(RouteSystem::MAX_BUNDLED_ROUTES);
    constexpr int32_t numTotalRoutes = numLocalRoutes + numBundledRoutes;

    CG_Printf(
      "^7Usage:\n"
      "route_record [name]\n\n"
      "Start recording a route. If ^3[name] ^7is not given, the name is auto-generated based on the current\n"
      "number of saved routes. Names are case-insensitive, and color codes are automatically stripped.\n"
      "The name is automatically concatenated from the arguments given to the command.\n"
      "The maximum length for the name is ^3%i ^7characters.\n"
      "You may record up to ^3%i ^7local routes, and bundle up to ^3%i ^7routes for a single map, for a total of up to ^3%i ^7routes.\n",
      static_cast<int32_t>(RouteSystem::MAX_ROUTE_NAME_LEN), numLocalRoutes, numBundledRoutes, numTotalRoutes);
  } else if (StringUtils::iEqual(arg, "route_stoprecord") || StringUtils::iEqual(arg, "stoprecord")) {
    CG_Printf("^7Usage:\n"
              "route_stoprecord\n\n"
              "Stops active route recording and saves it to a file.\n"
              "The route will be written to ^3'%sroutes_mapname.dat'^7.\n",
              RouteSystem::ROUTE_DIR_LOCAL);
  } else if (StringUtils::iEqual(arg, "route_cancel") || StringUtils::iEqual(arg, "cancel")) {
    CG_Printf("^7Usage:\n"
              "route_cancel\n\n"
              "Stops active route recording without saving to a file. The recording will be lost completely.\n");
  } else if (StringUtils::iEqual(arg, "route_delete") || StringUtils::iEqual(arg, "delete")) {
    CG_Printf(
      "^7Usage:\n"
      "route_delete <name|index> [index ...]\n\n"
      "Deletes a route with the given name or index, or multiple routes if given multiple indices. Use\n"
      "^3'route_list' ^7to see the names and indices of routes. When given multiple indices, they are matched\n"
      "against the route list as it was before deleting, so ^3'route_delete 1 2 3' ^7deletes the first three routes.\n"
      "You may only delete routes that are present in your local routes file. These are marked in the route list\n"
      "as ^3'local' ^7or ^3'local override'^7. Deleting a route is permanent and cannot be undone.\n"
      "The name is automatically concatenated from the arguments given to the command.\n");
  } else if (StringUtils::iEqual(arg, "route_rename") || StringUtils::iEqual(arg, "rename")) {
    CG_Printf(
      "^7Usage:\n"
      "route_rename <old name|index> <new name>\n\n"
      "Renames a route with the given name or index. Use ^3'route_list' ^7to see the names and indices of routes.\n"
      "You may only rename routes that are present in your local routes file. These are marked in the route list\n"
      "as ^3'local' ^7or ^3'local override'^7. If targeting the route by name, you must wrap the name in quotes,\n"
      "if it contains spaces. The new name is automatically concatenated from the rest of the arguments.\n");
  } else if (StringUtils::iEqual(arg, "route_list") || StringUtils::iEqual(arg, "list")) {
    CG_Printf(
      "^7Usage:\n"
      "route_list [b|bundled|l|local]\n\n"
      "Lists all loaded routes for the current map. The ^3'source' ^7column indicates whether the route was loaded from\n"
      "the local route file, or from a file bundled with the current map. ^7A route marked with ^3'local override' ^7means\n"
      "your local route file contains a route with the same name as the bundled route file, and is taking precedence.\n"
      "If ^3'bundled' ^7or ^3'local' ^7is given as an argument, only routes from those sources will be listed.\n");
  } else if (StringUtils::iEqual(arg, "route_reload") || StringUtils::iEqual(arg, "reload")) {
    CG_Printf("^7Usage:\n"
              "route_reload\n\n"
              "Reloads the local route file for the current map. You must execute this command if you are installing\n"
              "a new route file during a map, for the changes to take effect.\n");
  }
}

bool RouteHandler::canStartRecording(const playerState_t *ps) const {
  // this should only be possible in theory
  if (!ps) {
    CG_Printf("Cannot start recording without a valid playerstate.\n");
    return false;
  }

  if (recorder->isRecording()) {
    CG_Printf("Already recording a route.\n");
    return false;
  }

  if (!isPlaying(cg.clientNum)) {
    CG_Printf("Cannot record a route while spectating.\n");
    return false;
  }

  if (ps->eFlags & EF_DEAD) {
    CG_Printf("Cannot record a route while dead.\n");
    return false;
  }

  if (ps->pm_type == PM_NOCLIP) {
    CG_Printf("Cannot record a route while noclipping.\n");
    return false;
  }

  return true;
}

bool RouteHandler::validStateForRecording() const {
  if (!isPlaying(cg.clientNum)) {
    CG_Printf("Route recording canceled due to joining spectators.\n");
    return false;
  }

  if (team != cgs.clientinfo[cg.clientNum].team) {
    CG_Printf("Route recording canceled due to team switch.\n");
    return false;
  }

  if (ps->pm_type == PM_NOCLIP) {
    CG_Printf("Route recording canceled due to noclip.\n");
    return false;
  }

  return true;
}
}; // namespace ETJump
