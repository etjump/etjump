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

#pragma once

#include <array>
#include <map>
#include <string_view>
#include <utility>

#include "etj_log.h"
#include "etj_savepos_shared.h"
#include "etj_synchronization_context.h"
#include "etj_timerun_models.h"
#include "g_local.h"

namespace ETJump {
class TimerunRepository;

class TimerunV2 {
public:
  TimerunV2(std::string currentMap, std::unique_ptr<TimerunRepository> repository, std::unique_ptr<Log> logger,
            std::unique_ptr<SynchronizationContext> synchronizationContext);

  struct Player {
    Player(int clientNum, int userId, const std::vector<Timerun::Record> &runs,
           const std::map<std::string, std::vector<int32_t>> &bestSegments)
      : clientNum(clientNum), userId(userId), records(runs), bestSegments(bestSegments) {}

    int clientNum;
    int userId;
    std::vector<Timerun::Record> records;
    std::map<std::string, std::vector<int32_t>> bestSegments;
    bool running{};
    std::string name;
    std::optional<int> startTime;
    std::optional<int> completionTime;
    std::string activeRunName;
    bool runHasCheckpoints{};
    int nextCheckpointIdx{};
    std::array<int, MAX_TIMERUN_CHECKPOINTS> checkpointTimes{};
    std::array<bool, MAX_TIMERUN_CHECKPOINTS> checkpointIndicesHit{};
    // whether each of checkpointTimes' segments was gold when it was hit, kept
    // so a mid-run resync can be handed the run's verdicts so far
    std::array<bool, MAX_TIMERUN_CHECKPOINTS> bestPersonalSegments{};
    std::array<bool, MAX_TIMERUN_CHECKPOINTS> bestGlobalSegments{};
    // /loadcheckpoints stores checkpoints here
    std::map<std::string, std::array<int, MAX_TIMERUN_CHECKPOINTS>> overriddenCheckpoints;

    [[nodiscard]] const Timerun::Record *getRecord(int seasonId, const std::string &runName) const;
  };

  struct Ranking {
    Ranking(int rank, int userId, std::string name, double score)
      : rank(rank), userId(userId), name(std::move(name)), score(score) {}

    int rank;
    int userId;
    std::string name;
    double score;
  };

  void initialize();
  void shutdown();
  void runFrame();

  void clientConnect(int clientNum, int userId);
  void clientDisconnect(int clientNum);

  // ==========================================================================
  // Server commands
  // ==========================================================================
  void startTimer(const std::string &runName, int clientNum, const std::string &playerName, int currentTimeMs) const;
  void stopTimer(std::string_view runName, int clientNum, int currentTimeMs);
  void checkpoint(std::string_view runName, int clientNum, int checkpointIndex, int currentTimeMs) const;
  void startSaveposTimer(int clientNum, const std::string &playerName, int currentTimeMs,
                         const SavePosData &data) const;
  void interrupt(int clientNum);
  void connectNotify(int clientNum);

  // ==========================================================================
  // Client commands
  // ==========================================================================

  // Seasons
  void printSeasons(int clientNum);
  void addSeason(const Timerun::AddSeasonParams &params);
  void editSeason(const Timerun::EditSeasonParams &params);
  void deleteSeason(int clientNum, const std::string &name);

  // Rankings
  void printRankings(const Timerun::PrintRankingsParams &params);

  // Records
  void printRecords(const Timerun::PrintRecordsParams &params);
  void recordDetails(const Timerun::RecordDetailsParams &params);
  void recordHistory(const Timerun::RecordHistoryParams &params);
  void listRemovedRecords(const Timerun::ListRemovedRecordsParams &params);
  void removeRecord(const Timerun::RemoveRecordParams &params);
  void restoreRecord(const Timerun::RestoreRecordParams &params);

  // Checkpoints
  void listCheckpoints(const Timerun::ListCheckpointsParams &params);
  void compareCheckpoints(const Timerun::CompareCheckpointsParams &params);
  void loadCheckpoints(int clientNum, const std::string &mapName, const std::string &runName, int rank);

  // Segments
  void printBestSegments(const Timerun::BestSegmentsParams &params);
  void printBestSegmentHistory(const Timerun::BestSegmentHistoryParams &params);
  void listRemovedSegments(const Timerun::ListRemovedSegmentsParams &params);
  void removeSegment(const Timerun::RemoveSegmentParams &params);
  void restoreSegment(const Timerun::RestoreSegmentParams &params);

  [[nodiscard]] int32_t getRunStartTime(int32_t clientNum) const;

  static void removeDisallowedWeapons(gentity_t *ent);
  static void removePlayerProjectiles(gentity_t *ent);

  // returns true if weapon is considered an explosive by the "No explosives" timerun spawnflag
  static bool weaponIsExplosivePickup(int weapon);

private:
  void ensureInitialized() const;
  void computeRanks();
  void checkRecord(Player *player);
  void updateSeasonStates();

  void loadBestSegments();
  [[nodiscard]] Timerun::SegmentCacheSnapshot readSegmentCaches(const std::string &map, int32_t userId) const;
  // returns the client number of the player if they are online
  std::optional<int32_t> applySegmentCaches(const Timerun::SegmentCacheSnapshot &snapshot, int32_t userId);

  Player *findPlayerByUserId(int32_t userId);

  // returns nullptr if player object is unavailable, or if the player is already running
  [[nodiscard]] Player *setupPlayerData(int clientNum, const std::string &runName, const std::string &playerName,
                                        int currentTimeMs) const;

  static int indexForRunname(const std::string &runName);

  // We can have multiple seasons running at once.
  // This will figure out which one is the most relevant for the user
  const Timerun::Season *getMostRelevantSeason();

  // used by remove/restore record to clear any loaded checkpoints from runs that the commands may have targeted
  void clearOverriddenCheckpoints(const std::vector<Timerun::Record> &records);

  static bool isDebugging(int clientNum);

  bool initialized{};
  std::string _currentMap;
  std::unique_ptr<TimerunRepository> _repository;
  std::unique_ptr<Log> _logger;
  std::unique_ptr<SynchronizationContext> _sc;
  std::array<std::unique_ptr<Player>, MAX_CLIENTS> _players;

  std::vector<int> _activeSeasonsIds;
  std::vector<Timerun::Season> _activeSeasons;
  std::vector<int> _pastSeasonsIds;
  std::vector<Timerun::Season> _pastSeasons;
  std::vector<int> _upcomingSeasonsIds;
  std::vector<Timerun::Season> _upcomingSeasons;

  std::map<int, std::vector<Ranking>> _rankingsPerSeason;
  std::map<std::string, std::vector<int32_t>> bestSegments;
};
} // namespace ETJump
