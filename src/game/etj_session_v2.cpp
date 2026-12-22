/*
 * MIT License
 *
 * Copyright (c) 2025 ETJump team <zero@etjump.com>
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

#ifdef NEW_AUTH

  #include "etj_session_v2.h"

  #include "etj_crypto.h"
  #include "etj_filesystem.h"
  #include "etj_func_static_client.h"
  #include "etj_game.h"
  #include "etj_json_utilities.h"
  #include "etj_local.h"
  #include "etj_motd.h"
  #include "etj_printer.h"
  #include "etj_progression_tracker.h"
  #include "etj_save_system.h"
  #include "etj_session_result_types.h"
  #include "etj_timerun_v2.h"
  #include "g_local.h"
  #include "utilities.hpp"

namespace ETJump {
inline constexpr char SESSION_FILE[] = "session/client_%02i.json";

SessionV2::SessionV2(std::unique_ptr<UserRepository> userRepository, std::unique_ptr<Log> log,
                     std::unique_ptr<SynchronizationContext> synchronizationContext)
  : repository(std::move(userRepository)), logger(std::move(log)), sc(std::move(synchronizationContext)) {
  sc->startWorkerThreads(1);
  getExpiringBansForSession();
}

SessionV2::~SessionV2() {
  // stop the workers first, queued tasks still use the repository and logger
  sc->stopWorkerThreads();
  sc         = nullptr;
  repository = nullptr;
  logger     = nullptr;
}

void SessionV2::runFrame() {
  if (level.time > nextUnbanCheckTime) {
    removeExpiredBans();
    nextUnbanCheckTime = level.time + 5000;
  }

  sc->processCompletedTasks();
}

void SessionV2::initClientSession(const int clientNum) {
  resetClient(clientNum);

  char userinfo[MAX_INFO_STRING]{};
  trap_GetUserinfo(clientNum, userinfo, sizeof(userinfo));
  const std::string ip = Utilities::stripIPAddressPort(Info_ValueForKey(userinfo, "ip"));

  // treat listen servers as IPv4, as that's more likely correct
  // there's no way to know for sure whether localhost is IPv4 or IPv6,
  // but this really doesn't matter
  if (ip.find('.') != std::string::npos || ip == "localhost") {
    clients[clientNum].ipv4 = ip;
  } else {
    clients[clientNum].ipv6 = ip;
  }

  clients[clientNum].sessionStartTime = std::time(nullptr);
}

void SessionV2::resetClient(const int clientNum) {
  clients[clientNum].guid.clear();
  clients[clientNum].platform = Constants::OS_DEFAULT;
  clients[clientNum].hwid.clear();
  clients[clientNum].permissions.reset();
  clients[clientNum].ipv4.clear();
  clients[clientNum].ipv6.clear();
  clients[clientNum].sessionStartTime = 0;
  clients[clientNum].permissions.reset();

  clients[clientNum].user  = nullptr;
  clients[clientNum].level = nullptr;
}

void SessionV2::onClientConnect(const int clientNum, const bool firstTime) {
  G_DPrintf("%s called for %i\n", __func__, clientNum);

  if (firstTime) {
    initClientSession(clientNum);
    checkIPBan(clientNum);
  } else {
    if (readSessionData(clientNum)) {
      onAuthSuccess(clientNum);
    }
  }
}

void SessionV2::onClientDisconnect(const int clientNum) {
  G_DPrintf("%s called for %i\n", __func__, clientNum);
  // FIXME: this fires when a banned client tries to connect,
  // resulting in an error getting logged about a null user
  // technically correct, but a bit deceiving
  updateLastSeen(clientNum);
  resetClient(clientNum);

  // TODO: this is probably unnecessary and could be removed,
  //  there will only ever be max 64 of these files anyway
  FileSystem::remove(StringUtils::format(SESSION_FILE, clientNum));
}

void SessionV2::onClientBegin(const gentity_t *ent) {
  const int32_t clientNum = ClientNum(ent);

  G_DPrintf("%s called by %i\n", __func__, clientNum);

  if (clients[clientNum].guid.empty()) {
    G_DPrintf("Requesting authentication from %i\n", clientNum);
    Printer::command(clientNum, Constants::Authentication::AUTH_REQUEST);
  }

  if (!ent->client->sess.motdPrinted) {
    game.motd->printMotd(ent);
    ent->client->sess.motdPrinted = qtrue;
  }

  ETJump::Log::processMessages();
}

void SessionV2::onAuthSuccess(const int32_t clientNum) {
  gentity_t *ent         = g_entities + clientNum;
  const std::string guid = clients[clientNum].guid;
  const bool firstTime   = ent->client->sess.firstTime;
  const std::string func = __func__;

  sc->postTask(
    [this, clientNum, guid] {
      const auto user = repository->getUserData(guid);

      // this should never happen, because we have authenticated already
      if (user.id == 0) {
        throw std::runtime_error(StringUtils::format("Failed to get user data for GUID %s", guid));
      }

      return std::make_unique<GetUserDataResult>(user);
    },
    [this, clientNum, ent, firstTime](std::unique_ptr<SynchronizationContext::ResultBase> userData) {
      auto *const r = dynamic_cast<GetUserDataResult *>(userData.get());

      if (r == nullptr) {
        throw std::runtime_error("GetUserDataResult is null.");
      }

      clients[clientNum].user           = std::make_unique<UserV2>();
      clients[clientNum].user->id       = r->user.id;
      clients[clientNum].user->name     = r->user.name;
      clients[clientNum].user->greeting = r->user.greeting;
      clients[clientNum].user->title    = r->user.title;
      clients[clientNum].user->lastSeen = r->user.lastSeen;
      clients[clientNum].user->commands = r->user.commands;

      clients[clientNum].level = game.levels->GetLevel(r->user.level);

      if (firstTime) {
        printGreeting(clientNum);
        storeNewName(ent);

        if (r->user.lastSeen > 0) {
          Printer::popup(clientNum, StringUtils::format("^5Your last visit was on %s.",
                                                        TimeUtils::Time::fromInt(r->user.lastSeen).toDateTimeString()));
        }

        // mutes expire once map changes, so it only makes sense to check
        // this if the client is connecting for the first time
        if (isMuted(clientNum)) {
          ent->client->sess.muted = qtrue;
        }
      }

      parsePermissions(clientNum);
      game.timerunV2->clientConnect(clientNum, r->user.id);

      // restore per-client state that is keyed by GUID
      if (g_save.integer) {
        saveSystem->loadPositionsFromDatabase(ent);
      }

      progressionTrackers->restoreClientProgression(ent);
      FuncStaticClient::restoreStatesForClient(ent);
    },
    [this, clientNum, func](const std::runtime_error &e) {
      logger->error("%s failed: %s", func, e.what());
    });
}

bool SessionV2::authenticate(const gentity_t *ent) {
  const int argc              = trap_Argc();
  const int clientNum         = ClientNum(ent);
  const std::string cleanName = StringUtils::sanitize(ent->client->pers.netname);
  const std::string invalidResponse =
    StringUtils::format("authentication: Invalid response from %i %s (%s)", clientNum, cleanName, getIP(clientNum));

  // already authenticated (or in progress), don't let the identity be swapped mid-session
  if (!clients[clientNum].guid.empty()) {
    return true;
  }

  // auth response is 'auth <GUID> <OS> <HWIDs>'
  // the amount of HWIDs is dependent on OS
  char osBuf[8]{};
  trap_Argv(2, osBuf, sizeof(osBuf));
  clients[clientNum].platform = Q_atoi(osBuf);

  int numHWIDs = 0;

  switch (clients[clientNum].platform) {
    case Constants::OS_WIN_X86:
    case Constants::OS_WIN_X86_64:
      numHWIDs = Constants::Authentication::HWID_SIZE_WIN;
      break;
    case Constants::OS_LINUX_X86:
    case Constants::OS_LINUX_X86_64:
      numHWIDs = Constants::Authentication::HWID_SIZE_LINUX;
      break;
    case Constants::OS_MACOS_X86_64:
    case Constants::OS_MACOS_AARCH64:
      numHWIDs = Constants::Authentication::HWID_SIZE_MAC;
      break;
    default:
      // would otherwise authenticate with no HWID at all
      Printer::logAdminLn(invalidResponse);
      Printer::logAdminLn(
        StringUtils::format("authentication: Unknown platform '%s' from client %i %s", osBuf, clientNum, cleanName));
      return false;
  }

  const int NUM_EXPECTED_ARGS = 3 + numHWIDs;

  if (argc != NUM_EXPECTED_ARGS) {
    Printer::logAdminLn(invalidResponse);
    return false;
  }

  std::vector<std::string> hwid{};
  hwid.reserve(numHWIDs);
  bool hwidValid = true;

  char guidBuf[MAX_CVAR_VALUE_STRING]{};
  char hwidBuf[MAX_CVAR_VALUE_STRING]{};

  for (int i = 0; i < numHWIDs; i++) {
    trap_Argv(3 + i, hwidBuf, sizeof(hwidBuf));
    bool currentValid = true;

    if (!Crypto::isValidSHA2(hwidBuf)) {
      hwidValid    = false;
      currentValid = false;
    }

    // don't bother hashing invalid HWIDs
    hwid.emplace_back(currentValid ? Crypto::sha2(hwidBuf) : hwidBuf);
  }

  trap_Argv(1, guidBuf, sizeof(guidBuf));

  if (!hwidValid) {
    // servers may allow invalid HWID until the new system is widely
    // tested on larger variety of hardware, and we're confident that
    // it produces valid results
    if (g_allowInvalidHWID.integer) {
      Printer::logAdminLn(
        StringUtils::format("authentication: Allowing bad HWID response due to server settings from client %i %s: %s",
                            clientNum, cleanName, StringUtils::join(hwid, " ")));
    } else {
      Printer::logAdminLn(invalidResponse);
      Printer::logAdminLn(StringUtils::format("authentication: Bad HWID response from client %i %s: %s", clientNum,
                                              cleanName, StringUtils::join(hwid, " ")));
      return false;
    }
  }

  if (!Crypto::isValidSHA2(guidBuf)) {
    Printer::logAdminLn(invalidResponse);
    Printer::logAdminLn(StringUtils::format("authentication: Bad GUID response from client %i %s: %s", clientNum,
                                            cleanName, (guidBuf[0] == '\0' ? "empty guid" : guidBuf)));
    return false;
  }

  clients[clientNum].guid = Crypto::sha2(guidBuf);
  clients[clientNum].hwid = hwid;

  const std::string func  = __func__;
  const std::string &guid = clients[clientNum].guid;
  const int32_t platform  = clients[clientNum].platform;
  const std::string &ipv4 = clients[clientNum].ipv4;
  const std::string &ipv6 = clients[clientNum].ipv6;

  sc->postTask(
    [this, clientNum, guid, hwid, platform, ipv4, ipv6] {
      const auto user = repository->getUserData(guid);

      if (user.guid.empty()) {
        // user.id will be 0 here as it returns an empty user
        return std::make_unique<AuthenticationResult>(user.id, false);
      }

      // check after user data is successfully fetched so we have valid GUID
      if (isBanned(guid, hwid, user.id)) {
        return std::make_unique<AuthenticationResult>(0, true);
      }

      updateHWID(user.id, hwid, platform);
      updateLastKnownIP(user.id, ipv4, ipv6);

      return std::make_unique<AuthenticationResult>(user.id, false);
    },
    [this, clientNum, cleanName, func, guid](std::unique_ptr<SynchronizationContext::ResultBase> userData) {
      const auto result = dynamic_cast<AuthenticationResult *>(userData.get());

      if (result == nullptr) {
        throw std::runtime_error("AuthenticationResult is null.");
      }

      if (result->isBanned) {
        // the banned client may have left and the slot been reused while the task ran
        if (isCurrentClient(clientNum, guid)) {
          dropBannedClient(clientNum);
        }

        return;
      }

      if (result->userID == 0) {
        logger->info("Client %i %s with GUID %s not found in the database, sending migration request", clientNum,
                     cleanName, guid);

        Printer::command(clientNum, Constants::Authentication::GUID_MIGRATE_REQUEST);
      } else {
        onAuthSuccess(clientNum);
      }
    },
    [this, clientNum, cleanName](const std::runtime_error &e) {
      logger->error("Failed to get data for user %i %s - %s", clientNum, cleanName, e.what());
    });

  return true;
}

bool SessionV2::migrateGuid(const gentity_t *ent) {
  const int argc                  = trap_Argc();
  constexpr int NUM_EXPECTED_ARGS = 3;
  const int clientNum             = ClientNum(ent);
  const std::string cleanName     = StringUtils::sanitize(ent->client->pers.netname);
  const std::string spoofAttempt =
    StringUtils::format("authentication: Potential GUID migration spoof attempt by %i %s (%s)", clientNum,
                        cleanName.c_str(), getIP(clientNum));

  // clients must authenticate before they can migrate a GUID
  if (clients[clientNum].guid.empty()) {
    Printer::logAdminLn(spoofAttempt);
    return false;
  }

  // client sends 'guid_migrate <oldGuid> <migrationType>'
  if (argc != NUM_EXPECTED_ARGS) {
    Printer::logAdminLn(spoofAttempt);
    return false;
  }

  char guidBuf[MAX_TOKEN_CHARS]{};
  trap_Argv(1, guidBuf, sizeof(guidBuf));

  if (!Crypto::isValidSHA1(guidBuf)) {
    Printer::logAdminLn(spoofAttempt);
    return false;
  }

  const std::string oldGuid = Crypto::sha1(guidBuf);

  char typeBuf[2]{};
  trap_Argv(2, typeBuf, sizeof(typeBuf));
  const auto migrationType = static_cast<Constants::Authentication::MigrationType>(Q_atoi(typeBuf));

  const auto &client                   = clients[clientNum];
  const std::string &guid              = client.guid;
  const std::vector<std::string> &hwid = client.hwid;
  const int32_t platform               = client.platform;
  const std::string &ipv4              = client.ipv4;
  const std::string &ipv6              = client.ipv6;

  sc->postTask(
    [this, oldGuid, clientNum, migrationType, guid, hwid, platform, ipv4, ipv6] {
      const auto legacyAuth = repository->getLegacyAuthData(oldGuid);
      const auto user       = repository->getUserData(legacyAuth.userID);

      // this can happen if the user tries to authenticate using
      // an old GUID that has never been registered on the server,
      // and is also visiting for the first time (new GUID not in the db)
      if (user.id == 0) {
        return std::make_unique<GuidMigrationResult>(user.id, false, false, "");
      }

      if (isBanned(guid, hwid, user.id, oldGuid)) {
        return std::make_unique<GuidMigrationResult>(user.id, false, true, "");
      }

      // the account is already associated with the GUID we're currently using,
      // so there is nothing to migrate
      if (!guid.empty() && user.guid == guid) {
        return std::make_unique<GuidMigrationResult>(
          user.id, false, false, "Your current GUID is already linked to your old GUID. Nothing to do.\n");
      }

      // forced manual migration overrides the GUID in the database,
      // otherwise we only perform migration if the GUID in database is empty
      if (migrationType != Constants::Authentication::MigrationType::MANUAL_FORCE && !user.guid.empty()) {
        return std::make_unique<GuidMigrationResult>(
          user.id, false, false,
          "Your old GUID is already linked to a different GUID on this server.\n"
          "Run 'migrateGuid -f' to link it to your current GUID instead.\n"
          "Warning: this discards the data associated with your current GUID and cannot be undone.\n");
      }

      repository->migrateGuid(user.id, guid);

      // update HWID + last know IP, since we didn't do this during auth
      updateHWID(user.id, hwid, platform);
      updateLastKnownIP(user.id, ipv4, ipv6);

      return std::make_unique<GuidMigrationResult>(
        user.id, true, false,
        "Old GUID migrated successfully. Your old user data is now linked to your current GUID.\n");
    },
    [this, clientNum, cleanName, guid](std::unique_ptr<SynchronizationContext::ResultBase> legacyAuthData) {
      const auto *const result = dynamic_cast<GuidMigrationResult *>(legacyAuthData.get());

      if (result == nullptr) {
        throw std::runtime_error("GuidMigrationResults is null.");
      }

      if (result->isBanned) {
        // the banned client may have left and the slot been reused while the task ran
        if (isCurrentClient(clientNum, guid)) {
          dropBannedClient(clientNum);
        }

        return;
      }

      if (result->userID == 0) {
        addNewUser(clientNum);
        return;
      }

      if (result->migrated) {
        logger->info("GUID migration successfully performed for client %i %s.", clientNum, cleanName);
      } else {
        logger->info("No GUID migration performed for client %i %s.", clientNum, cleanName);
      }

      Printer::console(clientNum, result->message);

      if (result->migrated) {
        onAuthSuccess(clientNum);
      }
    },
    [this, clientNum, cleanName](const std::runtime_error &e) {
      Printer::console(clientNum, StringUtils::format("GUID migration failed: %s\n", e.what()));
      logger->error("GUID migration failed for client %i %s: %s", clientNum, cleanName, e.what());
    });

  return true;
}

void SessionV2::addNewUser(const int32_t clientNum) {
  // a client must authenticate before it can be added to the database
  if (clients[clientNum].guid.empty()) {
    logger->info("Refusing to add a new user for client %i with an empty GUID.", clientNum);
    return;
  }

  const std::string &name              = (g_entities + clientNum)->client->pers.netname;
  const std::string &guid              = clients[clientNum].guid;
  const std::string &ipv4              = clients[clientNum].ipv4;
  const std::string &ipv6              = clients[clientNum].ipv6;
  const std::vector<std::string> &hwid = clients[clientNum].hwid;
  const int32_t platform               = clients[clientNum].platform;

  sc->postTask(
    [this, clientNum, name, guid, ipv4, ipv6, hwid, platform] {
      UserModels::User user{};
      user.name = name;
      user.guid = guid;
      user.ipv4 = ipv4;
      user.ipv6 = ipv6;

      // repeated 'guid_migrate_fail', the user was already added
      if (repository->getUserID(guid) != 0) {
        return std::make_unique<AddUserResult>(0, "User already exists in the database, not adding again.");
      }

      // a new GUID is the first thing a banned player gets by deleting their
      // auth files, so the HWID must be checked before registering it
      if (isBanned(guid, hwid, 0)) {
        return std::make_unique<AddUserResult>(0, "Refusing to add a banned client as a new user.", true);
      }

      repository->addNewUser(user);

      // now that the user is in the db, we have a valid ID,
      // so we can store the HWIDs for the current user ID
      const int userID = repository->getUserID(guid);

      // TODO: remove the entry from DB if this fails?
      if (userID == 0) {
        throw std::runtime_error(StringUtils::format("Failed to get user id for GUID '%s'.", guid));
      }

      updateHWID(userID, hwid, platform);
      updateLastKnownIP(userID, ipv4, ipv6);

      return std::make_unique<AddUserResult>(userID, "Successfully added new user to the database.");
    },
    [this, clientNum, guid](std::unique_ptr<SynchronizationContext::ResultBase> addUserResult) {
      const auto *const result = dynamic_cast<AddUserResult *>(addUserResult.get());

      if (result == nullptr) {
        throw std::runtime_error("AddUserResult is null.");
      }

      logger->info(result->message);

      if (result->isBanned) {
        // the banned client may have left and the slot been reused while the task ran
        if (isCurrentClient(clientNum, guid)) {
          dropBannedClient(clientNum);
        }

        return;
      }

      if (result->userID != 0) {
        onAuthSuccess(clientNum);
      }
    },
    [this, clientNum](const std::runtime_error &e) {
      logger->error("Failed to add new user: %s", e.what());
      Printer::console(clientNum, "Failed to register your GUID with the server. Try reconnecting. "
                                  "If the problem persists, please report this to the developers.\n");
    });
}

// NOTE: this performs database operations, don't call this on the main thread!
void SessionV2::updateHWID(const int userID, const std::vector<std::string> &hwid, const int32_t platform) const {
  // if we're allowing invalid HWIDs, don't add them to the database!
  if (g_allowInvalidHWID.integer) {
    for (const auto &id : hwid) {
      if (StringUtils::startsWith(id, "NOHWID_")) {
        return;
      }
    }
  }

  // Since we're potentially updating HWID, we only need to check the existing ones for the users current platform.
  // HWID updates are best-effort, a failure here shouldn't fail authentication.
  try {
    const auto userHWIDs          = repository->getHWIDsForUsersPlatform(userID, platform);
    const std::string currentHWID = StringUtils::join(hwid, ",");

    // add the current one if it's not found in the database
    const bool known = std::any_of(userHWIDs.cbegin(), userHWIDs.cend(), [&currentHWID](const auto &userHWID) {
      return userHWID.hwid == currentHWID;
    });

    if (!known) {
      UserModels::UserHWID newHWID{};
      newHWID.userID   = userID;
      newHWID.platform = platform;
      newHWID.hwid     = currentHWID;
      repository->addHwid(newHWID);
    }
  } catch (const std::exception &e) {
    logger->error("Failed to update HWID for user %i: %s", userID, e.what());
  }
}

// NOTE: this performs database operations, don't call this on the main thread!
void SessionV2::updateLastKnownIP(const int32_t userID, const std::string &ipv4, const std::string &ipv6) const {
  // IP updates are best-effort, a failure here shouldn't fail authentication
  try {
    // a client connects using either IPv4 or IPv6, so only one of these is filled during a session
    // TODO: do we want to exclude 'localhost' here?
    if (!ipv4.empty()) {
      repository->updateIPv4(userID, ipv4);
    } else {
      repository->updateIPv6(userID, ipv6);
    }
  } catch (const std::exception &e) {
    logger->error("Failed to update last known IP for user %i: %s", userID, e.what());
  }
}

void SessionV2::updateLastSeen(const int32_t clientNum) {
  if (clients[clientNum].user == nullptr) {
    logger->error("%s: clientNum %i has a null 'user'.", __func__, clientNum);
    return;
  }

  const time_t t = std::time(nullptr);

  // capture this in the lambdas, as we reset the client right after calling
  // this, so the id might not be valid if we try to use it directly
  const int32_t id       = clients[clientNum].user->id;
  const std::string func = __func__;

  sc->postTask(
    [this, clientNum, id, t] {
      repository->updateLastSeen(id, t);
      return std::make_unique<UpdateLastSeenResult>(StringUtils::format("Updated last seen timestamp for user %i", id));
    },
    [this, id](std::unique_ptr<SynchronizationContext::ResultBase> updateLastSeenResult) {
      auto *const r = dynamic_cast<UpdateLastSeenResult *>(updateLastSeenResult.get());

      if (r == nullptr) {
        throw std::runtime_error("UpdateLastSeenResult is null.");
      }

      logger->info(r->message);
    },
    [this, id, func](const std::runtime_error &e) {
      logger->error("%s: %s", func, e.what());
    });
}

void SessionV2::parsePermissions(const int32_t clientNum) {
  clients[clientNum].permissions.reset();

  // not authenticated yet, no permissions until onAuthSuccess sets these
  if (!clients[clientNum].level || !clients[clientNum].user) {
    return;
  }

  // any per-user commands will override the commands defined by the level
  std::string commands = clients[clientNum].level->commands + clients[clientNum].user->commands;
  bool allow           = true;

  for (size_t i = 0; i < commands.length(); i++) {
    char c = commands.at(i);

    if (allow) {
      if (c == '*') {
        // allow all commands
        clients[clientNum].permissions.set();
      } else if (c == '+') {
        // ignore '+'
        continue;
      } else if (c == '-') {
        allow = false;
      } else {
        clients[clientNum].permissions.set(c, true);
      }
    } else {
      if (c == '*') {
        // ignore '*' if 'allow' is false
        continue;
      }

      if (c == '+') {
        allow = true;
      } else {
        clients[clientNum].permissions.set(c, false);
      }
    }
  }
}

std::bitset<MAX_COMMANDS> SessionV2::getPermissions(const gentity_t *ent) const {
  // null 'ent' means console, give all permissions
  if (!ent) {
    return std::bitset<MAX_COMMANDS>().set();
  }

  return clients[ClientNum(ent)].permissions;
}

bool SessionV2::hasPermission(const gentity_t *ent, const char flag) const {
  // null 'ent' means console, same as getPermissions
  if (!ent) {
    return true;
  }

  return clients[ClientNum(ent)].permissions[flag];
}

int32_t SessionV2::getID(const int32_t clientNum) const {
  if (!clients[clientNum].user) {
    return -1;
  }

  return clients[clientNum].user->id;
}

std::string SessionV2::getGUID(const int32_t clientNum) const {
  return clients[clientNum].guid;
}

int32_t SessionV2::getLevel(const gentity_t *ent) const {
  if (!clients[ClientNum(ent)].level) {
    return -1;
  }

  return clients[ClientNum(ent)].level->level;
}

const UserV2 *SessionV2::getUser(const int32_t clientNum) const {
  return clients[clientNum].user.get();
}

const Levels::Level *SessionV2::getLevel(const int32_t clientNum) const {
  return clients[clientNum].level;
}

int64_t SessionV2::getSessionStartTime(const int32_t clientNum) const {
  return clients[clientNum].sessionStartTime;
}

void SessionV2::storeNewName(const gentity_t *ent) const {
  const int32_t clientNum      = ClientNum(ent);
  const int32_t id             = clients[clientNum].user->id;
  const std::string clientName = ent->client->pers.netname;
  const std::string func       = __func__;

  sc->postTask(
    [this, id, clientName] {
      UserModels::Name name{};
      name.name      = clientName;
      name.cleanName = StringUtils::sanitize(clientName, true);
      name.userID    = id;

      std::string message;

      if (repository->addNewName(name)) {
        message = StringUtils::format("Added new nickname '%s' for user %i", name.name, name.userID);
      }

      return std::make_unique<AddNewNameResult>(message);
    },
    [this](std::unique_ptr<SynchronizationContext::ResultBase> addNewNameResult) {
      auto *const r = dynamic_cast<AddNewNameResult *>(addNewNameResult.get());

      if (r == nullptr) {
        throw std::runtime_error("AddNewNameResult is null");
      }

      if (!r->message.empty()) {
        logger->info(r->message);
      }
    },
    [this, func](const std::runtime_error &e) {
      logger->error("%s: %s", func, e.what());
    });
}

void SessionV2::listUsers(const gentity_t *ent, const int32_t page) const {
  const int32_t clientNum = ent ? ClientNum(ent) : Printer::CONSOLE_CLIENT_NUMBER;
  const std::string func  = __func__;

  sc->postTask(
    [this] {
      const auto users = repository->getUsers();
      return std::make_unique<GetUsersResult>(users);
    },
    [this, clientNum, page](std::unique_ptr<SynchronizationContext::ResultBase> getUsersResult) {
      auto *const r = dynamic_cast<GetUsersResult *>(getUsersResult.get());

      if (r == nullptr) {
        throw std::runtime_error("GetUsersResult is null.");
      }

      if (r->users.empty()) {
        Printer::chat(clientNum, "^3listusers: ^7no users found in the database.");
        return;
      }

      constexpr int32_t USERS_PER_PAGE = 20;
      const auto size                  = static_cast<uint32_t>(r->users.size());
      const uint32_t pages             = (size + USERS_PER_PAGE - 1) / USERS_PER_PAGE;

      if (page < 1 || page > pages) {
        Printer::chat(clientNum, "^3listusers: ^7invalid page.");
        return;
      }

      Printer::chat(clientNum, "^3listusers: ^7check console for more information.");

      const time_t t       = std::time(nullptr);
      const uint32_t start = (page - 1) * USERS_PER_PAGE;
      const uint32_t end   = std::min(start + USERS_PER_PAGE, size);

      std::string msg  = StringUtils::format("Listing page ^3%i ^7of ^3%i\n", page, pages);
      msg             += StringUtils::format("^7%-6s %-10s %-15s %-36s\n", "ID", "Level", "Last seen", "Name");

      for (uint32_t i = start; i < end; i++) {
        msg +=
          StringUtils::format("^7%-6i %-10i %-15s %-36s\n", r->users[i].id, r->users[i].level,
                              r->users[i].lastSeen > 0
                                ? TimeStampDifferenceToString(static_cast<int32_t>(t - r->users[i].lastSeen)) + " ago"
                                : "N/A",
                              r->users[i].name);
      }

      Printer::console(clientNum, msg);
    },
    [this, func](const std::runtime_error &e) {
      logger->error("%s: %s", func, e.what());
    });
}

void SessionV2::listUsernames(const gentity_t *ent, const int32_t id) const {
  const int32_t clientNum = ent ? ClientNum(ent) : Printer::CONSOLE_CLIENT_NUMBER;
  const std::string func  = __func__;

  sc->postTask(
    [this, id] {
      const auto usernames = repository->getUserNames(id);
      return std::make_unique<GetUserNamesResult>(usernames);
    },
    [this, clientNum, id](std::unique_ptr<SynchronizationContext::ResultBase> getUserNamesResult) {
      auto *const r = dynamic_cast<GetUserNamesResult *>(getUserNamesResult.get());

      if (r == nullptr) {
        throw std::runtime_error("GetUserNamesResult is null.");
      }

      if (r->usernames.empty()) {
        Printer::chat(clientNum, StringUtils::format("^3listusernames: ^7couldn't find any names with id ^3%i", id));
        return;
      }

      Printer::chat(clientNum, "^3listusernames: ^7check console for more information.");

      std::string msg =
        StringUtils::format("Found ^3%i ^7usernames for ID ^3%i^7:\n", static_cast<int32_t>(r->usernames.size()), id);

      for (const auto &name : r->usernames) {
        msg += name + "\n^7";
      }

      Printer::console(clientNum, msg);
    },
    [this, func](const std::runtime_error &e) {
      logger->error("%s: %s", func, e.what());
    });
}

void SessionV2::findUser(const gentity_t *ent, const std::string &name) const {
  // query is case-insensitive, so we just need to strip color codes
  const std::string cleanName = StringUtils::sanitize(name);
  const int32_t clientNum     = ent ? ClientNum(ent) : Printer::CONSOLE_CLIENT_NUMBER;
  const std::string func      = __func__;

  sc->postTask(
    [this, cleanName] {
      const auto users = repository->getUsersByName(cleanName);
      return std::make_unique<GetUsersByNameResult>(users);
    },
    [this, clientNum, cleanName](std::unique_ptr<SynchronizationContext::ResultBase> getUsersByNameResult) {
      auto *const r = dynamic_cast<GetUsersByNameResult *>(getUsersByNameResult.get());

      if (r == nullptr) {
        throw std::runtime_error("GetUsersByNameResult is null.");
      }

      if (r->users.empty()) {
        Printer::chat(clientNum, StringUtils::format("^3finduser: ^7no users found with name ^3'%s'^7.", cleanName));
        return;
      }

      Printer::chat(clientNum, "^3finduser: ^7check console for more information.");
      std::string msg = StringUtils::format("Listing users matching the name ^3'%s' ^7(max 20 results)\n\n"
                                            "ID       Name\n",
                                            cleanName);

      for (const auto &[id, name] : r->users) {
        msg += StringUtils::format("%-8d %-36s^7\n", id, name);
      }

      Printer::console(clientNum, msg);
    },
    [this, func](const std::runtime_error &e) {
      logger->error("%s: %s", func, e.what());
    });
}

void SessionV2::userInfo(const gentity_t *ent, const int32_t id) const {
  const int32_t clientNum = ent ? ClientNum(ent) : Printer::CONSOLE_CLIENT_NUMBER;
  const std::string func  = __func__;

  sc->postTask(
    [this, id] {
      const UserModels::User user = repository->getUserData(id);

      // if this user hasn't migrated from old GUID yet,
      // grab legacy auth data as well so we can display the old GUID
      std::optional<UserModels::LegacyAuth> legacyAuth;

      if (user.guid.empty()) {
        legacyAuth = repository->getLegacyAuthData(id);
      }

      return std::make_unique<GetUserDataResult>(user, legacyAuth);
    },
    [this, clientNum, id](std::unique_ptr<SynchronizationContext::ResultBase> getUserDataResult) {
      auto *const r = dynamic_cast<GetUserDataResult *>(getUserDataResult.get());

      if (r == nullptr) {
        throw std::runtime_error("GetUserDataResult is null.");
      }

      if (r->user.id == 0) {
        Printer::chat(clientNum, "^3userinfo: ^7no user found with id ^3" + std::to_string(id));
        return;
      }

      Printer::chat(clientNum, "^3userinfo: ^7check console for more information.");

      std::string guid = r->user.guid;

      if (guid.empty() && r->legacyAuth.has_value()) {
        guid = !r->legacyAuth.value().guid.empty() ? r->legacyAuth.value().guid : "N/A";
      }

      const std::string ipv4 = !r->user.ipv4.empty() ? r->user.ipv4 : "N/A";
      const std::string ipv6 = !r->user.ipv6.empty() ? r->user.ipv6 : "N/A";
      const std::string lastSeen =
        r->user.lastSeen > 0 ? TimeUtils::Time::fromInt(r->user.lastSeen).toDateTimeString() : "N/A";

      std::string msg = StringUtils::format("^5ID: ^7%d\n"
                                            "^5GUID: ^7%s\n"
                                            "^5Last IPv4: ^7%s\n"
                                            "^5Last IPv6: ^7%s\n"
                                            "^5Level: ^7%d\n"
                                            "^5Last seen:^7 %s\n"
                                            "^5Name: ^7%s\n"
                                            "^5Title: ^7%s\n"
                                            "^5Commands: ^7%s\n"
                                            "^5Greeting: ^7%s\n",
                                            r->user.id, guid, ipv4, ipv6, r->user.level, lastSeen, r->user.name,
                                            r->user.title, r->user.commands, r->user.greeting);

      Printer::console(clientNum, msg);
    },
    [this, func](const std::runtime_error &e) {
      logger->error("%s: %s", func, e.what());
    });
}

void SessionV2::editUser(const gentity_t *ent, const UserModels::EditUserParams &params) {
  const int32_t clientNum = ent ? ClientNum(ent) : Printer::CONSOLE_CLIENT_NUMBER;
  const std::string func  = __func__;

  sc->postTask(
    [this, params] {
      if (!repository->userExists(params.id)) {
        return std::make_unique<EditUserResult>(
          StringUtils::format("^3edituser: ^7no user found with id ^3%i", params.id), CLIENT_NOT_CONNECTED);
      }

      repository->editUser(params);

      return std::make_unique<EditUserResult>(
        StringUtils::format("^3edituser: ^7successfully updated user ^3%i", params.id), clientNumFromID(params.id));
    },
    [this, clientNum, params](std::unique_ptr<SynchronizationContext::ResultBase> editUserResult) {
      auto *const r = dynamic_cast<EditUserResult *>(editUserResult.get());

      if (r == nullptr) {
        throw std::runtime_error("EditUserResult is null.");
      }

      Printer::chat(clientNum, r->message);

      // update the client's in-memory data
      if (r->clientNum != CLIENT_NOT_CONNECTED) {
        if (params.commands.has_value()) {
          clients[r->clientNum].user->commands = params.commands.value();
          parsePermissions(r->clientNum);
        }

        if (params.greeting.has_value()) {
          clients[r->clientNum].user->greeting = params.greeting.value();
        }

        if (params.title.has_value()) {
          clients[r->clientNum].user->title = params.title.value();
        }
      }
    },
    [this, func](const std::runtime_error &e) {
      logger->error("%s: %s", func, e.what());
    });
}

void SessionV2::listBans(const gentity_t *ent, const int32_t page) const {
  const int32_t clientNum = ent ? ClientNum(ent) : Printer::CONSOLE_CLIENT_NUMBER;
  const std::string func  = __func__;

  sc->postTask(
    [this] {
      // this returns a lot of unneeded data for now, but in the future
      // we probably want to use it for better output
      const auto bans = repository->getBans();
      return std::make_unique<GetBansResult>(bans);
    },
    [this, clientNum, page](std::unique_ptr<SynchronizationContext::ResultBase> getBansResult) {
      auto *const r = dynamic_cast<GetBansResult *>(getBansResult.get());

      if (r == nullptr) {
        throw std::runtime_error("GetBanResult is null.");
      }

      if (r->bans.empty()) {
        Printer::chat(clientNum, "^3listbans: ^7no bans found in the database.");
        return;
      }

      constexpr int32_t BANS_PER_PAGE = 10;
      const auto size                 = static_cast<uint32_t>(r->bans.size());
      const uint32_t pages            = (size + BANS_PER_PAGE - 1) / BANS_PER_PAGE;

      if (page < 1 || page > pages) {
        Printer::chat(clientNum, "^3listbans: ^7invalid page.");
        return;
      }

      const uint32_t start = (page - 1) * BANS_PER_PAGE;
      const uint32_t end   = std::min(start + BANS_PER_PAGE, size);

      Printer::chat(clientNum, "^3listbans: ^7check console for more information.");

      std::string msg = StringUtils::format("^7Showing page ^3%i ^7of ^3%i\n", page, pages);

      // FIXME: this formatting is terrible, but it cannot really be fixed
      // properly because we run out of space on a single line.
      // We should display a bit less information here, and have a separate
      // '!baninfo <id>' command to display more detailed information
      // about a specific ban.
      for (uint32_t i = start; i < end; i++) {
        msg += StringUtils::format(
          "^7%-3i %s ^7%s %s ^7%s %s\n", r->bans[i].banID, r->bans[i].name, r->bans[i].banDate, r->bans[i].bannedBy,
          r->bans[i].expires > 0 ? TimeUtils::Time::fromInt(r->bans[i].expires).toDateTimeString() : "Never",
          r->bans[i].reason);
      }

      Printer::console(clientNum, msg);
    },
    [this, func](const std::runtime_error &e) {
      logger->error("%s: %s", func, e.what());
    });
}

/*
 * When this function gets called via '!setlevel' command,
 * the following checks should have already been done:
 * - 'params.level' is a valid number
 * - 'params.level' is a valid level that exists
 * - if 'params.id' is set, it's a valid number
 * - if 'params.targetClientNum' is set, it's a valid client
 * - if executing this as a client (not console),
 *   'params.level' isn't higher than your current level
 */
