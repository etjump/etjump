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

#ifdef NEW_AUTH

  #include <ctime>
  #include <utility>

  #include "etj_crypto.h"
  #include "etj_func_static_client.h"
  #include "etj_game.h"
  #include "etj_local.h"
  #include "etj_printer.h"
  #include "etj_progression_tracker.h"
  #include "etj_save_system.h"
  #include "etj_session_v2.h"
  #include "etj_timerun_v2.h"
  #include "g_local.h"
  #include "utilities.hpp"

namespace ETJump {
namespace {
class AuthenticationResult : public SynchronizationContext::ResultBase {
public:
  AuthenticationResult(const int userID, const bool isBanned) : userID(userID), isBanned(isBanned) {}

  int userID;
  bool isBanned;
};
} // namespace

bool SessionV2::authenticate(const gentity_t *ent) {
  const int argc              = trap_Argc();
  const int clientNum         = ClientNum(ent);
  const std::string cleanName = StringUtils::sanitize(ent->client->pers.netname);
  const std::string invalidResponse =
    StringUtils::format("%s: invalid response from %i %s (%s)", __func__, clientNum, cleanName, getIP(clientNum));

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
      Printer::logAdminLn("%s: Unknown platform '%s' from client %i %s", __func__, osBuf, clientNum, cleanName);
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
      Printer::logAdminLn("%s: Allowing bad HWID response due to server settings from client %i %s: %s", __func__,
                          clientNum, cleanName, StringUtils::join(hwid, " "));
    } else {
      Printer::logAdminLn(invalidResponse);
      Printer::logAdminLn("%s: Bad HWID response from client %i %s: %s", __func__, clientNum, cleanName,
                          StringUtils::join(hwid, " "));
      return false;
    }
  }

  if (!Crypto::isValidSHA2(guidBuf)) {
    Printer::logAdminLn(invalidResponse);
    Printer::logAdminLn("%s: Bad GUID response from client %i %s: %s", __func__, clientNum, cleanName,
                        (guidBuf[0] == '\0' ? "empty guid" : guidBuf));
    return false;
  }

  clients[clientNum].guid = Crypto::sha2(guidBuf);
  clients[clientNum].hwid = hwid;

  const std::string func  = __func__;
  const std::string &guid = clients[clientNum].guid;
  const int32_t platform  = clients[clientNum].platform;
  const std::string &ipv4 = clients[clientNum].ipv4;
  const std::string &ipv6 = clients[clientNum].ipv6;

  auto task = [this, guid, hwid, platform, ipv4, ipv6]() {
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
  };

  auto callback = [this, clientNum, cleanName, guid,
                   func](const std::unique_ptr<SynchronizationContext::ResultBase> userData) {
    const auto *const result = dynamic_cast<AuthenticationResult *>(userData.get());

    if (result == nullptr) {
      logger->error("%s: internal error: unexpected callback result type (expected AuthenticationResult)", func);
      throw std::runtime_error(StringUtils::format("%s: internal error: failed to process the task result. "
                                                   "Authentication could not be completed. Please report this bug.",
                                                   func));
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
  };

  auto error = [this, clientNum, cleanName, guid, func](const std::runtime_error &e) {
    logger->error("%s: %s (client %i %s, GUID %s)", func, e.what(), clientNum, cleanName, guid);

    if (isCurrentClient(clientNum, guid)) {
      Printer::console(clientNum, "Failed to authenticate with the server. Try reconnecting. "
                                  "If this keeps happening, please report this to the developers.\n");
    }
  };

  sc->postTask(std::move(task), std::move(callback), std::move(error));

  return true;
}

namespace {
class GuidMigrationResult : public SynchronizationContext::ResultBase {
public:
  enum class Status {
    MIGRATED,        // old GUID was migrated to the current GUID
    NOT_FOUND,       // no account is linked to the old GUID
    ALREADY_LINKED,  // the account already uses the current GUID
    LINKED_TO_OTHER, // the account is already linked to a different GUID
    BANNED,
  };

  explicit GuidMigrationResult(const Status status, std::string message = "")
    : status(status), message(std::move(message)) {}

