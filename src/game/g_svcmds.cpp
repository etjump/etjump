// this file holds commands that can be executed by the server console, but not
// remote clients

#include "etj_entity_utilities.h"
#include "etj_file.h"
#include "etj_local.h"
#include "etj_timerun_v2.h"
#include "g_local.h"

/*
==============================================================================

PACKET FILTERING


You can add or remove addresses from the filter list with:

addip <ip>
removeip <ip>

The ip address is specified in dot format, and you can use '*' to match any
value so you can specify an entire class C network with "addip 192.246.40.*"

Removeip will only remove an address specified exactly the same way.  You cannot
addip a subnet, then removeip a single host.

listip
Prints the current list of filters.

g_filterban <0 or 1>

If 1 (the default), then ip addresses matching the current list will be
prohibited from entering the game.  This is the default setting.

If 0, then only addresses matching the list will be allowed.  This lets you
easily set up a private game, or a game that only allows players from your local
network.

TTimo NOTE: GUID functions are copied over from the model of IP banning,
used to enforce max lives independently from server reconnect and team changes
(Xian)

TTimo NOTE: for persistence, bans are stored in g_banIPs cvar
MAX_CVAR_VALUE_STRING The size of the cvar string buffer is limiting the banning
to around 20 masks this could be improved by putting some g_banIPs2 g_banIps3
etc. maybe still, you should rely on PB for banning instead

==============================================================================
*/

typedef struct ipGUID_s {
  char compare[33];
} ipGUID_t;

inline constexpr int MAX_IPFILTERS = 1024;

typedef struct ipFilterList_s {
  ipFilter_t ipFilters[MAX_IPFILTERS];
  int numIPFilters;
  char cvarIPList[32];
} ipFilterList_t;

static ipFilterList_t ipFilters;

/*
=================
StringToFilter
=================
*/
qboolean StringToFilter(const char *s, ipFilter_t *f) {
  char num[128];
  int i, j;
  byte b[4];
  byte m[4];

  for (i = 0; i < 4; i++) {
    b[i] = 0;
    m[i] = 0;
  }

  for (i = 0; i < 4; i++) {
    if (*s < '0' || *s > '9') {
      if (*s == '*') // 'match any'
      {
        // b[i] and m[i] to 0
        s++;
        if (!*s) {
          break;
        }
        s++;
        continue;
      }
      G_Printf("Bad filter address: %s\n", s);
      return qfalse;
    }

    j = 0;
    while (*s >= '0' && *s <= '9') {
      num[j++] = *s++;
    }
    num[j] = 0;
    b[i]   = Q_atoi(num);
    m[i]   = 255;

    if (!*s) {
      break;
    }
    s++;
  }

  f->mask    = *(unsigned *)m;
  f->compare = *(unsigned *)b;

  return qtrue;
}

/*
=================
UpdateIPBans
=================
*/
static void UpdateIPBans(ipFilterList_t *ipFilterList) {
  byte b[4];
  byte m[4];
  int i, j;
  char iplist_final[MAX_CVAR_VALUE_STRING];
  char ip[64];

  *iplist_final = 0;
  for (i = 0; i < ipFilterList->numIPFilters; i++) {
    if (ipFilterList->ipFilters[i].compare == 0xffffffff) {
      continue;
    }

    *(unsigned *)b = ipFilterList->ipFilters[i].compare;
    *(unsigned *)m = ipFilterList->ipFilters[i].mask;
    *ip            = 0;
    for (j = 0; j < 4; j++) {
      if (m[j] != 255) {
        Q_strcat(ip, sizeof(ip), "*");
      } else {
        Q_strcat(ip, sizeof(ip), va("%i", b[j]));
      }
      Q_strcat(ip, sizeof(ip), (j < 3) ? "." : " ");
    }
    if (strlen(iplist_final) + strlen(ip) < MAX_CVAR_VALUE_STRING) {
      Q_strcat(iplist_final, sizeof(iplist_final), ip);
    } else {
      Com_Printf("%s overflowed at MAX_CVAR_VALUE_STRING\n", ipFilterList->cvarIPList);
      break;
    }
  }

  trap_Cvar_Set(ipFilterList->cvarIPList, iplist_final);
}

