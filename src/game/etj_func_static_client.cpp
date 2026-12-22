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

#include "etj_func_static_client.h"

#include <algorithm>
#include <stdexcept>

#include "etj_entity_utilities.h"
#include "etj_entity_utilities_shared.h"
#include "etj_local.h"
#include "etj_portalgun_shared.h"
#include "etj_session.h"

#ifdef NEW_AUTH
  #include "etj_session_v2.h"
#endif

namespace ETJump {
std::unordered_map<std::string, std::vector<FuncStaticClient::State>> FuncStaticClient::funcStaticClientSessionState;
static constexpr const char *DEFAULT_ANIM_FPS = "20";

/*
 * 'ent->s.effect1Time' and 'ent->s.effect2Time' are treated as boolean
 * bitsets by this entity. Clients 0-31 map to 'effect1Time',
 * clients 32-63 map to 'effect2Time'. If the bit corresponding to the
 * client's number is set in the entity, the entity is considered to be
 * in "off" state, and the client ignores collision with the entity.
 * Unless 'offShader' or 'offModel' are set, the entity will also be
 * completely invisible to the client.
 *
 * If 'model2' is set, the entity's brushmodel will be used for collision.
 *
 * 'model2' can optionally be animated with the 'ANIMATE' spawnflag, configured
 * with the 'frames', 'start' and 'fps' keys. The 'animtype' key selects the
 * animation type: 'loop' (default), 'on', 'off' or 'both', the last of which
 * plays the same clip once on both state transitions. One-off animations play
 * when the entity is turned on or off for a client, and hold on their last
 * frame. The 'offModel' shares the animation parameters with 'model2'.
 */
void FuncStaticClient::spawn(gentity_t *ent) {
  trap_SetBrushModel(ent, ent->model);
  InitMover(ent);

  // re-link with correct origin
  VectorCopy(ent->s.origin, ent->s.pos.trBase);
  VectorCopy(ent->s.origin, ent->r.currentOrigin);
  trap_LinkEntity(ent);

  ent->use     = use;
  ent->s.eType = ET_STATIC_CLIENT;

  // hide by default for all clients if spawnflag 1 is set
  if (ent->spawnflags & Spawnflags::START_INVIS) {
    ent->s.effect1Time = INT_MAX;
    ent->s.effect2Time = INT_MAX;
  }

  if (ent->spawnflags & Spawnflags::PAIN) {
    ent->pain       = pain;
    ent->takedamage = qtrue;
    // pretty sure this is useless but 'func_static' does it as well
    ent->isProp = qtrue;
    ent->health = FUNC_STATIC_PAIN_HEALTH;
  }

  char *s = nullptr;

  // 'model2' support so we can also use models (set via 'InitMover')
  // NOTE: using 'ent->s.density' for both 'offModel' and 'offShader',
  // since they are mutually exclusive - client knows how to interpret this
  // by checking if 'ent->s.modelindex2' is set or not
  if (ent->s.modelindex2) {
    // alternative model if 'model2' is set, when the brush is in "off" state
    if (G_SpawnString("offModel", "", &s)) {
      ent->s.density = G_ModelIndex(s);
    }

    vec3_t modelscale{};

    // 'modelscale/modelscale_vec' support, stored in 'angles2'
    // 'modelscale_vec' is preferred over regular 'modelscale'
    if (G_SpawnVector("modelscale_vec", "1 1 1", modelscale)) {
      VectorCopy(modelscale, ent->s.angles2);
    } else if (G_SpawnFloat("modelscale", "1", &modelscale[0])) {
      modelscale[1] = modelscale[0];
      modelscale[2] = modelscale[0];
      VectorCopy(modelscale, ent->s.angles2);
    }

    if (ent->spawnflags & Spawnflags::ANIMATE) {
      setupAnimations(ent);
    }
  } else {
    // animations are only supported for 'model2/offModel'
    if (ent->spawnflags & Spawnflags::ANIMATE) {
      G_Printf(S_COLOR_YELLOW "WARNING: 'ANIMATE' spawnflag on '%s' requires 'model2', ignoring\n", ent->classname);
    }

    // custom shader when the brush is in "off" state
    if (G_SpawnString("offShader", "", &s)) {
      ent->s.density = G_ShaderIndex(s);
    }
  }

  if (ent->spawnflags & Spawnflags::PORTAL_TARGET) {
    if (G_SpawnInt("portalsize", "0", &ent->count)) {
      ent->count = std::clamp(ent->count, 0, MAX_PORTAL_TARGET_SIZE);
    }

    // network the portal target info so client can predict portal placement
    vec3_t center;
    EntityUtilities::getOriginOrBmodelCenter(ent, center);
    PortalgunShared::setPortalTarget(ent->s, ent->count, center);
  }
}

void FuncStaticClient::use(gentity_t *self, [[maybe_unused]] gentity_t *other, gentity_t *activator) {
  if (!activator || !activator->client) {
    G_Error("'%s' cannot be used by a non-client entity", self->classname);
  }

  const int32_t clientNum = ClientNum(activator);
  self->activator         = activator;

  if (clientNum < MAX_CLIENTS / 2) {
    COM_BitCheck(&self->s.effect1Time, clientNum) ? turnOn(self, clientNum) : turnOff(self, clientNum);
  } else {
    COM_BitCheck(&self->s.effect2Time, clientNum) ? turnOn(self, clientNum) : turnOff(self, clientNum);
  }
}

void FuncStaticClient::pain(gentity_t *self, gentity_t *attacker, [[maybe_unused]] int32_t damage,
                            [[maybe_unused]] vec_t *point) {
  // do not error here, otherwise things like 'shooter_rocket'
  // hitting the entity will crash the server
  if (!attacker || !attacker->client) {
    return;
  }

  // reset the health so the entity never dies
  self->health    = FUNC_STATIC_PAIN_HEALTH;
  self->activator = attacker;

  G_UseTargets(self, self->activator);
}

void FuncStaticClient::forceVisibility(gentity_t *self, gentity_t *activator, bool hide) {
  const int32_t clientNum = ClientNum(activator);
  const bool hidden       = EntityUtilsShared::funcStaticClientIsHidden(&self->s, clientNum);

  // make sure this is a no-op if the entity is already in the requested state,
  // so we don't re-trigger script events for example
  if (hide) {
    if (!hidden) {
      turnOff(self, clientNum);
    }
  } else {
    if (hidden) {
      turnOn(self, clientNum);
    }
  }
}

void FuncStaticClient::reset(gentity_t *self, const int32_t clientNum) {
  if (self->spawnflags & Spawnflags::START_INVIS) {
    turnOffForClient(self, clientNum);
  } else {
    turnOnForClient(self, clientNum);
  }
}

void FuncStaticClient::setupAnimations(gentity_t *self) {
  int32_t numFrames  = 0;
  int32_t startFrame = 0;
  int32_t fps        = 0;
  char *animtype     = nullptr;

  // 'frames' has no sensible default, so it will error if the user forgets to set it
  G_SpawnInt("frames", "0", &numFrames);
  G_SpawnInt("start", "0", &startFrame);
  G_SpawnInt("fps", DEFAULT_ANIM_FPS, &fps);
  G_SpawnString("animtype", "loop", &animtype);

  if (numFrames <= 0 || numFrames > 1023) {
    G_Error("%s: value %i for 'frames' is outside of allowed range (1-1023)", self->classname, numFrames);
  }

  if (startFrame < 0 || startFrame > 1022) {
    G_Error("%s: value %i for 'start' is outside of allowed range (0-1022)", self->classname, startFrame);
  }

  // we can reasonably fall back to default here
  // 4 is the lower boundary for fps, as we transmit the duration as a 8-bit unsigned int (1000 / 3 = ~333)
  if (fps < 4 || fps > 1000) {
    G_Printf(S_COLOR_YELLOW
             "WARNING: value %i for 'fps' on '%s' is outside of allowed range (4-1000), setting to default (%s)\n",
             fps, self->classname, DEFAULT_ANIM_FPS);
    fps = Q_atoi(DEFAULT_ANIM_FPS);
  }

  FuncStaticClientAnimType type = FuncStaticClientAnimType::ANIM_LOOP;

  if (!Q_stricmp(animtype, "loop")) {
    type = FuncStaticClientAnimType::ANIM_LOOP;
  } else if (!Q_stricmp(animtype, "on")) {
    type = FuncStaticClientAnimType::ANIM_ON;
  } else if (!Q_stricmp(animtype, "off")) {
    type = FuncStaticClientAnimType::ANIM_OFF;
  } else if (!Q_stricmp(animtype, "both")) {
    type = FuncStaticClientAnimType::ANIM_BOTH;
  } else {
    G_Printf(
      S_COLOR_YELLOW
      "WARNING: unknown 'animtype' value '%s' in '%s', expected 'loop', 'on', 'off' or 'both' - setting to default ('loop')\n",
      animtype, self->classname);
    type = FuncStaticClientAnimType::ANIM_LOOP;
  }

  self->s.torsoAnim  = numFrames;
  self->s.frame      = rand() % self->s.torsoAnim;
  self->s.legsAnim   = startFrame + 1;
  self->s.weapon     = static_cast<int32_t>(1000.f / static_cast<float>(fps));
  self->s.nextWeapon = static_cast<int32_t>(type);
}

void FuncStaticClient::turnOn(gentity_t *self, const int32_t clientNum) {
  turnOnForClient(self, clientNum);

  if (self->spawnflags & Spawnflags::GIB_INSIDE && activatorIsInsideEnt(self, clientNum)) {
    G_Damage(g_entities + clientNum, self, self, nullptr, nullptr, 9999, DAMAGE_NO_PROTECTION, MOD_CRUSH);
  }

  if (self->spawnflags & Spawnflags::CONSUME_PORTALS) {
    deleteTouchingPortals(self, clientNum);
  }

  if (self->scriptName) {
    scriptEvent(self, "enabled");
  }
}

void FuncStaticClient::turnOff(gentity_t *self, const int32_t clientNum) {
  turnOffForClient(self, clientNum);

  if (self->scriptName) {
    scriptEvent(self, "disabled");
  }
}

void FuncStaticClient::turnOffForClient(gentity_t *self, int32_t clientNum) {
  if (clientNum < MAX_CLIENTS / 2) {
    COM_BitSet(&self->s.effect1Time, clientNum);
  } else {
    COM_BitSet(&self->s.effect2Time, clientNum);
  }
}

void FuncStaticClient::turnOnForClient(gentity_t *self, int32_t clientNum) {
  if (clientNum < MAX_CLIENTS / 2) {
    COM_BitClear(&self->s.effect1Time, clientNum);
  } else {
    COM_BitClear(&self->s.effect2Time, clientNum);
  }
}

bool FuncStaticClient::activatorIsInsideEnt(const gentity_t *self, const int32_t clientNum) {
  std::array<int32_t, MAX_GENTITIES> touch{};
  const gentity_t *activator = g_entities + clientNum;
  vec3_t mins{};
  vec3_t maxs{};

  VectorAdd(activator->r.currentOrigin, activator->client->ps.mins, mins);
  VectorAdd(activator->r.currentOrigin, activator->client->ps.maxs, maxs);

  const int32_t count = trap_EntitiesInBox(mins, maxs, touch.data(), MAX_GENTITIES);

  for (int32_t i = 0; i < count; i++) {
    if (touch[i] == self->s.number) {
      return true;
    }
  }

  return false;
}

void FuncStaticClient::syncToFireteamLeaderState(const int32_t clientNum, const int32_t leaderNum) {
  for (int32_t i = MAX_CLIENTS + BODY_QUEUE_SIZE; i < level.num_entities; i++) {
    gentity_t *ent = &g_entities[i];

    if (ent->s.eType != ET_STATIC_CLIENT) {
      continue;
    }

    if (!(ent->spawnflags & Spawnflags::FT_TEAMJUMP_SYNC)) {
      continue;
    }

    if (EntityUtilsShared::funcStaticClientIsHidden(&ent->s, leaderNum)) {
      turnOff(ent, clientNum);
    } else {
      turnOn(ent, clientNum);
    }
  }
}

void FuncStaticClient::deleteTouchingPortals(const gentity_t *self, const int32_t clientNum) {
  const gentity_t *activator = g_entities + clientNum;

  // we check against the portal origin instead of bbox, otherwise it's
  // possible to fire portals next to the entity while it's solid,
  // which then get deleted when it's toggled, which feels very wrong
  if (activator->portalBlue &&
      trap_EntityContact(activator->portalBlue->r.currentOrigin, activator->portalBlue->r.currentOrigin, self)) {
    G_FreeEntity(activator->portalBlue);
  }

  if (activator->portalRed &&
      trap_EntityContact(activator->portalRed->r.currentOrigin, activator->portalRed->r.currentOrigin, self)) {
    G_FreeEntity(activator->portalRed);
  }
}

void FuncStaticClient::scriptEvent(gentity_t *self, const char *trigger) {
  assert(self->activator);

  const team_t team = self->activator->client->sess.sessionTeam;

  if (team == TEAM_ALLIES || team == TEAM_AXIS) {
    G_Script_ScriptEvent(self, trigger, team == TEAM_AXIS ? "axis" : "allies");
  } else {
    G_Script_ScriptEvent(self, trigger, nullptr);
  }
}

void FuncStaticClient::saveStatesForClient(const gentity_t *client) {
  const int32_t clientNum = ClientNum(client);
#ifdef NEW_AUTH
  const std::string guid = game.sessionV2->getGUID(clientNum);
#else
  const std::string guid = session->Guid(client);
#endif

  // shouldn't happen
  if (guid.empty()) {
    G_Printf(S_COLOR_YELLOW "Failed to save 'func_static_client' state for client %i - empty GUID\n", clientNum);
    return;
  }

  // clear existing states from this map, if any are present
  funcStaticClientSessionState[guid].clear();

  gentity_t *ent = &g_entities[MAX_CLIENTS + BODY_QUEUE_SIZE];

  for (int32_t i = MAX_CLIENTS + BODY_QUEUE_SIZE; i < level.num_entities; i++, ent++) {
    if (ent->s.eType != ET_STATIC_CLIENT) {
      continue;
    }

    if (!(ent->spawnflags & Spawnflags::RETAIN_STATE)) {
      continue;
    }

    funcStaticClientSessionState[guid].push_back(
      {ent->s.number, EntityUtilsShared::funcStaticClientIsHidden(&ent->s, clientNum)});
  }
}

void FuncStaticClient::resetEntsForClient(int32_t clientNum) {
  gentity_t *ent = &g_entities[MAX_CLIENTS + BODY_QUEUE_SIZE];

  for (int32_t i = MAX_CLIENTS + BODY_QUEUE_SIZE; i < level.num_entities; i++, ent++) {
    if (ent->s.eType != ET_STATIC_CLIENT) {
      continue;
    }

    reset(ent, clientNum);
  }
}

void FuncStaticClient::restoreStatesForClient(const gentity_t *client) {
  const int32_t clientNum = ClientNum(client);
#ifdef NEW_AUTH
  const std::string guid = game.sessionV2->getGUID(clientNum);
#else
  const std::string guid = session->Guid(client);
#endif

  // shouldn't happen
  if (guid.empty()) {
    G_Printf(S_COLOR_YELLOW "Failed to restore 'func_static_client' state for client %i - empty GUID\n", clientNum);
    return;
  }

  try {
    const auto &states = funcStaticClientSessionState.at(guid);

    for (const auto &state : states) {
      gentity_t *ent = &g_entities[state.entityNum];

      if (ent->s.eType != ET_STATIC_CLIENT) {
        continue;
      }

      if (state.hidden) {
        turnOffForClient(ent, clientNum);
      } else {
        turnOnForClient(ent, clientNum);
      }
    }
  } catch (std::out_of_range &) {
    // client has no saved states (no-op)
    return;
  }
}

void FuncStaticClient::clearSavedStates() {
  funcStaticClientSessionState.clear();
}
} // namespace ETJump
