//===========================================================================
//
// Name:			g_script_actions.c
// Function:		Wolfenstein Entity Scripting
// Programmer:		Ridah
// Tab Size:		4 (real tabs)
//===========================================================================

#include "etj_entity_utilities.h"
#include "etj_func_static_client.h"
#include "etj_printer.h"
#include "etj_progression_tracker.h"
#include "etj_shader_config_handler.h"
#include "etj_string_utilities.h"
#include "etj_target_spawn_relay.h"

#include "../game/g_local.h"
#include "../game/q_shared.h"

/*
Contains the code to handle the various commands available with an event script.

These functions will return true if the action has been performed, and the
script should proceed to the next item on the list.
*/

void script_linkentity(gentity_t *ent);
int G_RemoveNamedBot(char *name);

qboolean G_ScriptAction_SetModelFromBrushmodel(gentity_t *ent, const char *params) {
  const char *token;
  char modelname[MAX_QPATH];
  int i;
  qboolean solid = qtrue;

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: setmodelfrombrushmodel must have an "
            "targetname\n");
  }
  Q_strncpyz(modelname, token, MAX_QPATH);

  ent->r.svFlags &= ~SVF_IGNOREBMODELEXTENTS;

  while (*token) {
    if (!Q_stricmp(token, "useoriginforpvs")) {
      ent->r.svFlags |= SVF_IGNOREBMODELEXTENTS;
    } else if (!Q_stricmp(token, "nonsolid")) {
      solid = qfalse;
    }

    token = COM_ParseExt(&params, qfalse);
  }

  for (i = 0; i < level.numBrushModels; i++) {
    if (!Q_stricmp(level.brushModelInfo[i].modelname, modelname)) {
      trap_SetBrushModel(ent, va("*%i", level.brushModelInfo[i].model));

      if (!solid) {
        ent->s.eFlags   |= EF_NONSOLID_BMODEL;
        ent->clipmask    = 0;
        ent->r.contents  = 0;

        trap_LinkEntity(ent);
      }

      return qtrue;
    }
  }

  G_Error("G_Scripting: setmodelfrombrushmodel target not found %s\n", modelname);

  return qtrue;
}

qboolean G_ScriptAction_SetPosition(gentity_t *ent, const char *params) {
  pathCorner_t *pPathCorner;
  const char *token;
  gentity_t *target;

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: setposition must have an targetname\n");
  }

  pPathCorner = BG_Find_PathCorner(token);

  if (pPathCorner) {
    G_SetOrigin(ent, pPathCorner->origin);
  } else {
    // find the entity with the given "targetname"
    target = G_FindByTargetname(NULL, token);
    if (!target) {
      G_Error("G_Scripting: can't find entity with "
              "\"targetname\" = \"%s\"\n",
              token);
    }

    G_SetOrigin(ent, target->r.currentOrigin);
    if (ent->client) {
      VectorCopy(target->r.currentOrigin, ent->client->ps.origin);
    }
  }

  return qtrue;
}

void SetPlayerSpawn(gentity_t *ent, int spawn, qboolean update);

qboolean G_ScriptAction_SetAutoSpawn(gentity_t *ent, const char *params) {
  const char *token;
  char spawnname[MAX_QPATH];
  team_t team;
  int *pTeamAutoSpawn;
  gentity_t *tent;

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: setautospawn must have a target spawn\n");
  }
  Q_strncpyz(spawnname, token, MAX_QPATH);

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: setautospawn must have a target team\n");
  }
  team           = static_cast<team_t>(Q_atoi(token));
  pTeamAutoSpawn = team == 0 ? &(level.axisAutoSpawn) : &(level.alliesAutoSpawn);

  tent = G_Find(NULL, FOFS(message), spawnname);
  if (!tent) {
    G_Error("G_Scripting: setautospawn, couldn't find target\n");
  }

  if (!tent->count) {
    return qfalse;
  }

  G_Printf("Setting %s autospawn to %s\n", team == 0 ? "Axis" : "Allied", spawnname);

  *pTeamAutoSpawn = tent->count - CS_MULTI_SPAWNTARGETS;

  G_UpdateSpawnCounts();

  return qtrue;
}

qboolean G_ScriptAction_ChangeModel(gentity_t *ent, const char *params) {
  const char *token;
  char tagname[MAX_QPATH];

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: changemodel must have a target model "
            "name\n");
  }

  COM_StripExtension(token, tagname);
  Q_strcat(tagname, MAX_QPATH, ".tag");
  ent->tagNumber = trap_LoadTag(tagname);

  // allow 'misc_gamemodel' models to be changed too
  if (ent->s.eType == ET_GAMEMODEL) {
    ent->s.modelindex = G_ModelIndex(token);
  } else {
    ent->s.modelindex2 = G_ModelIndex(token);
  }

  return qtrue;
}

qboolean G_ScriptAction_ShaderRemap(gentity_t *ent, const char *params) {
  const char *token;
  char oldShader[256];
  char newShader[256];

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: remapshader must have a target "
            "shader name\n");
  }
  Q_strncpyz(oldShader, token, 256);

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: remapshader must have a new shader "
            "name\n");
  }
  Q_strncpyz(newShader, token, 256);

  ETJump::shaderConfigHandler->addShaderRemap(oldShader, newShader);
  return qtrue;
}

qboolean G_ScriptAction_ShaderRemapFlush(gentity_t *ent, const char *params) {
  ETJump::shaderConfigHandler->updateShaderState();
  return qtrue;
}

qboolean G_ScriptAction_FollowPath(gentity_t *ent, const char *params) {
  const char *token;
  float speed;
  qboolean wait = qfalse;
  int backward;
  float length = 0;
  float dist;
  int i;

  if (params && (ent->scriptStatus.scriptFlags & SCFL_GOING_TO_MARKER)) {
    // we can't process a new movement until the last one has
    // finished
    return qfalse;
  }

  if (!params || ent->scriptStatus.scriptStackChangeTime < level.time) // we are waiting for it to reach destination
  {
    if (ent->s.pos.trTime + ent->s.pos.trDuration <= level.time) // we made it
    {
      ent->scriptStatus.scriptFlags &= ~SCFL_GOING_TO_MARKER;

      // set the angles at the destination
      BG_EvaluateTrajectory(&ent->s.apos, ent->s.apos.trTime + ent->s.apos.trDuration, ent->s.angles, qtrue,
                            ent->s.effect2Time);
      VectorCopy(ent->s.angles, ent->s.apos.trBase);
      VectorCopy(ent->s.angles, ent->r.currentAngles);
      ent->s.apos.trTime     = level.time;
      ent->s.apos.trDuration = 0;
      ent->s.apos.trType     = TR_STATIONARY;
      VectorClear(ent->s.apos.trDelta);

      // stop moving
      BG_EvaluateTrajectory(&ent->s.pos, level.time, ent->s.origin, qfalse, ent->s.effect2Time);
      VectorCopy(ent->s.origin, ent->s.pos.trBase);
      VectorCopy(ent->s.origin, ent->r.currentOrigin);
      ent->s.pos.trTime     = level.time;
      ent->s.pos.trDuration = 0;
      ent->s.pos.trType     = TR_STATIONARY;
      VectorClear(ent->s.pos.trDelta);

      script_linkentity(ent);

      return qtrue;
    }
  } else // we have just started this command
  {
    splinePath_t *pSpline;

    token = COM_ParseExt(&params, qfalse);
    if (!token[0]) {
      G_Error("G_Scripting: followpath must have a "
              "direction\n");
    }

    backward = Q_atoi(token);

    token = COM_ParseExt(&params, qfalse);
    if (!token[0]) {
      G_Error("G_Scripting: followpath must have an "
              "targetname\n");
    }
    pSpline = BG_Find_Spline(token);
    if (!pSpline) {
      G_Error("G_Scripting: can't find spline with "
              "\"targetname\" = \"%s\"\n",
              token);
    }

    token = COM_ParseExt(&params, qfalse);
    if (!token[0]) {
      G_Error("G_Scripting: followpath must have a "
              "speed\n");
    }

    speed = Q_atof(token);

    while (token[0]) {
      token = COM_ParseExt(&params, qfalse);
      if (token[0]) {
        if (!Q_stricmp(token, "wait")) {
          wait = qtrue;
        }

        if (!Q_stricmp(token, "length")) {
          token = COM_ParseExt(&params, qfalse);
          if (!token[0]) {
            G_Error("G_Scripting: "
                    "length must "
                    "have a "
                    "value\n");
          }

          length = Q_atof(token);
        }
      }
    }

    // calculate the trajectory
    ent->s.apos.trType = ent->s.pos.trType = TR_LINEAR_PATH;
    ent->s.apos.trTime = ent->s.pos.trTime = level.time;

    ent->s.apos.trBase[0] = length;

    ent->s.effect2Time = backward ? -(pSpline - splinePaths + 1) : pSpline - splinePaths + 1;

    VectorClear(ent->s.pos.trDelta);

    dist = 0;
    for (i = 0; i < MAX_SPLINE_SEGMENTS; i++) {
      dist += pSpline->segments[i].length;
    }

    ent->s.apos.trDuration = ent->s.pos.trDuration = 1000 * (dist / speed);

    if (!wait) {
      // round the duration to the next 50ms
      if (ent->s.pos.trDuration % 50) {
        float frac;

        frac =
          (float)(((ent->s.pos.trDuration / 50) * 50 + 50) - ent->s.pos.trDuration) / (float)(ent->s.pos.trDuration);
        if (frac < 1) {
          ent->s.apos.trDuration = ent->s.pos.trDuration = (ent->s.pos.trDuration / 50) * 50 + 50;
        }
      }

      // set the goto flag, so we can keep processing
      // the move until we reach the destination
      ent->scriptStatus.scriptFlags |= SCFL_GOING_TO_MARKER;
      return qtrue; // continue to next command
    }
  }

  BG_EvaluateTrajectory(&ent->s.pos, level.time, ent->r.currentOrigin, qfalse, ent->s.effect2Time);
  BG_EvaluateTrajectory(&ent->s.apos, level.time, ent->r.currentAngles, qtrue, ent->s.effect2Time);
  script_linkentity(ent);

  return qfalse;
}

qboolean G_ScriptAction_AttatchToTrain(gentity_t *ent, const char *params) {
  const char *token;
  gentity_t *target;

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: attatchtotrain must have a target\n");
  }

  target = G_FindByTargetname(NULL, token);
  if (!target) {
    G_Error("G_Scripting: can't find entity with "
            "\"targetname\" = \"%s\"\n",
            token);
  }

  ent->s.torsoAnim = target->s.number;

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: attatchtotrain must have a length\n");
  }

  ent->s.angles2[0] = Q_atof(token);

  ent->s.eFlags |= EF_PATH_LINK;

  return qtrue;
}

qboolean G_ScriptAction_FreezeAnimation(gentity_t *ent, const char *params) {
  ent->s.loopSound = 1;

  return qtrue;
}

qboolean G_ScriptAction_UnFreezeAnimation(gentity_t *ent, const char *params) {
  ent->s.loopSound = 0;

  return qtrue;
}

qboolean G_ScriptAction_StartAnimation(gentity_t *ent, const char *params) {
  const char *token;
  qboolean norandom = qfalse;
  qboolean nolerp   = qfalse;
  qboolean noloop   = qfalse;

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: startanimation must have a start "
            "frame\n");
  }

  ent->s.legsAnim = Q_atoi(token);

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: startanimation must have a frame "
            "count\n");
  }

  ent->s.torsoAnim = Q_atoi(token);

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: startanimation must have an fps count\n");
  }

  ent->s.weapon = static_cast<int>(1000.f / Q_atof(token));

  while (token[0]) {
    token = COM_ParseExt(&params, qfalse);
    if (token[0]) {
      if (!Q_stricmp(token, "norandom")) {
        norandom = qtrue;
      }

      if (!Q_stricmp(token, "nolerp")) {
        nolerp = qtrue;
      }

      if (!Q_stricmp(token, "noloop")) {
        noloop = qtrue;
      }
    }
  }

  if (norandom) {
    ent->s.frame = 0;
  } else {
    ent->s.frame = rand() % ent->s.torsoAnim;
  }

  if (noloop) {
    ent->s.clientNum = 1;
  } else {
    ent->s.clientNum = 0;
  }

  if (nolerp) {
    ent->s.animMovetype++;
  }

  return qtrue;
}

qboolean G_ScriptAction_SetSpeed(gentity_t *ent, const char *params) {
  vec3_t speed;
  int i;
  const char *token;
  qboolean gravity    = qfalse;
  qboolean lowgravity = qfalse;

  BG_EvaluateTrajectory(&ent->s.pos, level.time, ent->r.currentOrigin, qtrue, ent->s.effect2Time);
  VectorCopy(ent->r.currentOrigin, ent->s.pos.trBase);

  for (i = 0; i < 3; i++) {
    token = COM_Parse(&params);
    if (!token || !*token) {
      G_Error("G_Scripting: syntax: setspeed <x> <y> "
              "<z> [gravity|lowgravity]\n");
    }
    speed[i] = Q_atof(token);
  }
  token = COM_Parse(&params);
  while (token && *token) {
    if (!Q_stricmp(token, "gravity")) {
      gravity = qtrue;
    } else if (!Q_stricmp(token, "lowgravity")) {
      lowgravity = qtrue;
    }
  }

  if (gravity) {
    ent->s.pos.trType = TR_GRAVITY;
  } else if (lowgravity) {
    ent->s.pos.trType = TR_GRAVITY_LOW;
  } else {
    ent->s.pos.trType = TR_LINEAR;
  }
  ent->s.pos.trTime = level.time;

  VectorCopy(speed, ent->s.pos.trDelta);

  script_linkentity(ent);

  return qtrue;
}

qboolean G_ScriptAction_SetRotation(gentity_t *ent, const char *params) {
  vec3_t angles;
  int i;
  const char *token;

  BG_EvaluateTrajectory(&ent->s.apos, level.time, ent->r.currentAngles, qtrue, ent->s.effect2Time);
  VectorCopy(ent->r.currentAngles, ent->s.apos.trBase);

  ent->s.apos.trType = TR_LINEAR;
  ent->s.apos.trTime = level.time;

  for (i = 0; i < 3; i++) {
    token = COM_Parse(&params);
    if (!token || !token[0]) {
      G_Error("G_Scripting: syntax: setrotation "
              "<pitchspeed> <yawspeed> "
              "<rollspeed>\n");
    }
    angles[i] = Q_atof(token);
  }

  VectorCopy(angles, ent->s.apos.trDelta);
  script_linkentity(ent);

  return qtrue;
}

qboolean G_ScriptAction_StopRotation(gentity_t *ent, const char *params) {
  BG_EvaluateTrajectory(&ent->s.apos, level.time, ent->r.currentAngles, qtrue, ent->s.effect2Time);
  VectorCopy(ent->r.currentAngles, ent->s.apos.trBase);
  ent->s.apos.trTime     = level.time;
  ent->s.apos.trDuration = 0;
  ent->s.apos.trType     = TR_STATIONARY;
  VectorClear(ent->s.apos.trDelta);

  return qtrue;
}

/*
===============
G_ScriptAction_FollowSpline

  syntax: followspline <targetname> <speed> [wait]

  NOTE: speed may be modified to round the duration to the next 50ms for smooth
  transitions
===============
*/

qboolean G_ScriptAction_FollowSpline(gentity_t *ent, const char *params) {
  const char *token;
  float speed;
  qboolean wait = qfalse;
  int backward;
  float length  = 0;
  float roll[2] = {0, 0};

  if (params && (ent->scriptStatus.scriptFlags & SCFL_GOING_TO_MARKER)) {
    // we can't process a new movement until the last one has
    // finished
    return qfalse;
  }

  if (!params || ent->scriptStatus.scriptStackChangeTime < level.time) // we are waiting for it to reach destination
  {
    if (ent->s.pos.trTime + ent->s.pos.trDuration <= level.time) // we made it
    {
      ent->scriptStatus.scriptFlags &= ~SCFL_GOING_TO_MARKER;

      // set the angles at the destination
      BG_EvaluateTrajectory(&ent->s.apos, ent->s.apos.trTime + ent->s.apos.trDuration, ent->s.angles, qtrue,
                            ent->s.effect2Time);
      VectorCopy(ent->s.angles, ent->s.apos.trBase);
      VectorCopy(ent->s.angles, ent->r.currentAngles);
      ent->s.apos.trTime     = level.time;
      ent->s.apos.trDuration = 0;
      ent->s.apos.trType     = TR_STATIONARY;
      VectorClear(ent->s.apos.trDelta);

      // stop moving
      BG_EvaluateTrajectory(&ent->s.pos, level.time, ent->s.origin, qfalse, ent->s.effect2Time);
      VectorCopy(ent->s.origin, ent->s.pos.trBase);
      VectorCopy(ent->s.origin, ent->r.currentOrigin);
      ent->s.pos.trTime     = level.time;
      ent->s.pos.trDuration = 0;
      ent->s.pos.trType     = TR_STATIONARY;
      VectorClear(ent->s.pos.trDelta);

      script_linkentity(ent);

      return qtrue;
    }
  } else // we have just started this command
  {
    splinePath_t *pSpline;

    token = COM_ParseExt(&params, qfalse);
    if (!token[0]) {
      G_Error("G_Scripting: followspline must have a "
              "direction\n");
    }

    if (!Q_stricmp(token, "accum")) {
      int bufferIndex;

      token = COM_ParseExt(&params, qfalse);
      if (!token[0]) {
        G_Error("G_Scripting: accum without a "
                "buffer index\n");
      }

      bufferIndex = Q_atoi(token);
      if (bufferIndex < 0 || bufferIndex >= MAX_SCRIPT_ACCUM_BUFFERS) {
        G_Error("G_Scripting: accum buffer is "
                "outside range (0 - %i)\n",
                MAX_SCRIPT_ACCUM_BUFFERS - 1);
      }

      backward = ent->scriptAccumBuffer[bufferIndex] != 0 ? qtrue : qfalse;
    } else if (!Q_stricmp(token, "globalaccum")) {
      int bufferIndex;

      token = COM_ParseExt(&params, qfalse);
      if (!token[0]) {
        G_Error("G_Scripting: accum without a "
                "buffer index\n");
      }

      bufferIndex = Q_atoi(token);
      if (bufferIndex < 0 || bufferIndex >= MAX_SCRIPT_ACCUM_BUFFERS) {
        G_Error("G_Scripting: accum buffer is "
                "outside range (0 - %i)\n",
                MAX_SCRIPT_ACCUM_BUFFERS - 1);
      }

      backward = level.globalAccumBuffer[bufferIndex] != 0 ? qtrue : qfalse;
    } else {
      backward = Q_atoi(token);
    }

    token = COM_ParseExt(&params, qfalse);
    if (!token[0]) {
      G_Error("G_Scripting: followspline must have a "
              "targetname\n");
    }
    pSpline = BG_Find_Spline(token);
    if (!pSpline) {
      G_Error("G_Scripting: can't find spline with "
              "\"targetname\" = \"%s\"\n",
              token);
    }

    token = COM_ParseExt(&params, qfalse);
    if (!token[0]) {
      G_Error("G_Scripting: followspline must have a "
              "speed\n");
    }

    speed = Q_atof(token) * static_cast<float>(g_moverScale.value);

    while (token[0]) {
      token = COM_ParseExt(&params, qfalse);
      if (token[0]) {
        if (!Q_stricmp(token, "wait")) {
          wait = qtrue;
        }

        if (!Q_stricmp(token, "length")) {
          token = COM_ParseExt(&params, qfalse);
          if (!token[0]) {
            G_Error("G_Scripting: "
                    "length must "
                    "have a "
                    "value\n");
          }

          length = Q_atof(token);
        }

        if (!Q_stricmp(token, "roll")) {
          token = COM_ParseExt(&params, qfalse);
          if (!token[0]) {
            G_Error("G_Scripting: "
                    "roll must "
                    "have a start "
                    "angle\n");
          }

          roll[0] = Q_atof(token);

          token = COM_ParseExt(&params, qfalse);
          if (!token[0]) {
            G_Error("G_Scripting: "
                    "roll must "
                    "have an end "
                    "angle\n");
          }

          roll[1] = Q_atof(token);
        }

        if (!Q_stricmp(token, "dampin")) {
          if (roll[0] >= 0) {
            roll[0] += 1000;
          } else {
            roll[0] -= 1000;
          }
        }

        if (!Q_stricmp(token, "dampout")) {
          if (roll[0] >= 0) {
            roll[0] += 10000;
          } else {
            roll[0] -= 10000;
          }
        }
      }
    }

    // calculate the trajectory
    ent->s.apos.trType = ent->s.pos.trType = TR_SPLINE;
    ent->s.apos.trTime = ent->s.pos.trTime = level.time;

    ent->s.apos.trBase[0] = length;
    ent->s.apos.trBase[1] = roll[0];
    ent->s.apos.trBase[2] = roll[1];

    ent->s.effect2Time = backward ? -(pSpline - splinePaths + 1) : pSpline - splinePaths + 1;

    VectorClear(ent->s.pos.trDelta);
    ent->s.apos.trDuration = ent->s.pos.trDuration = 1000 * (pSpline->length / speed);

    if (!wait) {
      // round the duration to the next 50ms
      if (ent->s.pos.trDuration % 50) {
        float frac;

        frac =
          (float)(((ent->s.pos.trDuration / 50) * 50 + 50) - ent->s.pos.trDuration) / (float)(ent->s.pos.trDuration);
        if (frac < 1) {
          ent->s.apos.trDuration = ent->s.pos.trDuration = (ent->s.pos.trDuration / 50) * 50 + 50;
        }
      }

      // set the goto flag, so we can keep processing
      // the move until we reach the destination
      ent->scriptStatus.scriptFlags |= SCFL_GOING_TO_MARKER;
      return qtrue; // continue to next command
    }
  }

  BG_EvaluateTrajectory(&ent->s.pos, level.time, ent->r.currentOrigin, qfalse, ent->s.effect2Time);
  BG_EvaluateTrajectory(&ent->s.apos, level.time, ent->r.currentAngles, qtrue, ent->s.effect2Time);
  script_linkentity(ent);

  return qfalse;
}