/*
=================
G_FilterPacket
=================
*/
static qboolean G_FilterPacket(ipFilterList_t *ipFilterList, const char *from) {
  int i;
  unsigned in;
  byte m[4]{};
  const char *p;

  i = 0;
  p = from;
  while (*p && i < 4) {
    m[i] = 0;
    while (*p >= '0' && *p <= '9') {
      m[i] = m[i] * 10 + (*p - '0');
      p++;
    }
    if (!*p || *p == ':') {
      break;
    }
    i++;
    p++;
  }

  in = *(unsigned *)m;

  for (i = 0; i < ipFilterList->numIPFilters; i++)
    if ((in & ipFilterList->ipFilters[i].mask) == ipFilterList->ipFilters[i].compare) {
      return g_filterBan.integer != 0 ? qtrue : qfalse;
    }

  return g_filterBan.integer == 0 ? qtrue : qfalse;
}

qboolean G_FilterIPBanPacket(const char *from) {
  return (G_FilterPacket(&ipFilters, from));
}

/*
=================
AddIP
=================
*/
void AddIP(ipFilterList_t *ipFilterList, const char *str) {
  int i;

  for (i = 0; i < ipFilterList->numIPFilters; i++) {
    if (ipFilterList->ipFilters[i].compare == 0xffffffff) {
      break; // free spot
    }
  }

  if (i == ipFilterList->numIPFilters) {
    if (ipFilterList->numIPFilters == MAX_IPFILTERS) {
      G_Printf("IP filter list is full\n");
      return;
    }
    ipFilterList->numIPFilters++;
  }

  if (!StringToFilter(str, &ipFilterList->ipFilters[i])) {
    ipFilterList->ipFilters[i].compare = 0xffffffffu;
  }

  UpdateIPBans(ipFilterList);
}

void AddIPBan(const char *str) {
  AddIP(&ipFilters, str);
}

/*
=================
G_ProcessIPBans
=================
*/
void G_ProcessIPBans(void) {
  char *s, *t;
  char str[MAX_CVAR_VALUE_STRING];

  ipFilters.numIPFilters = 0;
  Q_strncpyz(ipFilters.cvarIPList, "g_banIPs", sizeof(ipFilters.cvarIPList));

  Q_strncpyz(str, g_banIPs.string, sizeof(str));

  for (t = s = g_banIPs.string; *t; /* */) {
    s = strchr(s, ' ');
    if (!s) {
      break;
    }
    while (*s == ' ')
      *s++ = 0;
    if (*t) {
      AddIP(&ipFilters, t);
    }
    t = s;
  }
}

/*
=================
Svcmd_AddIP_f
=================
*/
void Svcmd_AddIP_f(void) {
  char str[MAX_TOKEN_CHARS];

  if (trap_Argc() < 2) {
    G_Printf("Usage:  addip <ip-mask>\n");
    return;
  }

  trap_Argv(1, str, sizeof(str));

  AddIP(&ipFilters, str);
}

/*
=================
Svcmd_RemoveIP_f
=================
*/
void Svcmd_RemoveIP_f(void) {
  ipFilter_t f;
  int i;
  char str[MAX_TOKEN_CHARS];

  if (trap_Argc() < 2) {
    G_Printf("Usage:  removeip <ip-mask>\n");
    return;
  }

  trap_Argv(1, str, sizeof(str));

  if (!StringToFilter(str, &f)) {
    return;
  }

  for (i = 0; i < ipFilters.numIPFilters; i++) {
    if (ipFilters.ipFilters[i].mask == f.mask && ipFilters.ipFilters[i].compare == f.compare) {
      ipFilters.ipFilters[i].compare = 0xffffffffu;
      G_Printf("Removed.\n");

      UpdateIPBans(&ipFilters);
      return;
    }
  }

  G_Printf("Didn't find %s.\n", str);
}

