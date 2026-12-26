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

#include "etj_timerun_v2.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <unordered_set>
#include <utility>

#include "etj_container_utilities.h"
#include "etj_local.h"
#include "etj_log.h"
#include "etj_map_statistics.h"
#include "etj_printer.h"
#include "etj_synchronization_context.h"
#include "etj_timerun_repository.h"
#include "etj_timerun_shared.h"

namespace ETJump {
TimerunV2::TimerunV2(std::string currentMap, std::unique_ptr<TimerunRepository> repository, std::unique_ptr<Log> logger,
                     std::unique_ptr<SynchronizationContext> synchronizationContext)
  : _currentMap(std::move(currentMap)), _repository(std::move(repository)), _logger(std::move(logger)),
    _sc(std::move(synchronizationContext)) {}

const Timerun::Record *TimerunV2::Player::getRecord(int seasonId, const std::string &runName) const {
  for (const auto &r : records) {
    if (r.seasonId == seasonId && r.run == runName) {
      return &r;
    }
  }
  return nullptr;
}

void TimerunV2::initialize() {
  bool success = false;

  try {
    _repository->initialize();

    updateSeasonStates();

    const std::string activeSeasons =
      StringUtils::join(Container::map(_activeSeasons,
                                       [](const Timerun::Season &s) {
                                         return StringUtils::format("%s (%d)", s.name, s.id);
                                       }),
                        ", ");
    _logger->info("Active seasons: %s", activeSeasons);
    success = true;
  } catch (const std::exception &e) {
    _logger->error("%s: %s.", __func__, e.what());
    _logger->error(
      "Check the timerun database configuration and permissions; report this bug if the database is healthy.");
  }

  try {
    _sc->startWorkerThreads(1);
  } catch (const std::exception &e) {
    _logger->error("%s: failed to start timerun worker thread: %s.", __func__, e.what());
    _logger->error("Restart the server; if this persists, report this bug.");
    return;
  }

  initialized = success;

  if (initialized) {
    loadBestSegments();
    computeRanks();
  }
}

void TimerunV2::shutdown() {
  // tasks that are still running on the worker threads use the repository
  _sc->stopWorkerThreads();
  _repository->shutdown();
  _repository = nullptr;
}

void TimerunV2::runFrame() {
  _sc->processCompletedTasks();
}

namespace {
class ClientConnectResult : public SynchronizationContext::ResultBase {
public:
  ClientConnectResult(std::vector<Timerun::Record> runs, std::map<std::string, std::vector<int32_t>> bestSegments)
    : runs(std::move(runs)), bestSegments(std::move(bestSegments)) {}