void SessionV2::setLevel(const gentity_t *ent, const UserModels::SetLevelParams &params) {
  const int32_t clientNum = ent ? ClientNum(ent) : Printer::CONSOLE_CLIENT_NUMBER;
  const std::string func  = __func__;

  sc->postTask(
    [this, clientNum, params] {
      int32_t targetUserLevel = 0;
      int32_t targetClientNum = CLIENT_NOT_CONNECTED;

      // e.g. the target is still connecting, or ignored the auth request
      if (params.targetClientNum.has_value()) {
        const auto &target = clients[params.targetClientNum.value()];

        if (!target.level || !target.user) {
          return std::make_unique<SetLevelResult>("^3setlevel: ^7target has not finished authenticating yet.");
        }
      }

      // if 'id' is set, ensure it's a valid user
      if (params.id.has_value()) {
        // if the user is connected, we don't need to check the database
        targetClientNum = clientNumFromID(params.id.value());

        if (targetClientNum == CLIENT_NOT_CONNECTED) {
          const auto targetUser = repository->getUserData(params.id.value());

          if (targetUser.id == 0) {
            return std::make_unique<SetLevelResult>(
              StringUtils::format("^3setlevel: user with id ^3%i ^7does not exist.", params.id.value()));
          }

          targetUserLevel = targetUser.level;
        } else {
          targetUserLevel = clients[targetClientNum].level->level;
        }
      } else if (params.targetClientNum.has_value()) {
        targetClientNum = params.targetClientNum.value();
        targetUserLevel = clients[targetClientNum].level->level;
      } else {
        // shouldn't happen, 'id' or 'targetClientNum' should always be set
        Printer::chat(clientNum,
                      "^3setlevel: ^7no valid target found. This is a bug, please report this to the developers.");
        throw std::runtime_error(StringUtils::format(
          "called by client %i with no valid target! (id: %s targetClientNum: %s)", clientNum,
          params.id.has_value() ? std::to_string(params.id.value()) : "null",
          params.targetClientNum.has_value() ? std::to_string(params.targetClientNum.value()) : "null"));
      }

      if (params.level == targetUserLevel) {
        return std::make_unique<SetLevelResult>(
          StringUtils::format("^3setlevel: ^7targeted user is already a level ^3%i ^7user.", params.level));
      }

      // server can set any level to anyone
      if (clientNum != Printer::CONSOLE_CLIENT_NUMBER) {
        if (targetUserLevel > clients[clientNum].level->level) {
          return (std::make_unique<SetLevelResult>("^3setlevel: ^7you can't set the level of a fellow admin."));
        }
      }

      if (params.id.has_value()) {
        repository->setLevel(params.id.value(), params.level);
        std::optional<std::string> messageOther;

        // if the targeted user is online, update their in-memory
        // level and permissions, and send a message to them
        if (targetClientNum != CLIENT_NOT_CONNECTED) {
          clients[targetClientNum].level = game.levels->GetLevel(params.level);
          parsePermissions(targetClientNum);

          messageOther = StringUtils::format("^3setlevel: ^7you are now a level ^3%i ^7user (%s^7).", params.level,
                                             clients[targetClientNum].level->name);
        }

        return std::make_unique<SetLevelResult>(
          StringUtils::format("^3setlevel: ^7user with id ^3%i ^7is now a level ^3%i ^7user.", params.id.value(),
                              params.level),
          messageOther.has_value() ? messageOther : std::nullopt);
      }

      repository->setLevel(clients[targetClientNum].user->id, params.level);

      clients[targetClientNum].level = game.levels->GetLevel(params.level);
      parsePermissions(targetClientNum);

      return std::make_unique<SetLevelResult>(
        StringUtils::format("^3setlevel: ^7%s^7 is now a level ^3%i ^7user.",
                            (g_entities + targetClientNum)->client->pers.netname, params.level),
        StringUtils::format("^3setlevel: ^7you are now a level ^3%i ^7user (%s^7).", params.level,
                            clients[targetClientNum].level->name));
    },
    [this, clientNum, params, func](std::unique_ptr<SynchronizationContext::ResultBase> setLevelResult) {
      const auto *const r = dynamic_cast<SetLevelResult *>(setLevelResult.get());

      if (r == nullptr) {
        throw std::runtime_error("SetLevelResult is null.");
      }

      Printer::chat(clientNum, r->messageSelf);

      if (r->messageOther.has_value()) {
        // this shouldn't happen, but let's not crash the server in case
        // there's a logic bug somewhere in the task, as it is quite complex
        if (!params.id.has_value() && !params.targetClientNum.has_value()) {
          logger->error("%s: callback reached with no valid 'id' or 'targetClientNum'!", func);
        } else {
          // NOTE: don't use .value_or() here!
          // either 'params.targetClientNum' or 'params.id' is always null
          Printer::chat(params.targetClientNum.has_value() ? params.targetClientNum.value()
                                                           : clientNumFromID(params.id.value()),
                        r->messageOther.value());
        }
      }
    },
    [this, func](const std::runtime_error &e) {
      logger->error("%s: %s", func, e.what());
    });
}