/*
===================
Svcmd_EntityList_f
===================
*/
static void Svcmd_EntityList_f() {
  int e;
  int not_inuse       = 0;
  int numBrushEnts    = 0;
  int max_type_length = 20; // starting point, no less than 11

  // add removed bmodels since these are still part of bmodel limit
  numBrushEnts += level.numRemovedBModels;

  const gentity_t *check = g_entities;
  for (e = 0; e < level.num_entities; e++, check++) {
    if (!check->inuse) {
      continue;
    }

    size_t l;
    if (check->s.eType < ET_EVENTS) {
      l = std::strlen(entityTypeNames[check->s.eType]);
    } else {
      l = std::strlen(eventnames[check->s.eType - ET_EVENTS]);
    }
    if (l > static_cast<size_t>(max_type_length)) {
      max_type_length = static_cast<int>(l);
    }
  }

  check = g_entities;
  G_Printf("%-4s  %-*s %-28s %-32s %s\n", " Num", max_type_length, "Entity Type", "Class", "Scriptname", "Model");
  G_Printf("-------------------------------------------------------------------"
           "---------------------------------\n");
  for (e = 0; e < level.num_entities; e++, check++) {
    if (!check->inuse) {
      ++not_inuse;
      continue;
    }

    bool bmodel = false;

    if (check->model && check->model[0] == '*') {
      ++numBrushEnts;
      bmodel = true;
    }

    if (check->s.eType < ET_EVENTS) {
      G_Printf("^7%4i: %-*s %-28s ^9%-32s ^7%s\n", e, max_type_length, entityTypeNames[check->s.eType],
               check->classname && check->classname[0] ? check->classname : "noclass",
               check->scriptName && check->scriptName[0] ? check->scriptName : "", bmodel ? check->model : "");
    } else {
      G_Printf("^7%4i: %-*s %-28s ^9%-32s ^7%s\n", e, max_type_length, eventnames[check->s.eType - ET_EVENTS],
               check->classname && check->classname[0] ? check->classname : "noclass",
               check->scriptName && check->scriptName[0] ? check->scriptName : "", bmodel ? check->model : "");
    }
  }

  G_Printf("-------------------------------------------------------------------"
           "---------------------------------\n");
  G_Printf("%4i / %4i total entities\n", level.num_entities, MAX_GENTITIES);
  // bmodels are 1-indexed so the limit is actually MAX_SUBMODELS - 1
  G_Printf("%4i / %4i brush entities\n", numBrushEnts, MAX_SUBMODELS - 1);
  G_Printf("%4i / %4i entities inactive\n", not_inuse, level.num_entities);
}

// fretn, note: if a player is called '3' and there are only 2 players
// on the server (clientnum 0 and 1)
// this function will say 'client 3 is not connected'
// solution: first check for usernames, if none is found, check for slotnumbers
gclient_t *ClientForString(const char *s) {
  gclient_t *cl;
  int i;
  int idnum;

  // check for a name match
  for (i = 0; i < level.maxclients; i++) {
    cl = &level.clients[i];
    if (cl->pers.connected == CON_DISCONNECTED) {
      continue;
    }
    if (!Q_stricmp(cl->pers.netname, s)) {
      return cl;
    }
  }

  // numeric values are just slot numbers
  if (s[0] >= '0' && s[0] <= '9') {
    idnum = Q_atoi(s);
    if (idnum < 0 || idnum >= level.maxclients) {
      Com_Printf("Bad client slot: %i\n", idnum);
      return NULL;
    }

    cl = &level.clients[idnum];
    if (cl->pers.connected == CON_DISCONNECTED) {
      G_Printf("Client %i is not connected\n", idnum);
      return NULL;
    }
    return cl;
  }

  G_Printf("User %s is not on the server\n", s);

  return NULL;
}

// fretn

static bool G_Is_SV_Running() {
  char cvar[MAX_CVAR_VALUE_STRING];
  trap_Cvar_VariableStringBuffer("sv_running", cvar, sizeof(cvar));
  return Q_atoi(cvar);
}

// -fretn

/*
===================
Svcmd_ForceTeam_f

forceteam <player> <team>
===================
*/

