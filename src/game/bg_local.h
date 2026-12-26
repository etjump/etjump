// bg_local.h -- local definitions for the bg (both games) files

#pragma once

#include "bg_public.h"

// can't walk on very steep slopes
inline constexpr float MIN_WALK_NORMAL = 0.7f;

inline constexpr int STEPSIZE = 18;

inline constexpr float DELTA_FALL_NDIE   = 77.0f;
inline constexpr float DELTA_FALL_DMG_50 = 67.0f;
inline constexpr float DELTA_FALL_DMG_25 = 58.0f;
inline constexpr float DELTA_FALL_DMG_15 = 48.0f;
inline constexpr float DELTA_FALL_DMG_10 = 38.75f;
inline constexpr float DELTA_FALL_SHORT  = 7.0f; // no damage, just step sound

// all of the locals will be zeroed before each
// pmove, just to make damn sure we don't have
// any differences when running on client or server
typedef struct {
  vec3_t forward, right, up;
  float frametime;

  int msec;

  qboolean walking;
  qboolean groundPlane;
  trace_t groundTrace;

  float impactSpeed;

  vec3_t previous_origin;
  vec3_t previous_velocity;
  int previous_waterlevel;

  // Ridah, ladders
  qboolean ladder;

  // Feen: previous teleport (for crunch sound)
  qboolean previous_teleport;
  int previous_teleport_time;

  // the ground trace runs more than once per frame
  bool wallbugFrameCounted;
} pml_t;

extern pmove_t *pm;
extern pml_t pml;

// movement parameters

inline constexpr float pm_stopspeed = 100;

inline constexpr float pm_waterSwimScale = 0.5;
inline constexpr float pm_waterWadeScale = 0.70;
inline constexpr float pm_slagSwimScale  = 0.30;
inline constexpr float pm_slagWadeScale  = 0.70;

// was: 0.18 (too slow) then: 0.24 (too fast)
inline constexpr float pm_proneSpeedScale = 0.21;

inline constexpr float pm_accelerate      = 10;
inline constexpr float pm_airaccelerate   = 1;
inline constexpr float pm_wateraccelerate = 4;
inline constexpr float pm_slagaccelerate  = 2;
inline constexpr float pm_flyaccelerate   = 8;

inline constexpr float pm_friction          = 6;
inline constexpr float pm_waterfriction     = 1;
inline constexpr float pm_slagfriction      = 1;
inline constexpr float pm_flightfriction    = 3;
inline constexpr float pm_ladderfriction    = 14;
inline constexpr float pm_spectatorfriction = 5.0f;

extern int c_pmove;

namespace ETJump {
// tracks for how long the player has been stuck inside a solid while
// 'nowallbug' is enabled, returns true if velocity should be cleared
bool checkWallbug(pmove_t &pmove, pml_t &pmoveLocals, const trace_t &groundTrace);
} // namespace ETJump

void PM_AddTouchEnt(int entityNum);
void PM_AddEvent(int newEvent);

qboolean PM_SlideMove(qboolean gravity);
void PM_StepSlideMove(qboolean gravity);

qboolean PM_SlideMoveProne(qboolean gravity);
void PM_StepSlideMoveProne(qboolean gravity);

void PM_BeginWeaponChange(int oldweapon, int newweapon, qboolean reload);
