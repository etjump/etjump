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

  #include <algorithm>
  #include <ctime>
  #include <optional>
  #include <utility>

  #include "etj_local.h"
  #include "etj_printer.h"
  #include "etj_session_v2.h"
  #include "g_local.h"
  #include "utilities.hpp"

namespace ETJump {
namespace {
class GetUsersResult : public SynchronizationContext::ResultBase {
public:
  explicit GetUsersResult(std::vector<UserModels::User> users) : users(std::move(users)) {}

  std::vector<UserModels::User> users;
};
} // namespace

void SessionV2::listUsers(const gentity_t *ent, const int32_t page) const {
  const int32_t clientNum = ent ? ClientNum(ent) : Printer::CONSOLE_CLIENT_NUMBER;
  const std::string func  = __func__;

  auto task = [this]() {
    const auto users = repository->getUsers();
    return std::make_unique<GetUsersResult>(users);
  };

  auto callback = [this, clientNum, page,
                   func](const std::unique_ptr<SynchronizationContext::ResultBase> getUsersResult) {
    const auto *const r = dynamic_cast<GetUsersResult *>(getUsersResult.get());

    if (r == nullptr) {
      logger->error("%s: internal error: unexpected callback result type (expected GetUsersResult)", func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. Please report this bug.", func));
    }

    if (r->users.empty()) {
      Printer::chat(clientNum, "^3listusers: ^7no users found in the database.");
      return;
    }

    constexpr int32_t USERS_PER_PAGE = 20;
    const auto size                  = static_cast<uint32_t>(r->users.size());
    const uint32_t pages             = (size + USERS_PER_PAGE - 1) / USERS_PER_PAGE;

    if (page < 1 || page > pages) {
      Printer::chat(clientNum, "^3listusers: ^7invalid page ^3%i^7. Valid pages are ^31-%i^7.", page, pages);
      return;
    }

    Printer::chat(clientNum, "^3listusers: ^7check console for more information.");

    const time_t t       = std::time(nullptr);
    const uint32_t start = (page - 1) * USERS_PER_PAGE;
    const uint32_t end   = std::min(start + USERS_PER_PAGE, size);

    std::string msg  = StringUtils::format("Listing page ^3%i ^7of ^3%i\n", page, pages);
    msg             += StringUtils::format("^7%-6s %-10s %-15s %-36s\n", "ID", "Level", "Last seen", "Name");

    for (uint32_t i = start; i < end; i++) {
      msg += StringUtils::format(
        "^7%-6i %-10i %-15s %-36s\n", r->users[i].id, r->users[i].level,
        r->users[i].lastSeen > 0 ? TimeStampDifferenceToString(static_cast<int32_t>(t - r->users[i].lastSeen)) + " ago"
                                 : "N/A",
        r->users[i].name);
    }

    Printer::console(clientNum, msg);
  };

  auto error = [this, clientNum, page, func](const std::runtime_error &e) {
    logger->error("%s: %s (client %i, page %i)", func, e.what(), clientNum, page);
    Printer::chat(clientNum, "^3listusers: ^7failed to list users: %s", e.what());
  };

  sc->postTask(std::move(task), std::move(callback), std::move(error));
}

namespace {
class GetUserNamesResult : public SynchronizationContext::ResultBase {
public:
  explicit GetUserNamesResult(std::vector<std::string> usernames) : usernames(std::move(usernames)) {}

  std::vector<std::string> usernames;
};
} // namespace

void SessionV2::listUsernames(const gentity_t *ent, const int32_t id) const {
  const int32_t clientNum = ent ? ClientNum(ent) : Printer::CONSOLE_CLIENT_NUMBER;
  const std::string func  = __func__;

  auto task = [this, id]() {
    const auto usernames = repository->getUserNames(id);
    return std::make_unique<GetUserNamesResult>(usernames);
  };

  auto callback = [this, clientNum, id,
                   func](const std::unique_ptr<SynchronizationContext::ResultBase> getUserNamesResult) {
    const auto *const r = dynamic_cast<GetUserNamesResult *>(getUserNamesResult.get());

    if (r == nullptr) {
      logger->error("%s: internal error: unexpected callback result type (expected GetUserNamesResult)", func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. Please report this bug.", func));
    }

    if (r->usernames.empty()) {
      Printer::chat(clientNum, "^3listusernames: ^7couldn't find any names with id ^3%i", id);
      return;
    }

    Printer::chat(clientNum, "^3listusernames: ^7check console for more information.");

    std::string msg =
      StringUtils::format("Found ^3%i ^7usernames for ID ^3%i^7:\n", static_cast<int32_t>(r->usernames.size()), id);

    for (const auto &name : r->usernames) {
      msg += name + "\n^7";
    }

    Printer::console(clientNum, msg);
  };

  auto error = [this, clientNum, id, func](const std::runtime_error &e) {
    logger->error("%s: %s (client %i, user ID %i)", func, e.what(), clientNum, id);
    Printer::chat(clientNum, "^3listusernames: ^7failed to list usernames for user ID ^3%i^7: %s", id, e.what());
  };

  sc->postTask(std::move(task), std::move(callback), std::move(error));
}

namespace {
class GetUsersByNameResult : public SynchronizationContext::ResultBase {
public:
  explicit GetUsersByNameResult(std::vector<std::pair<int32_t, std::string>> users) : users(std::move(users)) {}

  std::vector<std::pair<int32_t, std::string>> users;
};
} // namespace

void SessionV2::findUser(const gentity_t *ent, const std::string &name) const {
  // query is case-insensitive, so we just need to strip color codes
  const std::string cleanName = StringUtils::sanitize(name);
  const int32_t clientNum     = ent ? ClientNum(ent) : Printer::CONSOLE_CLIENT_NUMBER;
  const std::string func      = __func__;

  auto task = [this, cleanName]() {
    const auto users = repository->getUsersByName(cleanName);
    return std::make_unique<GetUsersByNameResult>(users);
  };

  auto callback = [this, clientNum, cleanName,
                   func](const std::unique_ptr<SynchronizationContext::ResultBase> getUsersByNameResult) {
    const auto *const r = dynamic_cast<GetUsersByNameResult *>(getUsersByNameResult.get());

    if (r == nullptr) {
      logger->error("%s: internal error: unexpected callback result type (expected GetUsersByNameResult)", func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. Please report this bug.", func));
    }

    if (r->users.empty()) {
      Printer::chat(clientNum, "^3finduser: ^7no users found with name ^3'%s'^7.", cleanName);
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
  };

  auto error = [this, clientNum, cleanName, func](const std::runtime_error &e) {
    logger->error("%s: %s (client %i, name '%s')", func, e.what(), clientNum, cleanName);
    Printer::chat(clientNum, "^3finduser: ^7failed to search for users: %s", e.what());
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

void SessionV2::userInfo(const gentity_t *ent, const int32_t id) const {
  const int32_t clientNum = ent ? ClientNum(ent) : Printer::CONSOLE_CLIENT_NUMBER;
  const std::string func  = __func__;

  auto task = [this, id]() {
    const UserModels::User user = repository->getUserData(id);

    // if this user hasn't migrated from old GUID yet,
    // grab legacy auth data as well so we can display the old GUID
    std::optional<UserModels::LegacyAuth> legacyAuth;

    if (user.guid.empty()) {
      legacyAuth = repository->getLegacyAuthData(id);
    }

    return std::make_unique<GetUserDataResult>(user, legacyAuth);
  };

  auto callback = [this, clientNum, id,
                   func](const std::unique_ptr<SynchronizationContext::ResultBase> getUserDataResult) {
    const auto *const r = dynamic_cast<GetUserDataResult *>(getUserDataResult.get());

    if (r == nullptr) {
      logger->error("%s: internal error: unexpected callback result type (expected GetUserDataResult)", func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. Please report this bug.", func));
    }

    if (r->user.id == 0) {
      Printer::chat(clientNum, "^3userinfo: ^7no user found with id ^3%i.", id);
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
  };

  auto error = [this, clientNum, id, func](const std::runtime_error &e) {
    logger->error("%s: %s (client %i, user ID %i)", func, e.what(), clientNum, id);
    Printer::chat(clientNum, "^3userinfo: ^7failed to fetch user info for user ID ^3%i^7: %s", id, e.what());
  };

  sc->postTask(std::move(task), std::move(callback), std::move(error));
}

namespace {
class EditUserResult : public SynchronizationContext::ResultBase {
public:
  EditUserResult(std::string message, int32_t clientNum) : message(std::move(message)), clientNum(clientNum) {}

  std::string message;
  // clientNum of the edited user, if they are currently connected.
  // This is so that we can update the in-memory user data
  int32_t clientNum;
};
} // namespace

void SessionV2::editUser(const gentity_t *ent, const UserModels::EditUserParams &params) {
  const int32_t clientNum = ent ? ClientNum(ent) : Printer::CONSOLE_CLIENT_NUMBER;
  const std::string func  = __func__;

  auto task = [this, params]() {
    if (!repository->userExists(params.id)) {
      return std::make_unique<EditUserResult>(
        StringUtils::format("^3edituser: ^7no user found with id ^3%i.", params.id), CLIENT_NOT_CONNECTED);
    }

    repository->editUser(params);

    return std::make_unique<EditUserResult>(
      StringUtils::format("^3edituser: ^7successfully updated user ^3%i", params.id), clientNumFromID(params.id));
  };

  auto callback = [this, clientNum, params,
                   func](const std::unique_ptr<SynchronizationContext::ResultBase> editUserResult) {
    const auto *const r = dynamic_cast<EditUserResult *>(editUserResult.get());

    if (r == nullptr) {
      logger->error("%s: internal error: unexpected callback result type (expected EditUserResult)", func);
      throw std::runtime_error(StringUtils::format("%s: internal error: failed to process the task result. "
                                                   "The user may still have been edited. Please report this bug.",
                                                   func));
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
  };

  auto error = [this, clientNum, params, func](const std::runtime_error &e) {
    logger->error("%s: %s (client %i, user ID %i)", func, e.what(), clientNum, params.id);
    Printer::chat(clientNum, "^3edituser: ^7failed to edit user ^3%i^7: %s", params.id, e.what());
  };

  sc->postTask(std::move(task), std::move(callback), std::move(error));
}

namespace {
class GetBansResult : public SynchronizationContext::ResultBase {
public:
  explicit GetBansResult(std::vector<UserModels::Ban> bans) : bans(std::move(bans)) {}

  std::vector<UserModels::Ban> bans;
};
} // namespace

void SessionV2::listBans(const gentity_t *ent, const int32_t page) const {
  const int32_t clientNum = ent ? ClientNum(ent) : Printer::CONSOLE_CLIENT_NUMBER;
  const std::string func  = __func__;

  auto task = [this]() {
    // this returns a lot of unneeded data for now, but in the future
    // we probably want to use it for better output
    const auto bans = repository->getBans();
    return std::make_unique<GetBansResult>(bans);
  };

  auto callback = [this, clientNum, page,
                   func](const std::unique_ptr<SynchronizationContext::ResultBase> getBansResult) {
    const auto *const r = dynamic_cast<GetBansResult *>(getBansResult.get());

    if (r == nullptr) {
      logger->error("%s: internal error: unexpected callback result type (expected GetBansResult)", func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. Please report this bug.", func));
    }

    if (r->bans.empty()) {
      Printer::chat(clientNum, "^3listbans: ^7no bans found in the database.");
      return;
    }

    constexpr int32_t BANS_PER_PAGE = 10;
    const auto size                 = static_cast<uint32_t>(r->bans.size());
    const uint32_t pages            = (size + BANS_PER_PAGE - 1) / BANS_PER_PAGE;

    if (page < 1 || page > pages) {
      Printer::chat(clientNum, "^3listbans: ^7invalid page ^3%i^7. Valid pages are ^31-%i^7.", page, pages);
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
  };

  auto error = [this, clientNum, page, func](const std::runtime_error &e) {
    logger->error("%s: %s (client %i, page %i)", func, e.what(), clientNum, page);
    Printer::chat(clientNum, "^3listbans: ^7failed to list bans: %s", e.what());
  };

  sc->postTask(std::move(task), std::move(callback), std::move(error));
}

namespace {
class SetLevelResult : public SynchronizationContext::ResultBase {
public:
  enum class Status {
    UPDATED,
    NOT_FOUND,    // no user with the given ID exists
    SAME_LEVEL,   // the user is already at the requested level
    ABOVE_CALLER, // the target's current level is higher than the caller's
  };

  explicit SetLevelResult(const Status status) : status(status) {}

  Status status;
};
} // namespace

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
  const int32_t clientNum   = ent ? ClientNum(ent) : Printer::CONSOLE_CLIENT_NUMBER;
  const bool actorIsConsole = !ent;
  const std::string func    = __func__;

  // resolve the target and capture any live state the task needs here,
  // the task must not touch client or level state while the main thread can change it
  int32_t targetClientNum = CLIENT_NOT_CONNECTED;

  if (params.targetClientNum.has_value()) {
    targetClientNum = params.targetClientNum.value();
  } else if (params.id.has_value()) {
    targetClientNum = clientNumFromID(params.id.value());
  } else {
    // shouldn't happen, 'id' or 'targetClientNum' should always be set
    Printer::chat(
      clientNum,
      "^3setlevel: ^7no valid target found. This is an internal error, please report this to the developers.");
    logger->error("%s: internal error: called by client %i with no valid target (id: %s, targetClientNum: %s)", func,
                  clientNum, params.id.has_value() ? std::to_string(params.id.value()) : "null",
                  params.targetClientNum.has_value() ? std::to_string(params.targetClientNum.value()) : "null");
    return;
  }

  // e.g. the target is still connecting, or ignored the auth request
  if (targetClientNum != CLIENT_NOT_CONNECTED && (!clients[targetClientNum].level || !clients[targetClientNum].user)) {
    Printer::chat(clientNum, "^3setlevel: ^7target has not finished authenticating yet.");
    return;
  }

  // console has no level and can set any level to anyone
  const int32_t actorLevel = actorIsConsole ? 0 : clients[clientNum].level->level;
  const int32_t targetUserId =
    targetClientNum == CLIENT_NOT_CONNECTED ? params.id.value() : clients[targetClientNum].user->id;

  // only valid if the target is connected
  const int32_t liveTargetLevel = targetClientNum == CLIENT_NOT_CONNECTED ? 0 : clients[targetClientNum].level->level;
  const std::string targetName =
    targetClientNum == CLIENT_NOT_CONNECTED ? "" : (g_entities + targetClientNum)->client->pers.netname;

  auto task = [this, params, actorIsConsole, actorLevel, targetClientNum, liveTargetLevel, targetUserId]() {
    int32_t targetUserLevel = liveTargetLevel;

    // offline target, fetch their current level from the database
    if (targetClientNum == CLIENT_NOT_CONNECTED) {
      const auto targetUser = repository->getUserData(targetUserId);

      if (targetUser.id == 0) {
        return std::make_unique<SetLevelResult>(SetLevelResult::Status::NOT_FOUND);
      }

      targetUserLevel = targetUser.level;
    }

    if (params.level == targetUserLevel) {
      return std::make_unique<SetLevelResult>(SetLevelResult::Status::SAME_LEVEL);
    }

    // server can set any level to anyone
    if (!actorIsConsole && targetUserLevel > actorLevel) {
      return std::make_unique<SetLevelResult>(SetLevelResult::Status::ABOVE_CALLER);
    }

    repository->setLevel(targetUserId, params.level);

    return std::make_unique<SetLevelResult>(SetLevelResult::Status::UPDATED);
  };

  auto callback = [this, clientNum, params, targetClientNum, targetUserId, targetName,
                   func](const std::unique_ptr<SynchronizationContext::ResultBase> setLevelResult) {
    const auto *const r = dynamic_cast<SetLevelResult *>(setLevelResult.get());

    if (r == nullptr) {
      logger->error("%s: internal error: unexpected callback result type (expected SetLevelResult)", func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. "
                            "The user's level may still have been updated. Please report this bug.",
                            func));
    }

    switch (r->status) {
      case SetLevelResult::Status::NOT_FOUND:
        Printer::chat(clientNum, "^3setlevel: ^7user with id ^3%i ^7does not exist.", targetUserId);
        return;
      case SetLevelResult::Status::SAME_LEVEL:
        Printer::chat(clientNum, "^3setlevel: ^7targeted user is already a level ^3%i ^7user.", params.level);
        return;
      case SetLevelResult::Status::ABOVE_CALLER:
        Printer::chat(clientNum, "^3setlevel: ^7you can't set the level of a fellow admin.");
        return;
      case SetLevelResult::Status::UPDATED:
        break;
    }

    if (params.id.has_value()) {
      Printer::chat(clientNum, "^3setlevel: ^7user with id ^3%i ^7is now a level ^3%i ^7user.", targetUserId,
                    params.level);
    } else {
      Printer::chat(clientNum, "^3setlevel: ^7%s^7 is now a level ^3%i ^7user.", targetName, params.level);
    }

    // update the target's in-memory state and notify them, if they're still connected
    if (targetClientNum == CLIENT_NOT_CONNECTED) {
      return;
    }

    if (!clients[targetClientNum].user || clients[targetClientNum].user->id != targetUserId) {
      return;
    }

    clients[targetClientNum].level = game.levels->GetLevel(params.level);
    parsePermissions(targetClientNum);

    Printer::chat(targetClientNum, "^3setlevel: ^7you are now a level ^3%i ^7user (%s^7).", params.level,
                  clients[targetClientNum].level->name);
  };

  auto error = [this, clientNum, params, targetUserId, func](const std::runtime_error &e) {
    logger->error("%s: %s (client %i, target user ID %i, level %i)", func, e.what(), clientNum, targetUserId,
                  params.level);
    Printer::chat(clientNum, "^3setlevel: ^7failed to set level: %s", e.what());
  };

  sc->postTask(std::move(task), std::move(callback), std::move(error));
}

namespace {
class DeleteLevelResult : public SynchronizationContext::ResultBase {
public:
  explicit DeleteLevelResult(const int32_t numAffectedClients) : numAffectedClients(numAffectedClients) {}

  int32_t numAffectedClients;
};
} // namespace

void SessionV2::deleteLevel(const gentity_t *ent, const int32_t deletedLevel) {
  const int32_t clientNum = ent ? ClientNum(ent) : Printer::CONSOLE_CLIENT_NUMBER;
  const std::string func  = __func__;

  auto task = [this, deletedLevel]() {
    const int32_t affectedUsers = repository->deleteLevel(deletedLevel);
    return std::make_unique<DeleteLevelResult>(affectedUsers);
  };

  auto callback = [this, clientNum, deletedLevel,
                   func](const std::unique_ptr<SynchronizationContext::ResultBase> deleteLevelResult) {
    const auto *const r = dynamic_cast<DeleteLevelResult *>(deleteLevelResult.get());

    if (r == nullptr) {
      logger->error("%s: internal error: unexpected callback result type (expected DeleteLevelResult)", func);
      throw std::runtime_error(StringUtils::format("%s: internal error: failed to process the task result. "
                                                   "The level may still have been deleted. Please report this bug.",
                                                   func));
    }

    // collect any connected clients whose level is getting deleted,
    // before 'Delete' invalidates their level pointers
    std::vector<int32_t> connectedClients;
    connectedClients.reserve(level.numConnectedClients);

    for (int32_t i = 0; i < level.numConnectedClients; i++) {
      const int32_t cnum = level.sortedClients[i];

      if (clients[cnum].level && clients[cnum].level->level == deletedLevel) {
        connectedClients.emplace_back(cnum);
      }
    }

    // this should never fail, we've already checked that the level exists
    if (!game.levels->Delete(deletedLevel)) {
      throw std::runtime_error(
        StringUtils::format("%s: internal error: level %i was deleted from the database, "
                            "but it does not exist in the loaded levels. Please report this bug.",
                            func, deletedLevel));
    }

    Printer::chat(clientNum, "^3deletelevel: ^7level ^3%i ^7was deleted. ^3%i ^7%s been set to level 0.", deletedLevel,
                  r->numAffectedClients, r->numAffectedClients == 1 ? "user has" : "users have");

    for (const auto &cl : connectedClients) {
      clients[cl].level = game.levels->GetLevel(0);
      parsePermissions(cl);

      Printer::chat(
        cl, "^3deletelevel: ^7your previous level ^3%i ^7has been deleted. You are now a level ^30 ^7user (%s^7).",
        deletedLevel, clients[cl].level->name);
    }
  };

  auto error = [this, clientNum, deletedLevel, func](const std::runtime_error &e) {
    logger->error("%s: %s (client %i, level %i)", func, e.what(), clientNum, deletedLevel);
    Printer::chat(clientNum, "^3deletelevel: ^7failed to delete level ^3%i^7: %s", deletedLevel, e.what());
  };

  sc->postTask(std::move(task), std::move(callback), std::move(error));
}

namespace {
class BanResult : public SynchronizationContext::ResultBase {
public:
  BanResult(std::string message, int32_t banId, int64_t expires, std::optional<int32_t> clientNum = std::nullopt)
    : message(std::move(message)), banId(banId), expires(expires), clientNum(clientNum) {}

  std::string message;
  int32_t banId; // 0 if no ban was made
  int64_t expires;
  std::optional<int32_t> clientNum;
};
} // namespace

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

  auto task = [this, params, clientNum, clientAdminLevel, liveHwid, livePlatform, liveIpv4, liveIpv6, liveName]() {
    const auto target = repository->getUserData(params.id);

    if (target.id == 0) {
      return std::make_unique<BanResult>(StringUtils::format("^3ban: ^7user with ID ^3%i ^7does not exist.", params.id),
                                         0, 0);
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
      msg = StringUtils::format("^3ban: ^7player %s ^7(user ID ^3%i^7) was banned %s.", ban.name, ban.id, banDuration);
      return std::make_unique<BanResult>(msg, banId, ban.expires, params.targetClientNum);
    }

    msg = StringUtils::format("^3ban: ^7user with ID ^3%i ^7was banned %s.", ban.id, banDuration);
    return std::make_unique<BanResult>(msg, banId, ban.expires);
  };

  auto callback = [this, clientNum, func](const std::unique_ptr<SynchronizationContext::ResultBase> result) {
    const auto *const r = dynamic_cast<BanResult *>(result.get());

    if (r == nullptr) {
      logger->error("%s: internal error: unexpected callback result type (expected BanResult)", func);
      throw std::runtime_error(StringUtils::format("%s: internal error: failed to process the task result. "
                                                   "The ban may still have been added. Please report this bug.",
                                                   func));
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
  };

  auto error = [this, clientNum, params, func](const std::runtime_error &e) {
    logger->error("%s: %s (command executed by %s, target user ID %i)", func, e.what(), params.bannedBy, params.id);
    Printer::chat(clientNum, "^3ban: ^7failed to add ban for user ID ^3%i^7: %s", params.id, e.what());
  };

  sc->postTask(std::move(task), std::move(callback), std::move(error));
}

namespace {
class UnbanResult : public SynchronizationContext::ResultBase {
public:
  UnbanResult(std::string message, int32_t banId) : message(std::move(message)), banId(banId) {}

  std::string message;
  int32_t banId;
};
} // namespace

void SessionV2::unban(const gentity_t *ent, const int32_t banId) {
  const int32_t clientNum = ent ? ClientNum(ent) : Printer::CONSOLE_CLIENT_NUMBER;
  const std::string name  = ent ? ent->client->pers.netname : "Server console";
  const std::string func  = __func__;

  auto task = [this, banId]() {
    const int32_t id      = repository->unbanUser(banId);
    const std::string msg = (id == 0) ? StringUtils::format("^3unban: ^7no ban found with ID ^3%i^7.", banId)
                                      : StringUtils::format("^3unban: ^7removed ban with ID ^3%i^7.", id);

    return std::make_unique<UnbanResult>(msg, id);
  };

  auto callback = [this, clientNum, func](const std::unique_ptr<SynchronizationContext::ResultBase> result) {
    const auto *const r = dynamic_cast<UnbanResult *>(result.get());

    if (r == nullptr) {
      logger->error("%s: internal error: unexpected callback result type (expected UnbanResult)", func);
      throw std::runtime_error(StringUtils::format("%s: internal error: failed to process the task result. "
                                                   "The ban may still have been removed. Please report this bug.",
                                                   func));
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
  };

  auto error = [this, clientNum, banId, name, func](const std::runtime_error &e) {
    logger->error("%s: %s (command executed by %s, ban ID %i)", func, e.what(), name, banId);
    Printer::chat(clientNum, "^3unban: ^7failed to remove ban with ID ^3%i^7: %s", banId, e.what());
  };

  sc->postTask(std::move(task), std::move(callback), std::move(error));
}

namespace {
class MigrateUserResult : public SynchronizationContext::ResultBase {
public:
  enum class Status {
    MIGRATED,
    OLD_NOT_FOUND,  // no user with the old ID exists
    NEW_NOT_FOUND,  // no user with the new ID exists
    NEW_NO_GUID,    // the new user has never authenticated with a GUID
    ALREADY_LINKED, // the old user already uses the new user's GUID
    ABOVE_CALLER,   // the old user's level is higher than or equal to the caller's
  };

  explicit MigrateUserResult(const Status status) : status(status) {}

  Status status;
};
} // namespace

void SessionV2::migrateUser(const gentity_t *ent, const int32_t oldId, const int32_t newId) {
  const int32_t clientNum   = ent ? ClientNum(ent) : Printer::CONSOLE_CLIENT_NUMBER;
  const bool actorIsConsole = !ent;
  const int32_t actorLevel  = actorIsConsole ? 0 : clients[clientNum].level->level;
  const std::string func    = __func__;

  // capture the clients currently using these user IDs here, the
  // task must not read client state while the main thread can change it
  const int32_t targetClientNum = clientNumFromID(newId);
  const int32_t oldClientNum    = clientNumFromID(oldId);

  // the account that is currently connected is the one whose GUID the player
  // is using, so if that's the 'old' account, the arguments are likely swapped
  if (oldClientNum != CLIENT_NOT_CONNECTED) {
    Printer::chat(clientNum,
                  "^3migrate-user: ^7user ID ^3%i ^7is currently connected. The connected account should be "
                  "the new ID, as its GUID is the one being migrated to.",
                  oldId);

    if (targetClientNum == CLIENT_NOT_CONNECTED) {
      Printer::chat(clientNum, "^3migrate-user: ^7did you mean '!migrate-user %i %i'?", newId, oldId);
    }

    return;
  }

  auto task = [this, oldId, newId, actorIsConsole, actorLevel]() {
    const auto oldUser = repository->getUserData(oldId);

    if (oldUser.id == 0) {
      return std::make_unique<MigrateUserResult>(MigrateUserResult::Status::OLD_NOT_FOUND);
    }

    const auto newUser = repository->getUserData(newId);

    if (newUser.id == 0) {
      return std::make_unique<MigrateUserResult>(MigrateUserResult::Status::NEW_NOT_FOUND);
    }

    if (!actorIsConsole && oldUser.level >= actorLevel) {
      return std::make_unique<MigrateUserResult>(MigrateUserResult::Status::ABOVE_CALLER);
    }

    if (newUser.guid.empty()) {
      return std::make_unique<MigrateUserResult>(MigrateUserResult::Status::NEW_NO_GUID);
    }

    if (oldUser.guid == newUser.guid) {
      return std::make_unique<MigrateUserResult>(MigrateUserResult::Status::ALREADY_LINKED);
    }

    repository->migrateGuid(oldId, newUser.guid);

    return std::make_unique<MigrateUserResult>(MigrateUserResult::Status::MIGRATED);
  };

  auto callback = [this, clientNum, oldId, newId, targetClientNum,
                   func](const std::unique_ptr<SynchronizationContext::ResultBase> migrateUserResult) {
    const auto *const r = dynamic_cast<MigrateUserResult *>(migrateUserResult.get());

    if (r == nullptr) {
      logger->error("%s: internal error: unexpected callback result type (expected MigrateUserResult)", func);
      throw std::runtime_error(StringUtils::format("%s: internal error: failed to process the task result. "
                                                   "The user may still have been migrated. Please report this bug.",
                                                   func));
    }

    switch (r->status) {
      case MigrateUserResult::Status::OLD_NOT_FOUND:
        Printer::chat(clientNum, "^3migrate-user: ^7user with ID ^3%i ^7does not exist.", oldId);
        return;
      case MigrateUserResult::Status::NEW_NOT_FOUND:
        Printer::chat(clientNum, "^3migrate-user: ^7user with ID ^3%i ^7does not exist.", newId);
        return;
      case MigrateUserResult::Status::NEW_NO_GUID:
        Printer::chat(clientNum, "^3migrate-user: ^7user ID ^3%i ^7has not authenticated with a GUID yet.", newId);
        return;
      case MigrateUserResult::Status::ALREADY_LINKED:
        Printer::chat(clientNum, "^3migrate-user: ^7user ID ^3%i ^7is already using the GUID of user ID ^3%i^7.", oldId,
                      newId);
        return;
      case MigrateUserResult::Status::ABOVE_CALLER:
        Printer::chat(clientNum, "^3migrate-user: ^7you cannot migrate a fellow admin.");
        return;
      case MigrateUserResult::Status::MIGRATED:
        break;
    }

    Printer::chat(clientNum,
                  "^3migrate-user: ^7user ID ^3%i ^7is now linked to the GUID of user ID ^3%i^7. "
                  "User ID ^3%i ^7was removed.",
                  oldId, newId, newId);

    // apply the migrated account data on the affected client, if they're still connected
    if (targetClientNum != CLIENT_NOT_CONNECTED && clients[targetClientNum].user &&
        clients[targetClientNum].user->id == newId) {
      Printer::chat(targetClientNum, "^3migrate-user: ^7your account has been migrated by an administrator.");
      onAuthSuccess(targetClientNum);
    }
  };

  auto error = [this, clientNum, oldId, newId, func](const std::runtime_error &e) {
    logger->error("%s: %s (client %i, old user ID %i, new user ID %i)", func, e.what(), clientNum, oldId, newId);
    Printer::chat(clientNum, "^3migrate-user: ^7failed to migrate user: %s", e.what());
  };

  sc->postTask(std::move(task), std::move(callback), std::move(error));
}
} // namespace ETJump

#endif