  Status status;
  std::string message;
};
} // namespace

bool SessionV2::migrateGuid(const gentity_t *ent) {
  const int argc                  = trap_Argc();
  constexpr int NUM_EXPECTED_ARGS = 2;
  const int clientNum             = ClientNum(ent);
  const std::string cleanName     = StringUtils::sanitize(ent->client->pers.netname);
  const std::string spoofAttempt = StringUtils::format("%s: Potential spoof attempt by %i %s (%s)", __func__, clientNum,
                                                       cleanName.c_str(), getIP(clientNum));

  // clients must authenticate before they can migrate a GUID
  if (clients[clientNum].guid.empty()) {
    Printer::logAdminLn(spoofAttempt);
    return false;
  }

  // client sends 'guid_migrate <oldGuid>'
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

  const auto &client                   = clients[clientNum];
  const std::string &guid              = client.guid;
  const std::vector<std::string> &hwid = client.hwid;
  const int32_t platform               = client.platform;
  const std::string &ipv4              = client.ipv4;
  const std::string &ipv6              = client.ipv6;
  const std::string func               = __func__;

  auto task = [this, oldGuid, clientNum, guid, hwid, platform, ipv4, ipv6]() {
    const auto legacyAuth = repository->getLegacyAuthData(oldGuid);
    const auto user       = repository->getUserData(legacyAuth.userID);

    // this can happen if the user tries to authenticate using
    // an old GUID that has never been registered on the server,
    // and is also visiting for the first time (new GUID not in the db)
    if (user.id == 0) {
      return std::make_unique<GuidMigrationResult>(GuidMigrationResult::Status::NOT_FOUND);
    }

    if (isBanned(guid, hwid, user.id, oldGuid)) {
      return std::make_unique<GuidMigrationResult>(GuidMigrationResult::Status::BANNED);
    }

    // the account is already associated with the GUID we're currently using,
    // so there is nothing to migrate
    if (!guid.empty() && user.guid == guid) {
      return std::make_unique<GuidMigrationResult>(
        GuidMigrationResult::Status::ALREADY_LINKED,
        "Your current GUID is already linked to your old GUID. Nothing to do.\n");
    }

    // only perform migration if the GUID in the database is empty, as the old
    // GUID is no longer valid once the account has been migrated
    if (!user.guid.empty()) {
      return std::make_unique<GuidMigrationResult>(
        GuidMigrationResult::Status::LINKED_TO_OTHER,
        "Your old GUID is already linked to a different GUID on this server.\n"
        "If you believe this is a mistake, contact a server administrator.\n");
    }

    repository->migrateGuid(user.id, guid);

    // update HWID + last know IP, since we didn't do this during auth
    updateHWID(user.id, hwid, platform);
    updateLastKnownIP(user.id, ipv4, ipv6);

    return std::make_unique<GuidMigrationResult>(
      GuidMigrationResult::Status::MIGRATED,
      "Old GUID migrated successfully. Your old user data is now linked to your current GUID.\n");
  };

  auto callback = [this, clientNum, cleanName, guid,
                   func](const std::unique_ptr<SynchronizationContext::ResultBase> legacyAuthData) {
    const auto *const result = dynamic_cast<GuidMigrationResult *>(legacyAuthData.get());

    if (result == nullptr) {
      logger->error("%s: internal error: unexpected callback result type (expected GuidMigrationResult)", func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. "
                            "The GUID migration may still have been performed. Please report this bug.",
                            func));
    }

    switch (result->status) {
      case GuidMigrationResult::Status::BANNED:
        // the banned client may have left and the slot been reused while the task ran
        if (isCurrentClient(clientNum, guid)) {
          dropBannedClient(clientNum);
        }

        return;
      case GuidMigrationResult::Status::NOT_FOUND:
        // the old GUID is not linked to any account, register a new user
        addNewUser(clientNum);
        return;
      case GuidMigrationResult::Status::ALREADY_LINKED:
        // the account already uses our current GUID, nothing to migrate
        logger->info("No GUID migration performed for client %i %s.", clientNum, cleanName);
        Printer::console(clientNum, result->message);
        onAuthSuccess(clientNum);
        return;
      case GuidMigrationResult::Status::LINKED_TO_OTHER:
        // the old GUID belongs to another GUID already, register a new user
        // for the current GUID so the client isn't left unauthenticated
        logger->info("No GUID migration performed for client %i %s, registering a new user instead.", clientNum,
                     cleanName);
        Printer::console(clientNum, result->message);
        addNewUser(clientNum);
        return;
      case GuidMigrationResult::Status::MIGRATED:
        logger->info("GUID migration successfully performed for client %i %s.", clientNum, cleanName);
        Printer::console(clientNum, result->message);
        onAuthSuccess(clientNum);
        return;
    }
  };

  auto error = [this, clientNum, cleanName, oldGuid, guid, func](const std::runtime_error &e) {
    logger->error("%s: %s (client %i %s, old GUID %s, current GUID %s)", func, e.what(), clientNum, cleanName, oldGuid,
                  guid);

    if (isCurrentClient(clientNum, guid)) {
      Printer::console(clientNum,
                       "GUID migration failed: %s\n"
                       "Try reconnecting. If this keeps happening, please report this to the developers.\n",
                       e.what());
    }
  };

  sc->postTask(std::move(task), std::move(callback), std::move(error));

  return true;
}