/*
===============
G_ScriptAction_AbortMove

  syntax: abortmove
===============
*/
qboolean G_ScriptAction_AbortMove(gentity_t *ent, const char *params) {
  ent->scriptStatus.scriptFlags &= ~SCFL_GOING_TO_MARKER;

  // set the angles at the destination
  BG_EvaluateTrajectory(&ent->s.apos, ent->s.apos.trTime + ent->s.apos.trDuration, ent->s.angles, qtrue,
                        ent->s.effect2Time);
  VectorCopy(ent->s.angles, ent->s.apos.trBase);
  VectorCopy(ent->s.angles, ent->r.currentAngles);
  ent->s.apos.trTime     = level.time;
  ent->s.apos.trDuration = 0;
  ent->s.apos.trType     = TR_STATIONARY;
  VectorClear(ent->s.apos.trDelta);

  // stop moving
  BG_EvaluateTrajectory(&ent->s.pos, level.time, ent->s.origin, qfalse, ent->s.effect2Time);
  VectorCopy(ent->s.origin, ent->s.pos.trBase);
  VectorCopy(ent->s.origin, ent->r.currentOrigin);
  ent->s.pos.trTime     = level.time;
  ent->s.pos.trDuration = 0;
  ent->s.pos.trType     = TR_STATIONARY;
  VectorClear(ent->s.pos.trDelta);

  script_linkentity(ent);

  return qtrue;
}

/*
===============
G_ScriptAction_SetChargeTimeFactor

  syntax: setchargetimefactor <team> <class> <factor>

  team: 0 = axis, 1 = allies
===============
*/
qboolean G_ScriptAction_SetChargeTimeFactor(gentity_t *ent, const char *params) {
  const char *token;
  float factor;
  team_t team;
  char playerclass[64];

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: setchargetimefactor must have a team\n");
  }

  team = static_cast<team_t>(Q_atoi(token));

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: setchargetimefactor must have a "
            "class name\n");
  }

  Q_strncpyz(playerclass, token, sizeof(playerclass));

  token = COM_ParseExt(&params, qfalse);

  if (!token[0]) {
    G_Error("G_Scripting: setchargetimefactor must have a "
            "factor\n");
  }

  factor = Q_atof(token);

  if (factor < 0.f) {
    G_Printf("^3WARNING: setchargetimefactor with factor < 0, "
             "clamped to 0\n");
    factor = 0;
  } else if (factor > 1.f) {
    G_Printf("^3WARNING: setchargetimefactor with factor > 1, "
             "clamped to 1\n");
    factor = 1.f;
  }

  if (!Q_stricmp(playerclass, "soldier")) {
    level.soldierChargeTimeModifier[team] = factor;
    level.soldierChargeTime[team]         = g_soldierChargeTime.integer * factor;
  } else if (!Q_stricmp(playerclass, "medic")) {
    level.medicChargeTimeModifier[team] = factor;
    level.medicChargeTime[team]         = g_medicChargeTime.integer * factor;
  } else if (!Q_stricmp(playerclass, "engineer")) {
    level.engineerChargeTimeModifier[team] = factor;
    level.engineerChargeTime[team]         = g_engineerChargeTime.integer * factor;
  } else if (!Q_stricmp(playerclass, "fieldops")) {
    level.lieutenantChargeTimeModifier[team] = factor;
    level.lieutenantChargeTime[team]         = g_LTChargeTime.integer * factor;
  } else if (!Q_stricmp(playerclass,
                        "lieutenant")) // FIXME: remove from missionpack
  {
    level.lieutenantChargeTimeModifier[team] = factor;
    level.lieutenantChargeTime[team]         = g_LTChargeTime.integer * factor;
  } else if (!Q_stricmp(playerclass, "covertops")) {
    level.covertopsChargeTimeModifier[team] = factor;
    level.covertopsChargeTime[team]         = g_covertopsChargeTime.integer * factor;
  }

  {
    char cs[MAX_INFO_STRING];
    cs[0] = '\0';
    Info_SetValueForKey(cs, "axs_sld", va("%i", level.soldierChargeTime[0]));
    Info_SetValueForKey(cs, "ald_sld", va("%i", level.soldierChargeTime[1]));
    Info_SetValueForKey(cs, "axs_mdc", va("%i", level.medicChargeTime[0]));
    Info_SetValueForKey(cs, "ald_mdc", va("%i", level.medicChargeTime[1]));
    Info_SetValueForKey(cs, "axs_eng", va("%i", level.engineerChargeTime[0]));
    Info_SetValueForKey(cs, "ald_eng", va("%i", level.engineerChargeTime[1]));
    Info_SetValueForKey(cs, "axs_lnt", va("%i", level.lieutenantChargeTime[0]));
    Info_SetValueForKey(cs, "ald_lnt", va("%i", level.lieutenantChargeTime[1]));
    Info_SetValueForKey(cs, "axs_cvo", va("%i", level.covertopsChargeTime[0]));
    Info_SetValueForKey(cs, "ald_cvo", va("%i", level.covertopsChargeTime[1]));
    trap_SetConfigstring(CS_CHARGETIMES, cs);
  }

  return qtrue;
}

// Gordon: debris test
/*
=================
G_ScriptAction_SpawnRubble

  syntax: spawnrubble <targetname>
=================
*/
qboolean G_ScriptAction_SpawnRubble(gentity_t *ent, const char *params) {
  int i;

  for (i = 0; i < MAX_DEBRISCHUNKS; i++) {
    if (!Q_stricmp(level.debrisChunks[i].targetname, params)) {
      gentity_t *temp = G_TempEntity(level.debrisChunks[i].origin, EV_DEBRIS);
      VectorCopy(level.debrisChunks[i].velocity, temp->s.origin2);
      temp->s.modelindex = level.debrisChunks[i].model;
    }
  }

  return qtrue;
}

/*
=================
G_ScriptAction_AllowTankExit

  syntax: allowtankexit <yes|on|no|off>
=================
*/
qboolean G_ScriptAction_AllowTankExit(gentity_t *ent, const char *params) {
  const char *token;

  token = COM_ParseExt(&params, qfalse);
  if (!*token) {
    G_Error("G_Scripting: allowtankexit must have a enable "
            "value\n");
  }

  if (!Q_stricmp(token, "yes") || !Q_stricmp(token, "on") || Q_atoi(token)) {
    level.disableTankExit = qfalse;
  } else {
    level.disableTankExit = qtrue;
  }

  return qtrue;
}

qboolean G_ScriptAction_AllowTankEnter(gentity_t *ent, const char *params) {
  const char *token;

  token = COM_ParseExt(&params, qfalse);
  if (!*token) {
    G_Error("G_Scripting: allowtankenter must have a enable "
            "value\n");
  }

  if (!Q_stricmp(token, "yes") || !Q_stricmp(token, "on") || Q_atoi(token)) {
    level.disableTankEnter = qfalse;
  } else {
    level.disableTankEnter = qtrue;
  }

  return qtrue;
}

qboolean G_ScriptAction_SetTankAmmo(gentity_t *ent, const char *params) {
  const char *token;
  gentity_t *tank;

  token = COM_ParseExt(&params, qfalse);
  if (!*token) {
    G_Error("G_Scripting: settankammo must have a target\n");
  }

  tank = G_FindByTargetname(NULL, token);
  if (!tank) {
    G_Error("G_Scripting: settankammo, failed to find target "
            "(%s)\n",
            token);
  }

  if (tank->s.eType != ET_MOVER) {
    G_Error("G_Scripting: settankammo, must target a mover\n");
  }

  token = COM_ParseExt(&params, qfalse);
  if (!*token) {
    G_Error("G_Scripting: settankammo must have an amount\n");
  }

  tank->s.effect1Time = Q_atoi(token);

  return qtrue;
}

qboolean G_ScriptAction_AddTankAmmo(gentity_t *ent, const char *params) {
  const char *token;
  gentity_t *tank;

  token = COM_ParseExt(&params, qfalse);
  if (!*token) {
    G_Error("G_Scripting: addtankammo must have a target\n");
  }

  tank = G_FindByTargetname(NULL, token);
  if (!tank) {
    G_Error("G_Scripting: addtankammo, failed to find target "
            "(%s)\n",
            token);
  }

  if (tank->s.eType != ET_MOVER) {
    G_Error("G_Scripting: addtankammo, must target a mover\n");
  }

  token = COM_ParseExt(&params, qfalse);
  if (!*token) {
    G_Error("G_Scripting: addtankammo must have an amount\n");
  }

  tank->s.effect1Time += Q_atoi(token);

  token = COM_ParseExt(&params, qfalse);
  if (*token) {
    if (tank->s.effect1Time > Q_atoi(token)) {
      tank->s.effect1Time = Q_atoi(token);
    }
  }

  return qtrue;
}

qboolean G_ScriptAction_DisableMessage(gentity_t *ent, const char *params) {
  const char *token;
  gentity_t *target = NULL;

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: disablemessage must have a targetname\n");
  }

  // find the entity with the given "targetname"
  target = G_FindByTargetname(target, token);
  while (target) {
    target->s.aiState = AISTATE_QUERY;
  }

  return qtrue;
}

/*
=================
G_ScriptAction_Kill
=================
*/
qboolean G_ScriptAction_Kill(gentity_t *ent, const char *params) {
  const char *token;

  token = COM_ParseExt(&params, qfalse);
  if (!*token) {
    G_Error("G_Scripting: kill must have a target\n");
  }

  G_KillEnts(token, NULL, ent->enemy, ent->deathType);

  return qtrue;
}

/*
=================
G_ScriptAction_SetGlobalFog

  syntax: setglobalfog <bool:restore> <int:duration> [float:r] [float:g]
[float:b] [float:depthForOpaque]
=================
*/
qboolean G_ScriptAction_SetGlobalFog(gentity_t *ent, const char *params) {
  const char *token;
  qboolean restore;
  int duration;
  vec3_t color;
  float depthForOpaque;

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: setglobalfog must have a restore "
            "value\n");
  }

  restore = Q_atoi(token) ? qtrue : qfalse;

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: setglobalfog must have a duration "
            "value\n");
  }

  duration = Q_atoi(token);

  if (restore) {
    trap_SetConfigstring(CS_GLOBALFOGVARS, va("1 %i 0 0 0 0", duration));
    return qtrue;
  }

  Parse1DMatrix(&params, 3, color);

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: setglobalfog without restore flag "
            "must have a depth "
            "for opaque value\n");
  }

  depthForOpaque = Q_atof(token);

  trap_SetConfigstring(CS_GLOBALFOGVARS,
                       va("0 %i %f %f %f %f", duration, color[0], color[1], color[2], depthForOpaque));

  return qtrue;
}

// ===================

/*
===============
G_ScriptAction_GotoMarker

  syntax: gotomarker <targetname> <speed> [accel/deccel] [turntotarget] [wait]
[relative <position>]

  NOTE: speed may be modified to round the duration to the next 50ms for smooth
  transitions
===============
*/
qboolean G_ScriptAction_GotoMarker(gentity_t *ent, const char *params) {
  const char *token;
  gentity_t *target = NULL;
  vec3_t vec;
  float speed, dist;
  qboolean wait = qfalse, turntotarget = qfalse;
  int trType;
  int duration, i;
  vec3_t diff;
  vec3_t angles;

  if (params && (ent->scriptStatus.scriptFlags & SCFL_GOING_TO_MARKER)) {
    // we can't process a new movement until the last one has
    // finished
    return qfalse;
  }

  if (!params || ent->scriptStatus.scriptStackChangeTime < level.time) // we are waiting for it to reach destination
  {
    if (ent->s.pos.trTime + ent->s.pos.trDuration <= level.time) // we made it
    {
      ent->scriptStatus.scriptFlags &= ~SCFL_GOING_TO_MARKER;

      // set the angles at the destination
      BG_EvaluateTrajectory(&ent->s.apos, ent->s.apos.trTime + ent->s.apos.trDuration, ent->s.angles, qtrue,
                            ent->s.effect2Time);
      VectorCopy(ent->s.angles, ent->s.apos.trBase);
      VectorCopy(ent->s.angles, ent->r.currentAngles);
      ent->s.apos.trTime     = level.time;
      ent->s.apos.trDuration = 0;
      ent->s.apos.trType     = TR_STATIONARY;
      VectorClear(ent->s.apos.trDelta);

      // stop moving
      BG_EvaluateTrajectory(&ent->s.pos, level.time, ent->s.origin, qfalse, ent->s.effect2Time);
      VectorCopy(ent->s.origin, ent->s.pos.trBase);
      VectorCopy(ent->s.origin, ent->r.currentOrigin);
      ent->s.pos.trTime     = level.time;
      ent->s.pos.trDuration = 0;
      ent->s.pos.trType     = TR_STATIONARY;
      VectorClear(ent->s.pos.trDelta);

      script_linkentity(ent);

      return qtrue;
    }
  } else // we have just started this command
  {
    pathCorner_t *pPathCorner;

    token = COM_ParseExt(&params, qfalse);
    if (!token[0]) {
      G_Error("G_Scripting: gotomarker must have an "
              "targetname\n");
    }
    pPathCorner = BG_Find_PathCorner(token);
    if (pPathCorner) {
      VectorSubtract(pPathCorner->origin, ent->r.currentOrigin, vec);
    } else {
      // find the entity with the given "targetname"
      target = G_FindByTargetname(NULL, token);

      if (!target) {
        G_Error("G_Scripting: can't find entity "
                "with \"targetname\" = \"%s\"\n",
                token);
      }

      VectorSubtract(target->r.currentOrigin, ent->r.currentOrigin, vec);
    }

    token = COM_ParseExt(&params, qfalse);
    if (!token[0]) {
      G_Error("G_Scripting: gotomarker must have a "
              "speed\n");
    }

    speed  = Q_atof(token);
    trType = TR_LINEAR_STOP;

    while (token[0]) {
      token = COM_ParseExt(&params, qfalse);
      if (token[0]) {
        if (!Q_stricmp(token, "accel")) {
          trType = TR_ACCELERATE;
        } else if (!Q_stricmp(token, "deccel")) {
          trType = TR_DECCELERATE;
        } else if (!Q_stricmp(token, "wait")) {
          wait = qtrue;
        } else if (!Q_stricmp(token, "turntotarget")) {
          turntotarget = qtrue;
        } else if (!Q_stricmp(token, "relative")) {
          gentity_t *target2;
          pathCorner_t *pPathCorner2;
          vec3_t vec2 = {0, 0, 0};

          token        = COM_ParseExt(&params, qfalse);
          pPathCorner2 = BG_Find_PathCorner(token);
          target2      = G_FindByTargetname(NULL, token);
          if (pPathCorner2) {
            VectorCopy(pPathCorner2->origin, vec2);
          } else if (target2) {
            VectorCopy(target2->r.currentOrigin, vec2);
          } else {
            G_Error("Target for "
                    "relative "
                    "gotomarker "
                    "not found: "
                    "%s\n",
                    token);
          }

          VectorAdd(vec, ent->r.currentOrigin, vec);
          VectorSubtract(vec, vec2, vec);
        }
      }
    }

    // start the movement
    if (ent->s.eType == ET_MOVER) {
      VectorCopy(vec, ent->movedir);
      VectorCopy(ent->r.currentOrigin, ent->pos1);
      VectorAdd(ent->r.currentOrigin, vec, ent->pos2);
      ent->speed = speed * static_cast<float>(g_moverScale.value);
      dist       = VectorDistance(ent->pos1, ent->pos2);
      // setup the movement with the new parameters
      InitMover(ent);

      if (ent->s.eType == ET_MOVER && ent->spawnflags & 8) {
        ent->use = script_mover_use;
      }
      // start the movement

      SetMoverState(ent, MOVER_1TO2, level.time);
      if (trType != TR_LINEAR_STOP) // allow for
                                    // acceleration/decceleration
      {
        ent->s.pos.trDuration = 1000.0 * dist / (speed / 2.0);
        ent->s.pos.trType     = static_cast<trType_t>(trType);
      }
      ent->reached = NULL;

      if (turntotarget && !pPathCorner) {
        duration = ent->s.pos.trDuration;
        VectorCopy(target->s.angles, angles);

        for (i = 0; i < 3; i++) {
          diff[i] = AngleDifference(angles[i], ent->s.angles[i]);
          while (diff[i] > 180)
            diff[i] -= 360;
          while (diff[i] < -180)
            diff[i] += 360;
        }
        VectorCopy(ent->s.angles, ent->s.apos.trBase);
        if (duration) {
          VectorScale(diff, 1000.0 / (float)duration, ent->s.apos.trDelta);
        } else {
          VectorClear(ent->s.apos.trDelta);
        }
        ent->s.apos.trDuration = duration;
        ent->s.apos.trTime     = level.time;
        ent->s.apos.trType     = TR_LINEAR_STOP;
        if (trType != TR_LINEAR_STOP) // allow for
                                      // acceleration/decceleration
        {
          ent->s.pos.trDuration = 1000.0 * dist / (speed / 2.0);
          ent->s.pos.trType     = static_cast<trType_t>(trType);
        }
      }

    } else {
      // calculate the trajectory
      ent->s.pos.trType = TR_LINEAR_STOP;
      ent->s.pos.trTime = level.time;
      VectorCopy(ent->r.currentOrigin, ent->s.pos.trBase);
      dist = VectorNormalize(vec);
      VectorScale(vec, speed, ent->s.pos.trDelta);
      ent->s.pos.trDuration = 1000 * (dist / speed);

      if (turntotarget && !pPathCorner) {
        duration = ent->s.pos.trDuration;
        VectorCopy(target->s.angles, angles);

        for (i = 0; i < 3; i++) {
          diff[i] = AngleDifference(angles[i], ent->s.angles[i]);
          while (diff[i] > 180)
            diff[i] -= 360;
          while (diff[i] < -180)
            diff[i] += 360;
        }
        VectorCopy(ent->s.angles, ent->s.apos.trBase);
        if (duration) {
          VectorScale(diff, 1000.0 / (float)duration, ent->s.apos.trDelta);
        } else {
          VectorClear(ent->s.apos.trDelta);
        }
        ent->s.apos.trDuration = duration;
        ent->s.apos.trTime     = level.time;
        ent->s.apos.trType     = TR_LINEAR_STOP;
      }
    }

    if (!wait) {
      // round the duration to the next 50ms
      if (ent->s.pos.trDuration % 50) {
        float frac;

        frac =
          (float)(((ent->s.pos.trDuration / 50) * 50 + 50) - ent->s.pos.trDuration) / (float)(ent->s.pos.trDuration);
        if (frac < 1) {
          VectorScale(ent->s.pos.trDelta, 1.0 / (1.0 + frac), ent->s.pos.trDelta);
          ent->s.pos.trDuration = (ent->s.pos.trDuration / 50) * 50 + 50;
        }
      }

      // set the goto flag, so we can keep processing
      // the move until we reach the destination
      ent->scriptStatus.scriptFlags |= SCFL_GOING_TO_MARKER;
      return qtrue; // continue to next command
    }
  }

  BG_EvaluateTrajectory(&ent->s.pos, level.time, ent->r.currentOrigin, qfalse, ent->s.effect2Time);
  BG_EvaluateTrajectory(&ent->s.apos, level.time, ent->r.currentAngles, qtrue, ent->s.effect2Time);
  script_linkentity(ent);

  return qfalse;
}