void SessionV2::deleteLevel(const gentity_t *ent, const int32_t deletedLevel) {
  const int32_t clientNum = ent ? ClientNum(ent) : Printer::CONSOLE_CLIENT_NUMBER;
  const std::string func  = __func__;

  sc->postTask(
    [this, clientNum, deletedLevel] {
      std::vector<int32_t> connectedClients;
      connectedClients.reserve(level.numConnectedClients);

      // store any connected clients who's level is getting deleted
      for (int32_t i = 0; i < level.numConnectedClients; i++) {
        const int32_t cnum = level.sortedClients[i];

        if (clients[cnum].level && clients[cnum].level->level == deletedLevel) {
          connectedClients.emplace_back(cnum);
        }
      }

      // this should never fail, we've already checked that the level exists
      if (!game.levels->Delete(deletedLevel)) {
        Printer::chat(
          clientNum,
          StringUtils::format(
            "^3deletelevel: ^7level ^3%i ^7doesn't exist. This is a bug, please report this to the developers.",
            deletedLevel));
        throw std::runtime_error(StringUtils::format(
          "client %i tried to delete level %i that doesn't exist, but the level was already verified to exist earlier!",
          clientNum, deletedLevel));
      }

      const int32_t affectedUsers = repository->deleteLevel(deletedLevel);

      return std::make_unique<DeleteLevelResult>(affectedUsers, connectedClients);
    },
    [this, clientNum, deletedLevel](std::unique_ptr<SynchronizationContext::ResultBase> deleteLevelResult) {
      const auto *const r = dynamic_cast<DeleteLevelResult *>(deleteLevelResult.get());

      if (r == nullptr) {
        throw std::runtime_error("DeleteLevelResult is null.");
      }

      Printer::chat(clientNum,
                    StringUtils::format("^3deletelevel: ^7level ^3%i ^7was deleted. ^3%i ^7%s been set to level 0.",
                                        deletedLevel, r->numAffectedClients,
                                        r->numAffectedClients == 1 ? "user has" : "users have"));

      for (const auto &cl : r->connectedClients) {
        clients[cl].level = game.levels->GetLevel(0);
        parsePermissions(cl);

        Printer::chat(
          cl, StringUtils::format(
                "^3deletelevel: ^7your previous level ^3%i ^7has been deleted. You are now a level ^30 ^7user (%s^7).",
                deletedLevel, clients[cl].level->name));
      }
    },
    [this, func](const std::runtime_error &e) {
      logger->error("%s: %s", func, e.what());
    });
}

