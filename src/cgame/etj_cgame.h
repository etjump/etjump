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
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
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

#include "../game/bg_public.h"
#include "../game/etj_worldspawn_shared.h"
#include "../game/q_shared.h"

namespace ETJump {
class ClientCommandsHandler;
class EntityEventsHandler;
class PlayerEventsHandler;
class AwaitedCommandHandler;
class CvarUpdateHandler;

struct Core {
  std::shared_ptr<ClientCommandsHandler> serverCommands;
  std::shared_ptr<ClientCommandsHandler> consoleCommands;
  std::shared_ptr<EntityEventsHandler> entityEvents;
  std::shared_ptr<PlayerEventsHandler> playerEvents;
  std::unique_ptr<AwaitedCommandHandler> awaitedCommand;
  std::shared_ptr<CvarUpdateHandler> cvarUpdate;
};

class DemoCompatibility;
class AutoDemoRecorder;

struct Demo {
  std::unique_ptr<DemoCompatibility> compatibility;
  std::unique_ptr<AutoDemoRecorder> autoDemoRecorder;
};

class ClientAuthentication;
class OperatingSystem;
class SyscallExt;

struct Platform {
  std::unique_ptr<ClientAuthentication> authentication;
  std::unique_ptr<OperatingSystem> operatingSystem;
  std::unique_ptr<SyscallExt> syscallExt;
};

class ClientRtvHandler;
class CustomCommandMenu;
class Timerun;
class CommandCompletions;
class PortalPrediction;

struct Systems {
  std::unique_ptr<ClientRtvHandler> rtv;
  std::unique_ptr<CustomCommandMenu> customCommandMenu;
  std::shared_ptr<Timerun> timerun;
  std::unique_ptr<CommandCompletions> commandCompletions;
  std::unique_ptr<PortalPrediction> portalPrediction;
};

class EventLoop;
class CvarUnlocker;
class SavePos;
class ColorParser;
class TraceUtils;

struct Utils {
  std::unique_ptr<EventLoop> eventLoop;
  std::vector<std::unique_ptr<CvarUnlocker>> cvarUnlocker;
  std::unique_ptr<SavePos> savePos;
  std::unique_ptr<ColorParser> colorParser;
  std::unique_ptr<TraceUtils> trace;
};

class ConsoleShader;
class IRenderable;

struct UI {
  std::unique_ptr<ConsoleShader> consoleShader;
  std::vector<std::unique_ptr<IRenderable>> renderables;
};

class LeavesRemapper;
class PlayerBBox;
class TrickjumpLines;
class RouteHandler;

struct Visuals {
  std::unique_ptr<LeavesRemapper> leavesRemapper;
  std::unique_ptr<PlayerBBox> playerBBox;
  std::unique_ptr<TrickjumpLines> trickjumpLines;
  std::unique_ptr<RouteHandler> routeHandler;
};

class CHSData;
class CGazData;
class SnaphudData;
class UpmoveMeterData;
class SpectatorInfoData;
class PmoveUtilsV2;

struct HUDData {
  std::shared_ptr<CGazData> cgaz;
  std::shared_ptr<SnaphudData> snaphud;
  std::shared_ptr<UpmoveMeterData> upmove;
  std::shared_ptr<CHSData> chs;
  std::shared_ptr<SpectatorInfoData> spectatorInfo;
  std::unique_ptr<PmoveUtilsV2> pmoveV2;
};

class TimerunView;

struct HUD {
  std::vector<std::unique_ptr<IRenderable>> renderables;
  std::unique_ptr<TimerunView> timerunView;
};

// sane cap, can be safely increased if required
inline constexpr size_t MAX_ONSCREEN_TEXTS = 256;

struct OnScreenText {
  std::string text;
  vec3_t origin{};
  vec4_t color{1.0f, 1.0f, 1.0f, 1.0f};
  float x{};
  float y{};
  float width{};
  float height{};
  float scale{};
  // used to fade labels in and out when they become (un)occluded
  float occlusionAlpha{1.0f};
  bool fade{true};
  // true if the label was added this frame, unrefreshed labels fade out
  bool refreshed{};
};

struct CGameContext {
  Core core;
  Demo demo;

  Platform platform;
  Systems systems;
  Utils utils;
  UI ui;
  Visuals visuals;
  HUDData hudData;
  HUD hud;

  // communicated by the server
  std::vector<std::string> serverMapList;
  // communicated by the server, only the strings needed for callvote commands
  std::vector<std::string> customVoteLists;

  // communicated by the server, keys that are required
  // on client side for movement prediction etc
  SharedWorldspawnKeys sharedWSKeysGlobal;
  // communicated by the server, active worldspawn key overrides
  // for the current map
  std::vector<WorldspawnShared::KeyOverride> wsKeyOverrides;
  // actual active worldspawn key value, after overrides
  SharedWorldspawnKeys sharedWSKeys;

  // display state for 'etj_lerpPmove' - interpolated between the last two
  // physics frames at the current frame rate, used for rendering only
  // TODO: we might not need the entire playerstate here, this could be a
  // slimmed down version, to save some memory - maybe explore in the future
  playerState_t displayPlayerState;
  bool displayStateValid{};

  std::array<OnScreenText, MAX_ONSCREEN_TEXTS> onScreenTexts;
  size_t numOnScreenTexts{};
};
} // namespace ETJump