/*
=================
G_ScriptAction_Wait

  syntax:	wait <duration>
            wait random <min> <max>
=================
*/
qboolean G_ScriptAction_Wait(gentity_t *ent, const char *params) {
  const char *token;
  int duration;

  // get the duration
  token = COM_ParseExt(&params, qfalse);
  if (!*token) {
    G_Error("G_Scripting: wait must have a duration\n");
  }

  // Gordon: adding random wait ability
  if (!Q_stricmp(token, "random")) {
    int min, max;

    token = COM_ParseExt(&params, qfalse);
    if (!*token) {
      G_Error("G_Scripting: wait random must have a "
              "min duration\n");
    }
    min = Q_atoi(token);

    token = COM_ParseExt(&params, qfalse);
    if (!*token) {
      G_Error("G_Scripting: wait random must have a "
              "max duration\n");
    }
    max = Q_atoi(token);

    // get as close as possible to sv_fps 20 intervals for compatibility
    if (sv_fps.integer > 20) {
      min = min + DEFAULT_SV_FRAMETIME - (min % DEFAULT_SV_FRAMETIME) - level.frameTime;
      max = max + DEFAULT_SV_FRAMETIME - (max % DEFAULT_SV_FRAMETIME) - level.frameTime;
    }

    if (ent->scriptStatus.scriptStackChangeTime + min > level.time) {
      return qfalse;
    }

    if (ent->scriptStatus.scriptStackChangeTime + max < level.time) {
      return qtrue;
    }

    return !(rand() % (int)((max - min) * 0.02f)) ? qtrue : qfalse;
  }

  duration = Q_atoi(token);

  // get as close as possible to sv_fps 20 intervals for compatibility
  if (sv_fps.integer > 20) {
    duration = duration + DEFAULT_SV_FRAMETIME - (duration % DEFAULT_SV_FRAMETIME) - level.frameTime;
  }

  return (ent->scriptStatus.scriptStackChangeTime + duration < level.time) ? qtrue : qfalse;
}

/*
=================
G_ScriptAction_Trigger

  syntax: trigger <aiName/scriptName> <trigger>

  Calls the specified trigger for the given ai character or script entity
=================
*/
qboolean G_ScriptAction_Trigger(gentity_t *ent, const char *params) {
  gentity_t *trent;
  const char *pString, *token;
  char name[MAX_QPATH], trigger[MAX_QPATH];
  int oldId, i;
  qboolean terminate, found;

  // get the cast name
  pString = params;
  token   = COM_ParseExt(&pString, qfalse);
  Q_strncpyz(name, token, sizeof(name));
  if (!*name) {
    G_Error("G_Scripting: trigger must have a name and an "
            "identifier: %s\n",
            params);
  }

  token = COM_ParseExt(&pString, qfalse);
  Q_strncpyz(trigger, token, sizeof(trigger));
  if (!*trigger) {
    G_Error("G_Scripting: trigger must have a name and an "
            "identifier: %s\n",
            params);
  }

  if (!Q_stricmp(name, "self")) {
    trent = ent;
    oldId = trent->scriptStatus.scriptId;
    G_Script_ScriptEvent(trent, "trigger", trigger);
    // if the script changed, return false so we don't muck with
    // it's variables
    return ((trent != ent) || (oldId == trent->scriptStatus.scriptId)) ? qtrue : qfalse;
  } else if (!Q_stricmp(name, "global")) {
    terminate = qfalse;
    found     = qfalse;
    // for all entities/bots with this scriptName
    trent = g_entities;
    for (i = 0; i < level.num_entities; i++, trent++) {
      if (!trent->inuse) {
        continue;
      }
      if (!trent->scriptName) {
        continue;
      }
      if (!trent->scriptName[0]) {
        continue;
      }
      found = qtrue;
      if (!(trent->r.svFlags & SVF_BOT)) {
        oldId = trent->scriptStatus.scriptId;
        G_Script_ScriptEvent(trent, "trigger", trigger);
        // if the script changed, return false
        // so we don't muck with it's variables
        if ((trent == ent) && (oldId != trent->scriptStatus.scriptId)) {
          terminate = qtrue;
        }
      }
    }
    //
    if (terminate) {
      return qfalse;
    }
    if (found) {
      return qtrue;
    }
  } else if (!Q_stricmp(name, "player")) {
    for (i = 0; i < MAX_CLIENTS; i++) {
      if (level.clients[i].pers.connected != CON_CONNECTED) {
        continue;
      }
      G_Script_ScriptEvent(&g_entities[i], "trigger", trigger);
    }
    return qtrue; // always true, as players aren't always there
  } else if (!Q_stricmp(name, "activator")) {
    return qtrue; // always true, as players aren't always there
  } else {
    terminate = qfalse;
    found     = qfalse;
    // for all entities/bots with this scriptName
    trent = G_Find(NULL, FOFS(scriptName), name);
    while (trent) {
      found = qtrue;
      if (!(trent->r.svFlags & SVF_BOT)) {
        oldId = trent->scriptStatus.scriptId;
        G_Script_ScriptEvent(trent, "trigger", trigger);
        // if the script changed, return false
        // so we don't muck with it's variables
        if ((trent == ent) && (oldId != trent->scriptStatus.scriptId)) {
          terminate = qtrue;
        }
      }
      trent = G_Find(trent, FOFS(scriptName), name);
    }
    //
    if (terminate) {
      return qfalse;
    }
    if (found) {
      return qtrue;
    }
  }

  //	G_Error( "G_Scripting: trigger has unknown name: %s\n", name );
  G_Printf("G_Scripting: trigger has unknown name: %s\n", name);
  return qtrue; // shutup the compiler
}

/*
================
G_ScriptAction_PlaySound

  syntax: playsound <soundname OR scriptname> [LOOPING]

  Currently only allows playing on the VOICE channel, unless you use a sound
script.

  Use the optional LOOPING paramater to attach the sound to the entities looping
channel.
================
*/
qboolean G_ScriptAction_PlaySound(gentity_t *ent, const char *params) {
  const char *token;
  char sound[MAX_QPATH];
  qboolean looping   = qfalse;
  int volume         = 255;
  bool onlyActivator = false;

  if (!params) {
    G_Error("G_Scripting: syntax error\n\nplaysound <soundname "
            "OR scriptname>\n");
  }

  token = COM_ParseExt(&params, qfalse);
  Q_strncpyz(sound, token, sizeof(sound));

  token = COM_ParseExt(&params, qfalse);
  while (*token) {
    if (!Q_stricmp(token, "looping")) {
      looping = qtrue;
    } else if (!Q_stricmp(token, "volume")) {
      token  = COM_ParseExt(&params, qfalse);
      volume = Q_atoi(token);
      if (!volume) {
        volume = 255;
      }
    } else if (!Q_stricmp(token, "private")) {
      onlyActivator = true;
    }

    token = COM_ParseExt(&params, qfalse);
  }

  if (onlyActivator) {
    if (looping) {
      G_Error("G_ScriptAction_PlaySound: can't play looping private sound\n");
    }

    if (!ent->activator) {
      G_Error("G_ScriptAction_PlaySound: no activator on playsound private\n");
      return qfalse;
    }

    gentity_t *noiseEnt =
      ETJump::soundEvent(ent->activator->r.currentOrigin, EV_GENERAL_CLIENT_SOUND_VOLUME, G_SoundIndex(sound));
    noiseEnt->s.onFireStart = volume >> 1;
    noiseEnt->s.teamNum     = ClientNum(ent->activator);
  } else if (!looping) {
    if (volume == 255) {
      G_AddEvent(ent, EV_GENERAL_SOUND, G_SoundIndex(sound));
    } else {
      G_AddEvent(ent, EV_GENERAL_SOUND_VOLUME, G_SoundIndex(sound));
      ent->s.onFireStart = volume >> 1;
    }
  } else {
    // looping channel
    ent->s.loopSound   = G_SoundIndex(sound);
    ent->s.onFireStart = volume >> 1;
  }

  return qtrue;
}

// START Mad Doc - TDF
/*
================
G_ScriptAction_FadeAllSounds

  syntax: fadeallsounds [UP/DOWN] time

  Fades all sounds up or down, going from the current level to max or zero in
'time' milliseconds

================
*/
qboolean G_ScriptAction_FadeAllSounds(gentity_t *ent, const char *params) {
  const char *token;
  qboolean up = qfalse;
  int time;

  if (!params) {
    G_Error("G_Scripting: usage: FadeAllSounds [up|down] time\n");
  }

  token = COM_ParseExt(&params, qfalse);

  if (!Q_stricmp(token, "up")) {
    up = qtrue;
  } else if (!Q_stricmp(token, "down")) {
    up = qfalse;
  } else {
    G_Error("G_Scripting: FadeAllSounds found '%s' when "
            "expecting [up|down]\n",
            token);
  }

  token = COM_ParseExt(&params, qfalse);

  time = Q_atoi(token);
  if (!time) {
    G_Error("G_Scripting: FadeAllSounds found '%s' when "
            "expecting 'time'\n",
            token);
  }

  trap_SendServerCommand(-1, va("snd_fade %f %d %i", (up) ? 1.0 : 0.0, time, (up) ? 0 : 1));

  return qtrue;
}

// GS Copied in code from old source for mu_start, mu_play & mu_stop
/*
==================
AICast_ScriptAction_MusicStart

==================
*/
qboolean G_ScriptAction_MusicStart(gentity_t *ent, const char *params) {
  const char *token;
  char cvarName[MAX_QPATH];
  int fadeupTime = 0;

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: syntax: mu_start <musicfile> "
            "<fadeuptime>");
  }
  Q_strncpyz(cvarName, token, sizeof(cvarName));

  token = COM_ParseExt(&params, qfalse);
  if (token[0]) {
    fadeupTime = Q_atoi(token);
  }

  trap_SendServerCommand(-1, va("mu_start %s %d", cvarName, fadeupTime));

  return qtrue;
}

/*
==================
AICast_ScriptAction_MusicPlay

==================
*/
qboolean G_ScriptAction_MusicPlay(gentity_t *ent, const char *params) {
  const char *token;
  char cvarName[MAX_QPATH];
  int fadeupTime = 0;

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: syntax: mu_play <musicfile> [fadeup "
            "time]");
  }
  Q_strncpyz(cvarName, token, sizeof(cvarName));

  trap_SendServerCommand(-1, va("mu_play %s %d", cvarName, fadeupTime));

  return qtrue;
}

/*
==================
AICast_ScriptAction_MusicStop
==================
*/
qboolean G_ScriptAction_MusicStop(gentity_t *ent, const char *params) {
  const char *token;
  int fadeoutTime = 0;

  token = COM_ParseExt(&params, qfalse);
  if (token[0]) {
    fadeoutTime = Q_atoi(token);
  }

  trap_SendServerCommand(-1, va("mu_stop %i\n", fadeoutTime));

  return qtrue;
}

/*
==================
G_ScriptAction_MusicQueue
==================
*/
qboolean G_ScriptAction_MusicQueue(gentity_t *ent, const char *params) {
  const char *token;
  char cvarName[MAX_QPATH];

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: syntax: mu_queue <musicfile>");
  }
  Q_strncpyz(cvarName, token, sizeof(cvarName));

  trap_SetConfigstring(CS_MUSIC_QUEUE, cvarName);

  return qtrue;
}

/*
==================
G_ScriptAction_MusicFade
==================
*/
qboolean G_ScriptAction_MusicFade(gentity_t *ent, const char *params) {
  const char *token;
  int fadeoutTime = 0;
  float targetVol = 0.0;

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: syntax: mu_fade <target volume "
            "0.0-1.0> <fadeout time>");
  }
  targetVol = Q_atof(token);
  if (targetVol < 0 || targetVol >= 1) {
    G_Error("G_Scripting: syntax: mu_fade <target volume "
            "0.0-1.0> <fadeout time>");
  }

  token = COM_ParseExt(&params, qfalse);
  if (!token[0] || token[0] < '0' || token[0] > '9') {
    G_Error("G_Scripting: syntax: mu_fade <target volume "
            "0.0-1.0> <fadeout time>");
  }
  fadeoutTime = Q_atoi(token);

  trap_SendServerCommand(-1, va("mu_fade %f %i\n", targetVol, fadeoutTime));

  return qtrue;
}

/*
=================
G_ScriptAction_PlayAnim

  syntax: playanim <startframe> <endframe> [looping <FOREVER/duration>] [rate
<FPS>]

  NOTE: all source animations must be at 20fps
=================
*/
qboolean G_ScriptAction_PlayAnim(gentity_t *ent, const char *params) {
  const char *pString, *token;
  char tokens[2][MAX_QPATH];
  int i;
  // TTimo might be used uninitialized
  int endtime      = 0;
  qboolean looping = qfalse, forever = qfalse;
  int startframe, endframe, idealframe;
  int rate = 20;

  if ((ent->scriptStatus.scriptFlags & SCFL_ANIMATING) && (ent->scriptStatus.scriptStackChangeTime == level.time)) {
    // this is a new call, so cancel the previous animation
    ent->scriptStatus.scriptFlags &= ~SCFL_ANIMATING;
  }

  pString = params;

  for (i = 0; i < 2; i++) {
    token = COM_ParseExt(&pString, qfalse);

    if (!token || !token[0]) {
      G_Printf("G_Scripting: syntax error\n\nplayanim <startframe> <endframe> "
               "[LOOPING <duration>]\n");
      return qtrue;
    } else {
      Q_strncpyz(tokens[i], token, sizeof(tokens[i]));
    }
  }

  startframe = Q_atoi(tokens[0]);
  endframe   = Q_atoi(tokens[1]);

  // check for optional parameters
  token = COM_ParseExt(&pString, qfalse);
  if (token[0]) {
    if (!Q_stricmp(token, "looping")) {
      looping = qtrue;

      token = COM_ParseExt(&pString, qfalse);
      if (!token || !token[0]) {
        G_Printf("G_Scripting: syntax error\n\nplayanim <startframe> "
                 "<endframe> [LOOPING <duration>]\n");
        return qtrue;
      }

      if (!Q_stricmp(token, "untilreachmarker")) {
        if (level.time < ent->s.pos.trTime + ent->s.pos.trDuration) {
          endtime = level.time + 100;
        } else {
          endtime = 0;
        }
      } else if (!Q_stricmp(token, "forever")) {
        ent->scriptStatus.animatingParams  = params;
        ent->scriptStatus.scriptFlags     |= SCFL_ANIMATING;
        // we don't care when it ends, since we are going forever!
        endtime = level.time + 100;
        forever = qtrue;
      } else {
        endtime = ent->scriptStatus.scriptStackChangeTime + Q_atoi(token);
      }

      token = COM_ParseExt(&pString, qfalse);
    }

    if (token[0] && !Q_stricmp(token, "rate")) {
      token = COM_ParseExt(&pString, qfalse);
      if (!token[0]) {
        G_Error("G_Scripting: playanim has RATE parameter without an actual "
                "rate specified");
      }

      rate = Q_atoi(token);

      // ensure we don't div by 0 for idealFrame below
      if (rate <= 0 || rate > 1000) {
        rate = 20;
        G_Printf("G_ScriptAction_PlayAnim: rate out of range (1 - 1000), "
                 "setting default 20\n");
      }
    }

    if (!looping) {
      endtime = ent->scriptStatus.scriptStackChangeTime + ((endframe - startframe) * (1000 / 20));
    }
  }

  idealframe =
    startframe + static_cast<int>(std::floor(static_cast<float>(level.time - ent->scriptStatus.scriptStackChangeTime) /
                                             (1000.0 / static_cast<float>(rate))));

  if (looping) {
    ent->s.frame = startframe + (idealframe - startframe) % (endframe - startframe);
  } else {
    if (idealframe > endframe) {
      ent->s.frame = endframe;
    } else {
      ent->s.frame = idealframe;
    }
  }

  if (forever) {
    return qtrue; // continue to the next command
  }

  return (endtime <= level.time) ? qtrue : qfalse;
}

/*
=================
G_ScriptAction_AlertEntity

  syntax: alertentity <targetname>

 Arnout: modified to target multiple entities with the same targetname
=================
*/
qboolean G_ScriptAction_AlertEntity(gentity_t *ent, const char *params) {
  gentity_t *alertent    = NULL;
  qboolean foundalertent = qfalse;
  int hash;

  if (!params || !*params) {
    G_Error("G_Scripting: alertentity without targetname\n");
  }
  hash = BG_StringHashValue(params);

  // find this targetname
  while (1) {
    alertent = G_FindByTargetnameFast(alertent, params, hash);
    if (!alertent) {
      if (!foundalertent) {
        G_Error("G_Scripting: alertentity cannot "
                "find targetname \"%s\"\n",
                params);
      } else {
        break;
      }
    }

    foundalertent = qtrue;

    if (alertent->client) {
      // call this entity's AlertEntity function
      if (!alertent->AIScript_AlertEntity) {
        G_Error("G_Scripting: alertentity \"%s\" "
                "(classname = %s) doesn't have "
                "an \"AIScript_AlertEntity\" "
                "function\n",
                params, alertent->classname);
      }
      alertent->AIScript_AlertEntity(alertent);
    } else {
      if (!alertent->use) {
        G_Error("G_Scripting: alertentity \"%s\" "
                "(classname = %s) doesn't have "
                "a \"use\" function\n",
                params, alertent->classname);
      }
      G_UseEntity(alertent, NULL, NULL);
    }
  }

  return qtrue;
}

