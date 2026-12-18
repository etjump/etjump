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

#include <memory>
#include <vector>

#include "etj_route_renderer.h"
#include "etj_route_system_types.h"

#include "../game/etj_shared.h"

namespace ETJump {
class ClientCommandsHandler;
class CvarUpdateHandler;
class EntityEventsHandler;
class PlayerEventsHandler;

class RouteIO;
class RouteRecorder;
class RouteStore;

class RouteHandler {
public:
  RouteHandler(const std::shared_ptr<CvarUpdateHandler> &cvarUpdate,
               const std::shared_ptr<ClientCommandsHandler> &consoleCommands,
               const std::shared_ptr<EntityEventsHandler> &entityEvents,
               const std::shared_ptr<PlayerEventsHandler> &playerEvents);
  ~RouteHandler();

  void runFrame();
  void drawStatus() const;

private:
  enum class RouteRenderMode {
    BUNDLED = 1 << 0,
    LOCAL   = 1 << 1,
  };

  enum class AutoRecordMode {
    LOAD    = 1 << 0,
    RESPAWN = 1 << 1,
  };

  enum class StatusStyle {
    SIMPLE   = 1,
    DETAILED = 2,
  };

  void startListeners();
  void setRenderDistance(const vmCvar_t *cvar);
  void checkAutoRecord(AutoRecordMode event);

  void jumpEvent();

  void record(const std::vector<std::string> &args);
  void stopRecord();
  void cancelRecord();
  void deleteRoute(const std::vector<std::string> &args);
  void renameRoute(const std::vector<std::string> &args);
  void listRoutes(const std::vector<std::string> &args);
  void reloadRoutes(bool silent);

  void loadRoutes(bool silent);
  [[nodiscard]] bool saveRoutes() const;

  static void printHelp(const std::vector<std::string> &args);

  [[nodiscard]] bool canStartRecording(const playerState_t *ps) const;
  [[nodiscard]] bool validStateForRecording() const;

  RouteSystem::RecorderInput buildInput();
  void setMarkerNormal(RouteSystem::RecorderInput &input) const;
  void setTeleportMarkerNormal(RouteSystem::RecorderInput &input, bool in);
  bool splitRecordingOnTeleport(RouteSystem::RecorderInput &input);
  static bool segmentInRange(const RouteSystem::RouteSegment &segment, const vec3_t pos, float radius);

  std::vector<RouteSystem::RouteSegmentView> activeSegments;

  float renderDistance{};
  const playerState_t *ps{};
  int32_t lastTeleportBit{};
  team_t team{};
  RouteSystem::RecorderInput previousInput{};

  EnumBitset<RouteRenderMode> renderMode;

  std::unique_ptr<RouteRecorder> recorder;
  std::unique_ptr<RouteRenderer> renderer;
  std::unique_ptr<RouteStore> store;

  std::shared_ptr<CvarUpdateHandler> cvarUpdate;
  std::shared_ptr<ClientCommandsHandler> consoleCommands;
  std::shared_ptr<EntityEventsHandler> entityEvents;
  std::shared_ptr<PlayerEventsHandler> playerEvents;
};
} // namespace ETJump