void SessionV2::ban(const gentity_t *ent, const UserModels::BanParams &params) {
  const std::string func   = __func__;
  int32_t clientNum        = Printer::CONSOLE_CLIENT_NUMBER;
  int32_t clientAdminLevel = 0;

  if (ent) {
    clientNum        = ClientNum(ent);
    clientAdminLevel = clients[clientNum].level->level;
  }

  // snapshot the target's live data so a ban doesn't depend on the database
  // metadata being up to date, and so the worker task doesn't read client
  // state that might have changed by the time it runs
  std::vector<std::string> liveHwid;
  int32_t livePlatform = Constants::OS_DEFAULT;
  std::string liveIpv4;
  std::string liveIpv6;
  std::string liveName;

  if (params.targetClientNum.has_value()) {
    const int32_t targetNum = params.targetClientNum.value();

    if (g_entities[targetNum].client) {
      const auto &target = clients[targetNum];

      liveHwid     = target.hwid;
      livePlatform = target.platform;
      liveIpv4     = target.ipv4;
      liveIpv6     = target.ipv6;
      liveName     = g_entities[targetNum].client->pers.netname;
    }
  }

  sc->postTask(
    [this, params, clientNum, clientAdminLevel, liveHwid, livePlatform, liveIpv4, liveIpv6, liveName]() {
      const auto target = repository->getUserData(params.id);

      if (target.id == 0) {
        return std::make_unique<BanResult>(
          StringUtils::format("^3ban: ^7user with ID ^3%i ^7does not exist.", params.id), 0, 0);
      }

      if (clientNum != Printer::CONSOLE_CLIENT_NUMBER && clientAdminLevel <= target.level) {
        return std::make_unique<BanResult>("^3ban: ^7you cannot ban a fellow admin.", 0, 0);
      }

      const auto legacyAuth = repository->getLegacyAuthData(target.id);
      const auto hwidData   = repository->getHWIDsForUser(target.id);

      std::time_t t = std::time(nullptr);

      UserModels::BanUserParams ban;
      ban.id          = params.id;
      ban.name        = params.targetClientNum.has_value() && !liveName.empty() ? liveName : target.name;
      ban.bannedBy    = params.bannedBy;
      ban.banDate     = TimeUtils::Time::fromInt(t).toDateTimeString();
      ban.expires     = params.expires == 0 ? params.expires : params.expires + t;
      ban.reason      = params.reason;
      ban.parentBanId = 0; // FIXME: actually handle this in the command
      ban.guid        = target.guid;
      ban.ipv4        = !liveIpv4.empty() ? liveIpv4 : target.ipv4;
      ban.ipv6        = !liveIpv6.empty() ? liveIpv6 : target.ipv6;
      ban.legacyGUID  = legacyAuth.guid != "MALFORMED_ENTRY" ? legacyAuth.guid : "";
      ban.legacyHWID  = legacyAuth.hwid != "MALFORMED_ENTRY" ? legacyAuth.hwid : "";

      for (const auto &data : hwidData) {
        UserModels::HWIDBanParams hwidBan;

        hwidBan.platform = data.platform;
        hwidBan.hwid     = data.hwid;

        ban.hwidBan.emplace_back(hwidBan);
      }

      // make sure the HWID used by the connected client is included, even if
      // the database metadata hasn't been updated for some reason
      if (!liveHwid.empty()) {
        const std::string currentHWID = StringUtils::join(liveHwid, ",");

        const bool alreadyBanned = std::any_of(ban.hwidBan.cbegin(), ban.hwidBan.cend(), [&](const auto &hwidBan) {
          return hwidBan.platform == livePlatform && hwidBan.hwid == currentHWID;
        });

        if (!alreadyBanned) {
          UserModels::HWIDBanParams hwidBan;

          hwidBan.platform = livePlatform;
          hwidBan.hwid     = currentHWID;

          ban.hwidBan.emplace_back(hwidBan);
        }
      }

      const int32_t banId = repository->banUser(ban);

      std::string msg;
      std::string banDuration =
        ban.expires == 0 ? "permanently" : "for " + StringUtils::getPluralizedString(params.expires, "second");

      if (params.targetClientNum.has_value()) {
        msg =
          StringUtils::format("^3ban: ^7player %s ^7(user ID ^3%i^7) was banned %s.", ban.name, ban.id, banDuration);
        return std::make_unique<BanResult>(msg, banId, ban.expires, params.targetClientNum);
      }

      msg = StringUtils::format("^3ban: ^7user with ID ^3%i ^7was banned %s.", ban.id, banDuration);
      return std::make_unique<BanResult>(msg, banId, ban.expires);
    },
    [this, clientNum](const auto result) {
      const auto *const r = dynamic_cast<BanResult *>(result.get());

      if (r == nullptr) {
        throw std::runtime_error("BanResult is NULL.");
      }

      Printer::chat(clientNum, r->message);

      if (r->clientNum.has_value()) {
        trap_DropClient(r->clientNum.value(), "You are banned.", 0);
      }

      // if the ban isn't permanent, add to expiring bans so we can
      // potentially unban the user during this session automatically
      if (r->banId > 0 && r->expires > 0) {
        expiringBans.emplace_back(r->banId, r->expires);
      }
    },
    [this, clientNum, params, func](const std::runtime_error &e) {
      Printer::chat(clientNum, StringUtils::format("^3ban: ^7failed to add ban for user ID ^3%i^7.\n", params.id));
      logger->error("%s: command executed by %s failed: %s", func, params.bannedBy, e.what());
    });
}