/*
=================
G_ScriptAction_ToggleSpeaker

  syntax: togglespeaker <targetname>
=================
*/
qboolean G_ScriptAction_ToggleSpeaker(gentity_t *ent, const char *params) {
  int i;
  long hash;
  gentity_t *tent;
  bg_speaker_t *speaker;

  if (!params || !*params) {
    G_Error("G_Scripting: togglespeaker without targetname\n");
  }

  hash = BG_StringHashValue(params);

  // find this targetname
  for (i = 0; i < BG_NumScriptSpeakers(); i++) {
    speaker = BG_GetScriptSpeaker(i);

    if (hash != speaker->targetnamehash && Q_stricmp(params, speaker->targetname)) {
      continue;
    }

    tent                    = G_TempEntity(speaker->origin, EV_ALERT_SPEAKER);
    tent->r.svFlags         = SVF_BROADCAST;
    tent->s.otherEntityNum  = i;
    tent->s.otherEntityNum2 = 0;
  }

  return qtrue;
}

/*
=================
G_ScriptAction_DisableSpeaker

  syntax: disablespeaker <targetname>
=================
*/
qboolean G_ScriptAction_DisableSpeaker(gentity_t *ent, const char *params) {
  int i;
  long hash;
  gentity_t *tent;
  bg_speaker_t *speaker;

  if (!params || !*params) {
    G_Error("G_Scripting: disablespeaker without targetname\n");
  }

  hash = BG_StringHashValue(params);

  // find this targetname
  for (i = 0; i < BG_NumScriptSpeakers(); i++) {
    speaker = BG_GetScriptSpeaker(i);

    if (hash != speaker->targetnamehash && Q_stricmp(params, speaker->targetname)) {
      continue;
    }

    tent                    = G_TempEntity(speaker->origin, EV_ALERT_SPEAKER);
    tent->r.svFlags         = SVF_BROADCAST;
    tent->s.otherEntityNum  = i;
    tent->s.otherEntityNum2 = 1;
  }

  return qtrue;
}

/*
=================
G_ScriptAction_EnableSpeaker

  syntax: enablespeaker <targetname>
=================
*/
qboolean G_ScriptAction_EnableSpeaker(gentity_t *ent, const char *params) {
  int i;
  long hash;
  gentity_t *tent;
  bg_speaker_t *speaker;

  if (!params || !*params) {
    G_Error("G_Scripting: enablespeaker without targetname\n");
  }

  hash = BG_StringHashValue(params);

  // find this targetname
  for (i = 0; i < BG_NumScriptSpeakers(); i++) {
    speaker = BG_GetScriptSpeaker(i);

    if (hash != speaker->targetnamehash && Q_stricmp(params, speaker->targetname)) {
      continue;
    }

    tent                    = G_TempEntity(speaker->origin, EV_ALERT_SPEAKER);
    tent->r.svFlags         = SVF_BROADCAST;
    tent->s.otherEntityNum  = i;
    tent->s.otherEntityNum2 = 2;
  }

  return qtrue;
}

/*
=================
G_ScriptAction_Accum

  syntax: accum <buffer_index> <command> <paramater...>

  Commands:

    accum <n> inc <m>
    accum <n> abort_if_less_than <m>
    accum <n> abort_if_greater_than <m>
    accum <n> abort_if_not_equal <m>
    accum <n> abort_if_equal <m>
    accum <n> set <m>
    accum <n> random <m>
    accum <n> bitset <m>
    accum <n> bitreset <m>
    accum <n> abort_if_bitset <m>
    accum <n> abort_if_not_bitset <m>

// Gordon: added (12/06/02)
    accum <n> trigger_if_equal <m> <s> <t>

// Gordon: added (12/06/02)
    accum <n> wait_while_equal <m>
=================
*/

qboolean G_ScriptAction_Accum(gentity_t *ent, const char *params) {
  const char *pString, *token;
  char lastToken[MAX_QPATH], name[MAX_QPATH];
  int bufferIndex;
  qboolean terminate, found;

  pString = params;

  token = COM_ParseExt(&pString, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: accum without a buffer index\n");
  }

  bufferIndex = Q_atoi(token);
  if (bufferIndex >= MAX_SCRIPT_ACCUM_BUFFERS) {
    G_Error("G_Scripting: accum buffer is outside range (0 - %i)\n", MAX_SCRIPT_ACCUM_BUFFERS);
  }

  token = COM_ParseExt(&pString, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: accum without a command\n");
  }

  Q_strncpyz(lastToken, token, sizeof(lastToken));
  token = COM_ParseExt(&pString, qfalse);

  if (!Q_stricmp(lastToken, "inc")) {
    if (!token[0]) {
      G_Error("Scripting: accum %s requires a parameter\n", lastToken);
    }

    ent->scriptAccumBuffer[bufferIndex] += Q_atoi(token);
  } else if (!Q_stricmp(lastToken, "abort_if_less_than")) {
    if (!token[0]) {
      G_Error("Scripting: accum %s requires a parameter\n", lastToken);
    }

    if (ent->scriptAccumBuffer[bufferIndex] < Q_atoi(token)) {
      // abort the current script
      ent->scriptStatus.scriptStackHead = ent->scriptEvents[ent->scriptStatus.scriptEventIndex].stack.numItems;
    }
  } else if (!Q_stricmp(lastToken, "abort_if_greater_than")) {
    if (!token[0]) {
      G_Error("Scripting: accum %s requires a parameter\n", lastToken);
    }

    if (ent->scriptAccumBuffer[bufferIndex] > Q_atoi(token)) {
      // abort the current script
      ent->scriptStatus.scriptStackHead = ent->scriptEvents[ent->scriptStatus.scriptEventIndex].stack.numItems;
    }
  } else if (!Q_stricmp(lastToken, "abort_if_not_equal") || !Q_stricmp(lastToken, "abort_if_not_equals")) {
    if (!token[0]) {
      G_Error("Scripting: accum %s requires a parameter\n", lastToken);
    }

    if (ent->scriptAccumBuffer[bufferIndex] != Q_atoi(token)) {
      // abort the current script
      ent->scriptStatus.scriptStackHead = ent->scriptEvents[ent->scriptStatus.scriptEventIndex].stack.numItems;
    }
  } else if (!Q_stricmp(lastToken, "abort_if_equal")) {
    if (!token[0]) {
      G_Error("Scripting: accum %s requires a parameter\n", lastToken);
    }

    if (ent->scriptAccumBuffer[bufferIndex] == Q_atoi(token)) {
      // abort the current script
      ent->scriptStatus.scriptStackHead = ent->scriptEvents[ent->scriptStatus.scriptEventIndex].stack.numItems;
    }
  } else if (!Q_stricmp(lastToken, "bitset")) {
    if (!token[0]) {
      G_Error("Scripting: accum %s requires a parameter\n", lastToken);
    }

    ent->scriptAccumBuffer[bufferIndex] |= (1 << Q_atoi(token));
  } else if (!Q_stricmp(lastToken, "bitreset")) {
    if (!token[0]) {
      G_Error("Scripting: accum %s requires a parameter\n", lastToken);
    }

    ent->scriptAccumBuffer[bufferIndex] &= ~(1 << Q_atoi(token));
  } else if (!Q_stricmp(lastToken, "abort_if_bitset")) {
    if (!token[0]) {
      G_Error("Scripting: accum %s requires a parameter\n", lastToken);
    }

    if (ent->scriptAccumBuffer[bufferIndex] & (1 << Q_atoi(token))) {
      // abort the current script
      ent->scriptStatus.scriptStackHead = ent->scriptEvents[ent->scriptStatus.scriptEventIndex].stack.numItems;
    }
  } else if (!Q_stricmp(lastToken, "abort_if_not_bitset")) {
    if (!token[0]) {
      G_Error("Scripting: accum %s requires a parameter\n", lastToken);
    }

    if (!(ent->scriptAccumBuffer[bufferIndex] & (1 << Q_atoi(token)))) {
      // abort the current script
      ent->scriptStatus.scriptStackHead = ent->scriptEvents[ent->scriptStatus.scriptEventIndex].stack.numItems;
    }
  } else if (!Q_stricmp(lastToken, "set")) {
    if (!token[0]) {
      G_Error("Scripting: accum %s requires a parameter\n", lastToken);
    }

    ent->scriptAccumBuffer[bufferIndex] = Q_atoi(token);
  } else if (!Q_stricmp(lastToken, "random")) {
    if (!token[0]) {
      G_Error("Scripting: accum %s requires a parameter\n", lastToken);
    }

    const int randomValue = Q_atoi(token);

    if (randomValue == 0) {
      G_Error("G_ScriptAction_Accum: random requires a non-zero value\n");
    }

    ent->scriptAccumBuffer[bufferIndex] = rand() % randomValue;
  } else if (!Q_stricmp(lastToken, "trigger_if_equal")) {
    if (!token[0]) {
      G_Error("Scripting: accum %s requires a parameter\n", lastToken);
    }

    if (ent->scriptAccumBuffer[bufferIndex] == Q_atoi(token)) {
      gentity_t *trent;
      int oldId;

      token = COM_ParseExt(&pString, qfalse);
      Q_strncpyz(lastToken, token, sizeof(lastToken));

      if (!*lastToken) {
        G_Error("G_Scripting: trigger must have a name and an identifier: %s\n", params);
      }

      token = COM_ParseExt(&pString, qfalse);
      Q_strncpyz(name, token, sizeof(name));

      if (!*name) {
        G_Error("G_Scripting: trigger must have a name and an identifier: %s\n", params);
      }

      terminate = qfalse;
      found     = qfalse;
      // for all entities/bots with this scriptName
      trent = G_Find(nullptr, FOFS(scriptName), lastToken);

      while (trent) {
        found = qtrue;
        oldId = trent->scriptStatus.scriptId;
        G_Script_ScriptEvent(trent, "trigger", name);

        // if the script changed, return false,
        // so we don't muck with its variables
        if ((trent == ent) && (oldId != trent->scriptStatus.scriptId)) {
          terminate = qtrue;
        }

        trent = G_Find(trent, FOFS(scriptName), lastToken);
      }

      if (terminate) {
        return qfalse;
      }

      if (found) {
        return qtrue;
      }

      G_Printf("G_Scripting: trigger has unknown name: %s\n", name);
      return qtrue;
    }
  } else if (!Q_stricmp(lastToken, "wait_while_equal")) {
    if (!token[0]) {
      G_Error("Scripting: accum %s requires a parameter\n", lastToken);
    }

    if (ent->scriptAccumBuffer[bufferIndex] == Q_atoi(token)) {
      return qfalse;
    }
  } else if (!Q_stricmp(lastToken, "set_to_dynamitecount")) {
  } else {
    G_Error("Scripting: accum %s: unknown command\n", params);
  }

  return qtrue;
}

/*
=================
G_ScriptAction_GlobalAccum

  syntax: globalAccum <buffer_index> <command> <paramater...>

  Commands:

    globalAccum <n> inc <m>
    globalAccum <n> abort_if_less_than <m>
    globalAccum <n> abort_if_greater_than <m>
    globalAccum <n> abort_if_not_equal <m>
    globalAccum <n> abort_if_equal <m>
    globalAccum <n> set <m>
    globalAccum <n> random <m>
    globalAccum <n> bitset <m>
    globalAccum <n> bitreset <m>
    globalAccum <n> abort_if_bitset <m>
    globalAccum <n> abort_if_not_bitset <m>

// Gordon: added (12/06/02)
    globalAccum <n> trigger_if_equal <m> <s> <t>

// Gordon: added (12/06/02)
    globalAccum <n> wait_while_equal <m>
=================
*/
qboolean G_ScriptAction_GlobalAccum(gentity_t *ent, const char *params) {
  const char *pString, *token;
  char lastToken[MAX_QPATH], name[MAX_QPATH];
  int bufferIndex;
  qboolean terminate, found;

  pString = params;

  token = COM_ParseExt(&pString, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: accum without a buffer index\n");
  }

  bufferIndex = Q_atoi(token);
  if (bufferIndex >= MAX_SCRIPT_ACCUM_BUFFERS) {
    G_Error("G_Scripting: accum buffer is outside range (0 - %i)\n", MAX_SCRIPT_ACCUM_BUFFERS);
  }

  token = COM_ParseExt(&pString, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: accum without a command\n");
  }

  Q_strncpyz(lastToken, token, sizeof(lastToken));
  token = COM_ParseExt(&pString, qfalse);

  if (!Q_stricmp(lastToken, "inc")) {
    if (!token[0]) {
      G_Error("Scripting: accum %s requires a parameter\n", lastToken);
    }

    level.globalAccumBuffer[bufferIndex] += Q_atoi(token);
  } else if (!Q_stricmp(lastToken, "abort_if_less_than")) {
    if (!token[0]) {
      G_Error("Scripting: accum %s requires a parameter\n", lastToken);
    }

    if (level.globalAccumBuffer[bufferIndex] < Q_atoi(token)) {
      // abort the current script
      ent->scriptStatus.scriptStackHead = ent->scriptEvents[ent->scriptStatus.scriptEventIndex].stack.numItems;
    }
  } else if (!Q_stricmp(lastToken, "abort_if_greater_than")) {
    if (!token[0]) {
      G_Error("Scripting: accum %s requires a parameter\n", lastToken);
    }

    if (level.globalAccumBuffer[bufferIndex] > Q_atoi(token)) {
      // abort the current script
      ent->scriptStatus.scriptStackHead = ent->scriptEvents[ent->scriptStatus.scriptEventIndex].stack.numItems;
    }
  } else if (!Q_stricmp(lastToken, "abort_if_not_equal") || !Q_stricmp(lastToken, "abort_if_not_equals")) {
    if (!token[0]) {
      G_Error("Scripting: accum %s requires a parameter\n", lastToken);
    }

    if (level.globalAccumBuffer[bufferIndex] != Q_atoi(token)) {
      // abort the current script
      ent->scriptStatus.scriptStackHead = ent->scriptEvents[ent->scriptStatus.scriptEventIndex].stack.numItems;
    }
  } else if (!Q_stricmp(lastToken, "abort_if_equal")) {
    if (!token[0]) {
      G_Error("Scripting: accum %s requires a parameter\n", lastToken);
    }

    if (level.globalAccumBuffer[bufferIndex] == Q_atoi(token)) {
      // abort the current script
      ent->scriptStatus.scriptStackHead = ent->scriptEvents[ent->scriptStatus.scriptEventIndex].stack.numItems;
    }
  } else if (!Q_stricmp(lastToken, "bitset")) {
    if (!token[0]) {
      G_Error("Scripting: accum %s requires a parameter\n", lastToken);
    }

    level.globalAccumBuffer[bufferIndex] |= (1 << Q_atoi(token));
  } else if (!Q_stricmp(lastToken, "bitreset")) {
    if (!token[0]) {
      G_Error("Scripting: accum %s requires a parameter\n", lastToken);
    }

    level.globalAccumBuffer[bufferIndex] &= ~(1 << Q_atoi(token));
  } else if (!Q_stricmp(lastToken, "abort_if_bitset")) {
    if (!token[0]) {
      G_Error("Scripting: accum %s requires a parameter\n", lastToken);
    }

    if (level.globalAccumBuffer[bufferIndex] & (1 << Q_atoi(token))) {
      // abort the current script
      ent->scriptStatus.scriptStackHead = ent->scriptEvents[ent->scriptStatus.scriptEventIndex].stack.numItems;
    }
  } else if (!Q_stricmp(lastToken, "abort_if_not_bitset")) {
    if (!token[0]) {
      G_Error("Scripting: accum %s requires a parameter\n", lastToken);
    }
    if (!(level.globalAccumBuffer[bufferIndex] & (1 << Q_atoi(token)))) {
      // abort the current script
      ent->scriptStatus.scriptStackHead = ent->scriptEvents[ent->scriptStatus.scriptEventIndex].stack.numItems;
    }
  } else if (!Q_stricmp(lastToken, "set")) {
    if (!token[0]) {
      G_Error("Scripting: accum %s requires a parameter\n", lastToken);
    }

    level.globalAccumBuffer[bufferIndex] = Q_atoi(token);
  } else if (!Q_stricmp(lastToken, "random")) {
    if (!token[0]) {
      G_Error("Scripting: accum %s requires a parameter\n", lastToken);
    }

    const int randomValue = Q_atoi(token);

    if (randomValue == 0) {
      G_Error("G_ScriptAction_GlobalAccum: random requires a non-zero value\n");
    }

    level.globalAccumBuffer[bufferIndex] = rand() % randomValue;
  } else if (!Q_stricmp(lastToken, "trigger_if_equal")) {
    if (!token[0]) {
      G_Error("Scripting: accum %s requires a parameter\n", lastToken);
    }

    if (level.globalAccumBuffer[bufferIndex] == Q_atoi(token)) {
      gentity_t *trent;
      int oldId;

      token = COM_ParseExt(&pString, qfalse);
      Q_strncpyz(lastToken, token, sizeof(lastToken));

      if (!*lastToken) {
        G_Error("G_Scripting: trigger must have a name and an identifier: %s\n", params);
      }

      token = COM_ParseExt(&pString, qfalse);
      Q_strncpyz(name, token, sizeof(name));

      if (!*name) {
        G_Error("G_Scripting: trigger must have a name and an identifier: %s\n", params);
      }

      terminate = qfalse;
      found     = qfalse;
      // for all entities/bots with this scriptName
      trent = G_Find(nullptr, FOFS(scriptName), lastToken);
      while (trent) {
        found = qtrue;
        oldId = trent->scriptStatus.scriptId;
        G_Script_ScriptEvent(trent, "trigger", name);

        // if the script changed, return false,
        // so we don't muck with its variables
        if ((trent == ent) && (oldId != trent->scriptStatus.scriptId)) {
          terminate = qtrue;
        }

        trent = G_Find(trent, FOFS(scriptName), lastToken);
      }
      //
      if (terminate) {
        return qfalse;
      }

      if (found) {
        return qtrue;
      }

      G_Printf("G_Scripting: trigger has unknown name: %s\n", name);
      return qtrue;
    }
  } else if (!Q_stricmp(lastToken, "wait_while_equal")) {
    if (!token[0]) {
      G_Error("Scripting: accum %s requires a parameter\n", lastToken);
    }

    if (level.globalAccumBuffer[bufferIndex] == Q_atoi(token)) {
      return qfalse;
    }
  } else {
    G_Error("Scripting: accum %s: unknown command\n", params);
  }

  return qtrue;
}

/*
=================
G_ScriptAction_Print

  syntax: print <text>

  Mostly for debugging purposes
=================
*/
qboolean G_ScriptAction_Print(gentity_t *ent, const char *params) {
  // Default to printing whole string
  const char *printThis = params;

  const char *pString, *token;
  int printLevel = 0;

  if (!params || !params[0]) {
    G_Error("G_Scripting: print requires some text\n");
  }

  // Start parsing at the beginning of the string
  pString = params;

  // See if the first parameter is a /N, where N is a number
  token = COM_ParseExt(&pString, qfalse);
  if (token && token[0] == '/') {
    // Get the integer version of the print debug level
    printLevel = Q_atoi(&(token[1]));

    // Just print what's left
    printThis = pString;
  }

  // Only print if our debug level is as high as the print level
  if (g_scriptDebugLevel.integer >= printLevel) {
    G_Printf("(G_Script) %s-> %s\n", ent->scriptName, printThis);
  }

  return qtrue;
}

