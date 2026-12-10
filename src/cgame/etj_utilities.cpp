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

#include "etj_utilities.h"

#include <string>
#include <utility>

#include "cg_local.h"
#include "etj_demo_compatibility.h"
#include "etj_event_loop.h"
#include "etj_player_events_handler.h"

#include "../game/etj_hideme_shared.h"
#include "../game/etj_portalgun_shared.h"
#include "../game/etj_string_utilities.h"

namespace ETJump {
std::string composeShader(const char *name, ShaderStage general, ShaderStages stages) {
  std::string shader;
  // shader name
  shader = shader + name + " {\n";
  // General Directives
  for (auto &dir : general) {
    shader = shader + dir + "\n";
  }
  // Stage Directives
  for (auto &stage : stages) {
    shader += "{\n";
    for (auto &dir : stage) {
      shader = shader + dir + "\n";
    }
    shader += "}\n";
  }
  shader += "}\n";

  return shader;
}

std::string composeShader(const char *name, ShaderStages stages) {
  return composeShader(name, {""}, stages);
}

int setTimeout(std::function<void()> fun, int delay) {
  return cgame.utils.eventLoop->schedule(std::move(fun), delay);
}

bool clearTimeout(int handle) {
  return cgame.utils.eventLoop->unschedule(handle);
}

int setInterval(std::function<void()> fun, int delay) {
  return cgame.utils.eventLoop->schedulePersistent(std::move(fun), delay);
}

bool clearInterval(int handle) {
  return cgame.utils.eventLoop->unschedule(handle);
}

int setImmediate(std::function<void()> fun) {
  return cgame.utils.eventLoop->schedule(std::move(fun), 0, TaskPriorities::Immediate);
}

bool clearImmediate(int handle) {
  return cgame.utils.eventLoop->unschedule(handle);
}

void executeTimeout(int handle) {
  cgame.utils.eventLoop->execute(handle);
}

bool configFileExists(const std::string &filename) {
  bool fileExists = true;
  int len;
  fileHandle_t f;
  std::string str = filename + ".cfg";

  len = trap_FS_FOpenFile(str.c_str(), &f, FS_READ);
  if (!f || len < 0) {
    // file not found
    fileExists = false;
  }

  trap_FS_FCloseFile(f);
  return fileExists;
}

void execFile(const std::string &filename, ExecFileType type) {
  const bool quiet = static_cast<int>(type) & etj_useExecQuiet.integer;
  const std::string cmd =
    quiet ? StringUtils::format("execq \"%s.cfg\"\n", filename) : StringUtils::format("exec \"%s.cfg\"\n", filename);
  trap_SendConsoleCommand(cmd.c_str());
}

bool isValidClientNum(const int clientNum) {
  return clientNum >= 0 && clientNum < MAX_CLIENTS;
}

bool isPlaying(const int clientNum) {
  return (cgs.clientinfo[clientNum].team == TEAM_ALLIES || cgs.clientinfo[clientNum].team == TEAM_AXIS);
}

int getSvFps() {
  if (!cg.demoPlayback) {
    return cgs.sv_fps;
  }

  int fps;

  if (cgame.demo.compatibility->flags.svFpsUnavailable) {
    // no way to know for sure, assume default
    fps = 1000 / DEFAULT_SV_FRAMETIME;
  } else if (cgame.demo.compatibility->flags.svFpsInSysteminfo) {
    const char *cs = CG_ConfigString(CS_SYSTEMINFO);
    fps            = Q_atoi(Info_ValueForKey(cs, "sv_fps"));
  } else {
    fps = cgs.sv_fps;
  }

  return fps;
}

bool playerIsSolid(const int self, const int other) {
  if (cg_ghostPlayers.integer == 1) {
    if (self == other) {
      return false;
    }

    if (!isPlaying(self) || !isPlaying(other)) {
      return false;
    }

    if (!CG_IsOnSameFireteam(self, other) ||
        (CG_IsOnSameFireteam(self, other) && !cgs.clientinfo[self].fireteamData->noGhost)) {
      return false;
    }
  }

  return true;
}

bool playerIsNoclipping(const int clientNum) {
  return cg_entities[clientNum].currentState.density & static_cast<int>(PlayerDensityFlags::Noclip);
}

bool skipPortalDraw(const int selfNum, const int otherNum) {
  if (selfNum == otherNum) {
    return false;
  }

  if (etj_portalTeam.integer == static_cast<int32_t>(PortalTeamOpts::ALL) ||
      (etj_viewPlayerPortals.integer && !cgs.clientinfo[otherNum].hideMe)) {
    return false;
  }

  if (etj_portalTeam.integer == static_cast<int32_t>(PortalTeamOpts::FIRETEAM) &&
      CG_IsOnSameFireteam(selfNum, otherNum)) {
    return false;
  }

  return true;
}

// compatibility version, for old shader index numbering (1 shader per index)
static void registerGameShaderCompat(const int32_t index, const char *shader) {
  cgs.gameShaders[index] = shader[0] == '*' ? trap_R_RegisterShader(shader + 1) : trap_R_RegisterShaderNoMip(shader);
  Q_strncpyz(cgs.gameShaderNames[index], shader[0] == '*' ? shader + 1 : shader, MAX_QPATH);
}

void registerGameShader(const int32_t index, const char *shaderStr) {
  if (cgame.demo.compatibility->flags.oldShaderIndexOrder) {
    registerGameShaderCompat(index, shaderStr);
    return;
  }

  const auto shaders  = StringUtils::split(shaderStr, " ");
  const int32_t start = index * MAX_SHADERS_PER_INDEX;

  for (int32_t i = 0; i < static_cast<int32_t>(shaders.size()); i++) {
    // 1-indexed, index 0 is always empty (invalid)
    const int32_t shaderNum   = start + i + 1;
    const std::string &shader = shaders[i];

    if (StringUtils::startsWith(shaders[i], "*")) {
      const char *s              = shader.c_str() + 1;
      cgs.gameShaders[shaderNum] = trap_R_RegisterShader(s);
      Q_strncpyz(cgs.gameShaderNames[shaderNum], s, MAX_QPATH);
    } else {
      cgs.gameShaders[shaderNum] = trap_R_RegisterShaderNoMip(shader.c_str());
      Q_strncpyz(cgs.gameShaderNames[shaderNum], shader.c_str(), MAX_QPATH);
    }
  }
}

void centerCursor() {
  cgDC.cursor.virtX = SCREEN_CENTER_X;
  cgDC.cursor.virtY = SCREEN_CENTER_Y;
  cgDC.cursor.realX = cgDC.glconfig.vidWidth / 2;
  cgDC.cursor.realY = cgDC.glconfig.vidHeight / 2;

  cgs.cursorX     = cgDC.cursor.virtX;
  cgs.cursorY     = cgDC.cursor.virtY;
  cgs.realCursorX = cgDC.cursor.realX;
  cgs.realCursorY = cgDC.cursor.realY;
}

void addLoopingSound(const vec3_t origin, const vec3_t velocity, const sfxHandle_t sfx, const int32_t volume,
                     const int32_t soundTime) {
  if (etj_loopedSounds.integer > 0) {
    trap_S_AddLoopingSound(origin, velocity, sfx, volume, soundTime);
  }
}

void addRealLoopingSound(const vec3_t origin, const vec3_t velocity, const sfxHandle_t sfx, const int32_t range,
                         const int32_t volume, const int32_t soundTime) {
  if (etj_loopedSounds.integer > 0) {
    trap_S_AddRealLoopingSound(origin, velocity, sfx, range, volume, soundTime);
  }
}

bool hideMeCheck(const int32_t entityNum) {
  if (entityNum < 0 || entityNum >= MAX_CLIENTS || entityNum == cg.clientNum) {
    return false;
  }

  if (!cgs.clientinfo[entityNum].hideMe) {
    return false;
  }

  // when spectating, this is the followed player
  const int32_t viewNum = cg.snap ? cg.snap->ps.clientNum : cg.clientNum;

  if (entityNum == viewNum) {
    return false;
  }

  // solid players stay visible, so nobody collides with an invisible player
  return !playerIsSolid(viewNum, entityNum);
}

bool hideMeCreatorCheck(const entityState_t *es) {
  return hideMeCheck(HideMe::creatorOf(*es));
}

int32_t getExtraTraceContents(const int32_t value) {
  if (etj_extraTrace.integer & 1 << value) {
    return CONTENTS_SOLID | CONTENTS_PLAYERCLIP;
  }

  return CONTENTS_SOLID;
}

int32_t weapnumForClient() {
  if (cg.snap->ps.pm_flags & PMF_FOLLOW || cg.demoPlayback) {
    return cg.snap->ps.weapon;
  }

  return cg.weaponSelect;
}

bool showingScores() {
  return (cg.showScores || cg.scoreFadeTime + FADE_TIME > cg.time);
}

void onPlayerRespawn(bool revived) {
  cgame.core.playerEvents->check("respawn", {revived ? "1" : "0"});
}

playerState_t *getValidPlayerState() {
  return (cg.snap->ps.clientNum != cg.clientNum || cg.demoPlayback)
           // spectating/demo playback
           ? &cg.snap->ps
           // playing
           : &cg.predictedPlayerState;
}

void resetTransitionEffects() {
  cg.damageTime = cg.duckTime = cg.landTime = cg.stepTime = 0;
}

void resetCustomvoteInfo() {
  cg.numCustomvotesRequested     = false;
  cg.customvoteInfoRequested     = false;
  cg.numCustomvotes              = -1;
  cg.numCustomvoteInfosRequested = 0;

  trap_SendConsoleCommand("uiResetCustomvotes\n");
}

void setPmoveMaxs(const playerState_t *ps) {
  if (!ps) {
    return;
  }

  // if we're not interpolating, 'cg_pmove.maxs' is setup correctly
  if (!cg.demoPlayback && !(ps->pm_flags & PMF_FOLLOW)) {
    VectorCopy(cg_pmove.maxs, cg.pmoveMaxs);
    return;
  }

  VectorCopy(ps->maxs, cg.pmoveMaxs);

  if (ps->eFlags & EF_CROUCHING) {
    cg.pmoveMaxs[2] = CROUCH_MAXS_Z;
  } else if (ps->eFlags & (EF_PRONE | EF_PRONE_MOVING)) {
    cg.pmoveMaxs[2] = PRONE_MAXS_Z;
  }
}
} // namespace ETJump