void Svcmd_ForceTeam_f(void) {
  gclient_t *cl;
  char str[MAX_TOKEN_CHARS];

  // find the player
  trap_Argv(1, str, sizeof(str));
  cl = ClientForString(str);
  if (!cl) {
    return;
  }

  // set the team
  trap_Argv(2, str, sizeof(str));
  SetTeam(&g_entities[cl - level.clients], str, qfalse, static_cast<weapon_t>(cl->sess.playerWeapon),
          static_cast<weapon_t>(cl->sess.playerWeapon2), qtrue);
}

/*
==================
Svcmd_ResetMatch_f

OSP - multiuse now for both map restarts and total match resets
==================
*/
void Svcmd_ResetMatch_f(qboolean fDoRestart) {
  int i;

  for (i = 0; i < level.numConnectedClients; i++) {
    g_entities[level.sortedClients[i]].client->pers.ready = qfalse;
  }

  if (fDoRestart) {
    trap_SendConsoleCommand(EXEC_APPEND, "map_restart 0\n");
  }
}

// ydnar: modified from maddoc sp func
extern qboolean ReviveEntity(gentity_t *ent, gentity_t *traceEnt);
extern int FindClientByName(char *name);

void Svcmd_RevivePlayer(char *name) {
  int clientNum;
  gentity_t *player;

  if (!g_cheats.integer) {
    trap_SendServerCommand(-1, va("print \"Cheats are not enabled "
                                  "on this server.\n\""));
    return;
  }

  clientNum = FindClientByName(name);
  if (clientNum < 0) {
    return;
  }
  player = &g_entities[clientNum];

  ReviveEntity(player, player);
}

/*
==================
Svcmd_KickNum_f

Kick a user off of the server
==================
*/

static void Svcmd_KickNum_f(void) {
  int timeout = 300;
  int clientNum;
  char name[MAX_TOKEN_CHARS], sTimeout[MAX_TOKEN_CHARS];

  if (!G_Is_SV_Running()) {
    G_Printf("Server is not running.\n");
    return;
  }

  if (trap_Argc() < 2 || trap_Argc() > 3) {
    G_Printf("Usage: kick <client number> [timeout]\n");
    return;
  }

  if (trap_Argc() == 3) {
    trap_Argv(2, sTimeout, sizeof(sTimeout));
    timeout = Q_atoi(sTimeout);
  } else {
    timeout = 300;
  }

  trap_Argv(1, name, sizeof(name));

  if ((clientNum = ClientNumberFromString(NULL, name)) == -1) {
    G_Printf("Client not found!\n");
    return;
  }

  trap_DropClient(clientNum, "player kicked", timeout);
}

void G_AddIpMute(char *ip) {
  int i = 0;
  for (i = 0; i < MAX_IP_MUTES; i++) {
    if (!level.ipMutes[i].inuse) {
      break;
    }
  }

  if (i == MAX_IP_MUTES) {
    return; // No free mutes, start unmuting people!
  }

  Q_strncpyz(level.ipMutes[i].ip, ip, sizeof(level.ipMutes[i].ip));
  level.ipMutes[i].inuse = qtrue;
}

qboolean G_isIPMuted(const char *originalIp) {
  char ip[32] = "\0";
  int i       = 0;
  Q_strncpyz(ip, originalIp, sizeof(ip));

  // Must remove port from ip
  for (i = 0; i < static_cast<int>(strlen(ip)); i++) {
    if (ip[i] == ':') {
      ip[i] = 0;
    }
  }

  for (i = 0; i < MAX_IP_MUTES; i++) {
    if (!level.ipMutes[i].inuse) {
      continue;
    } else {
      if (!Q_stricmp(level.ipMutes[i].ip, ip)) {
        return qtrue;
      }
    }
  }
  return qfalse;
}

void G_RemoveIPMute(char *ip) {
  int i = 0;
  for (i = 0; i < MAX_IP_MUTES; i++) {
    if (!level.ipMutes[i].inuse) {
      continue;
    } else {
      if (!Q_strncmp(level.ipMutes[i].ip, ip, strlen(level.ipMutes[i].ip))) {
        level.ipMutes[i].inuse = qfalse;
        return;
      }
    }
  }
}