/*
=================
G_ScriptAction_FaceAngles

  syntax: faceangles <pitch> <yaw> <roll> <duration/GOTOTIME> [ACCEL/DECCEL]

  The entity will face the given angles, taking <duration> to get their. If the
  GOTOTIME is given instead of a timed duration, the duration calculated from
the last gotomarker command will be used instead.
=================
*/
qboolean G_ScriptAction_FaceAngles(gentity_t *ent, const char *params) {
  const char *token;
  int duration, i;
  vec3_t diff;
  vec3_t angles;
  int trType = TR_LINEAR_STOP;

  if (!params || !params[0]) {
    G_Error("G_Scripting: syntax: faceangles <pitch> <yaw> <roll> "
            "<duration/GOTOTIME>\n");
  }

  if (ent->scriptStatus.scriptStackChangeTime == level.time) {
    for (i = 0; i < 3; i++) {
      token = COM_Parse(&params);
      if (!token || !token[0]) {
        G_Error("G_Scripting: syntax: faceangles "
                "<pitch> <yaw> <roll> "
                "<duration/GOTOTIME>\n");
      }
      angles[i] = Q_atof(token);
    }

    token = COM_Parse(&params);
    if (!token || !token[0]) {
      G_Error("G_Scripting: faceangles requires a "
              "<pitch> <yaw> <roll> "
              "<duration/GOTOTIME>\n");
    }
    if (!Q_stricmp(token, "gototime")) {
      duration = ent->s.pos.trDuration;
    } else {
      duration = Q_atoi(token);
    }

    token = COM_Parse(&params);
    if (token && token[0]) {
      if (!Q_stricmp(token, "accel")) {
        trType = TR_ACCELERATE;
      }
      if (!Q_stricmp(token, "deccel")) {
        trType = TR_DECCELERATE;
      }
    }

    for (i = 0; i < 3; i++) {
      diff[i] = AngleDifference(angles[i], ent->s.angles[i]);
      while (diff[i] > 180)
        diff[i] -= 360;
      while (diff[i] < -180)
        diff[i] += 360;
    }

    VectorCopy(ent->s.angles, ent->s.apos.trBase);
    if (duration) {
      VectorScale(diff, 1000.0 / (float)duration, ent->s.apos.trDelta);
    } else {
      VectorClear(ent->s.apos.trDelta);
    }
    ent->s.apos.trDuration = duration;
    ent->s.apos.trTime     = level.time;
    ent->s.apos.trType     = TR_LINEAR_STOP;

    if (trType != TR_LINEAR_STOP) // accel / deccel logic
    {                             // calc the speed from duration and start/end delta
      for (i = 0; i < 3; i++) {
        ent->s.apos.trDelta[i] = 2.0 * 1000.0 * diff[i] / (float)duration;
      }
      ent->s.apos.trType = static_cast<trType_t>(trType);
    }

  } else if (ent->s.apos.trTime + ent->s.apos.trDuration <= level.time) {
    // finished turning
    BG_EvaluateTrajectory(&ent->s.apos, ent->s.apos.trTime + ent->s.apos.trDuration, ent->s.angles, qtrue,
                          ent->s.effect2Time);
    VectorCopy(ent->s.angles, ent->s.apos.trBase);
    VectorCopy(ent->s.angles, ent->r.currentAngles);
    ent->s.apos.trTime     = level.time;
    ent->s.apos.trDuration = 0;
    ent->s.apos.trType     = TR_STATIONARY;
    VectorClear(ent->s.apos.trDelta);

    script_linkentity(ent);

    return qtrue;
  }

  BG_EvaluateTrajectory(&ent->s.apos, level.time, ent->r.currentAngles, qtrue, ent->s.effect2Time);
  script_linkentity(ent);

  return qfalse;
}

/*
===================
G_ScriptAction_ResetScript

    causes any currently running scripts to abort, in favour of the current
script
===================
*/
qboolean G_ScriptAction_ResetScript(gentity_t *ent, const char *params) {
  if (level.time == ent->scriptStatus.scriptStackChangeTime) {
    return qfalse;
  }

  return qtrue;
}

/*
===================
G_ScriptAction_TagConnect

    syntax: attachtotag <targetname/scriptname> <tagname>

    connect this entity onto the tag of another entity
===================
*/
qboolean G_ScriptAction_TagConnect(gentity_t *ent, const char *params) {
  const char *token;
  gentity_t *parent;

  token = COM_Parse(&params);
  if (!token[0]) {
    G_Error("G_ScriptAction_TagConnect: syntax: attachtotag "
            "<targetname> "
            "<tagname>\n");
  }

  parent = G_FindByTargetname(NULL, token);
  if (!parent) {
    parent = G_Find(NULL, FOFS(scriptName), token);
    if (!parent) {
      G_Error("G_ScriptAction_TagConnect: unable to "
              "find entity with "
              "targetname \"%s\"",
              token);
    }
  }

  token = COM_Parse(&params);
  if (!token[0]) {
    G_Error("G_ScriptAction_TagConnect: syntax: attachtotag "
            "<targetname> "
            "<tagname>\n");
  }

  ent->tagParent = parent;
  Q_strncpyz(ent->tagName, token, MAX_QPATH);

  G_ProcessTagConnect(ent, qtrue);

  // clear out the angles so it always starts out facing the tag
  // direction
  VectorClear(ent->s.angles);
  VectorCopy(ent->s.angles, ent->s.apos.trBase);
  ent->s.apos.trTime     = level.time;
  ent->s.apos.trDuration = 0;
  ent->s.apos.trType     = TR_STATIONARY;
  VectorClear(ent->s.apos.trDelta);

  return qtrue;
}

/*
====================
G_ScriptAction_Halt

  syntax: halt

  Stop moving.
====================
*/
qboolean G_ScriptAction_Halt(gentity_t *ent, const char *params) {
  if (level.time == ent->scriptStatus.scriptStackChangeTime) {
    ent->scriptStatus.scriptFlags &= ~SCFL_GOING_TO_MARKER;

    // stop the angles
    BG_EvaluateTrajectory(&ent->s.apos, level.time, ent->s.angles, qtrue, ent->s.effect2Time);
    VectorCopy(ent->s.angles, ent->s.apos.trBase);
    VectorCopy(ent->s.angles, ent->r.currentAngles);
    ent->s.apos.trTime     = level.time;
    ent->s.apos.trDuration = 0;
    ent->s.apos.trType     = TR_STATIONARY;
    VectorClear(ent->s.apos.trDelta);

    // stop moving
    BG_EvaluateTrajectory(&ent->s.pos, level.time, ent->s.origin, qfalse, ent->s.effect2Time);
    VectorCopy(ent->s.origin, ent->s.pos.trBase);
    VectorCopy(ent->s.origin, ent->r.currentOrigin);
    ent->s.pos.trTime     = level.time;
    ent->s.pos.trDuration = 0;
    ent->s.pos.trType     = TR_STATIONARY;
    VectorClear(ent->s.pos.trDelta);

    script_linkentity(ent);

    return qfalse; // kill any currently running script
  } else {
    return qtrue;
  }
}

/*
===================
G_ScriptAction_StopSound

  syntax: stopsound

  Stops any looping sounds for this entity.
===================
*/
qboolean G_ScriptAction_StopSound(gentity_t *ent, const char *params) {
  ent->s.loopSound = 0;
  return qtrue;
}

/*
=================
G_ScriptAction_EntityScriptName
=================
*/
qboolean G_ScriptAction_EntityScriptName(gentity_t *ent, const char *params) {
  trap_Cvar_Set("g_scriptName", params);
  return qtrue;
}

/*
=================
G_ScriptAction_AIScriptName
=================
*/
qboolean G_ScriptAction_AIScriptName(gentity_t *ent, const char *params) {
  return qtrue;
}

// -----------------------------------------------------------------------

/*
===================
G_ScriptAction_AxisRespawntime

  syntax: wm_axis_respawntime <seconds>
===================
*/
qboolean G_ScriptAction_AxisRespawntime(gentity_t *ent, const char *params) {
  const char *token;

  token = COM_Parse(&params);
  if (!token[0]) {
    G_Error("G_ScriptAction_AxisRespawntime: time parameter "
            "required\n");
  }

  if (g_userAxisRespawnTime.integer) {
    trap_Cvar_Set("g_redlimbotime", va("%i", g_userAxisRespawnTime.integer * 1000));
  } else {
    trap_Cvar_Set("g_redlimbotime", va("%s000", token));
  }

  return qtrue;
}

/*
===================
G_ScriptAction_AlliedRespawntime

  syntax: wm_allied_respawntime <seconds>
===================
*/
qboolean G_ScriptAction_AlliedRespawntime(gentity_t *ent, const char *params) {
  const char *token;

  token = COM_Parse(&params);
  if (!token[0]) {
    G_Error("G_ScriptAction_AlliedRespawntime: time parameter "
            "required\n");
  }

  if (g_userAlliedRespawnTime.integer) {
    trap_Cvar_Set("g_bluelimbotime", va("%i", g_userAlliedRespawnTime.integer * 1000));
  } else {
    trap_Cvar_Set("g_bluelimbotime", va("%s000", token));
  }

  return qtrue;
}

/*
===================
G_ScriptAction_NumberofObjectives

  syntax: wm_number_of_objectives <number>
===================
*/
qboolean G_ScriptAction_NumberofObjectives(gentity_t *ent, const char *params) {
  const char *token;
  char cs[MAX_STRING_CHARS];

  int num;

  token = COM_Parse(&params);
  if (!token[0]) {
    G_Error("G_ScriptAction_NumberofObjectives: number "
            "parameter required\n");
  }

  num = Q_atoi(token);
  if (num < 1 || num > MAX_OBJECTIVES) {
    G_Error("G_ScriptAction_NumberofObjectives: Invalid number "
            "of objectives\n");
  }

  trap_GetConfigstring(CS_MULTI_INFO, cs, sizeof(cs));

  Info_SetValueForKey(cs, "numobjectives", token);

  trap_SetConfigstring(CS_MULTI_INFO, cs);

  return qtrue;
}

/*
===================
G_ScriptAction_SetMainObjective

  syntax: wm_set_main_objective <objective_number> <team>
===================
*/
qboolean G_ScriptAction_SetMainObjective(gentity_t *ent, const char *params) {
  /*	const char *pString, *token;
      char	cs[MAX_STRING_CHARS];
      char*	parm;
      int		num, cs_obj;

      pString = params;
      token = COM_Parse(&pString);
      if (!token[0]) {
          G_Error( "G_ScriptAction_ObjectiveImage: number parameter
     required\n"
     );
      }

      num = Q_atoi( token );
      if ( num < 1 || num > MAX_OBJECTIVES ) {
          G_Error( "G_ScriptAction_ObjectiveImage: Invalid objective
     number\n"
     );
      }
      parm = va("%i", num);

      token = COM_Parse(&pString);
      if (!token[0]) {
          G_Error( "G_ScriptAction_ObjectiveImage: team parameter
     required\n" );
      }

      cs_obj = !Q_atoi(token) ? CS_MAIN_AXIS_OBJECTIVE :
     CS_MAIN_ALLIES_OBJECTIVE; trap_GetConfigstring( cs_obj, cs,
     sizeof(cs) );

      if ( Q_stricmp( cs , parm ) ) {
          trap_SetConfigstring( cs_obj, parm );
      }*/

  return qtrue;
}

/*
===================
G_ScriptAction_ObjectiveStatus

  syntax: wm_objective_status <objective_number> <team> <status>
===================
*/
qboolean G_ScriptAction_ObjectiveStatus(gentity_t *ent, const char *params) {
  const char *token;
  char cs[MAX_STRING_CHARS];
  const char *parm;

  int num;

  token = COM_Parse(&params);
  if (!token[0]) {
    G_Error("G_ScriptAction_ObjectiveImage: number parameter "
            "required\n");
  }

  num = Q_atoi(token);
  if (num < 1 || num > MAX_OBJECTIVES) {
    G_Error("G_ScriptAction_ObjectiveImage: Invalid objective "
            "number\n");
  }

  token = COM_Parse(&params);
  if (!token[0]) {
    G_Error("G_ScriptAction_ObjectiveImage: team parameter "
            "required\n");
  }
  parm = Q_atoi(token) == 0 ? "x" : "a";

  token = COM_Parse(&params);
  if (!token[0]) {
    G_Error("G_ScriptAction_ObjectiveImage: status parameter "
            "required\n");
  }

  if (Q_atoi(token) != 0 && Q_atoi(token) != 1 && Q_atoi(token) != 2) {
    G_Error("G_ScriptAction_ObjectiveImage: status parameter "
            "must be 0 "
            "(default), 1 (complete) or 2 (failed)\n");
  }

  trap_GetConfigstring(CS_MULTI_OBJECTIVE, cs, sizeof(cs));
  Info_SetValueForKey(cs, va("%s%i", parm, num), token);
  trap_SetConfigstring(CS_MULTI_OBJECTIVE, cs);

  return qtrue;
}

qboolean G_ScriptAction_SetDebugLevel(gentity_t *ent, const char *params) {
  const char *token;
  int debugLevel = 0;

  if (!params || !params[0]) {
    G_Error("G_ScriptAction_SetDebugLevel: requires integer "
            "level\n");
  }

  // Start parsing at the beginning of the string

  // See if the first parameter is a /N, where N is a number
  token = COM_ParseExt(&params, qfalse);
  if (token && token[0]) {
    // Get the integer version of the debug level
    debugLevel = Q_atoi(token);

    // Set the debug level
    trap_Cvar_Set("g_scriptDebugLevel", va("%i", debugLevel));
  }

  return qtrue;
}

qboolean G_ScriptAction_VoiceAnnounce(gentity_t *ent, const char *params) {
  const char *token;
  int num, sysmsg;

  if (g_gamestate.integer == GS_INTERMISSION) {
    return qtrue;
  }

  token = COM_Parse(&params);
  if (!token[0]) {
    G_Error("G_ScriptAction_VoiceAnnounce: team parameter "
            "required\n");
  }

  num = Q_atoi(token);
  if (num != 0 && num != 1) {
    G_Error("G_ScriptAction_VoiceAnnounce: Invalid team number\n");
  }

  token = COM_Parse(&params);
  if (!token[0]) {
    G_Error("G_ScriptAction_VoiceAnnounce: system message "
            "parameter required\n");
  }

  sysmsg = G_GetSysMessageNumber(token);
  if (sysmsg == -1) {
    G_Error("G_ScriptAction_VoiceAnnounce: invalid system "
            "message\n");
  }

  G_SendSystemMessage(static_cast<sysMsg_t>(sysmsg), !num ? TEAM_AXIS : TEAM_ALLIES);

  return qtrue;
}

/*
===================
G_ScriptAction_SetWinner

  syntax: wm_setwinner <team>

  team: 0==AXIS, 1==ALLIED
===================
*/
qboolean G_ScriptAction_SetWinner(gentity_t *ent, const char *params) {
  const char *token;
  char cs[MAX_STRING_CHARS];
  int num;

  if (g_gamestate.integer == GS_INTERMISSION) {
    return qtrue;
  }

  token = COM_Parse(&params);
  if (!token[0]) {
    G_Error("G_ScriptAction_SetWinner: number parameter "
            "required\n");
  }

  num = Q_atoi(token);
  if (num < -1 || num > 1) {
    G_Error("G_ScriptAction_SetWinner: Invalid team number\n");
  }

  trap_GetConfigstring(CS_MULTI_MAPWINNER, cs, sizeof(cs));

  Info_SetValueForKey(cs, "winner", token);

  trap_SetConfigstring(CS_MULTI_MAPWINNER, cs);

  return qtrue;
}

/*
===================
G_ScriptAction_SetDefendingTeam

  syntax: wm_set_objective_status <status>

  status: 0==axis, 1==allies

  NERVE - SMF - sets defending team for stopwatch mode
===================
*/
qboolean G_ScriptAction_SetDefendingTeam(gentity_t *ent, const char *params) {
  const char *token;
  char cs[MAX_STRING_CHARS];
  int num;

  if (g_gamestate.integer == GS_INTERMISSION) {
    return qtrue;
  }

  token = COM_Parse(&params);
  if (!token[0]) {
    G_Error("G_ScriptAction_SetDefendingTeam: number parameter "
            "required\n");
  }

  num = Q_atoi(token);
  if (num < 0 || num > 1) {
    G_Error("G_ScriptAction_SetDefendingTeam: Invalid team "
            "number\n");
  }

  trap_GetConfigstring(CS_MULTI_INFO, cs, sizeof(cs));

  Info_SetValueForKey(cs, "defender", token);

  trap_SetConfigstring(CS_MULTI_INFO, cs);

  return qtrue;
}

/*
===================
G_ScriptAction_AddTeamVoiceAnnounce

  syntax: wm_addteamvoiceannounce
===================
*/
qboolean G_ScriptAction_AddTeamVoiceAnnounce(gentity_t *ent, const char *params) {
  const char *token;
  int team, i, index;

  if (g_gamestate.integer != GS_PLAYING) {
    return qtrue;
  }

  token = COM_Parse(&params);
  if (!*token) {
    G_Error("G_ScriptAction_AddTeamVoiceAnnounce: team "
            "parameter required\n");
  }

  if (Q_atoi(token)) {
    team = 1;
  } else {
    team = 0;
  }

  token = COM_Parse(&params);
  if (!*token) {
    G_Error("G_ScriptAction_AddTeamVoiceAnnounce: sound "
            "parameter required\n");
  }

  index = G_SoundIndex(token);

  for (i = 0; i < MAX_COMMANDER_TEAM_SOUNDS; i++) {
    if (level.commanderSounds[team][i].index == index + 1) {
      return qtrue; // already exists
    }
  }

  for (i = 0; i < MAX_COMMANDER_TEAM_SOUNDS; i++) {
    if (!level.commanderSounds[team][i].index) {
      level.commanderSounds[team][i].index = index + 1;
      break;
    }
  }

  return qtrue;
}

qboolean G_ScriptAction_RemoveTeamVoiceAnnounce(gentity_t *ent, const char *params) {
  const char *token;
  int team;
  int index, i;

  token = COM_Parse(&params);
  if (!*token) {
    G_Error("G_ScriptAction_RemoveTeamVoiceAnnounce: team "
            "parameter required\n");
  }

  if (Q_atoi(token)) {
    team = 1;
  } else {
    team = 0;
  }

  token = COM_Parse(&params);
  if (!*token) {
    G_Error("G_ScriptAction_RemoveTeamVoiceAnnounce: sound "
            "parameter required\n");
  }

  index = G_SoundIndex(token);

  for (i = 0; i < MAX_COMMANDER_TEAM_SOUNDS; i++) {
    if (index + 1 == level.commanderSounds[team][i].index) {
      level.commanderSounds[team][i].index = 0;
    }
  }

  return qtrue;
}

/*
===================
G_ScriptAction_TeamVoiceAnnounce

  syntax: wm_teamvoiceannounce <team> <soundname>
===================
*/
qboolean G_ScriptAction_TeamVoiceAnnounce(gentity_t *ent, const char *params) {
  const char *token;
  team_t team;
  gentity_t *tent;

  if (g_gamestate.integer != GS_PLAYING) {
    return qtrue;
  }

  token = COM_Parse(&params);
  if (!*token) {
    G_Error("G_ScriptAction_TeamVoiceAnnounce: team parameter "
            "required\n");
  }

  if (Q_atoi(token)) {
    team = TEAM_ALLIES;
  } else {
    team = TEAM_AXIS;
  }

  token = COM_Parse(&params);
  if (!*token) {
    G_Error("G_ScriptAction_TeamVoiceAnnounce: sound parameter "
            "required\n");
  }

  tent              = G_TempEntity(vec3_origin, EV_GLOBAL_TEAM_SOUND);
  tent->s.teamNum   = team;
  tent->s.eventParm = G_SoundIndex(token);
  tent->r.svFlags   = SVF_BROADCAST;

  return qtrue;
}