void SessionV2::unban(const gentity_t *ent, const int32_t banId) {
  const int32_t clientNum = ent ? ClientNum(ent) : Printer::CONSOLE_CLIENT_NUMBER;
  const std::string name  = ent ? ent->client->pers.netname : "Server console";
  const std::string func  = __func__;

  sc->postTask(
    [this, banId]() {
      const int32_t id      = repository->unbanUser(banId);
      const std::string msg = (id == 0) ? StringUtils::format("^3unban: ^7no ban found with ID ^3%i^7.", banId)
                                        : StringUtils::format("^3unban: ^7removed ban with ID ^3%i^7.", id);

      return std::make_unique<UnbanResult>(msg, id);
    },
    [this, clientNum](const auto result) {
      const auto *const r = dynamic_cast<UnbanResult *>(result.get());

      if (r == nullptr) {
        throw std::runtime_error("UnbanResult is NULL.");
      }

      Printer::chat(clientNum, r->message);

      // make sure the ban is removed from 'expiringBans'
      // in case this was a temporary ban
      if (r->banId > 0) {
        expiringBans.erase(std::remove_if(expiringBans.begin(), expiringBans.end(),
                                          [&r](const auto &pair) {
                                            return pair.first == r->banId;
                                          }),
                           expiringBans.end());
      }
    },
    [this, clientNum, banId, name, func](const std::runtime_error &e) {
      Printer::chat(clientNum,
                    StringUtils::format("^3unban: ^7failed to execute unban operation for ban ID ^3%i^7.", banId));
      logger->error("%s: command executed by %s failed: %s", func, name, e.what());
    });
}