  std::vector<Timerun::Record> runs;
  std::map<std::string, std::vector<int32_t>> bestSegments;
};
} // namespace

void TimerunV2::clientConnect(int clientNum, int userId) {
  const std::string func = __func__;

  auto task = [this, userId] {
    ensureInitialized();

    auto runs               = _repository->getRecordsForPlayer(_activeSeasonsIds, _currentMap, userId);
    auto playerBestSegments = _repository->getPlayerBestSegments(Timerun::DEFAULT_SEASON_ID, _currentMap, userId);

    return std::make_unique<ClientConnectResult>(std::move(runs), std::move(playerBestSegments));
  };

  auto callback = [this, clientNum, userId, func](std::unique_ptr<SynchronizationContext::ResultBase> result) {
    const auto *const clientConnectResult = dynamic_cast<ClientConnectResult *>(result.get());

    if (!clientConnectResult) {
      _logger->error("%s: internal error: unexpected callback result type (expected ClientConnectResult)", func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. Please report this bug.", func));
    }

    _players[clientNum] =
      std::make_unique<Player>(clientNum, userId, clientConnectResult->runs, clientConnectResult->bestSegments);
  };

  auto error = [this, clientNum, userId, func](const std::runtime_error &error) {
    _logger->error("%s: %s (client %d, user ID %d)", func, error.what(), clientNum, userId);
    Printer::chat(clientNum, "%s", error.what());
    Printer::chat(clientNum, "Timeruns will not work. Try reconnecting; if this keeps happening, report this bug.");
  };

  _sc->postTask(std::move(task), std::move(callback), std::move(error));
}

void TimerunV2::clientDisconnect(int clientNum) {
  // other clients would keep showing the run for the next player in this slot
  interrupt(clientNum);
  _players[clientNum] = nullptr;
}

void TimerunV2::ensureInitialized() const {
  if (!initialized) {
    throw std::runtime_error("Timerun system is not initialized. Try changing the map or restarting the server, "
                             "and check the timerun database configuration if this persists.");
  }
}

namespace {
class ComputeRanksResult : public SynchronizationContext::ResultBase {
public:
  explicit ComputeRanksResult(const std::map<int, std::vector<TimerunV2::Ranking>> &rankings) : rankings(rankings) {}

  std::map<int, std::vector<TimerunV2::Ranking>> rankings;
};
} // namespace

void TimerunV2::computeRanks() {
  const std::string func = __func__;

  // the map list reads main thread state, so it can't be built in the task
  auto task = [this, maps = game.mapStatistics->getMaps()]() {
    ensureInitialized();

    auto start   = std::chrono::high_resolution_clock::now();
    auto records = _repository->getRecords();
    auto now     = std::chrono::high_resolution_clock::now();
    _logger->info("loaded all records for rankings computation in %fs",
                  static_cast<double>((now - start).count()) / 1000.0 / 1000.0 / 1000.0);

    start = now;

    int seasonId = 1;
    std::string map;
    std::string run;
    int rank    = 1;
    int topTime = 0;

    using SeasonId = int;
    using UserId   = int;

    std::map<SeasonId, std::map<UserId, double>> scores;
    std::map<UserId, std::string> latestName{};
    const double maxPointsPerRun = 1000.0;

    const std::unordered_set<std::string> validMaps(maps.cbegin(), maps.cend());

    for (const auto &r : records) {
      // we don't want to compute score for maps not on the server,
      // e.g. when a new version of a map is released
      if (validMaps.count(r.map) == 0) {
        continue;
      }
      if (scores.count(r.seasonId) == 0) {
        scores[r.seasonId] = {};
      }
      if (scores[r.seasonId].count(r.userId) == 0) {
        scores[r.seasonId][r.userId] = 0;
      }
      latestName[r.userId] = r.playerName;
      if (seasonId != r.seasonId || map != r.map || run != r.run) {
        seasonId = r.seasonId;
        map      = r.map;
        run      = r.run;
        rank     = 1;
        topTime  = r.time;

        scores[r.seasonId][r.userId] += maxPointsPerRun;
      } else {
        if (topTime == 0 || r.time == 0) {
          continue;
        }

        // c1 == (#1 time) / (time of the current player)
        double c1 = static_cast<double>(topTime) / static_cast<double>(r.time);

        const double pctLoss2to50      = 1.0;
        const double pctLoss51to100    = 0.5;
        const double pctLoss101onwards = 0.25;

        double c2 = 100.0 - pctLoss2to50 * std::min(static_cast<double>(rank), 50.0);
        if (rank > 50)
          c2 -= pctLoss51to100 * (std::min(static_cast<double>(rank), 100.0) - 50.0);
        if (rank > 100)
          c2 -= pctLoss101onwards * static_cast<double>(rank - 100);

        c2 /= 100;

        if (c2 < 0) {
          continue;
        }

        scores[r.seasonId][r.userId] += maxPointsPerRun * c1 * c2;
      }
      ++rank;
    }

    std::map<SeasonId, std::vector<Ranking>> rankings;

    for (const auto &season : scores) {
      if (rankings.count(season.first) == 0) {
        rankings[season.first] = {};
      }

      for (const auto &user : season.second) {
        // exclude users with 0 points from rankings
        if (user.second == 0) {
          continue;
        }
        rankings[season.first].emplace_back(0, user.first, latestName[user.first], user.second);
      }
    }

    for (auto &season : rankings) {
      std::sort(begin(season.second), end(season.second), [](const auto lhs, const auto rhs) {
        return lhs.score > rhs.score;
      });

      for (unsigned i = 0, len = season.second.size(); i < len; ++i) {
        season.second[i].rank = static_cast<int>(i) + 1;
      }
    }

    now = std::chrono::high_resolution_clock::now();

    _logger->info("computed rankings in %fs", static_cast<double>((now - start).count()) / 1000.0 / 1000.0 / 1000.0);

    return std::make_unique<ComputeRanksResult>(rankings);
  };

  auto callback = [this, func](const auto r) {
    auto *const result = dynamic_cast<ComputeRanksResult *>(r.get());

    if (result == nullptr) {
      _logger->error("%s: internal error: unexpected callback result type (expected ComputeRanksResult)", func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. Please report this bug.", func));
    }

    _rankingsPerSeason = std::move(result->rankings);
  };

  auto error = [this, func](auto e) {
    _logger->error("%s: %s. Rankings will be incomplete.", func, e.what());
  };

  _sc->postTask(std::move(task), std::move(callback), std::move(error));
}

namespace {
class CheckRecordResult : public SynchronizationContext::ResultBase {
public:
  struct NewRecord {
    Timerun::Record record;
    std::string seasonName;
    std::optional<int> previousTime;
  };

  CheckRecordResult() : clientNum(-1) {}

  int clientNum;
  // id of the most relevant (most recently started) active season
  int32_t mostRelevantSeasonId{};
  // Active seasons when the completion was processed. Stored on the worker
  // thread and passed along with the result object, since '_activeSeasons'
  // may be mutated by a worker thread while the callback is being executed.
  std::vector<Timerun::Season> activeSeasons;
  // Most relevant season record
  std::map<int, bool> isTopRecordPerSeason;
  std::map<int, NewRecord> newOwnRecordsPerSeason;
  // segments this completion improved, per season
  std::map<int32_t, std::vector<Timerun::BestSegmentUpdate>> bestSegmentUpdates;

  // our previous overall record
  std::optional<Timerun::Record> playerPreviousOverallRecord;
  // our previous seasonal record
  std::optional<Timerun::Record> playerPreviousSeasonalRecord;

  // previous overall record
  std::optional<Timerun::Record> previousOverallRecord;
  // previous seasonal record
  std::optional<Timerun::Record> previousSeasonalRecord;
};
} // namespace

void TimerunV2::checkRecord(Player *player) {
  const auto clientNum                              = player->clientNum;
  const auto &activeRunName                         = player->activeRunName;
  const auto userId                                 = player->userId;
  const auto completionTime                         = player->completionTime.value();
  const std::map<std::string, std::string> metadata = {
    {"mod_version", GAME_VERSION}
  };
  const std::string playerName = player->name;
  const auto checkpoints       = Container::map(player->checkpointTimes, [](int time) {
    return time;
  });
  const std::string func       = __func__;

  auto task = [this, activeRunName, userId, completionTime, playerName, metadata, checkpoints, clientNum]() {
    ensureInitialized();

    /*
     * We want to check the record for all seasons.
     *
     * If player makes a new overall record, it is broadcasted
     * If player makes a new relevant season record and there's no overall
     * record, it is broadcasted If player makes a new season record, it
     * is printed for the player but not for others
     */

    const auto topRecords = _repository->getTopRecords(_activeSeasonsIds, _currentMap, activeRunName);

    std::map<int, Timerun::Record> topRecordForSeason{};

    // get the top times of the run we just finished for active seasons
    for (const auto &tr : topRecords) {
      topRecordForSeason[tr.seasonId] = tr;
    }

    auto playerRecords = _repository->getRecordsForPlayer(_activeSeasonsIds, _currentMap, activeRunName, userId);

    std::map<int, const Timerun::Record *> playerTopRecordForSeason{};

    // get our previous top times of the run we just finished
    // for active seasons
    for (const auto &r : playerRecords) {
      playerTopRecordForSeason[r.seasonId] = &r;
    }

    std::map<int, Timerun::Record> playerNewTopRecordForSeason{};
    std::map<int, bool> isNewRecordForSeason{};
    std::vector<Timerun::RecordCompletion> completions;

    // go through active seasons and check if we beat any of the old
    // records if we did, we store the record in
    // playerNewTopRecordForSeason this only checks against our own
    // personal previous times, not against other player's times
    // one timestamp for the whole completion: every active season's copy of
    // this run, and the segments derived from it, must share a record date
    const auto recordDate = TimeUtils::getCurrentTime(false);

    for (auto seasonId : _activeSeasonsIds) {
      Timerun::Record record;
      record.seasonId    = seasonId;
      record.map         = _currentMap;
      record.run         = activeRunName;
      record.userId      = userId;
      record.time        = completionTime;
      record.checkpoints = checkpoints;
      record.recordDate  = recordDate;
      record.playerName  = playerName;
      record.metadata    = metadata;

      auto insert      = false;
      auto isNewRecord = false;
      if (playerTopRecordForSeason.count(seasonId) == 0) {
        isNewRecord = true;
        insert      = true;
      } else {
        insert      = false;
        isNewRecord = completionTime < playerTopRecordForSeason[seasonId]->time;
      }
      isNewRecordForSeason[seasonId] = isNewRecord;

      if (isNewRecord) {
        playerNewTopRecordForSeason[seasonId] = record;
      }

      completions.emplace_back(Timerun::RecordCompletion{std::move(record), isNewRecord, insert});
    }

    // record, history and segment writes for every season copy of this
    // completion are one transaction
    auto bestSegmentUpdates = _repository->recordCompletion(completions);

    auto result                = std::make_unique<CheckRecordResult>();
    result->clientNum          = clientNum;
    result->bestSegmentUpdates = std::move(bestSegmentUpdates);

    // resolve most relevant season here, as '_activeSeasons' may be
    // modified by the worker thread, which can result in the most
    // relevant season being changed by the time we get to the callback
    const auto *const mostRelevantSeason = getMostRelevantSeason();

    if (mostRelevantSeason == nullptr) {
      throw std::runtime_error(
        "No active timerun season found while checking the record. Check the timerun database configuration.");
    }

    result->mostRelevantSeasonId = mostRelevantSeason->id;

    // go through old records and update any records we might have beaten
    for (const auto &[seasonId, isNewRecord] : isNewRecordForSeason) {
      if (!isNewRecord) {
        continue;
      }

      CheckRecordResult::NewRecord record{};

      for (const auto &activeSeason : _activeSeasons) {
        if (seasonId == activeSeason.id) {
          record.seasonName = activeSeason.name;
          break;
        }
      }

      record.previousTime = playerTopRecordForSeason.count(seasonId) > 0
                              ? std::make_optional<int>(playerTopRecordForSeason[seasonId]->time)
                              : std::nullopt;
      record.record       = playerNewTopRecordForSeason[seasonId];

      result->newOwnRecordsPerSeason[seasonId] = record;

      // see if we beat the previous record time for this season
      auto topRecordIt = topRecordForSeason.find(seasonId);
      if (topRecordIt != end(topRecordForSeason)) {
        auto topTime = topRecordIt->second.time;

        // store the old record
        if (seasonId == Timerun::DEFAULT_SEASON_ID) {
          result->previousOverallRecord = topRecordIt->second;
        } else if (seasonId == result->mostRelevantSeasonId) {
          result->previousSeasonalRecord = topRecordIt->second;
        }

        if (record.record.time < topTime) {
          result->isTopRecordPerSeason[seasonId] = true;
        }
      } else {
        result->isTopRecordPerSeason[seasonId] = true;
      }
    }

    for (const auto &seasonId : _activeSeasonsIds) {
      if (result->isTopRecordPerSeason.count(seasonId) == 0) {
        result->isTopRecordPerSeason[seasonId] = false;
      }
    }

    auto playerPreviousOverallRecordIt = playerTopRecordForSeason.find(Timerun::DEFAULT_SEASON_ID);

    // store our own previous overall record
    if (playerPreviousOverallRecordIt != end(playerTopRecordForSeason)) {
      result->playerPreviousOverallRecord = *playerPreviousOverallRecordIt->second;
    }

    result->activeSeasons = _activeSeasons;

    return result;
  };

  auto callback = [this, completionTime, activeRunName, playerName, clientNum, userId,
                   func](std::unique_ptr<SynchronizationContext::ResultBase> result) {
    const auto *const checkRecordResult = dynamic_cast<CheckRecordResult *>(result.get());

    if (!checkRecordResult) {
      _logger->error("%s: internal error: unexpected callback result type (expected CheckRecordResult)", func);
      throw std::runtime_error(StringUtils::format("%s: internal error: failed to process the task result. "
                                                   "The record may already have been saved. Please report this bug.",
                                                   func));
    }

    std::string diffString;
    bool isNewRecord               = false;
    const int playerPreviousRecord = checkRecordResult->playerPreviousOverallRecord.has_value()
                                       ? checkRecordResult->playerPreviousOverallRecord.value().time
                                       : 0;

    // sanity check: 'isTopRecordPerSeason' should always contain the entries for default and most relevant season
    // this should only be possible if the database is edited manually
    if (checkRecordResult->isTopRecordPerSeason.count(Timerun::DEFAULT_SEASON_ID) == 0) {
      throw std::runtime_error(
        StringUtils::format("%s: internal error: missing overall record details for the completed run. "
                            "The record was saved, but completion message cannot be generated.",
                            func));
    }

    if (checkRecordResult->isTopRecordPerSeason.count(checkRecordResult->mostRelevantSeasonId) == 0) {
      throw std::runtime_error(
        StringUtils::format("%s: internal error: missing seasonal record details for the completed run. "
                            "The record was saved, but completion message cannot be generated.",
                            func));
    }

    // Overall record
    if (checkRecordResult->isTopRecordPerSeason.at(Timerun::DEFAULT_SEASON_ID)) {
      // should not happen, but let's not crash the server - if we hit this, the task is broken
      assert(checkRecordResult->newOwnRecordsPerSeason.count(Timerun::DEFAULT_SEASON_ID) > 0);

      if (checkRecordResult->newOwnRecordsPerSeason.count(Timerun::DEFAULT_SEASON_ID) == 0) {
        throw std::runtime_error(
          StringUtils::format("%s: internal error: missing personal entries of overall records for the completed run. "
                              "The record was saved, but completion message cannot be generated.",
                              func));
      }

      const auto &record                  = checkRecordResult->newOwnRecordsPerSeason.at(Timerun::DEFAULT_SEASON_ID);
      const int32_t previousTopRecordTime = checkRecordResult->previousOverallRecord.has_value()
                                              ? checkRecordResult->previousOverallRecord.value().time
                                              : 0;

      // print banner only if there was an existing overall record
      if (completionTime < previousTopRecordTime) {
        diffString = "^7(" + TimeUtils::diffToString(completionTime, previousTopRecordTime) + "^7)";

        Printer::bannerAll("^7%s ^7broke the overall server record for ^3%s\n^7with ^3%s %s ^7!!!\n", playerName,
                           StringUtils::sanitize(record.record.run), TimeUtils::millisToString(record.record.time),
                           diffString);
      }

      Printer::commandAll(TimerunCommands::Record(clientNum, record.record.time,
                                                  record.previousTime.value_or(TimerunCommands::NO_PREVIOUS_RECORD),
                                                  record.record.run)
                            .serialize());
      isNewRecord = true;
    }
    // Relevant season record
    else if (checkRecordResult->isTopRecordPerSeason.at(checkRecordResult->mostRelevantSeasonId)) {
      // should not happen, but let's not crash the server - if we hit this, the task is broken
      assert(checkRecordResult->newOwnRecordsPerSeason.count(checkRecordResult->mostRelevantSeasonId) > 0);

      if (checkRecordResult->newOwnRecordsPerSeason.count(checkRecordResult->mostRelevantSeasonId) == 0) {
        throw std::runtime_error(
          StringUtils::format("%s: internal error: missing personal entries of seasonal records for the completed run. "
                              "The record was saved, but completion message cannot be generated.",
                              func));
      }

      const auto &record = checkRecordResult->newOwnRecordsPerSeason.at(checkRecordResult->mostRelevantSeasonId);
      const int32_t previousTopRecordTime = checkRecordResult->previousSeasonalRecord.has_value()
                                              ? checkRecordResult->previousSeasonalRecord.value().time
                                              : 0;

      // print banner only if there was an existing seasonal record
      if (completionTime < previousTopRecordTime) {
        diffString = "^7(" + TimeUtils::diffToString(completionTime, previousTopRecordTime) + "^7)";

        Printer::bannerAll("^7%s ^7broke the server record on ^3%s^7 season for ^3%s\n^7with ^3%s %s ^7!!!\n",
                           playerName, record.seasonName, StringUtils::sanitize(record.record.run),
                           TimeUtils::millisToString(record.record.time), diffString);
      }

      // Send a record only if we beat our old PB
      if (completionTime < playerPreviousRecord) {
        Printer::commandAll(TimerunCommands::Record(clientNum, record.record.time,
                                                    record.previousTime.value_or(TimerunCommands::NO_PREVIOUS_RECORD),
                                                    record.record.run)
                              .serialize());
        isNewRecord = true;
      }
    }

    // By default, print the other seasons to console
    for (const auto &record : checkRecordResult->newOwnRecordsPerSeason) {
      const auto seasonId = record.first;
      if (seasonId == Timerun::DEFAULT_SEASON_ID || seasonId == checkRecordResult->mostRelevantSeasonId) {
        continue;
      }

      diffString.clear();

      if (record.second.previousTime.has_value()) {
        diffString =
          "^7(" + TimeUtils::diffToString(record.second.record.time, record.second.previousTime.value()) + "^7)";
      }

      Printer::console(checkRecordResult->clientNum,
                       StringUtils::format("^7New personal record on season ^3%s^7 for ^7^3%s ^7with ^3%s %s^7!\n",
                                           record.second.seasonName, record.second.record.run,
                                           TimeUtils::millisToString(record.second.record.time), diffString));
    }

    // It's possible that the player may have disconnected right after
    // the run ends, thus '_players[clientNum]' may be a null slot.
    // Resolve by user ID so we target a valid slot.
    auto *const player = findPlayerByUserId(userId);

    if (player) {
      for (const auto &newRecord : checkRecordResult->newOwnRecordsPerSeason) {
        bool foundCachedRecord = false;

        for (auto &cachedRecord : player->records) {
          if (cachedRecord.isSameRunAs(&newRecord.second.record)) {
            cachedRecord      = newRecord.second.record;
            foundCachedRecord = true;
          }
        }

        if (!foundCachedRecord) {
          player->records.push_back(newRecord.second.record);
        }
      }
    }

    // Patch the in-memory best segments with whatever this completion
    // improved. Only the default season feeds the caches, since that is
    // what the server command sends.
    const auto updatesIt = checkRecordResult->bestSegmentUpdates.find(Timerun::DEFAULT_SEASON_ID);

    if (updatesIt != checkRecordResult->bestSegmentUpdates.end()) {
      auto &globalSegments = bestSegments[activeRunName];

      for (const auto &update : updatesIt->second) {
        const auto size = static_cast<size_t>(update.segment);

        if (globalSegments.size() < size) {
          globalSegments.resize(size);
        }

        if (update.global) {
          globalSegments[update.segment - 1] = update.time;
        }
      }

      if (player) {
        auto &personalSegments = player->bestSegments[activeRunName];

        for (const auto &update : updatesIt->second) {
          const auto size = static_cast<size_t>(update.segment);

          if (personalSegments.size() < size) {
            personalSegments.resize(size);
          }

          if (update.personal) {
            personalSegments[update.segment - 1] = update.time;
          }
        }
      }
    }

    // Announce the best segments this completion beat, one line per scope
    // rather than one per segment: a record run improves nearly every
    // segment by construction, so per-segment lines are noisiest exactly
    // where they say least. The updates carry every write, first sets
    // included, so filter on a prior existing - a segment set for the
    // first time beat nothing, the same rule the record announcements
    // follow. A global best is necessarily also a personal best, so it
    // counts in both the server-best popup and the player's own line.
    const auto runName = StringUtils::sanitize(activeRunName);

    const auto segmentList = [](const std::vector<int32_t> &segments) {
      return StringUtils::join(Container::map(segments,
                                              [](int32_t segment) {
                                                return std::to_string(segment);
                                              }),
                               ", ");
    };

    // The updates are keyed by active season, so walk the seasons for the
    // names and pull each one's updates; a season with nothing improved is
    // simply skipped.
    for (const auto &activeSeason : checkRecordResult->activeSeasons) {
      const auto seasonUpdatesIt = checkRecordResult->bestSegmentUpdates.find(activeSeason.id);

      if (seasonUpdatesIt == checkRecordResult->bestSegmentUpdates.end()) {
        continue;
      }

      const bool isDefaultSeason = activeSeason.id == Timerun::DEFAULT_SEASON_ID;

      std::vector<int32_t> globalSegments;
      std::vector<int32_t> personalSegments;

      for (const auto &update : seasonUpdatesIt->second) {
        if (update.global && update.previousGlobal.has_value()) {
          globalSegments.push_back(update.segment);
        }

        if (update.personal && update.previousPersonal.has_value()) {
          personalSegments.push_back(update.segment);
        }
      }

      if (isDefaultSeason && !globalSegments.empty()) {
        const auto count = static_cast<int>(globalSegments.size());

        Printer::popupAll("^3%s ^7set ^3%d^7 new server-best segment%s on ^3%s^7 (%s)!", playerName, count,
                          count == 1 ? "" : "s", runName, segmentList(globalSegments));
      }

      if (personalSegments.empty()) {
        continue;
      }

      const auto count         = static_cast<int>(personalSegments.size());
      const std::string plural = count == 1 ? "" : "s";
      const auto list          = segmentList(personalSegments);

      // the default season is the overall best, so its line stays bare;
      // the others name themselves, the way their record lines do
      if (isDefaultSeason) {
        Printer::console(clientNum, "^7You beat your best on ^3%d^7 segment%s of ^7^3%s^7 (%s)!\n", count, plural,
                         runName, list);
      } else {
        Printer::console(clientNum, "^7You beat your best on ^3%d^7 segment%s of ^7^3%s^7 on season ^3%s^7 (%s)!\n",
                         count, plural, runName, activeSeason.name, list);
      }
    }

    // Send a completion if we didn't make a new record, but had a previous record set for this run.
    // Otherwise the player didn't have a time set on the run at all,
    // so we should send a record so autodemo can save the demo.
    if (!isNewRecord) {
      if (playerPreviousRecord && playerPreviousRecord <= completionTime) {
        Printer::commandAll(TimerunCommands::Completion(
                              clientNum, completionTime,
                              checkRecordResult->playerPreviousOverallRecord.has_value()
                                ? std::make_optional<int>(checkRecordResult->playerPreviousOverallRecord.value().time)
                                : std::nullopt,
                              activeRunName)
                              .serialize());
      } else {
        Printer::commandAll(TimerunCommands::Record(
                              clientNum, completionTime,
                              checkRecordResult->playerPreviousOverallRecord.has_value()
                                ? std::make_optional<int>(checkRecordResult->playerPreviousOverallRecord.value().time)
                                : std::nullopt,
                              activeRunName)
                              .serialize());
      }
    }
  };

  auto error = [this, activeRunName, completionTime, clientNum, func](const std::runtime_error &e) {
    _logger->error("%s: %s (map '%s', run '%s', completionTime %d, client %d)", func, e.what(), _currentMap,
                   activeRunName, completionTime, clientNum);
    Printer::chat(clientNum, "%s", e.what());
    Printer::chat(clientNum,
                  "Try changing the map or restarting the server. If this keeps happening, report this bug.");
  };

  _sc->postTask(std::move(task), std::move(callback), std::move(error));
}

void TimerunV2::updateSeasonStates() {
  const auto seasons     = _repository->getSeasons();
  const auto currentTime = TimeUtils::getCurrentTime(false);

  _activeSeasonsIds = std::vector<int>();
  _activeSeasons    = std::vector<Timerun::Season>();

  _pastSeasonsIds = std::vector<int>();
  _pastSeasons    = std::vector<Timerun::Season>();

  _upcomingSeasonsIds = std::vector<int>();
  _upcomingSeasons    = std::vector<Timerun::Season>();

  for (const auto &season : seasons) {
    // upcoming seasons
    if (season.startTime > currentTime) {
      _upcomingSeasons.push_back(season);
    }
    // active seasons
    else if (!season.endTime.has_value() || season.endTime.value() > currentTime) {
      _activeSeasons.push_back(season);
    }
    // past seasons
    else {
      _pastSeasons.push_back(season);
    }
  }

  auto getSeasonId = [](const Timerun::Season &s) {
    return s.id;
  };

  _activeSeasonsIds   = Container::map(_activeSeasons, getSeasonId);
  _pastSeasonsIds     = Container::map(_pastSeasons, getSeasonId);
  _upcomingSeasonsIds = Container::map(_upcomingSeasons, getSeasonId);

  _logger->info("Successfully updated season states: Active seasons: (%d), Upcoming seasons: (%d) Past seasons: (%d)",
                _activeSeasonsIds.size(), _upcomingSeasonsIds.size(), _pastSeasonsIds.size());
}

namespace {
class BestSegmentsResult : public SynchronizationContext::ResultBase {
public:
  explicit BestSegmentsResult(std::map<std::string, std::vector<int32_t>> segments) : segments(std::move(segments)) {}

  std::map<std::string, std::vector<int32_t>> segments;
};
} // namespace

void TimerunV2::loadBestSegments() {
  const std::string func = __func__;

  auto task = [this] {
    ensureInitialized();
    return std::make_unique<BestSegmentsResult>(_repository->getBestSegments(Timerun::DEFAULT_SEASON_ID, _currentMap));
  };

  auto callback = [this, func](std::unique_ptr<SynchronizationContext::ResultBase> result) {
    const auto *const r = dynamic_cast<BestSegmentsResult *>(result.get());

    if (r == nullptr) {
      _logger->error("%s: internal error: unexpected callback result type (expected BestSegmentsResult)", func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. Please report this bug.", func));
    }

    bestSegments = r->segments;
  };

  auto error = [this, func](const std::runtime_error &e) {
    _logger->error("%s: %s (map '%s')", func, e.what(), _currentMap);
  };

  _sc->postTask(std::move(task), std::move(callback), std::move(error));
}

Timerun::SegmentCacheSnapshot TimerunV2::readSegmentCaches(const std::string &map, int32_t userId) const {
  Timerun::SegmentCacheSnapshot snapshot;

  // the global cache is always for the map we're currently on
  snapshot.global = _repository->getBestSegments(Timerun::DEFAULT_SEASON_ID, _currentMap);

  // the player cache only covers the current map, so there's nothing to
  // re-read when the mutation happened elsewhere
  if (StringUtils::iEqual(map, _currentMap)) {
    snapshot.player    = _repository->getPlayerBestSegments(Timerun::DEFAULT_SEASON_ID, _currentMap, userId);
    snapshot.hasPlayer = true;
  }

  return snapshot;
}

std::optional<int32_t> TimerunV2::applySegmentCaches(const Timerun::SegmentCacheSnapshot &snapshot, int32_t userId) {
  bestSegments = snapshot.global;

  auto *const player = findPlayerByUserId(userId);

  if (player == nullptr) {
    return std::nullopt;
  }

  if (snapshot.hasPlayer) {
    player->bestSegments = snapshot.player;
  }

  return player->clientNum;
}

TimerunV2::Player *TimerunV2::findPlayerByUserId(int32_t userId) {
  for (auto &player : _players) {
    if (player && player->userId == userId) {
      return player.get();
    }
  }

  return nullptr;
}

namespace {
constexpr int32_t START_FAIL_PRINT_INTERVAL = 5000;
} // namespace

TimerunV2::Player *TimerunV2::setupPlayerData(const int clientNum, const std::string &runName,
                                              const std::string &playerName, const int currentTimeMs) const {
  auto *const player = _players[clientNum].get();

  if (!player) {
    gclient_t *const client = g_entities[clientNum].client;

    // start triggers fire every frame while the player is inside of them,
    // and unlike the center prints of other start failures, these lines stack up
    if (level.time > client->timerunLastStartFailPrintTime + START_FAIL_PRINT_INTERVAL) {
      _logger->error("%s: failed to start run '%s' for client %d: timerun player data is not loaded yet "
                     "or the client disconnected.",
                     __func__, runName, clientNum);
      Printer::chat(clientNum, "Your timerun could not be started because your timerun data is not loaded yet. "
                               "Try again in a moment, or reconnect if this keeps happening.");
      client->timerunLastStartFailPrintTime = level.time;
    }

    return nullptr;
  }

  if (player->running) {
    return nullptr;
  }

  // a savepos file can name a run that is not on the map
  const int runIndex = indexForRunname(runName);

  player->running           = true;
  player->name              = playerName;
  player->startTime         = currentTimeMs;
  player->completionTime    = std::nullopt;
  player->activeRunName     = runName;
  player->runHasCheckpoints = runIndex < level.timerunNamesCount && level.checkpointsCount[runIndex] != 0;
  player->checkpointTimes.fill(TIMERUN_CHECKPOINT_NOT_SET);
  player->checkpointIndicesHit.fill(false);
  player->bestPersonalSegments.fill(false);
  player->bestGlobalSegments.fill(false);
  player->nextCheckpointIdx = 0;

  return player;
}

int TimerunV2::indexForRunname(const std::string &runName) {
  int index;
  std::string currentRun;
  std::string activeRun = StringUtils::sanitize(runName, true);

  for (index = 0; index < level.timerunNamesCount; index++) {
    currentRun = StringUtils::sanitize(level.timerunNames[index], true);
    if (currentRun == activeRun) {
      break;
    }
  }

  return index;
}

int32_t TimerunV2::getRunStartTime(const int32_t clientNum) const {
  return _players[clientNum]->startTime.value_or(0);
}

const Timerun::Season *TimerunV2::getMostRelevantSeason() {
  if (_activeSeasons.empty()) {
    return nullptr;
  }

  // Most relevant = Most recently started
  const Timerun::Season *mostRelevant = _activeSeasons.data();

  for (const auto &season : _activeSeasons) {
    if (mostRelevant->startTime < season.startTime) {
      mostRelevant = &season;
    }
  }

  return mostRelevant;
}

void TimerunV2::clearOverriddenCheckpoints(const std::vector<Timerun::Record> &records) {
  if (records.empty() || !StringUtils::iEqual(records.front().map, _currentMap)) {
    return;
  }

  for (auto &player : _players) {
    if (!player) {
      continue;
    }

    for (const auto &record : records) {
      // loadcheckpoints only reads default-season records
      if (record.seasonId != Timerun::DEFAULT_SEASON_ID) {
        continue;
      }

      const std::string sanitizedRun = StringUtils::sanitize(record.run, true);
      size_t erased                  = player->overriddenCheckpoints.erase(sanitizedRun);

      if (erased > 0) {
        Printer::chat(player->clientNum,
                      "Your loaded checkpoints on run ^3'%s' ^7have been cleared because the record has changed. "
                      "It may have been removed, or replaced by another record. "
                      "Check ^3'records' ^7output, and reload checkpoints from a desired run.",
                      sanitizedRun);
      }
    }
  }
}

void TimerunV2::removeDisallowedWeapons(gentity_t *ent) {
  for (int i = 0; i < WP_NUM_WEAPONS; i++) {
    if (BG_WeaponDisallowedInTimeruns(i)) {
      COM_BitClear(ent->client->ps.weapons, i);
      ent->client->ps.ammo[i]     = 0;
      ent->client->ps.ammoclip[i] = 0;
    }
  }

  // expire grenades
  ent->client->ps.grenadeTimeLeft = 0;
}

void TimerunV2::removePlayerProjectiles(gentity_t *ent) {
  for (int i = MAX_CLIENTS + BODY_QUEUE_SIZE; i < level.num_entities; i++) {
    gentity_t *e = &g_entities[i];

    if (e->s.eType == ET_MISSILE) {
      if (e->parent && e->parent->s.number == ClientNum(ent)) {
        G_FreeEntity(e);
      }
    }
  }
}

bool TimerunV2::weaponIsExplosivePickup(const int weapon) {
  // FIXME: we should allow K43/Garand, but remove rifle nades on pickup
  switch (weapon) {
    case WP_GRENADE_LAUNCHER:
    case WP_PANZERFAUST:
    case WP_FLAMETHROWER:
    case WP_GRENADE_PINEAPPLE:
    case WP_DYNAMITE:
    case WP_PLIERS:
    case WP_KAR98:
    case WP_CARBINE:
    case WP_LANDMINE:
    case WP_SATCHEL:
    case WP_SATCHEL_DET:
    case WP_MORTAR:
    case WP_GPG40:
    case WP_M7:
    case WP_MORTAR_SET:
      return true;
    default:
      return false;
  }
}

bool TimerunV2::isDebugging(const int clientNum) {
  std::vector<std::string> debuggers;

  if (g_debugTrackers.integer) {
    debuggers.emplace_back("Tracker");
  }

  if (debuggers.empty()) {
    return false;
  }

  Printer::popup(clientNum, "Record not saved:\n");

  for (auto &debugger : debuggers) {
    std::string fmt = StringUtils::format("- ^3%s ^7debugging enabled.\n", debugger);
    Printer::popup(clientNum, fmt);
  }

  return true;
}
} // namespace ETJump