void G_ClearIPMutes() {
  int i;
  for (i = 0; i < MAX_IP_MUTES; i++)
    level.ipMutes[i].inuse = qfalse;
}

void AC_ListCheaters() {
  int i = 0;
  for (; i < level.numConnectedClients; i++) {
    int clientNum     = level.sortedClients[i];
    gentity_t *target = g_entities + clientNum;

    if (target->client->cheatDetected) {
      G_Printf("Cheater: %s\n", target->client->pers.netname);
    }
  }
}

void G_ListIPMutes() {
  int i;
  G_Printf("IP Mutes:\n");
  for (i = 0; i < MAX_IP_MUTES; i++) {
    if (level.ipMutes[i].inuse) {
      G_Printf("%s\n", level.ipMutes[i].ip);
    }
  }
}

// -fretn

char *ConcatArgs(int start);

namespace ETJump {
static void dumpEntities() {
  const auto &entities = EntityUtilities::getParsedEntities();

  // check if the vector is empty too in order to avoid dumping an empty
  // file if the user tires to dump without reloading the map
  // the vector is never empty if the map was loaded with 'developer 1'
  // because worldspawn is an entity (and you need a spawnpoint to load the map)
  if (!g_developer.integer || entities.empty()) {
    G_Printf("You must be in developer mode to dump entities.\n"
             "Set ^3'developer 1' ^7and reload the map to dump entities.\n");
    return;
  }

  std::string arg            = ConcatArgs(1);
  const std::string filename = StringUtils::format("maps/%s.ent", arg.empty() ? level.rawmapname : arg);

  try {
    File out(filename, File::Mode::Write);
    std::string contents;

    for (const auto &entity : entities) {
      contents += entity;
    }

    out.write(contents);
    G_Printf("Dumped entities to ^3'%s'\n", filename.c_str());
  } catch (const File::FileIOException &e) {
    G_Printf("Failed to write file ^3'%s'\n", e.what());
  }
}

static void listScriptEvents(const gentity_t *target) {
  if (!target->numScriptEvents) {
    G_Printf("No event blocks found for ^3'%s'\n", target->scriptName);
    return;
  }

  std::string blocks = StringUtils::format("Event blocks of ^3'%s'^7:\n", target->scriptName);

  for (int i = 0; i < target->numScriptEvents; i++) {
    const g_script_event_t &block = target->scriptEvents[i];
    blocks +=
      StringUtils::format("  %s %s\n", gScriptEvents[block.eventNum].eventStr, block.params ? block.params : "");
  }

  G_Printf("%s", blocks.c_str());
}

// fires the event on every entity with the given scriptname, with the caller as the activator
static void fireScriptEvent(gentity_t *ent, const char *name) {
  char event[MAX_QPATH];
  char param[MAX_STRING_TOKENS];
  trap_Argv(2, event, sizeof(event));
  Q_strlwr(event);
  trap_Argv(3, param, sizeof(param)); // empty if not given

  if (G_Script_EventForString(event) < 0) {
    G_Printf("Unknown script event ^3'%s'\n", event);
    return;
  }

  gentity_t *target = nullptr;

  while ((target = G_Find(target, FOFS(scriptName), name)) != nullptr) {
    target->activator = ent;
    G_Script_ScriptEvent(target, event, param);
  }
}

static void runScriptEvent() {
  if (!g_cheats.integer) {
    G_Printf("Cheats are not enabled on this server.\n");
    return;
  }

  const int argc = trap_Argc();

  if (argc < 2 || argc > 4) {
    G_Printf("^3Usage: ^7script_event <scriptname> [event] [parameter]\n"
             "Runs the matching event block of every entity with the given scriptname.\n"
             "The activator will be the player with client number 0\n."
             "Lists the available event blocks if no event is given.\n"
             "Only the script runs, e.g. 'death' does not kill the entity.\n");
    return;
  }

  char name[MAX_STRING_TOKENS];
  trap_Argv(1, name, sizeof(name));

  const gentity_t *target = G_Find(nullptr, FOFS(scriptName), name);

  if (!target) {
    G_Printf("No entity found with scriptname ^3'%s'\n", name);
    return;
  }

  if (argc == 2) {
    // entities sharing a scriptname run the same script, so listing the first one is enough
    listScriptEvents(target);
  } else {
    gentity_t *ent = g_entities[0].client->pers.connected == CON_CONNECTED ? &g_entities[0] : nullptr;
    fireScriptEvent(ent, name);
  }
}
} // namespace ETJump