void SessionV2::addMute(const int32_t clientNum) {
  if (clients[clientNum].guid.empty()) {
    logger->error("Unable to add mute for client %i - empty GUID!", clientNum);
    return;
  }

  if (std::find(mutedClients.cbegin(), mutedClients.cend(), clients[clientNum].guid) == mutedClients.cend()) {
    mutedClients.emplace_back(clients[clientNum].guid);
    logger->info("Added mute for client %i with GUID %s", clientNum, clients[clientNum].guid);
  }
}

void SessionV2::removeMute(const int32_t clientNum) {
  if (clients[clientNum].guid.empty()) {
    logger->error("Unable to remove mute from client %i - empty GUID!", clientNum);
    return;
  }

  const auto it = std::find(mutedClients.cbegin(), mutedClients.cend(), clients[clientNum].guid);

  if (it != mutedClients.cend()) {
    mutedClients.erase(it);
    logger->info("Removed mute from client %i with GUID %s", clientNum, clients[clientNum].guid);
  }
}

bool SessionV2::isMuted(const int32_t clientNum) const {
  return std::find(mutedClients.cbegin(), mutedClients.cend(), clients[clientNum].guid) != mutedClients.cend();
}

bool SessionV2::readSessionData(const int clientNum) {
  Json::Value root;
  std::string err;

  const auto parsingFailed = [&] {
    logger->error("Failed to read session data for client %i: %s", clientNum, err);

    // re-initialize the session completely
    initClientSession(clientNum);
    Printer::command(clientNum, Constants::Authentication::AUTH_REQUEST);
  };

  // if we can't read the data for some reason, send authentication request
  if (!JsonUtils::readFile(StringUtils::format(SESSION_FILE, clientNum), root, &err)) {
    parsingFailed();
    return false;
  }

  if (!JsonUtils::parseValue(clients[clientNum].guid, root["guid"], &err, "guid")) {
    parsingFailed();
    return false;
  }

  // the client never authenticated before the map change (written as ""),
  // start over so onClientBegin requests authentication
  if (!Crypto::isValidSHA2(clients[clientNum].guid)) {
    initClientSession(clientNum);
    return false;
  }

  const Json::Value hwid = root["hwid"];

  for (int i = 0; i < hwid.size(); ++i) {
    std::string value;

    if (!JsonUtils::parseValue(value, root["hwid"][i], &err, "hwid")) {
      parsingFailed();
      return false;
    }

    clients[clientNum].hwid.emplace_back(std::move(value));
  }

  if (!JsonUtils::parseValue(clients[clientNum].sessionStartTime, root["sessionStartTime"], &err, "sessionStartTime")) {
    parsingFailed();
    return false;
  }

  if (!JsonUtils::parseValue(clients[clientNum].platform, root["platform"], &err, "platform")) {
    parsingFailed();
    return false;
  }

  return true;
}

