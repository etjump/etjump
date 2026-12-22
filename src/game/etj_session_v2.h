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

#pragma once

#ifdef NEW_AUTH
  #include <bitset>
  #include <memory>

  #include "etj_levels.h"
  #include "etj_log.h"
  #include "etj_synchronization_context.h"
  #include "etj_user_repository.h"
  #include "etj_user_v2.h"
  #include "q_shared.h"

namespace ETJump {
inline constexpr int32_t MAX_COMMANDS         = 256;
inline constexpr int32_t CLIENT_NOT_CONNECTED = -1;

class SessionV2 {
public:
  SessionV2(std::unique_ptr<UserRepository> userRepository, std::unique_ptr<Log> log,
            std::unique_ptr<SynchronizationContext> synchronizationContext);
  ~SessionV2();

  void runFrame();

  void initClientSession(int clientNum);
  void resetClient(int clientNum);
  void onClientConnect(int clientNum, bool firstTime);
  void onClientDisconnect(int clientNum);
  void onClientBegin(const gentity_t *ent);

  bool authenticate(const gentity_t *ent);
  bool migrateGuid(const gentity_t *ent);
  void addNewUser(int32_t clientNum);

  void parsePermissions(int32_t clientNum);
  std::bitset<MAX_COMMANDS> getPermissions(const gentity_t *ent) const;
  bool hasPermission(const gentity_t *ent, char flag) const;

  [[nodiscard]] int32_t getID(int32_t clientNum) const;
  [[nodiscard]] std::string getGUID(int32_t clientNum) const;
  [[nodiscard]] int32_t getLevel(const gentity_t *ent) const;

  [[nodiscard]] const UserV2 *getUser(int32_t clientNum) const;
  [[nodiscard]] const Levels::Level *getLevel(int32_t clientNum) const;

  [[nodiscard]] int64_t getSessionStartTime(int32_t clientNum) const;

  void storeNewName(const gentity_t *ent) const;

  void addMute(int32_t clientNum);
  void removeMute(int32_t clientNum);
  [[nodiscard]] bool isMuted(int32_t clientNum) const;

  // admin command functions
  void listUsers(const gentity_t *ent, int32_t page) const;
  void listUsernames(const gentity_t *ent, int32_t id) const;
  void findUser(const gentity_t *ent, const std::string &name) const;
  void userInfo(const gentity_t *ent, int32_t id) const;
  void editUser(const gentity_t *ent, const UserModels::EditUserParams &params);
  void listBans(const gentity_t *ent, int32_t page) const;
  void setLevel(const gentity_t *ent, const UserModels::SetLevelParams &params);
  void deleteLevel(const gentity_t *ent, int32_t deletedLevel);
  void ban(const gentity_t *ent, const UserModels::BanParams &params);
  void unban(const gentity_t *ent, int32_t banId);
  void migrateUser(const gentity_t *ent, int32_t oldId, int32_t newId);

  bool readSessionData(int clientNum);
  void writeSessionData() const;

private:
  struct Client {
    std::string guid;
    int platform;
    std::vector<std::string> hwid;
    std::bitset<MAX_COMMANDS> permissions;
    std::string ipv4;
    std::string ipv6;
    int64_t sessionStartTime{};
    std::unique_ptr<UserV2> user;
    const Levels::Level *level;
  };

  void onAuthSuccess(int32_t clientNum);
  void getExpiringBansForSession();
  void removeExpiredBans();

  void updateHWID(int32_t userID, const std::vector<std::string> &hwid, int32_t platform) const;
  void updateLastKnownIP(int32_t userID, const std::string &ipv4, const std::string &ipv6) const;
  void updateLastSeen(int32_t clientNum);

  [[nodiscard]] std::string getIP(int32_t clientNum) const;
  void checkIPBan(int clientNum) const;
  [[nodiscard]] bool isBanned(const std::string &guid, const std::vector<std::string> &hwid, int32_t userID,
                              const std::string &legacyGuid = "") const;
  void dropBannedClient(int clientNum) const;

  void printGreeting(int32_t clientNum) const;
  std::string formatGreeting(const gentity_t *ent, const std::string &greeting) const;

  // true if the slot still belongs to the same connected client that
  // started an async task, i.e. it hasn't disconnected or been replaced
  [[nodiscard]] bool isCurrentClient(int32_t clientNum, const std::string &guid) const;

  // -1 if the user is not connected
  [[nodiscard]] int32_t clientNumFromID(int32_t id) const;

  // TODO: this could maybe be a map or a vector rather than an array,
  //  we don't actually need 64 copies of 'Client' like, ever
  std::array<Client, MAX_CLIENTS> clients{};

  std::vector<std::string> mutedClients;
  // banId, expires
  std::vector<std::pair<int32_t, int64_t>> expiringBans;
  int32_t nextUnbanCheckTime{};

  std::unique_ptr<UserRepository> repository;
  std::unique_ptr<Log> logger;
  std::unique_ptr<SynchronizationContext> sc;
};
} // namespace ETJump

#endif