/*
===================
G_ScriptAction_Announce

  syntax: wm_announce_icon <icon number> <"text to send to all clients">
===================
*/
qboolean G_ScriptAction_Announce_Icon(gentity_t *ent, const char *params) {
  const char *token;
  int iconnumber;

  if (g_gamestate.integer == GS_INTERMISSION) {
    return qtrue;
  }

  token = COM_Parse(&params);
  if (!*token) {
    G_Error("G_ScriptAction_Announce_Icon: icon index "
            "parameter required\n");
  }
  iconnumber = Q_atoi(token);
  if (iconnumber < 0 || iconnumber >= PM_NUM_TYPES) {
    G_Error("G_ScriptAction_Announce_Icon: icon index "
            "parameter out of range %i\n",
            iconnumber);
  }

  token = COM_Parse(&params);
  if (!*token) {
    G_Error("G_ScriptAction_Announce_Icon: statement parameter "
            "required\n");
  }

  trap_SendServerCommand(-1, va("cpmi %i \"%s\"", iconnumber, token));

  return qtrue;
}

/*
===================
G_ScriptAction_Announce

  syntax: wm_announce <"text to send to all clients">
===================
*/
qboolean G_ScriptAction_Announce(gentity_t *ent, const char *params) {
  const char *token;

  if (g_gamestate.integer == GS_INTERMISSION) {
    return qtrue;
  }

  token = COM_Parse(&params);
  if (!token[0]) {
    G_Error("G_ScriptAction_Announce: statement parameter "
            "required\n");
  }

  std::string str = token;
  auto activator  = ent->activator;
  if (activator && activator->client) {
    const std::string name = StringUtils::format("%s^7", activator->client->pers.netname);
    StringUtils::replaceAll(str, "%s", name);
  }

  Printer::popupAll(str);

  return qtrue;
}

/*
===================
G_ScriptAction_EndRound

  syntax: wm_endround <>
===================
*/

extern void LogExit(const char *string);

qboolean G_ScriptAction_EndRound(gentity_t *ent, const char *params) {
  return qfalse;
}

/*
===================
G_ScriptAction_SetRoundTimelimit

  syntax: wm_set_round_timelimit <number>
===================
*/
qboolean G_ScriptAction_SetRoundTimelimit(gentity_t *ent, const char *params) {
  trap_Cvar_Set("timelimit", 0);
  return qtrue;
}

/*
===================
G_ScriptAction_RemoveEntity

  syntax: remove
===================
*/
qboolean G_ScriptAction_RemoveEntity(gentity_t *ent, const char *params) {
  // keep track of removed bmodels for 'entitylist' cmd
  if (ent->model && ent->model[0] == '*') {
    level.numRemovedBModels++;
  }

  if (!Q_stricmp(ent->classname, "target_spawn_relay")) {
    ETJump::TargetSpawnRelay::invalidateSpawnRelayPointers(ent);
  }

  ent->think     = G_FreeEntity;
  ent->nextthink = level.time + FRAMETIME;

  return qtrue;
}

/*
===================
G_ScriptAction_SetDamagable
===================
*/
qboolean G_ScriptAction_SetDamagable(gentity_t *ent, const char *params) {
  gentity_t *target;
  const char *token;
  char name[MAX_QPATH], state[MAX_QPATH];
  qboolean canDamage;

  token = COM_ParseExt(&params, qfalse);
  Q_strncpyz(name, token, sizeof(name));
  if (!name[0]) {
    G_Error("G_Scripting: setdamagable must have a name and an "
            "state\n");
  }

  token = COM_ParseExt(&params, qfalse);
  Q_strncpyz(state, token, sizeof(state));
  if (!state[0]) {
    G_Error("G_Scripting: setdamagable must have a name and an "
            "state\n");
  }

  canDamage = Q_atoi(state) == 1 ? qtrue : qfalse;

  // look for entities
  target = &g_entities[MAX_CLIENTS - 1];
  target = G_FindByTargetname(target, name);
  while (target) {
    target->takedamage = canDamage;
    target             = G_FindByTargetname(target, name);
  }

  return qtrue;
}

/*
===================
G_ScriptAction_SetState

  syntax: remove
===================
*/
qboolean G_ScriptAction_SetState(gentity_t *ent, const char *params) {
  gentity_t *target;
  const char *token;
  char name[MAX_QPATH], state[MAX_QPATH];
  entState_t entState = STATE_DEFAULT;
  int hash;
  qboolean found = qfalse;

  // get the cast name
  token = COM_ParseExt(&params, qfalse);
  Q_strncpyz(name, token, sizeof(name));
  if (!*name) {
    G_Error("G_Scripting: setstate must have a name and an "
            "state\n");
  }

  token = COM_ParseExt(&params, qfalse);
  Q_strncpyz(state, token, sizeof(state));
  if (!state[0]) {
    G_Error("G_Scripting: setstate must have a name and an "
            "state\n");
  }

  if (!Q_stricmp(state, "default")) {
    entState = STATE_DEFAULT;
  } else if (!Q_stricmp(state, "invisible")) {
    entState = STATE_INVISIBLE;
  } else if (!Q_stricmp(state, "underconstruction")) {
    entState = STATE_UNDERCONSTRUCTION;
  } else {
    G_Error("G_Scripting: setstate with invalid state '%s'\n", state);
  }

  // look for an entities
  target = &g_entities[MAX_CLIENTS - 1];
  hash   = BG_StringHashValue(name);
  while (1) {
    target = G_FindByTargetnameFast(target, name, hash);

    if (!target) {
      if (!found) {
        G_Printf("^1Warning: setstate called "
                 "and no entities found\n");
      }
      break;
    }

    found = qtrue;

    G_SetEntState(target, entState);
  }

  return qtrue;
}

extern void Cmd_StartCamera_f(gentity_t *ent);
extern void Cmd_StopCamera_f(gentity_t *ent);

/*
===================
G_ScriptAction_StartCam

  syntax: startcam <camera filename> <black>
===================
*/
qboolean G_ScriptAction_StartCam(gentity_t *ent, const char *params) {
  const char *token;
  char camfile[256];

  if (!ent->client) {
    return qfalse;
  }

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_ScriptAction_StartCam: filename parameter "
            "required\n");
  }

  Q_strncpyz(camfile, token, sizeof(camfile));
  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_ScriptAction_StartCam: black parameter required\n");
  }

  Cmd_StartCamera_f(ent);

  // issue a start camera command to the client
  trap_SendServerCommand(ent - g_entities, va("startCam %s %d", camfile, (int)Q_atoi(token)));

  return qtrue;
}

/*
===================
G_ScriptAction_SetInitialCamera

  syntax: SetInitialCamera <camera filename> <black>
===================
*/
qboolean G_ScriptAction_SetInitialCamera(gentity_t *ent, const char *params) {
  const char *token;
  char camfile[256];

  if (!ent->client) {
    return qfalse;
  }

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_ScriptAction_SetInitialCamera: filename "
            "parameter required\n");
  }

  Q_strncpyz(camfile, token, sizeof(camfile));
  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_ScriptAction_SetInitialCamera: black parameter "
            "required\n");
  }

  //	Cmd_StartCamera_f( ent );

  // issue a start camera command to the client
  trap_SendServerCommand(ent - g_entities, va("SetInitialCamera %s %d", camfile, (int)Q_atoi(token)));

  return qtrue;
}

/*
===================
G_ScriptAction_StopCam

  syntax: stopcam
===================
*/
qboolean G_ScriptAction_StopCam(gentity_t *ent, const char *params) {
  if (!ent->client) {
    return qfalse;
  }

  trap_SendServerCommand(ent - g_entities, "stopCam");

  return qtrue;
}

/*
===================
G_ScriptAction_RepairMG42

  syntax: repairmg42 <target>
===================
*/
qboolean G_ScriptAction_RepairMG42(gentity_t *ent, const char *params) {
  gentity_t *target;
  const char *token;
  char name[MAX_QPATH];

  token = COM_ParseExt(&params, qfalse);
  Q_strncpyz(name, token, sizeof(name));
  if (!name[0]) {
    G_Error("G_Scripting: repairmg42 must have a target\n");
  }

  // look for entities
  for (target = &g_entities[MAX_CLIENTS - 1]; target; target = G_FindByTargetname(target, name)) {
    if (target->takedamage) {
      continue;
    }

    if (target->s.eType != ET_MG42_BARREL) {
      continue;
    }

    target->s.frame = 0;

    if (target->mg42BaseEnt > 0) {
      g_entities[target->mg42BaseEnt].health     = MG42_MULTIPLAYER_HEALTH;
      g_entities[target->mg42BaseEnt].takedamage = qtrue;
      target->health                             = 0;
    } else {
      target->health = MG42_MULTIPLAYER_HEALTH;
    }

    target->takedamage  = qtrue;
    target->s.eFlags   &= ~EF_SMOKING;
  }

  return qtrue;
}

/*
===================
G_ScriptAction_SetHQStatus

  syntax: sethqstatus <team> <status>
===================
*/
qboolean G_ScriptAction_SetHQStatus(gentity_t *ent, const char *params) {
  const char *token;
  team_t team;
  qboolean exists = qfalse;

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: sethqstatus must have a team\n");
  }

  team = static_cast<team_t>(Q_atoi(token));

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: sethqstatus must have a status\n");
  }

  exists = Q_atoi(token) ? qtrue : qfalse;

  // just in case
  if (!level.gameManager) {
    return qtrue;
  }

  if (team == 0) {
    level.gameManager->s.modelindex = exists;
  } else if (team == 1) {
    level.gameManager->s.modelindex2 = exists;
  } else {
    G_Error("G_Scripting: sethqstatus with bad team set");
  }

  return qtrue;
}

// Mad Doc - TDF
/*
===================
G_ScriptAction_PrintAccum

  syntax: printaccum <accumNumber>

  prints out the value of  accum 'accumNumber'
===================
*/
qboolean G_ScriptAction_PrintAccum(gentity_t *ent, const char *params) {
  const char *token;
  int bufferIndex;

  if (!params || !params[0]) {
    G_Error("G_ScriptAction_PrintAccum: syntax: PrintAccum "
            "<accumNumber>\n");
  }

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_ScriptAction_PrintAccum: syntax: PrintAccum "
            "<accumNumber>\n");
  }

  bufferIndex = Q_atoi(token);
  if ((bufferIndex < 0) || (bufferIndex >= MAX_SCRIPT_ACCUM_BUFFERS)) {
    G_Error("G_ScriptAction_PrintAccum: buffer is outside "
            "range (0 - %i)",
            MAX_SCRIPT_ACCUM_BUFFERS);
  }

  G_Printf("(G_Script) %s: Accum[%i] = %d\n", ent->scriptName, bufferIndex, ent->scriptAccumBuffer[bufferIndex]);

  return qtrue;
}

// Mad Doc - TDF
/*
===================
G_ScriptAction_PrintGlobalAccum

  syntax: printGlobalAccum <globalaccumnumber>

  prints out the value of global accum 'globalaccumnumber'
===================
*/
qboolean G_ScriptAction_PrintGlobalAccum(gentity_t *ent, const char *params) {
  const char *token;
  int bufferIndex;

  if (!params || !params[0]) {
    G_Error("G_ScriptAction_PrintGlobalAccum: syntax: "
            "PrintGlobalAccum "
            "<globalAccumNumber>\n");
  }

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("G_ScriptAction_PrintGlobalAccum: syntax: "
            "PrintGlobalAccum "
            "<globalAccumNumber>\n");
  }

  bufferIndex = Q_atoi(token);
  if ((bufferIndex < 0) || (bufferIndex >= MAX_SCRIPT_ACCUM_BUFFERS)) {
    G_Error("PrintGlobalAccum: buffer is outside range (0 - %i)", MAX_SCRIPT_ACCUM_BUFFERS);
  }

  G_Printf("(G_Script) GlobalAccum[%i] = %d\n", bufferIndex, level.globalAccumBuffer[bufferIndex]);

  return qtrue;
}

void AutoBuildConstruction(gentity_t *constructible);

qboolean G_ScriptAction_Construct(gentity_t *ent, const char *params) {
  const char *token;
  gentity_t *constructible;

  token = COM_ParseExt(&params, qfalse);
  if (!token) {
    G_Error("G_Scripting: \"construct\" must have a targetname\n");
  }

  constructible = G_FindByTargetname(nullptr, token);
  if (!constructible || !constructible->inuse || constructible->s.eType != ET_CONSTRUCTIBLE) {
    G_Error("G_Scripting: \"construct\" could not find entity with targetname: "
            "%s\n",
            token);
  }

  AutoBuildConstruction(constructible);

  return qtrue;
}

/*
===================
G_ScriptAction_ConstructibleClass

  syntax: constructible_class <int:class>
===================
*/
qboolean G_ScriptAction_ConstructibleClass(gentity_t *ent, const char *params) {
  const char *token;
  int value;

  token = COM_ParseExt(&params, qfalse);
  if (!token) {
    G_Error("G_Scripting: \"constructible_class\" must have a "
            "class value\n");
  }

  value = Q_atoi(token);

  if (value <= 0 || value > NUM_CONSTRUCTIBLE_CLASSES) {
    G_Error("G_Scripting: \"constructible_class\" has a bad "
            "value %i\n",
            value);
  }

  value--;

  ent->constructibleStats = g_constructible_classes[value];
  ent->constructibleStats.weaponclass--;
  ent->health = ent->constructibleStats.health;

  return qtrue;
}

/*
===================
G_ScriptAction_ConstructibleChargeBarReq

  syntax: constructible_chargebarreq <float:fraction>
===================
*/
qboolean G_ScriptAction_ConstructibleChargeBarReq(gentity_t *ent, const char *params) {
  const char *token;
  float value;

  token = COM_ParseExt(&params, qfalse);
  if (!token) {
    G_Error("G_Scripting: \"constructible_chargebarreq\" must "
            "have a fraction "
            "value\n");
  }

  value = Q_atof(token);

  if (value < 0) {
    G_Error("G_Scripting: \"constructible_chargebarreq\" has a "
            "bad value %f\n",
            value);
  }

  ent->constructibleStats.chargebarreq = value;

  return qtrue;
}

/*
===================
G_ScriptAction_ConstructibleConstructXPBonus

  syntax: constructible_constructxpbonus <int:xppoints>
===================
*/
qboolean G_ScriptAction_ConstructibleConstructXPBonus(gentity_t *ent, const char *params) {
  const char *token;
  int value;

  token = COM_ParseExt(&params, qfalse);
  if (!token) {
    G_Error("G_Scripting: \"constructible_constructxpbonus\" "
            "must have a "
            "xppoints value\n");
  }

  value = Q_atoi(token);

  if (value < 0) {
    G_Error("G_Scripting: \"constructible_constructxpbonus\" "
            "has a bad value %i\n",
            value);
  }

  ent->constructibleStats.constructxpbonus = value;

  return qtrue;
}

/*
===================
G_ScriptAction_ConstructibleDestructXPBonus

  syntax: constructible_destructxpbonus <int:xppoints>
===================
*/
qboolean G_ScriptAction_ConstructibleDestructXPBonus(gentity_t *ent, const char *params) {
  const char *token;
  int value;

  token = COM_ParseExt(&params, qfalse);
  if (!token) {
    G_Error("G_Scripting: \"constructible_destructxpbonus\" "
            "must have a "
            "xppoints value\n");
  }

  value = Q_atoi(token);

  if (value < 0) {
    G_Error("G_Scripting: \"constructible_destructxpbonus\" "
            "has a bad value %i\n",
            value);
  }

  ent->constructibleStats.destructxpbonus = value;

  return qtrue;
}

/*
===================
G_ScriptAction_ConstructibleHealth

  syntax: constructible_health <int:health>
===================
*/
qboolean G_ScriptAction_ConstructibleHealth(gentity_t *ent, const char *params) {
  const char *token;
  int value;

  token = COM_ParseExt(&params, qfalse);
  if (!token) {
    G_Error("G_Scripting: \"constructible_health\" must have a "
            "health value\n");
  }

  value = Q_atoi(token);

  if (value <= 0) {
    G_Error("G_Scripting: \"constructible_health\" has a bad "
            "value %i\n",
            value);
  }

  ent->constructibleStats.health = value;
  ent->health                    = ent->constructibleStats.health;

  return qtrue;
}

/*
===================
G_ScriptAction_ConstructibleWeaponclass

  syntax: constructible_weaponclass <int:class>
===================
*/
qboolean G_ScriptAction_ConstructibleWeaponclass(gentity_t *ent, const char *params) {
  const char *token;
  int value;

  token = COM_ParseExt(&params, qfalse);
  if (!token) {
    G_Error("G_Scripting: \"constructible_weaponclass\" must "
            "have a weapon "
            "class value\n");
  }

  value = Q_atoi(token);

  if (value < 1 || value > 3) {
    G_Error("G_Scripting: \"constructible_weaponclass\" has a "
            "bad value %i\n",
            value);
  }

  ent->constructibleStats.weaponclass = value;
  ent->constructibleStats.weaponclass--;

  return qtrue;
}

/*
===================
G_ScriptAction_ConstructibleDuration

  syntax: constructible_duration <int:duration>
===================
*/
qboolean G_ScriptAction_ConstructibleDuration(gentity_t *ent, const char *params) {
  const char *token;
  int value;

  token = COM_ParseExt(&params, qfalse);
  if (!token) {
    G_Error("G_Scripting: \"constructible_duration\" must have "
            "a duration value\n");
  }

  value = Q_atoi(token);

  if (value < 0) {
    G_Error("G_Scripting: \"constructible_duration\" has a bad "
            "value %i\n",
            value);
  }

  ent->constructibleStats.duration = value;

  return qtrue;
}