// TODO: do we want to write other fields of the Client struct here too?
//  we need GUID and session start time for proper session persistence,
//  HWID is unnecessary I think, but it was written on the old system too
//  the other data might be usedful to reduce db access, e.g. IPv4/6
void SessionV2::writeSessionData() const {
  for (int i = 0; i < level.numConnectedClients; i++) {
    const int clientNum = level.sortedClients[i];
    Json::Value root;

    root["guid"] = clients[clientNum].guid;

    root["hwid"] = Json::arrayValue;
    for (const auto &hwid : clients[clientNum].hwid) {
      root["hwid"].append(hwid);
    }

    root["sessionStartTime"] = clients[clientNum].sessionStartTime;
    root["platform"]         = clients[clientNum].platform;

    std::string err;

    if (!JsonUtils::writeFile(StringUtils::format(SESSION_FILE, clientNum), root, &err)) {
      logger->error("Failed to write session data for client %i: %s", clientNum, err);
    }
  }
}

void SessionV2::getExpiringBansForSession() {
  const std::string func = __func__;

  sc->postTask(
    [this]() {
      const auto bans = repository->getBans();
      return std::make_unique<GetBansResult>(bans);
    },
    [this](const auto result) {
      const auto *const r = dynamic_cast<GetBansResult *>(result.get());

      if (r == nullptr) {
        throw std::runtime_error("GetBanResult is NULL.");
      }

      expiringBans.clear();

      // include bans that already expired (e.g. while the server was down),
      // so removeExpiredBans deletes them on the next frame
      for (const auto &ban : r->bans) {
        if (ban.expires > 0) {
          expiringBans.emplace_back(ban.banID, ban.expires);
        }
      }
    },
    [this, func](const std::runtime_error &e) {
      logger->error("%s: %s", func, e.what());
    });
}

