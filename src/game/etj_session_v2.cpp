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

  #include <algorithm>
  #include <ctime>
  #include <utility>

  #include "etj_crypto.h"
  #include "etj_filesystem.h"
  #include "etj_game.h"
  #include "etj_json_utilities.h"
  #include "etj_local.h"
  #include "etj_motd.h"
  #include "etj_printer.h"
  #include "g_local.h"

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

namespace {
class UpdateLastSeenResult : public SynchronizationContext::ResultBase {
public:
  explicit UpdateLastSeenResult(std::string message) : message(std::move(message)) {}

  std::string message;
};
} // namespace

void SessionV2::updateLastSeen(const int32_t clientNum) {
  if (clients[clientNum].user == nullptr) {
    logger->error("%s: client %i has no user data - cannot update last seen timestamp.", __func__, clientNum);
    return;
  }

  const time_t t = std::time(nullptr);

  // capture this in the lambdas, as we reset the client right after calling
  // this, so the id might not be valid if we try to use it directly
  const int32_t id       = clients[clientNum].user->id;
  const std::string func = __func__;

  auto task = [this, id, t]() {
    repository->updateLastSeen(id, t);
    return std::make_unique<UpdateLastSeenResult>(StringUtils::format("Updated last seen timestamp for user %i", id));
  };

  auto callback = [this, func](const std::unique_ptr<SynchronizationContext::ResultBase> result) {
    const auto *const r = dynamic_cast<UpdateLastSeenResult *>(result.get());

    if (r == nullptr) {
      logger->error("%s: internal error: unexpected callback result type (expected UpdateLastSeenResult)", func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. Please report this bug.", func));
    }

    logger->info(r->message);
  };

  auto error = [this, id, func](const std::runtime_error &e) {
    logger->error("%s: %s (user ID %i)", func, e.what(), id);
  };

  sc->postTask(std::move(task), std::move(callback), std::move(error));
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

namespace {
class AddNewNameResult : public SynchronizationContext::ResultBase {
public:
  explicit AddNewNameResult(std::string message) : message(std::move(message)) {}

  std::string message;
};
} // namespace

void SessionV2::storeNewName(const gentity_t *ent) const {
  const int32_t clientNum      = ClientNum(ent);
  const int32_t id             = clients[clientNum].user->id;
  const std::string clientName = ent->client->pers.netname;
  const std::string func       = __func__;

  auto task = [this, id, clientName]() {
    UserModels::Name name{};
    name.name      = clientName;
    name.cleanName = StringUtils::sanitize(clientName, true);
    name.userID    = id;

    std::string message;

    if (repository->addNewName(name)) {
      message = StringUtils::format("Added new nickname '%s' for user %i", name.name, name.userID);
    }

    return std::make_unique<AddNewNameResult>(message);
  };

  auto callback = [this, func](const std::unique_ptr<SynchronizationContext::ResultBase> result) {
    const auto *const r = dynamic_cast<AddNewNameResult *>(result.get());

    if (r == nullptr) {
      logger->error("%s: internal error: unexpected callback result type (expected AddNewNameResult)", func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. Please report this bug.", func));
    }

    if (!r->message.empty()) {
      logger->info(r->message);
    }
  };

  auto error = [this, id, func](const std::runtime_error &e) {
    logger->error("%s: %s (user ID %i)", func, e.what(), id);
  };

  sc->postTask(std::move(task), std::move(callback), std::move(error));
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

namespace {
class GetBansResult : public SynchronizationContext::ResultBase {
public:
  explicit GetBansResult(std::vector<UserModels::Ban> bans) : bans(std::move(bans)) {}

  std::vector<UserModels::Ban> bans;
};
} // namespace

void SessionV2::getExpiringBansForSession() {
  const std::string func = __func__;

  auto task = [this]() {
    auto bans = repository->getBans();
    return std::make_unique<GetBansResult>(std::move(bans));
  };

  auto callback = [this, func](const std::unique_ptr<SynchronizationContext::ResultBase> result) {
    const auto *const r = dynamic_cast<GetBansResult *>(result.get());

    if (r == nullptr) {
      logger->error("%s: internal error: unexpected callback result type (expected GetBansResult)", func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. Please report this bug.", func));
    }

    expiringBans.clear();

    // include bans that already expired (e.g. while the server was down),
    // so removeExpiredBans deletes them on the next frame
    for (const auto &ban : r->bans) {
      if (ban.expires > 0) {
        expiringBans.emplace_back(ban.banID, ban.expires);
      }
    }
  };

  auto error = [this, func](const std::runtime_error &e) {
    logger->error("%s: %s", func, e.what());
  };

  sc->postTask(std::move(task), std::move(callback), std::move(error));
}

namespace {
class BanExpiryResult : public SynchronizationContext::ResultBase {
public:
  BanExpiryResult(std::string message, std::vector<int32_t> expiredBans)
    : message(std::move(message)), expiredBans(std::move(expiredBans)) {}

  std::string message;
  std::vector<int32_t> expiredBans;
};
} // namespace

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

  auto task = [this, banIds]() {
    auto unbans = repository->unbanUsers(banIds);

    // we shouldn't be here if the query returns no results
    if (unbans.empty()) {
      throw std::runtime_error(
        StringUtils::format("Failed to remove expired ban(s) with ID(s) %s: no matching bans found in the database. "
                            "This is an internal error, please report this bug.",
                            StringUtils::join(banIds, ", ")));
    }

    if (unbans.size() == 1) {
      return std::make_unique<BanExpiryResult>(
        StringUtils::format("Ban with ID %i has been automatically removed due to expiring.", unbans[0]),
        std::move(unbans));
    }

    return std::make_unique<BanExpiryResult>(
      StringUtils::format("Bans with IDs %s have been automatically removed due to expiring.",
                          StringUtils::join(unbans, ", ")),
      std::move(unbans));
  };

  auto callback = [this, func](const std::unique_ptr<SynchronizationContext::ResultBase> result) {
    const auto *const r = dynamic_cast<BanExpiryResult *>(result.get());

    if (r == nullptr) {
      logger->error("%s: internal error: unexpected callback result type (expected BanExpiryResult)", func);
      throw std::runtime_error(StringUtils::format("%s: internal error: failed to process the task result. "
                                                   "The expired bans may still have been removed. "
                                                   "Please report this bug.",
                                                   func));
    }

    for (const auto &ban : r->expiredBans) {
      expiringBans.erase(std::remove_if(expiringBans.begin(), expiringBans.end(),
                                        [ban](const auto &pair) {
                                          return pair.first == ban;
                                        }),
                         expiringBans.end());
    }

    logger->info(r->message);
  };

  auto error = [this, banIds, func](const std::runtime_error &e) {
    logger->error("%s: %s (ban IDs: %s)", func, e.what(), StringUtils::join(banIds, ", "));
  };

  sc->postTask(std::move(task), std::move(callback), std::move(error));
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
