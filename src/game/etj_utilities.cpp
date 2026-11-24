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

#include "etj_entity_utilities.h"
#include "etj_filesystem.h"
#include "etj_map_statistics.h"
#include "etj_timerun_v2.h"
#include "etj_worldspawn.h"

std::vector<int> Utilities::getSpectators(int clientNum) {
  std::vector<int> spectators;

  for (auto i = 0; i < level.numConnectedClients; i++) {
    gentity_t *player = g_entities + level.sortedClients[i];

    if (level.sortedClients[i] == clientNum) {
      continue;
    }

    if (!player->client) {
      continue;
    }

    if (player->client->sess.sessionTeam != TEAM_SPECTATOR) {
      continue;
    }

    if (player->client->ps.clientNum == clientNum) {
      spectators.push_back(level.sortedClients[i]);
    }
  }

  return spectators;
}

void Utilities::startRun(int clientNum) {
  gentity_t *player = g_entities + clientNum;

  player->client->sess.timerunActive = qtrue;
  ETJump::UpdateClientConfigString(*player);

  if (!(player->client->sess.runSpawnflags & static_cast<int>(ETJump::TimerunSpawnflags::NoSave))) {
    ETJump::saveSystem->clearTimerunSaves(player);
  }

  // if cheats are enabled, just exit here
  if (g_cheats.integer) {
    return;
  }

  ETJump::TimerunV2::removeDisallowedWeapons(player);
  ETJump::TimerunV2::removePlayerProjectiles(player);

  // force swap if the current weapon isn't allowed in timeruns
  if (BG_WeaponDisallowedInTimeruns(player->client->ps.weapon)) {
    selectValidWeapon(player);
  }

  ETJump::EntityUtilities::clearPortals(player);
}

void Utilities::stopRun(int clientNum) {
  gentity_t *player = g_entities + clientNum;

  player->client->sess.timerunActive = qfalse;
  ETJump::UpdateClientConfigString(*player);
}

void Utilities::selectValidWeapon(const gentity_t *ent) {
  const weapon_t primary = G_GetPrimaryWeaponForClient(ent->client);

  // primary > secondary > knife
  if (primary != WP_NONE && BG_WeaponHasAmmo(&ent->client->ps, primary)) {
    ent->client->ps.weapon = primary;
  } else if (COM_BitCheck(ent->client->ps.weapons, ent->client->sess.playerWeapon2) &&
             BG_WeaponHasAmmo(&ent->client->ps, ent->client->sess.playerWeapon2)) {
    ent->client->ps.weapon = ent->client->sess.playerWeapon2;
  } else {
    ent->client->ps.weapon = WP_KNIFE;
  }
}

bool Utilities::inNoNoclipArea(gentity_t *ent) {
  trace_t trace;
  trap_TraceCapsule(&trace, ent->client->ps.origin, ent->r.mins, ent->r.maxs, ent->client->ps.origin,
                    ent->client->ps.clientNum, CONTENTS_NONOCLIP);

  // if we're touching a no-noclip area, do another trace for solids
  // so that we don't get instantly stuck in a wall, unable to noclip
  // if we fly to a no-noclip area through a wall
  switch (game.worldspawn->resolvedKeysForClient(ent).noNoclip) {
    default: // AreaOpts::FORBID_INSIDE
      if (trace.fraction != 1.0f) {
        trap_TraceCapsule(&trace, ent->client->ps.origin, ent->r.mins, ent->r.maxs, ent->client->ps.origin,
                          ent->client->ps.clientNum, CONTENTS_SOLID);

        if (!trace.allsolid) {
          return true;
        }
      }

      return false;
    case ETJump::AreaOpts::FORBID_OUTSIDE:
      if (trace.fraction == 1.0f) {
        trap_TraceCapsule(&trace, ent->client->ps.origin, ent->r.mins, ent->r.maxs, ent->client->ps.origin,
                          ent->client->ps.clientNum, CONTENTS_SOLID);

        if (!trace.allsolid) {
          return true;
        }
      }

      return false;
    case ETJump::AreaOpts::ALLOW_EVERYWHERE:
      return false;
    case ETJump::AreaOpts::FORBID_EVERYWHERE:
      return true;
  }
}

std::string Utilities::timestampToString(int timestamp, const char *format, const char *start) {
  char buf[1024];
  struct tm *lt    = NULL;
  time_t toConvert = timestamp;
  lt               = localtime(&toConvert);
  if (timestamp > 0) {
    strftime(buf, sizeof(buf), format, lt);
  } else {
    return start;
  }

  return std::string(buf);
}