void SessionV2::removeExpiredBans() {
  std::time_t t = std::time(nullptr);
  std::vector<int32_t> banIds;

  for (const auto &[id, expires] : expiringBans) {
    if (t > expires) {
      banIds.emplace_back(id);
    }
  }

  if (banIds.empty()) {
    return;
  }

  const std::string func = __func__;

  sc->postTask(
    [this, banIds]() {
      const auto unbans = repository->unbanUsers(banIds);

      // we shouldn't be here if the query returns no results
      if (unbans.empty()) {
        throw std::runtime_error(
          "Trying to remove non-existent expiring ban(s). This is a bug, please report this to the developers.");
      }

      if (unbans.size() == 1) {
        return std::make_unique<BanExpiryResult>(
          StringUtils::format("Ban with ID %i has been automatically removed due to expiring.", unbans[0]), unbans);
      }

      return std::make_unique<BanExpiryResult>(
        StringUtils::format("Bans with IDs %s have been automatically removed due to expiring.",
                            StringUtils::join(unbans, ", ")),
        unbans);
    },
    [this](const auto result) {
      const auto *const r = dynamic_cast<BanExpiryResult *>(result.get());

      if (r == nullptr) {
        throw std::runtime_error("BanExpiryResult is NULL.");
      }

      for (const auto &ban : r->expiredBans) {
        expiringBans.erase(std::remove_if(expiringBans.begin(), expiringBans.end(),
                                          [ban](const auto &pair) {
                                            return pair.first == ban;
                                          }),
                           expiringBans.end());
      }

      logger->info(r->message);
    },
    [this, func](const std::runtime_error &e) {
      logger->error("%s: %s", func, e.what());
    });
}

std::string SessionV2::getIP(const int32_t clientNum) const {
  if (!clients[clientNum].ipv4.empty()) {
    return clients[clientNum].ipv4;
  }

  if (!clients[clientNum].ipv6.empty()) {
    return clients[clientNum].ipv6;
  }

  return "Unknown IP";
}

void SessionV2::checkIPBan(const int clientNum) const {
  // copy these, the worker must not read 'clients' while the main thread changes it
  const std::string ipv4 = clients[clientNum].ipv4;
  const std::string ipv6 = clients[clientNum].ipv6;

  sc->postTask(
    [this, ipv4, ipv6] {
      const std::vector<UserModels::BannedIPAddresses> bannedIPs = repository->getBannedIPAddresses();

      if (bannedIPs.empty()) {
        return std::make_unique<IPBanResult>(false, "");
      }

      // we check for both IP addresses as we ban both last known
      // IP address (old bans won't have any IPv6 addresses though)
      for (const auto &ban : bannedIPs) {
        if (!ban.ipv4.empty() && ban.ipv4 == ipv4) {
          return std::make_unique<IPBanResult>(true, ban.ipv4);
        }

        if (!ban.ipv6.empty() && ban.ipv6 == ipv6) {
          return std::make_unique<IPBanResult>(true, ban.ipv6);
        }
      }

      return std::make_unique<IPBanResult>(false, "");
    },
    [this, clientNum, ipv4, ipv6](std::unique_ptr<SynchronizationContext::ResultBase> ipBanResult) {
      const auto result = dynamic_cast<IPBanResult *>(ipBanResult.get());

      if (result == nullptr) {
        throw std::runtime_error("IPBanResult is null.");
      }

      // the client may have disconnected or been rejected while the query ran,
      // and the slot may now belong to someone else
      const gclient_t *client = g_entities[clientNum].client;

      if (!client || client->pers.connected == CON_DISCONNECTED || clients[clientNum].ipv4 != ipv4 ||
          clients[clientNum].ipv6 != ipv6) {
        return;
      }

      if (result->isBanned) {
        const std::string cleanName = StringUtils::sanitize(client->pers.netname);
        Printer::logAdminLn(StringUtils::format("authentication: Rejected connection from IP banned client %i %s (%s)",
                                                clientNum, cleanName, result->ip));
        trap_DropClient(clientNum, "You are banned.", 0);
      }
    },
    [this](const std::exception &e) {
      logger->error("Failed to check IPBanResult: %s", e.what());
    });
}

// NOTE: this performs database operations, don't call this on the main thread!
bool SessionV2::isBanned(const std::string &guid, const std::vector<std::string> &hwid, const int32_t userID,
                         const std::string &legacyGuid) const {
  const auto bans            = repository->getBanData();
  const std::string userHwid = StringUtils::join(hwid, ",");

  UserModels::LegacyAuth legacyAuth{};
  std::vector<std::string> legacyAuthHWIDs{};

  if (!legacyGuid.empty()) {
    legacyAuth = repository->getLegacyAuthData(legacyGuid);

    if (legacyAuth.userID == userID) {
      legacyAuthHWIDs = StringUtils::split(legacyAuth.hwid, ",");
    }
  }

  for (const auto &ban : bans) {
    if (guid == ban.guid) {
      return true;
    }

    for (const auto &bannedHwid : ban.hwids) {
      // TODO: this should not be a boolean operation
      //  https://github.com/etjump/etjump/issues/1559
      if (userHwid == bannedHwid) {
        return true;
      }
    }

    if (!legacyGuid.empty() && legacyGuid == ban.legacyGUID) {
      return true;
    }

    // if we have legacy auth data, we can check for legacy hwid bans
    if (legacyAuth.userID == userID) {
      // legacy data may have multiple HWIDs, but bans only ever
      // stored the HWID at the time of the ban, so check all of them
      for (const auto &hwid : legacyAuthHWIDs) {
        if (hwid == ban.legacyHWID) {
          return true;
        }
      }
    }
  }

  return false;
}

void SessionV2::dropBannedClient(const int clientNum) const {
  const std::string cleanName = StringUtils::sanitize(g_entities[clientNum].client->pers.netname);

  Printer::logAdminLn(
    StringUtils::format("authentication: Banned player %s tried to connect with GUID '%s' and HWID '%s'", cleanName,
                        clients[clientNum].guid, StringUtils::join(clients[clientNum].hwid, ",")));
  Printer::popupAll(
    StringUtils::format("Banned player %s ^7tried to connect.", g_entities[clientNum].client->pers.netname));
  trap_DropClient(clientNum, "You are banned.", 0);
}

void SessionV2::printGreeting(const int32_t clientNum) const {
  const gentity_t *ent = g_entities + clientNum;

  // print custom greeting if the client has one
  if (!clients[clientNum].user->greeting.empty()) {
    Printer::chatAll(formatGreeting(ent, clients[clientNum].user->greeting));
  } else {
    // see if the clients admin level has a greeting associated with it
    if (!clients[clientNum].level) {
      logger->error("No level associated with user %i", clients[clientNum].user->id);
      return;
    }

    if (clients[clientNum].level->greeting.empty()) {
      return;
    }

    Printer::chatAll(formatGreeting(ent, clients[clientNum].level->greeting));
  }
}

std::string SessionV2::formatGreeting(const gentity_t *ent, const std::string &greeting) const {
  std::string s = greeting;
  StringUtils::replaceAll(s, "[n]", ent->client->pers.netname);
  const auto lastSeen = clients[ClientNum(ent)].user->lastSeen;

  const std::string lastSeenStr = lastSeen > 0 ? TimeUtils::Time::fromInt(lastSeen).toDateTimeString() : "never";
  StringUtils::replaceAll(s, "[t]", lastSeenStr);

  const time_t t = std::time(nullptr);
  StringUtils::replaceAll(s, "[d]", TimeStampDifferenceToString(static_cast<int32_t>(t - lastSeen)));

  return s;
}

bool SessionV2::isCurrentClient(const int32_t clientNum, const std::string &guid) const {
  const gclient_t *client = g_entities[clientNum].client;

  if (!client || client->pers.connected == CON_DISCONNECTED) {
    return false;
  }

  return !guid.empty() && clients[clientNum].guid == guid;
}

int32_t SessionV2::clientNumFromID(const int32_t id) const {
  for (int32_t i = 0; i < level.numConnectedClients; i++) {
    const int32_t clientNum = level.sortedClients[i];

    if (clients[clientNum].user && clients[clientNum].user->id == id) {
      return clientNum;
    }
  }

  return CLIENT_NOT_CONNECTED;
}
} // namespace ETJump

#endif