/*
=================
ConsoleCommand

=================
*/
qboolean ConsoleCommand(void) {
  char cmd[MAX_TOKEN_CHARS];

  trap_Argv(0, cmd, sizeof(cmd));

  if (Q_stricmp(cmd, "entitylist") == 0) {
    Svcmd_EntityList_f();
    return qtrue;
  }

  if (Q_stricmp(cmd, "forceteam") == 0) {
    Svcmd_ForceTeam_f();
    return qtrue;
  }

  if (Q_stricmp(cmd, "game_memory") == 0) {
    Svcmd_GameMem_f();
    return qtrue;
  }

  /*if (Q_stricmp (cmd, "addbot") == 0) {
      Svcmd_AddBot_f();
      return qtrue;
  }
  if (Q_stricmp (cmd, "removebot") == 0) {
      Svcmd_AddBot_f();
      return qtrue;
  }*/
  if (Q_stricmp(cmd, "addip") == 0) {
    Svcmd_AddIP_f();
    return qtrue;
  }

  if (Q_stricmp(cmd, "removeip") == 0) {
    Svcmd_RemoveIP_f();
    return qtrue;
  }

  if (Q_stricmp(cmd, "listip") == 0) {
    trap_SendConsoleCommand(EXEC_INSERT, "g_banIPs\n");
    return qtrue;
  }

  // START - Mad Doc - TDF
  if (Q_stricmp(cmd, "revive") == 0) {
    trap_Argv(1, cmd, sizeof(cmd));
    Svcmd_RevivePlayer(cmd);
    return qtrue;
  }
  // END - Mad Doc - TDF

  // fretn - moved from engine

  if (!Q_stricmp(cmd, "clientkick")) {
    Svcmd_KickNum_f();
    return qtrue;
  }

  if (!Q_stricmp(cmd, "m")) {
    Cmd_PrivateMessage_f(NULL);
    return qtrue;
  }

  if (!Q_stricmp(cmd, "ipmutes")) {
    G_ListIPMutes();
    return qtrue;
  }

  if (!Q_stricmp(cmd, "listcheaters")) {
    AC_ListCheaters();
    return qtrue;
  }

  if (!Q_stricmp(cmd, "mod_information")) {
    G_LogPrintf("%s %s %s\n", GAME_NAME, GAME_VERSION_DATED, __TIME__);
    return qtrue;
  }

  if (!Q_stricmp(cmd, "dumpEntities")) {
    ETJump::dumpEntities();
    return qtrue;
  }

  if (!Q_stricmp(cmd, "script_event")) {
    ETJump::runScriptEvent();
    return qtrue;
  }

  if (OnConsoleCommand()) {
    return qtrue;
  }

  // -fretn

  if (g_dedicated.integer) {
    if (!Q_stricmp(cmd, "qsay")) {
      trap_SendServerCommand(-1, va("chat \"%s\"", ConcatArgs(1)));
      return qtrue;
    } else if (!Q_stricmp(cmd, "enc_qsay")) {
      trap_SendServerCommand(-1, va("enc_chat \"%s\"", ConcatArgs(1)));
      return qtrue;
    } else if (!Q_stricmp(cmd, "cp")) {
      trap_SendServerCommand(-1, va("cp \"%s\n\"", ConcatArgs(1)));
      return qtrue;
    }

    // OSP - console also gets ref command

    // everything else will also be printed as a say command
    //		trap_SendServerCommand( -1, va("cpm \"server:
    //%s\n\"", ConcatArgs(0)
    //)
    //);

    // prints to the console instead now
  }

  return qfalse;
}