namespace {
class AddUserResult : public SynchronizationContext::ResultBase {
public:
  AddUserResult(const int userID, std::string message, const bool isBanned = false)
    : userID(userID), message(std::move(message)), isBanned(isBanned) {}

  int userID;
  std::string message;
  bool isBanned;
};
} // namespace

void SessionV2::addNewUser(const int32_t clientNum) {
  // a client must authenticate before it can be added to the database
  if (clients[clientNum].guid.empty()) {
    logger->error("%s: refusing to add a new user for client %i with an empty GUID.", __func__, clientNum);
    return;
  }

  const std::string &name              = (g_entities + clientNum)->client->pers.netname;
  const std::string &guid              = clients[clientNum].guid;
  const std::string &ipv4              = clients[clientNum].ipv4;
  const std::string &ipv6              = clients[clientNum].ipv6;
  const std::vector<std::string> &hwid = clients[clientNum].hwid;
  const int32_t platform               = clients[clientNum].platform;
  const std::string func               = __func__;

  auto task = [this, name, guid, ipv4, ipv6, hwid, platform]() {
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
      throw std::runtime_error(StringUtils::format("Failed to retrieve user ID for newly added GUID '%s'. "
                                                   "The user may not have been added to the database correctly.",
                                                   guid));
    }

    updateHWID(userID, hwid, platform);
    updateLastKnownIP(userID, ipv4, ipv6);

    return std::make_unique<AddUserResult>(userID, "Successfully added new user to the database.");
  };

  auto callback = [this, clientNum, guid,
                   func](const std::unique_ptr<SynchronizationContext::ResultBase> addUserResult) {
    const auto *const result = dynamic_cast<AddUserResult *>(addUserResult.get());

    if (result == nullptr) {
      logger->error("%s: internal error: unexpected callback result type (expected AddUserResult)", func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. "
                            "The user may still have been added to the database. Please report this bug.",
                            func));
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
  };

  auto error = [this, clientNum, guid, func](const std::runtime_error &e) {
    logger->error("%s: %s (client %i, GUID %s)", func, e.what(), clientNum, guid);

    if (isCurrentClient(clientNum, guid)) {
      Printer::console(clientNum, "Failed to register your GUID with the server. Try reconnecting. "
                                  "If the problem persists, please report this to the developers.\n");
    }
  };

  sc->postTask(std::move(task), std::move(callback), std::move(error));
}

namespace {
class GetUserDataResult : public SynchronizationContext::ResultBase {
public:
  explicit GetUserDataResult(UserModels::User user, std::optional<UserModels::LegacyAuth> legacyAuth = std::nullopt)
    : user(std::move(user)), legacyAuth(std::move(legacyAuth)) {}

  UserModels::User user;
  std::optional<UserModels::LegacyAuth> legacyAuth;
};
} // namespace