bool Utilities::anyonePlaying() {
  for (auto i = 0; i < level.numConnectedClients; i++) {
    auto clientNum = level.sortedClients[i];
    auto target    = g_entities + clientNum;

    if (target->client->sess.sessionTeam != TEAM_SPECTATOR) {
      return true;
    }
  }
  return false;
}

void Utilities::Log(const std::string &message) {
  G_LogPrintf(message.c_str());
}

void Utilities::Console(const std::string &message) {
  G_Printf(message.c_str());
}

void Utilities::Error(const std::string &error) {
  G_Error(error.c_str());
}

std::vector<std::string> Utilities::getMaps() {
  std::vector<std::string> maps;
  ETJump::MapStatistics mapStats;

  int i       = 0;
  int numDirs = 0;
  int dirLen  = 0;
  char dirList[32768];
  char *dirPtr = nullptr;
  numDirs      = trap_FS_GetFileList("maps", ".bsp", dirList, sizeof(dirList));
  dirPtr       = dirList;

  for (i = 0; i < numDirs; i++, dirPtr += dirLen + 1) {
    dirLen = static_cast<int>(strlen(dirPtr));
    if (strlen(dirPtr) > 4) {
      dirPtr[strlen(dirPtr) - 4] = '\0';
    }

    char buf[MAX_QPATH] = "\0";
    Q_strncpyz(buf, dirPtr, sizeof(buf));
    Q_strlwr(buf);

    if (ETJump::MapStatistics::isBlockedMap(buf)) {
      continue;
    }

    maps.emplace_back(buf);
  }

  return maps;
}

void Utilities::copyStanceFromClient(gentity_t *self, const gentity_t *target) {
  // safeguards
  if (!target || !target->client || !self || !self->client) {
    return;
  }

  if (target->client->ps.eFlags & EF_CROUCHING) {
    self->client->ps.eFlags   &= ~EF_PRONE;
    self->client->ps.eFlags   &= ~EF_PRONE_MOVING;
    self->client->ps.pm_flags |= PMF_DUCKED;
  } else if (target->client->ps.eFlags & EF_PRONE || target->client->ps.eFlags & EF_PRONE_MOVING) {
    self->client->ps.eFlags |= EF_PRONE;
    SetClientViewAngle(self, target->client->ps.viewangles);
  } else {
    self->client->ps.eFlags   &= ~EF_PRONE;
    self->client->ps.eFlags   &= ~EF_PRONE_MOVING;
    self->client->ps.pm_flags &= ~PMF_DUCKED;
  }
}

team_t Utilities::teamFromString(const std::string_view team) {
  if (StringUtils::iEqual(team, "axis") || StringUtils::iEqual(team, "r")) {
    return TEAM_AXIS;
  }

  if (StringUtils::iEqual(team, "allies") || StringUtils::iEqual(team, "allied") || StringUtils::iEqual(team, "b")) {
    return TEAM_ALLIES;
  }

  if (StringUtils::iEqual(team, "spectator") || StringUtils::iEqual(team, "spectators") ||
      StringUtils::iEqual(team, "s")) {
    return TEAM_SPECTATOR;
  }

  return TEAM_FREE;
}

void Utilities::execMapAutoexec() {
  const char *filename = va("autoexec_%s.cfg", level.rawmapname);

  if (FileSystem::exists(filename)) {
    trap_SendConsoleCommand(EXEC_APPEND, va("exec %s\n", filename));
  } else if (FileSystem::exists(ETJump::AUTOEXEC_MAP_DEFAULT)) {
    trap_SendConsoleCommand(EXEC_APPEND, va("exec %s\n", ETJump::AUTOEXEC_MAP_DEFAULT));
  }
}

std::string Utilities::stripIPAddressPort(const std::string &address) {
  if (address.empty()) {
    return "";
  }

  // IPv6 addresses should be enclosed in square brackets if a port is attached
  if (address[0] == '[') {
    const auto closingBracketPos = address.find(']');

    if (closingBracketPos != std::string::npos) {
      return address.substr(1, closingBracketPos - 1);
    }

    // malformed address
    return "";
  }

  // only IPv4 (or 'localhost') with a port has exactly one colon,
  // bare IPv6 addresses (including IPv4-mapped '::ffff:1.2.3.4') have more
  const auto colonPos = address.find(':');

  if (colonPos != std::string::npos && address.find(':', colonPos + 1) == std::string::npos) {
    return address.substr(0, colonPos);
  }

  // no port attached
  return address;
}