/*
===================
G_ScriptAction_Cvar

  syntax: cvar <cvarName> <operation> <value>
===================
*/
qboolean G_ScriptAction_Cvar(gentity_t *ent, const char *params) {
  const char *pString, *token;
  char lastToken[MAX_QPATH], name[MAX_QPATH], cvarName[MAX_QPATH];
  int cvarValue;
  qboolean terminate, found;

  pString = params;

  token = COM_ParseExt(&pString, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: cvar without a cvar name\n");
  }
  Q_strncpyz(cvarName, token, sizeof(cvarName));

  cvarValue = trap_Cvar_VariableIntegerValue(cvarName);

  token = COM_ParseExt(&pString, qfalse);
  if (!token[0]) {
    G_Error("G_Scripting: cvar without a command\n");
  }

  Q_strncpyz(lastToken, token, sizeof(lastToken));
  token = COM_ParseExt(&pString, qfalse);

  // ETJump: we don't allow these as they can be abused
  if (!Q_stricmp(lastToken, "inc") || (!Q_stricmp(lastToken, "set") || (!Q_stricmp(lastToken, "random")))) {
    if (!token[0]) {
      G_Error("G_Scripting: cvar %s requires a parameter\n", lastToken);
    }
    G_Printf("G_Scripting: cvar %s is not allowed.\n", lastToken);
  } else if (!Q_stricmp(lastToken, "abort_if_less_than")) {
    if (!token[0]) {
      G_Error("G_Scripting: cvar %s requires a parameter\n", lastToken);
    }
    if (cvarValue < Q_atoi(token)) {
      // abort the current script
      ent->scriptStatus.scriptStackHead = ent->scriptEvents[ent->scriptStatus.scriptEventIndex].stack.numItems;
    }
  } else if (!Q_stricmp(lastToken, "abort_if_greater_than")) {
    if (!token[0]) {
      G_Error("G_Scripting: cvar %s requires a parameter\n", lastToken);
    }
    if (cvarValue > Q_atoi(token)) {
      // abort the current script
      ent->scriptStatus.scriptStackHead = ent->scriptEvents[ent->scriptStatus.scriptEventIndex].stack.numItems;
    }
  } else if (!Q_stricmp(lastToken, "abort_if_not_equal") || !Q_stricmp(lastToken, "abort_if_not_equals")) {
    if (!token[0]) {
      G_Error("G_Scripting: cvar %s requires a parameter\n", lastToken);
    }
    if (cvarValue != Q_atoi(token)) {
      // abort the current script
      ent->scriptStatus.scriptStackHead = ent->scriptEvents[ent->scriptStatus.scriptEventIndex].stack.numItems;
    }
  } else if (!Q_stricmp(lastToken, "abort_if_equal") || !Q_stricmp(lastToken, "abort_if_equals")) {
    if (!token[0]) {
      G_Error("G_Scripting: cvar %s requires a parameter\n", lastToken);
    }
    if (cvarValue == Q_atoi(token)) {
      // abort the current script
      ent->scriptStatus.scriptStackHead = ent->scriptEvents[ent->scriptStatus.scriptEventIndex].stack.numItems;
    }
  } else if (!Q_stricmp(lastToken, "bitset")) {
    if (!token[0]) {
      G_Error("G_Scripting: cvar %s requires a parameter\n", lastToken);
    }
    cvarValue |= (1 << Q_atoi(token));
  } else if (!Q_stricmp(lastToken, "bitreset")) {
    if (!token[0]) {
      G_Error("G_Scripting: cvar %s requires a parameter\n", lastToken);
    }
    cvarValue &= ~(1 << Q_atoi(token));
  } else if (!Q_stricmp(lastToken, "abort_if_bitset")) {
    if (!token[0]) {
      G_Error("G_Scripting: cvar %s requires a parameter\n", lastToken);
    }
    if (cvarValue & (1 << Q_atoi(token))) {
      // abort the current script
      ent->scriptStatus.scriptStackHead = ent->scriptEvents[ent->scriptStatus.scriptEventIndex].stack.numItems;
    }
  } else if (!Q_stricmp(lastToken, "abort_if_not_bitset")) {
    if (!token[0]) {
      G_Error("G_Scripting: cvar %s requires a parameter\n", lastToken);
    }
    if (!(cvarValue & (1 << Q_atoi(token)))) {
      // abort the current script
      ent->scriptStatus.scriptStackHead = ent->scriptEvents[ent->scriptStatus.scriptEventIndex].stack.numItems;
    }
  } else if (!Q_stricmp(lastToken, "trigger_if_equal")) {
    if (!token[0]) {
      G_Error("G_Scripting: cvar %s requires a parameter\n", lastToken);
    }
    if (cvarValue == Q_atoi(token)) {
      gentity_t *trent;
      int oldId;

      token = COM_ParseExt(&pString, qfalse);
      Q_strncpyz(lastToken, token, sizeof(lastToken));
      if (!*lastToken) {
        G_Error("G_Scripting: trigger must have a name and an identifier: %s\n", params);
      }

      token = COM_ParseExt(&pString, qfalse);
      Q_strncpyz(name, token, sizeof(name));
      if (!*name) {
        G_Error("G_Scripting: trigger must have a name and an identifier: %s\n", params);
      }

      terminate = qfalse;
      found     = qfalse;
      // for all entities/bots with this scriptName
      trent = nullptr;

      for (trent = G_Find(trent, FOFS(scriptName), lastToken); trent;
           trent = G_Find(trent, FOFS(scriptName), lastToken)) {
        found = qtrue;
        oldId = trent->scriptStatus.scriptId;
        G_Script_ScriptEvent(trent, "trigger", name);
        // if the script changed, return false,
        // so we don't muck with its variables
        if ((trent == ent) && (oldId != trent->scriptStatus.scriptId)) {
          terminate = qtrue;
        }
      }
      //
      if (terminate) {
        return qfalse;
      }
      if (found) {
        return qtrue;
      }
      G_Printf("G_Scripting: trigger has unknown name: %s\n", name);
      return qtrue;
    }
  } else if (!Q_stricmp(lastToken, "wait_while_equal")) {
    if (!token[0]) {
      G_Error("G_Scripting: cvar %s requires a parameter\n", lastToken);
    }
    if (cvarValue == Q_atoi(token)) {
      return qfalse;
    }
  } else {
    G_Error("G_Scripting: cvar %s: unknown command\n", params);
  }

  return qtrue;
}

/*
=====================
G_ScriptAction_AbortIfWarmup
=====================
*/
qboolean G_ScriptAction_AbortIfWarmup(gentity_t *ent, const char *params) {
  if (level.warmupTime) {
    // abort the current script
    ent->scriptStatus.scriptStackHead = ent->scriptEvents[ent->scriptStatus.scriptEventIndex].stack.numItems;
  }
  //
  return qtrue;
}

/*
====================
G_ScriptAction_AbortIfNotSinglePlayer
====================
*/
qboolean G_ScriptAction_AbortIfNotSinglePlayer(gentity_t *ent, const char *params) {
  ent->scriptStatus.scriptStackHead = ent->scriptEvents[ent->scriptStatus.scriptEventIndex].stack.numItems;

  return qtrue;
}

/*
====================
 G_ModifyTOI

 Sets up necessary updates for 'trigger_objective_info'
 after it's modified via 'set' script action
====================
*/
void G_ModifyTOI(gentity_t *ent) {
  char *scorestring;
  char *customimage;
  int cix, cia, objflags;

  if (G_SpawnString("customimage", "", &customimage)) {
    cix = cia = G_ShaderIndex(customimage);
  } else {
    cix = cia = 0;

    if (G_SpawnString("customaxisimage", "", &customimage)) {
      cix = G_ShaderIndex(customimage);
      G_SetConfigStringValue(CS_OID_DATA + ent->s.teamNum, "cix", va("%i", cix));
    }

    if (G_SpawnString("customalliesimage", "", &customimage) || G_SpawnString("customalliedimage", "", &customimage)) {
      cia = G_ShaderIndex(customimage);
      G_SetConfigStringValue(CS_OID_DATA + ent->s.teamNum, "cia", va("%i", cia));
    }
  }

  G_SetConfigStringValue(CS_OID_DATA + ent->s.teamNum, "e", va("%i", static_cast<int>(ent - g_entities)));

  if (G_SpawnInt("objflags", "0", &objflags)) {
    G_SetConfigStringValue(CS_OID_DATA + ent->s.teamNum, "o", va("%i", objflags));
  }

  G_SetConfigStringValue(CS_OID_DATA + ent->s.teamNum, "s", va("%i", ent->spawnflags));
  G_SetConfigStringValue(CS_OID_DATA + ent->s.teamNum, "n", ent->message ? ent->message : "");

  if (G_SpawnString("score", "0", &scorestring)) {
    ent->accuracy = Q_atof(scorestring);
  }

  trap_SetConfigstring(CS_OID_TRIGGERS + ent->s.teamNum, ent->track);

  if (ent->s.origin[0] != 0.f || ent->s.origin[1] != 0.f || ent->s.origin[2] != 0.f) {
    G_SetConfigStringValue(CS_OID_DATA + ent->s.teamNum, "x", va("%i", static_cast<int>(ent->s.origin[0])));
    G_SetConfigStringValue(CS_OID_DATA + ent->s.teamNum, "y", va("%i", static_cast<int>(ent->s.origin[1])));
    G_SetConfigStringValue(CS_OID_DATA + ent->s.teamNum, "z", va("%i", static_cast<int>(ent->s.origin[2])));
  } else {
    vec3_t mid;
    VectorAdd(ent->r.absmin, ent->r.absmax, mid);
    VectorScale(mid, 0.5f, mid);

    G_SetConfigStringValue(CS_OID_DATA + ent->s.teamNum, "x", va("%i", static_cast<int>(mid[0])));
    G_SetConfigStringValue(CS_OID_DATA + ent->s.teamNum, "y", va("%i", static_cast<int>(mid[1])));
    G_SetConfigStringValue(CS_OID_DATA + ent->s.teamNum, "z", va("%i", static_cast<int>(mid[2])));
  }

  if (!ent->target) {
    // no target - just link and go
    trap_LinkEntity(ent);
  } else {
    // finalize spawning on fourth frame
    // to allow for proper linking with targets
    ent->nextthink = level.time + (3 * FRAMETIME);
    ent->think     = Think_SetupObjectiveInfo;
  }
}

/*
===================
etpro_ScriptAction_SetValues

Ikkyo - change key/value pairs of any entity

syntax (example):
set
{
    origin "3510 -960 1280"
    classname "ookblat"
    etc etc
}
available fields can be found in field_t of g_spawn.c, it is quite simple to add
new ones
===================
*/
qboolean etpro_ScriptAction_SetValues(gentity_t *ent, const char *params) {
  const char *token;
  char key[MAX_TOKEN_CHARS], value[MAX_TOKEN_CHARS];
  bool classchanged = false;
  bool nospawn      = false;

  // rain - reset and fill in the spawnVars info so that spawn
  // functions can use them
  level.numSpawnVars     = 0;
  level.numSpawnVarChars = 0;

  // Get each key/value pair
  while (true) {
    token = COM_ParseExt(&params, qfalse);
    if (!token[0]) {
      break;
    }

    Q_strncpyz(key, token, sizeof(key));

    token = COM_ParseExt(&params, qfalse);
    if (!token[0]) {
      G_Error("key \"%s\" has no value", key);
      break;
    }

    Q_strncpyz(value, token, sizeof(value));

    if (g_scriptDebug.integer) {
      G_Printf("%d : (%s) %s: set [%s] [%s] [%s]\n", level.time, ent->scriptName ? ent->scriptName : "n/a",
               GAME_VERSION, ent->scriptName ? ent->scriptName : "n/a", key, value);
    }

    if (!Q_stricmp(key, "classname_nospawn")) {
      Q_strncpyz(key, "classname", sizeof(key));
      nospawn = true;
    }

    if (!Q_stricmp(key, "classname")) {
      if (Q_stricmp(value, ent->classname)) {
        classchanged = true;
      }
    }

    // rain - add spawn var so that spawn functions can use them
    if (level.numSpawnVars == MAX_SPAWN_VARS) {
      G_Error("G_ParseSpawnVars: MAX_SPAWN_VARS");
    }
    level.spawnVars[level.numSpawnVars][0] = G_AddSpawnVarToken(key);
    level.spawnVars[level.numSpawnVars][1] = G_AddSpawnVarToken(value);
    level.numSpawnVars++;

    G_ParseField(key, value, ent);

    if (!Q_stricmp(ent->classname, "trigger_objective_info") && !classchanged) {
      G_ModifyTOI(ent);
    }

    if (!Q_stricmp(key, "targetname")) {
      // need to hash this ent targetname for setstate script targets...
      ent->targetnamehash = static_cast<int>(BG_StringHashValue(ent->targetname));
    }
  }

  // move editor origin to pos
  VectorCopy(ent->s.origin, ent->s.pos.trBase);
  VectorCopy(ent->s.origin, ent->r.currentOrigin);

  // rain - if the classname was changed, call the spawn func again
  if (classchanged) {
    if (!nospawn) {
      // provide a bit more meaningful error message if someone
      // tries to do this while spawning is disabled
      if (!level.spawning) {
        G_Error("%s: 'classname' must be changed inside a 'spawn' script event.\n", __func__);
      }

      G_CallSpawn(ent);
    }

    trap_LinkEntity(ent);
  }

  // relink if once linked
  if (ent->r.linked) {
    trap_LinkEntity(ent);
  }

  return qtrue;
}

void G_SpawnGEntityFromSpawnVars();