void SessionV2::onAuthSuccess(const int32_t clientNum) {
  gentity_t *ent         = g_entities + clientNum;
  const std::string guid = clients[clientNum].guid;
  const bool firstTime   = ent->client->sess.firstTime;
  const std::string func = __func__;

  auto task = [this, guid]() {
    const auto user = repository->getUserData(guid);

    // this should never happen, because we have authenticated already
    if (user.id == 0) {
      throw std::runtime_error(StringUtils::format("Failed to load user data for authenticated GUID '%s'. "
                                                   "The user may have been removed from the database while connected.",
                                                   guid));
    }

    return std::make_unique<GetUserDataResult>(user);
  };

  auto callback = [this, clientNum, ent, firstTime,
                   func](const std::unique_ptr<SynchronizationContext::ResultBase> userData) {
    auto *const r = dynamic_cast<GetUserDataResult *>(userData.get());

    if (r == nullptr) {
      logger->error("%s: internal error: unexpected callback result type (expected GetUserDataResult)", func);
      throw std::runtime_error(StringUtils::format("%s: internal error: failed to process the task result. "
                                                   "The client session was not initialized. Please report this bug.",
                                                   func));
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
        Printer::popup(clientNum, "^5Your last visit was on %s.",
                       TimeUtils::Time::fromInt(r->user.lastSeen).toDateTimeString());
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
  };

  auto error = [this, clientNum, guid, func](const std::runtime_error &e) {
    logger->error("%s: %s (client %i, GUID %s)", func, e.what(), clientNum, guid);

    if (isCurrentClient(clientNum, guid)) {
      Printer::console(clientNum, "Failed to load your user data. Try reconnecting. "
                                  "If this keeps happening, please report this to the developers.\n");
    }
  };

  sc->postTask(std::move(task), std::move(callback), std::move(error));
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
    logger->error("%s: failed to update HWID for user %i (platform %i): %s", __func__, userID, platform, e.what());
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
    logger->error("%s: failed to update last known IP for user %i: %s", __func__, userID, e.what());
  }
}

namespace {
class IPBanResult : public SynchronizationContext::ResultBase {
public:
  IPBanResult(const bool isBanned, std::string ip) : isBanned(isBanned), ip(std::move(ip)) {}

  bool isBanned;
  std::string ip;
};
} // namespace

void SessionV2::checkIPBan(const int clientNum) const {
  // copy these, the worker must not read 'clients' while the main thread changes it
  const std::string ipv4 = clients[clientNum].ipv4;
  const std::string ipv6 = clients[clientNum].ipv6;
  const std::string func = __func__;

  auto task = [this, ipv4, ipv6]() {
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
  };

  auto callback = [this, clientNum, ipv4, ipv6,
                   func](const std::unique_ptr<SynchronizationContext::ResultBase> ipBanResult) {
    const auto result = dynamic_cast<IPBanResult *>(ipBanResult.get());

    if (result == nullptr) {
      logger->error("%s: internal error: unexpected callback result type (expected IPBanResult)", func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. Please report this bug.", func));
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
      Printer::logAdminLn("authentication: Rejected connection from IP banned client %i %s (%s)", clientNum, cleanName,
                          result->ip);
      trap_DropClient(clientNum, "You are banned.", 0);
    }
  };

  auto error = [this, clientNum, ipv4, ipv6, func](const std::runtime_error &e) {
    logger->error("%s: %s (client %i, IPv4 '%s', IPv6 '%s')", func, e.what(), clientNum, ipv4, ipv6);
  };

  sc->postTask(std::move(task), std::move(callback), std::move(error));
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

  Printer::logAdminLn("authentication: banned player %s tried to connect with GUID '%s' and HWID '%s'", cleanName,
                      clients[clientNum].guid, StringUtils::join(clients[clientNum].hwid, ","));
  Printer::popupAll("Banned player %s ^7tried to connect.", g_entities[clientNum].client->pers.netname);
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
      logger->error("%s: no level associated with user %i (client %i); cannot print level greeting.", __func__,
                    clients[clientNum].user->id, clientNum);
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
} // namespace ETJump

#endif