namespace ETJump::ScriptActions {
inline constexpr char setPlayerAutoSpawnUsage[] = "setplayerautospawn <objective description>";
inline constexpr char setPlayerSpawnUsage[]     = "setplayerautospawn <objective description>";
inline constexpr char damagePlayerUsage[]       = "damageplayer <damage>";
inline constexpr char createUsage[]             = R"(create { "key1" "value1" "key2" "value2" .. })";
inline constexpr char deleteUsage[]             = R"(delete { "key1" "value1" "key2" "value2" .. })";
inline constexpr char editentityUsage[] = R"(editentity { match { "key1" "value1" .. } set { "key1" "value1" .. } })";
inline constexpr char useTargetUsage[]  = "usetarget <targetname>";
inline constexpr char wmAnnouncePrivateUsage[] = "wm_announce_private <message>";
inline constexpr char trackerUsage[]           = "tracker [index] <command> <value>";
inline constexpr char changeSkinUsage[]        = "changeskin <skinfile>";
inline constexpr char setVisibilityUsage[]     = "setvisibility <targetname> <on|off>";

inline constexpr char printMessageUsage[] =
  "printmessage <message> [global|activator|team|axis|allies|fireteam] [popup|center|chat]";

#define FORMAT_FUNC_NAME(x) StringUtils::format("ScriptActions::%s", x).c_str()

namespace {
struct EntityMatch {
  // number of k/v pairs this entity has matched
  uint8_t numMatched = 0;
  // the matched k/v pairs, for printing
  std::vector<std::string> paramsMatched;
};

// appends a "key value" pair to 'out', quoting 'value' if it contains spaces
void appendKeyValue(std::string &out, const std::string_view key, const std::string_view value) {
  if (!out.empty()) {
    out += ' ';
  }

  out += key;

  if (value.find(' ') != std::string::npos) {
    out += " \"";
    out += value;
    out += '"';
  } else {
    out += ' ';
    out += value;
  }
}

enum class ScriptSpawnType {
  PLAYER_SPAWN     = 1,
  PLAYER_AUTOSPAWN = 2,
};
} // namespace

static qboolean scriptSetPlayerSpawn(gentity_t *ent, const char *params, ScriptSpawnType type,
                                     const std::string_view func) {
  const auto *activator = ent->activator;

  if (!activator || !activator->client) {
    G_Printf(S_COLOR_RED "%s: activator must be a client\n", FORMAT_FUNC_NAME(func));
    return qfalse;
  }

  // get target name
  const auto *const token = COM_ParseExt(&params, qfalse);

  if (!token[0]) {
    const auto *const usageStr =
      type == ScriptSpawnType::PLAYER_AUTOSPAWN ? setPlayerAutoSpawnUsage : setPlayerSpawnUsage;
    G_Error("%s: required parameter 'objective description' was not "
            "provided\n\n%s\n",
            FORMAT_FUNC_NAME(func), usageStr);
  }

  // get objective entity
  char spawnname[MAX_QPATH];
  Q_strncpyz(spawnname, token, MAX_QPATH);
  const auto *targetSpawn = G_Find(nullptr, FOFS(message), spawnname);

  if (!targetSpawn) {
    G_Error("%s: couldn't find a spawnpoint matching name '%s'\n", FORMAT_FUNC_NAME(func), spawnname);
  }

  if (!targetSpawn->count) {
    return qfalse;
  }

  if (type == ScriptSpawnType::PLAYER_AUTOSPAWN) {
    activator->client->sess.autoSpawnObjectiveIndex = (targetSpawn->count - CS_MULTI_SPAWNTARGETS) + 1;
    G_Printf("Setting auto spawn for %s to %s\n", activator->client->pers.netname, spawnname);
  } else {
    activator->client->sess.spawnObjectiveIndex = (targetSpawn->count - CS_MULTI_SPAWNTARGETS) + 1;
    G_Printf("Forcing spawn change for %s to %s\n", activator->client->pers.netname, spawnname);
  }

  // store updates
  G_UpdateSpawnCounts();
  return qtrue;
}

/*
 * usage: 'setplayerautospawn <objective description>'
 * must be called with a valid client as activator
 */
qboolean setPlayerAutoSpawn(gentity_t *ent, const char *params) {
  return scriptSetPlayerSpawn(ent, params, ScriptSpawnType::PLAYER_AUTOSPAWN, __func__);
}

/*
 * usage: 'setplayerspawn <objective description>'
 * must be called with a valid client as activator
 */
qboolean setPlayerSpawn(gentity_t *ent, const char *params) {
  return scriptSetPlayerSpawn(ent, params, ScriptSpawnType::PLAYER_SPAWN, __func__);
}

/*
 * usage: 'damageplayer <damage>'
 * must be called with a valid client as activator
 */
qboolean damagePlayer(gentity_t *ent, const char *params) {
  auto *const activator = ent->activator;

  if (!activator || !activator->client) {
    G_Printf(S_COLOR_RED "%s: activator must be a client\n", FORMAT_FUNC_NAME(__func__));
    return qfalse;
  }

  const auto *const token = COM_ParseExt(&params, qfalse);

  if (!token[0]) {
    G_Error("%s: required parameter 'damage' was not provided\n\n%s\n", FORMAT_FUNC_NAME(__func__), damagePlayerUsage);
  }

  const int32_t damage = Q_atoi(token);

  G_Damage(activator, nullptr, nullptr, nullptr, nullptr, damage, DAMAGE_NO_PROTECTION, MOD_TELEFRAG);
  return qtrue;
}

/*
 * usage: 'killplayer'
 * must be called with a valid client as activator
 */
qboolean killPlayer(gentity_t *ent, const char *params) {
  auto *const activator = ent->activator;

  if (!activator || !activator->client) {
    G_Printf(S_COLOR_RED "%s: activator must be a client\n", FORMAT_FUNC_NAME(__func__));
    return qfalse;
  }

  activator->flags                         &= ~FL_GODMODE;
  activator->client->ps.stats[STAT_HEALTH] = activator->health = 0;
  activator->client->ps.persistant[PERS_HWEAPON_USE]           = 0;

  player_die(activator, activator, activator, (g_gamestate.integer == GS_PLAYING) ? 100000 : 135, MOD_SUICIDE);
  activator->client->sess.lastKillTime = level.time;

  return qtrue;
}

/*
 * usage: 'create { "key1" "value1" "key2" "value2" .. }'
 */
qboolean create(gentity_t *ent, const char *params) {
  const char *token = nullptr;
  char key[MAX_TOKEN_CHARS];

  // reset and fill in the spawnVars info so that spawn functions can use them
  level.numSpawnVars     = 0;
  level.numSpawnVarChars = 0;

  // get each key/value pair
  while (true) {
    token = COM_ParseExt(&params, qfalse);

    if (!token[0]) {
      break;
    }

    Q_strncpyz(key, token, sizeof(key));
    token = COM_ParseExt(&params, qfalse);

    if (!token[0]) {
      G_Error("%s: key '%s' has no value\n\n%s\n", FORMAT_FUNC_NAME(__func__), key, createUsage);
    }

    // add spawn var so that spawn functions can use them
    if (level.numSpawnVars == MAX_SPAWN_VARS) {
      G_Error("%s: MAX_SPAWN_VARS (%i) reached, too many keys in an entity", FORMAT_FUNC_NAME(__func__),
              MAX_SPAWN_VARS);
    }

    level.spawnVars[level.numSpawnVars][0] = G_AddSpawnVarToken(key);
    level.spawnVars[level.numSpawnVars][1] = G_AddSpawnVarToken(token);
    level.numSpawnVars++;
  }

  G_SpawnGEntityFromSpawnVars();

  return qtrue;
}

// since 'delete' is a reserved keyword
inline constexpr char deleteFuncStr[] = "delete";

/*
 * usage: 'delete { "key1" "value1" "key2" "value2" .. }'
 */
qboolean deleteAction(gentity_t *ent, const char *params) {
  char key[MAX_TOKEN_CHARS]{};
  char value[MAX_TOKEN_CHARS]{};
  const char *p = params;

  // params may contain multiple k/v pairs for more precise targeting,
  // each of these values must match the entity before we delete it
  std::array<EntityMatch, MAX_GENTITIES> matches{};
  int32_t count = 0; // number of valid k/v pairs in params

  while (true) {
    const char *token = COM_ParseExt(&p, qfalse);

    if (!token[0]) {
      break;
    }

    Q_strncpyz(key, token, sizeof(key));

    token = COM_ParseExt(&p, qfalse);

    if (!token[0]) {
      G_Error("%s: key '%s' has no value\n\n%s\n", FORMAT_FUNC_NAME(deleteFuncStr), key, deleteUsage);
    }

    Q_strncpyz(value, token, sizeof(value));

    // k/v pair parsed successfully, add it to count
    count++;

    const auto result = ETJump::EntityUtilities::findEntitiesByField(key, value, FORMAT_FUNC_NAME(deleteFuncStr));

    if (result.stopParsing) {
      break;
    }

    if (!result.valid) {
      count--;
      continue;
    }

    for (const int entity : result.entities) {
      matches[entity].numMatched++;
      matches[entity].paramsMatched.emplace_back(StringUtils::format(R"(%s "%s")", key, value));
    }
  }

  // no k/v pairs found?
  if (!count) {
    return qtrue;
  }

  int numDeleted = 0;

  // delete all entities that passed the tests
  for (int i = MAX_CLIENTS + BODY_QUEUE_SIZE; i < ENTITYNUM_MAX_NORMAL; i++) {
    if (matches[i].numMatched == count) {
      numDeleted++;
      const std::string paramsMatched = StringUtils::join(matches[i].paramsMatched, ", ");
      G_Printf("%s: deleted entity %i [^z%s^7], matched params: ^3'%s'\n", __func__, i, g_entities[i].classname,
               paramsMatched.c_str());

      if (StringUtils::iEqual(g_entities[i].classname, "target_spawn_relay")) {
        ETJump::TargetSpawnRelay::invalidateSpawnRelayPointers(&g_entities[i]);
      }

      G_FreeEntity(&g_entities[i]);
    }
  }

  // did we actually delete anything?
  if (!numDeleted) {
    G_Printf("%s: no entities found matching params ^3'%s'\n", FORMAT_FUNC_NAME(deleteFuncStr), params);
  }

  return qtrue;
}

/*
 * usage: 'usetarget <targetname'
 * same as 'alertentity' except passes the activator data to the targeted entity
 */
qboolean useTarget(gentity_t *ent, const char *params) {
  if (!ent || !ent->activator) {
    G_Error("%s: activator must be a client, consider using 'alertentity' "
            "instead\n",
            FORMAT_FUNC_NAME(__func__));
  }

  if (!params || !*params) {
    G_Error("%s: required parameter 'targetname' was not provided\n\n%s\n", FORMAT_FUNC_NAME(__func__), useTargetUsage);
  }

  const auto hash        = static_cast<int32_t>(BG_StringHashValue(params));
  qboolean foundalertent = qfalse;
  gentity_t *alertent    = nullptr;

  while (true) {
    alertent = G_FindByTargetnameFast(alertent, params, hash);
    if (!alertent) {
      if (!foundalertent) {
        G_Error("%s: cannot find an entity with targetname '%s'\n", FORMAT_FUNC_NAME(__func__), params);
      } else {
        break;
      }
    }

    foundalertent = qtrue;

    if (!alertent->use) {
      G_Error("%s: \"%s\" (classname = %s) doesn't have a \"use\" function\n", FORMAT_FUNC_NAME(__func__), params,
              alertent->classname);
    }

    G_UseEntity(alertent, nullptr, ent->activator);
  }

  return qtrue;
}

/*
 * usage: 'wm_announce_private <message>'
 * must be called with a valid client as activator
 */
qboolean wmAnnouncePrivate(gentity_t *ent, const char *params) {
  const char *token = nullptr;

  const auto *const activator = ent->activator;

  if (!activator || !activator->client) {
    // if we don't error out here, script execution hangs in the block where
    // this gets called, so better to error out to avoid any confusion
    G_Error("%s: activator must be a client\n", FORMAT_FUNC_NAME(__func__));
  }

  token = COM_Parse(&params);

  if (!token[0]) {
    G_Error("%s: required parameter 'message' was not provided\n\n%s\n", FORMAT_FUNC_NAME(__func__),
            wmAnnouncePrivateUsage);
  }

  std::string str        = token;
  const std::string name = StringUtils::format("%s^7", activator->client->pers.netname);
  StringUtils::replaceAll(str, "%s", name);

  Printer::popup(activator, str);

  return qtrue;
}

namespace {
enum class PrintAudience {
  Global,
  Activator,
  Team,
  Axis,
  Allies,
  Fireteam
};
enum class PrintPosition {
  Popup,
  Center,
  Chat
};

std::optional<PrintAudience> parsePrintAudience(const std::string_view name) {
  static constexpr std::pair<std::string_view, PrintAudience> AUDIENCES[] = {
    {"global",    PrintAudience::Global   },
    {"activator", PrintAudience::Activator},
    {"team",      PrintAudience::Team     },
    {"axis",      PrintAudience::Axis     },
    {"allies",    PrintAudience::Allies   },
    {"fireteam",  PrintAudience::Fireteam },
  };

  for (const auto &[audienceName, audience] : AUDIENCES) {
    if (StringUtils::iEqual(name, audienceName)) {
      return audience;
    }
  }

  return std::nullopt;
}

std::optional<PrintPosition> parsePrintPosition(const std::string_view name) {
  static constexpr std::pair<std::string_view, PrintPosition> POSITIONS[] = {
    {"popup",  PrintPosition::Popup },
    {"center", PrintPosition::Center},
    {"chat",   PrintPosition::Chat  },
  };

  for (const auto &[positionName, position] : POSITIONS) {
    if (StringUtils::iEqual(name, positionName)) {
      return position;
    }
  }

  return std::nullopt;
}

// 'activator' is only null for the global, axis and allies audiences
bool isPrintRecipient(const PrintAudience audience, const gentity_t *activator, const int32_t clientNum) {
  const team_t team = level.clients[clientNum].sess.sessionTeam;

  switch (audience) {
    case PrintAudience::Global:
      return true;
    case PrintAudience::Activator:
      return ClientNum(activator) == clientNum;
    case PrintAudience::Team:
      return team == activator->client->sess.sessionTeam;
    case PrintAudience::Axis:
      return team == TEAM_AXIS;
    case PrintAudience::Allies:
      return team == TEAM_ALLIES;
    case PrintAudience::Fireteam: {
      // like fireteam chat, the activator always gets its own message
      if (ClientNum(activator) == clientNum) {
        return true;
      }

      fireteamData_t *activatorFireteam = nullptr;
      fireteamData_t *clientFireteam    = nullptr;

      return G_IsOnFireteam(ClientNum(activator), &activatorFireteam) && G_IsOnFireteam(clientNum, &clientFireteam) &&
             activatorFireteam == clientFireteam;
    }
  }

  return false;
}

void sendPrintMessage(const PrintPosition position, const int32_t clientNum, const std::string &message) {
  switch (position) {
    case PrintPosition::Popup:
      Printer::popup(clientNum, "%s", message);
      break;
    case PrintPosition::Center:
      Printer::center(clientNum, "%s", message);
      break;
    case PrintPosition::Chat:
      Printer::chat(clientNum, "%s", message);
      break;
  }
}
} // namespace

qboolean printMessage(gentity_t *ent, const char *params) {
  const char *token = COM_Parse(&params);

  if (!token[0]) {
    G_Error("%s: required parameter 'message' was not provided\n\n%s\n", FORMAT_FUNC_NAME(__func__), printMessageUsage);
  }

  std::string message = token;

  token                                       = COM_Parse(&params);
  const std::optional<PrintAudience> audience = parsePrintAudience(token[0] ? token : "global");

  if (!audience) {
    G_Error("%s: unknown audience '%s'\n\n%s\n", FORMAT_FUNC_NAME(__func__), token, printMessageUsage);
  }

  token                                       = COM_Parse(&params);
  const std::optional<PrintPosition> position = parsePrintPosition(token[0] ? token : "popup");

  if (!position) {
    G_Error("%s: unknown position '%s'\n\n%s\n", FORMAT_FUNC_NAME(__func__), token, printMessageUsage);
  }

  const auto *const activator = ent->activator;
  const bool hasName          = message.find("[n]") != std::string::npos || message.find("%s") != std::string::npos;
  const bool needsActivator   = hasName || *audience == PrintAudience::Activator || *audience == PrintAudience::Team ||
                                *audience == PrintAudience::Fireteam;

  if (needsActivator && (!activator || !activator->client)) {
    // only warn, like target_print, so the rest of the script block still runs
    G_Printf("^3WARNING: ^7%s: activator must be a player for this message: %s\n", FORMAT_FUNC_NAME(__func__),
             message.c_str());
    return qtrue;
  }

  if (hasName) {
    const std::string name = StringUtils::format("%s^7", activator->client->pers.netname);
    StringUtils::replaceAll(message, "[n]", name);
    StringUtils::replaceAll(message, "%s", name);
  }

  for (int32_t clientNum = 0; clientNum < MAX_CLIENTS; clientNum++) {
    if (level.clients[clientNum].pers.connected != CON_CONNECTED) {
      continue;
    }

    if (isPrintRecipient(*audience, activator, clientNum)) {
      sendPrintMessage(*position, clientNum, message);
    }
  }

  return qtrue;
}

/*
 * usage: 'tracker [index] <command> <value>'
 * must be called with a valid client as activator
 */
qboolean tracker(gentity_t *ent, const char *params) {
  const auto *const activator = ent->activator;

  if (!activator || !activator->client) {
    // if we don't error out here, script execution hangs in the block where
    // this gets called, so better to error out to avoid any confusion
    G_Error("%s: activator must be a client\n", FORMAT_FUNC_NAME(__func__));
  }

  auto *const progression = activator->client->pers.progression;

  // keep track of old values for debug print
  std::array<int32_t, MAX_PROGRESSION_TRACKERS> oldValues{};

  if (g_debugTrackers.integer) {
    memcpy(oldValues.data(), progression, sizeof(oldValues));
  }

  const char *token = nullptr;
  char command[MAX_QPATH]{};

  token = COM_ParseExt(&params, qfalse);

  if (!token[0]) {
    G_Error("%s: required parameter 'command' was not provided\n\n%s\n", FORMAT_FUNC_NAME(__func__), trackerUsage);
  }

  int trackerIndex = 0;

  // if index is omitted, token is the command
  if (Q_isnumeric(token[0])) {
    // trackers are 1 indexed in user code
    trackerIndex = Q_atoi(token) - 1;

    if (trackerIndex < 0 || trackerIndex >= MAX_PROGRESSION_TRACKERS) {
      G_Error("%s: invalid tracker index '%i', valid range is 1 - %i\n", FORMAT_FUNC_NAME(__func__), trackerIndex + 1,
              MAX_PROGRESSION_TRACKERS);
    }

    // parse next arg as command instead
    token = COM_ParseExt(&params, qfalse);
  }

  if (!token[0]) {
    G_Error("%s: required parameter 'command' was not provided\n\n%s\n", FORMAT_FUNC_NAME(__func__), trackerUsage);
  }

  // TODO: we should validate the parsed command before doing this, so invalid
  // command such as 'tracker 1 foo' will print that the command is invalid,
  // rather than that the value is missing, as that's the first error
  // chronologically when reading the command normally
  Q_strncpyz(command, token, sizeof(command));
  token = COM_ParseExt(&params, qfalse);

  if (!token[0]) {
    G_Error("%s: required parameter 'value' was not provided\n\n%s\n", FORMAT_FUNC_NAME(__func__), trackerUsage);
  }

  const int trackerValue  = Q_atoi(token);
  const int clientTracker = progression[trackerIndex];

  bool abort = false;

  if (!Q_stricmp(command, "inc")) {
    progression[trackerIndex] += trackerValue;
  } else if (!Q_stricmp(command, "abort_if_less_than")) {
    abort = clientTracker < trackerValue;
  } else if (!Q_stricmp(command, "abort_if_greater_than")) {
    abort = clientTracker > trackerValue;
  } else if (!Q_stricmp(command, "abort_if_not_equal") || !Q_stricmp(command, "abort_if_not_equals")) {
    abort = clientTracker != trackerValue;
  } else if (!Q_stricmp(command, "abort_if_equal")) {
    abort = clientTracker == trackerValue;
  } else if (!Q_stricmp(command, "bitset")) {
    progression[trackerIndex] |= (1 << trackerValue);
  } else if (!Q_stricmp(command, "bitreset")) {
    progression[trackerIndex] &= ~(1 << trackerValue);
  } else if (!Q_stricmp(command, "abort_if_bitset")) {
    abort = static_cast<bool>(clientTracker & (1 << trackerValue));
  } else if (!Q_stricmp(command, "abort_if_not_bitset")) {
    abort = !(static_cast<bool>(clientTracker & (1 << trackerValue)));
  } else if (!Q_stricmp(command, "set")) {
    progression[trackerIndex] = trackerValue;
  } else {
    G_Error("%s: unknown tracker command '%s'\n", FORMAT_FUNC_NAME(__func__), command);
  }

  if (abort) {
    ent->scriptStatus.scriptStackHead = ent->scriptEvents[ent->scriptStatus.scriptEventIndex].stack.numItems;
  }

  if (g_debugTrackers.integer) {
    ETJump::ProgressionTrackers::printTrackerChanges(activator, oldValues);
  }

  return qtrue;
}

/*
 * usage: 'changeskin <skinfile>'
 */
qboolean changeSkin(gentity_t *ent, const char *params) {
  const char *token = COM_ParseExt(&params, qfalse);

  if (!token[0]) {
    G_Error("%s: required parameter 'skinfile' was not provided\n\n%s\n", FORMAT_FUNC_NAME(__func__), changeSkinUsage);
  }

  // misc_constructiblemarker holds the .skin in ent->s.effect1Time,
  // since it supports 'model2' key for drawing a model
  if (ent->s.eType == ET_CONSTRUCTIBLE_MARKER) {
    ent->s.effect1Time = G_SkinIndex(token);
  } else {
    ent->s.modelindex2 = G_SkinIndex(token);
  }

  return qtrue;
}

qboolean editEntity([[maybe_unused]] gentity_t *ent, const char *params) {
  std::string key;
  std::string value;

  // 'params' is encoded by the parser as two brace-delimited blocks:
  // { <selector k/v pairs> } { <set k/v pairs> }
  // the selector pairs target the entities to modify, the set pairs are
  // applied to every matched entity
  std::array<EntityMatch, MAX_GENTITIES> matches{};
  int32_t count = 0; // number of valid selector k/v pairs in the match block

  std::string matchParams; // for error messages
  std::string setParams;

  const char *token = COM_ParseExt(&params, qfalse);

  if (token[0] != '{') {
    G_Error("%s: expected a 'match' block\n\n%s\n", FORMAT_FUNC_NAME(__func__), editentityUsage);
  }

  while (true) {
    token = COM_ParseExt(&params, qfalse);

    if (!token[0]) {
      G_Error("%s: unterminated 'match' block\n\n%s\n", FORMAT_FUNC_NAME(__func__), editentityUsage);
    }

    if (token[0] == '}') {
      break;
    }

    key = token;

    token = COM_ParseExt(&params, qfalse);

    if (!token[0] || token[0] == '}') {
      G_Error("%s: key '%s' has no value\n\n%s\n", FORMAT_FUNC_NAME(__func__), key.c_str(), editentityUsage);
    }

    value = token;

    // selector pair parsed successfully, add it to count
    count++;

    const auto result = ETJump::EntityUtilities::findEntitiesByField(key, value, FORMAT_FUNC_NAME(__func__));

    if (result.stopParsing) {
      G_Error("%s: invalid field in 'match' block\n\n%s\n", FORMAT_FUNC_NAME(__func__), editentityUsage);
    }

    if (!result.valid) {
      count--;
      continue;
    }

    for (const int entity : result.entities) {
      matches[entity].numMatched++;
      matches[entity].paramsMatched.emplace_back(StringUtils::format(R"(%s "%s")", key, value));
    }

    appendKeyValue(matchParams, key, value);
  }

  // no selector k/v pairs found?
  if (!count) {
    G_Error("%s: no selector k/v pairs in the 'match' block\n\n%s\n", FORMAT_FUNC_NAME(__func__), editentityUsage);
  }

  token = COM_ParseExt(&params, qfalse);

  if (token[0] != '{') {
    G_Error("%s: expected a 'set' block\n\n%s\n", FORMAT_FUNC_NAME(__func__), editentityUsage);
  }

  while (true) {
    token = COM_ParseExt(&params, qfalse);

    if (!token[0]) {
      G_Error("%s: unterminated 'set' block\n\n%s\n", FORMAT_FUNC_NAME(__func__), editentityUsage);
    }

    if (token[0] == '}') {
      break;
    }

    key = token;

    token = COM_ParseExt(&params, qfalse);

    if (!token[0] || token[0] == '}') {
      G_Error("%s: key '%s' has no value\n\n%s\n", FORMAT_FUNC_NAME(__func__), key.c_str(), editentityUsage);
    }

    value = token;

    appendKeyValue(setParams, key, value);
  }

  int numChanged = 0;

  // apply the new k/v pairs to all entities that matched every selector pair
  for (int i = MAX_CLIENTS + BODY_QUEUE_SIZE; i < ENTITYNUM_MAX_NORMAL; i++) {
    if (matches[i].numMatched == count) {
      numChanged++;
      etpro_ScriptAction_SetValues(&g_entities[i], setParams.c_str());
    }
  }

  // did we actually change anything?
  if (!numChanged) {
    G_Printf("%s: no entities found matching params ^3'%s'\n", FORMAT_FUNC_NAME(__func__), matchParams.c_str());
  }

  return qtrue;
}

// this is currently used only for 'func_static_client', but the naming is generic so it may be expanded
// in the future to work on other entities, should we add support for more entities with per-client state
// NOTE: this is strictly different from 'setstate', as that links/unlinks the entity - this only calls
// an entity-specific function that handles its own internal state, not a global state
qboolean setVisibility(gentity_t *ent, const char *params) {
  if (!ent->activator || !ent->activator->client) {
    G_Error(S_COLOR_RED "%s: activator must be a client\n", FORMAT_FUNC_NAME(__func__));
  }

  const char *token = COM_ParseExt(&params, qfalse);

  if (!token[0]) {
    G_Error("%s: required parameter 'targetname' was not provided\n\n%s\n", FORMAT_FUNC_NAME(__func__),
            setVisibilityUsage);
  }

  // save the targetname now before the parser stomps on it
  const std::string targetName = token;
  const auto hash              = static_cast<int32_t>(BG_StringHashValue(targetName.c_str()));

  token = COM_ParseExt(&params, qfalse);
  if (!token[0]) {
    G_Error("%s: no state provided\n\n%s\n", FORMAT_FUNC_NAME(__func__), setVisibilityUsage);
  }

  bool hide{};

  if (!Q_stricmp(token, "on")) {
    hide = false;
  } else if (!Q_stricmp(token, "off")) {
    hide = true;
  } else {
    G_Error("%s: invalid state '%s'\n\n%s\n", FORMAT_FUNC_NAME(__func__), token, setVisibilityUsage);
  }

  gentity_t *target{};
  bool found = false;

  while (true) {
    target = G_FindByTargetnameFast(target, targetName.c_str(), hash);

    if (!target) {
      if (!found) {
        G_Printf(S_COLOR_YELLOW "WARNING: 'setvisibility' called but no entities found with targetname '%s'\n",
                 targetName.c_str());
      }

      break;
    }

    found = true;

    if (target->s.eType != ET_STATIC_CLIENT) {
      G_Printf(S_COLOR_YELLOW "WARNING: 'setvisibility' on '%s' is not supported\n", target->classname);
      continue;
    }

    // forward the activator to the entity since we're not directly activating it
    target->activator = ent->activator;
    FuncStaticClient::forceVisibility(target, target->activator, hide);
  }

  return qtrue;
}
} // namespace ETJump::ScriptActions
