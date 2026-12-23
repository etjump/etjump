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

#include "etj_timerun_repository.h"

#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <set>
#include <tuple>
#include <utility>

#include "etj_container_utilities.h"
#include "etj_database_v2.h"
#include "etj_timerun_shared.h"
#include "q_shared.h"

namespace ETJump {
namespace {
// canonical forms used for all database writes and lookups:
// maps are always stored lowercase/sanitized, runs are stored net-safe in 'run' for display,
// and matched through 'run_sanitized' (color codes stripped, lowercased) which is their identity
std::string canonicalRunDisplay(const std::string &run) {
  return StringUtils::sanitizeNetString(run);
}

std::string canonicalRunKey(const std::string &run) {
  return StringUtils::sanitize(canonicalRunDisplay(run), true);
}

std::string canonicalMap(const std::string &map) {
  return StringUtils::sanitize(map, true);
}

std::vector<int32_t> parseCheckpoints(const std::string &checkpointsString) {
  return Container::map(Container::filter(StringUtils::split(checkpointsString, ","),
                                          [](const std::string &input) {
                                            return !StringUtils::trim(input).empty();
                                          }),
                        [](const std::string &checkpoint) {
                          try {
                            return std::stoi(StringUtils::trim(checkpoint));
                          } catch (const std::logic_error &) {
                            return TIMERUN_CHECKPOINT_NOT_SET;
                          }
                        });
}

std::string buildSeasonNotFoundError(const std::string_view season) {
  return StringUtils::format("No season found matching ^3'%s'^7. Use ^3'seasons' ^7command to list available seasons.",
                             season);
}

Timerun::Record getRecordFromStandardQueryResult(int seasonId, std::string map, std::string runName, int userId,
                                                 int time, std::string checkpointsString, std::string recordDate,
                                                 std::string playerName, std::string metadataString) {
  auto checkpoints               = parseCheckpoints(checkpointsString);
  TimeUtils::Time recordDateTime = TimeUtils::Time::fromString(recordDate);

  Timerun::Record record;
  record.seasonId    = seasonId;
  record.map         = std::move(map);
  record.run         = std::move(runName);
  record.userId      = userId;
  record.time        = time;
  record.recordDate  = std::move(recordDateTime);
  record.checkpoints = std::move(checkpoints);
  record.playerName  = std::move(playerName);
  record.metadata    = TimerunRepository::deserializeMetadata(metadataString);

  return record;
}

std::string buildMatchSuggestionsError(const std::string &matchItem, const std::string &searchTerm,
                                       const std::vector<std::string> &matches) {
  static constexpr int32_t MATCH_ITEMS_PER_ROW = 3;

  std::string error =
    StringUtils::format("Multiple %ss match ^3'%s'^7. Did you mean one of these?\n", matchItem, searchTerm);

  int32_t i = 0;
  for (const auto &match : matches) {
    if (i != 0 && i % MATCH_ITEMS_PER_ROW == 0) {
      error += '\n';
    }

    error += StringUtils::format("%-22s", match);
    ++i;
  }

  return error;
}

std::string createSeasonPredicate(const std::vector<Timerun::Season> &seasons) {
  return StringUtils::join(Container::map(seasons,
                                          [](const auto &) {
                                            return "season_id=?";
                                          }),
                           " or ");
}
} // namespace

void TimerunRepository::initialize() {
  migrate();
}

void TimerunRepository::shutdown() {
  _database = nullptr;
}

std::vector<Timerun::Record> TimerunRepository::getRecordsForPlayer(const std::vector<int> activeSeasons,
                                                                    const std::string &map, int userId) {
  auto parameters = StringUtils::join(Container::map(activeSeasons,
                                                     [](int season) {
                                                       return std::to_string(season);
                                                     }),
                                      ", ");

  auto binder = _database->sql << StringUtils::format(R"(
          select
            %s
          from record
          where season_id in (%s) and
            map=? and
            user_id=?;
        )",
                                                      _defaultRecordFieldsStr, parameters)
                               << canonicalMap(map) << userId;

  auto records = getRecordsFromQuery(binder);

  return records;
}

Timerun::Season TimerunRepository::addSeason(Timerun::AddSeasonParams params) {
  int count = 0;
  _database->sql << R"(
                      select count(name) from season where name=? collate nocase;
                    )"
                 << params.name >>
    count;

  if (count > 0) {
    throw std::runtime_error(
      StringUtils::format("A season named ^3'%s'^7 already exists. Choose a different name.", params.name));
  }

  if (params.endTime.has_value()) {
    if (params.startTime >= params.endTime.value()) {
      throw std::runtime_error("Season start time must be before end time.");
    }
  }

  std::string insert = R"(
                    insert into season (
                      name,
                      start_time,
                      end_time
                    ) values (
                      ?,
                      ?,
                      ?
                    );
                  )";

  if (params.endTime.has_value())
    _database->sql << insert << params.name << params.startTime.toDateTimeString()
                   << (*params.endTime).toDateTimeString();
  else
    _database->sql << insert << params.name << params.startTime.toDateTimeString() << nullptr;

  return Timerun::Season{static_cast<int>(_database->sql.last_insert_rowid()), params.name, params.startTime,
                         params.endTime};
}

std::vector<Timerun::Record> TimerunRepository::getRecordsForPlayer(const std::vector<int> &activeSeasons,
                                                                    const std::string &map, const std::string &run,
                                                                    int userId) {
  auto records = std::vector<Timerun::Record>();

  _database->sql << StringUtils::format(R"(
    select
      season_id,
      map,
      run,
      user_id,
      time,
      checkpoints,
      record_date,
      player_name,
      metadata
    from record
    where season_id in (%s) and
      map=? and
      run_sanitized=? and
      user_id=?;
    )",
                                        StringUtils::join(activeSeasons, ", "))
                 << canonicalMap(map) << canonicalRunKey(run) << userId >>
    [&records](int seasonId, std::string map, std::string runName, int userId, int time, std::string checkpointsString,
               std::string recordDate, std::string playerName, std::string metadataString) {
      auto record = getRecordFromStandardQueryResult(seasonId, std::move(map), std::move(runName), userId, time,
                                                     std::move(checkpointsString), std::move(recordDate),
                                                     std::move(playerName), std::move(metadataString));

      records.push_back(std::move(record));
    };

  return records;
}

// assembles (run, segment, time) rows into a run -> segment durations map;
// segment numbers are 1-based, so segment N lands at index N - 1
static std::map<std::string, std::vector<int32_t>> bestSegmentsFromRows(sqlite::database_binder &binder) {
  std::map<std::string, std::vector<int32_t>> bestSegments;

  binder >> [&bestSegments](std::string run, int32_t segment, int32_t time) {
    auto &runSegments = bestSegments[std::move(run)];

    if (runSegments.size() < static_cast<size_t>(segment)) {
      runSegments.resize(segment);
    }

    runSegments[segment - 1] = time;
  };

  return bestSegments;
}

// assembles (segment, time) rows into a segment durations map
static std::map<int32_t, int32_t> segmentTimesFromRows(sqlite::database_binder &binder) {
  std::map<int32_t, int32_t> segmentTimes;

  binder >> [&segmentTimes](int32_t segment, int32_t time) {
    segmentTimes[segment] = time;
  };

  return segmentTimes;
}

std::map<std::string, std::vector<int32_t>> TimerunRepository::getBestSegments(int32_t seasonId,
                                                                               const std::string &map) const {
  auto binder = _database->sql << R"(
    select run, segment, time
    from best_segments
    where season_id = ? and map = ?
    order by run, segment;
  )" << seasonId << canonicalMap(map);

  return bestSegmentsFromRows(binder);
}

std::map<std::string, std::vector<int32_t>>
TimerunRepository::getPlayerBestSegments(int32_t seasonId, const std::string &map, int userId) const {
  auto binder = _database->sql << R"(
    select run, segment, time
    from player_best_segments
    where season_id = ? and map = ? and user_id = ?
    order by run, segment;
  )" << seasonId << canonicalMap(map)
                               << userId;

  return bestSegmentsFromRows(binder);
}

void TimerunRepository::insertRecordRow(const Timerun::Record &record) {
  _database->sql << R"(
    insert into record (
      season_id,
      map,
      run,
      run_sanitized,
      user_id,
      time,
      checkpoints,
      record_date,
      player_name,
      metadata
    ) values (
      ?,
      ?,
      ?,
      ?,
      ?,
      ?,
      ?,
      ?,
      ?,
      ?
    );
  )" << record.seasonId
                 << canonicalMap(record.map) << canonicalRunDisplay(record.run) << canonicalRunKey(record.run)
                 << record.userId << record.time << StringUtils::join(record.checkpoints, ",")
                 << record.recordDate.toDateTimeString() << record.playerName << serializeMetadata(record.metadata);
}

// the rank a record holds among the current records of the same run, stored
// when the record is written: the number of strictly faster times plus one,
// so records that share a time share a rank, matching how '/records' displays
// tied records
static constexpr const char *RECORD_RANK_SQL = "      (select count(*) + 1\n"
                                               "        from record r2\n"
                                               "        where r2.season_id = r.season_id\n"
                                               "          and r2.map = r.map\n"
                                               "          and r2.run_sanitized = r.run_sanitized\n"
                                               "          and r2.time < r.time)";

void TimerunRepository::insertRecordHistory(const Timerun::Record &record) {
  _database->sql << StringUtils::format(R"(
    insert into record_history (
      season_id,
      map,
      run,
      run_sanitized,
      user_id,
      time,
      rank,
      checkpoints,
      record_date,
      player_name,
      metadata
    )
    select
      r.season_id,
      r.map,
      r.run,
      r.run_sanitized,
      r.user_id,
      r.time,
%s,
      r.checkpoints,
      r.record_date,
      r.player_name,
      r.metadata
    from record r
    where
      r.season_id = ? and
      r.map = ? and
      r.run_sanitized = ? and
      r.user_id = ?;
  )",
                                        RECORD_RANK_SQL)
                 << record.seasonId << canonicalMap(record.map) << canonicalRunKey(record.run) << record.userId;
}

void TimerunRepository::updateRecordRow(const Timerun::Record &record) {
  _database->sql << R"(
    update
      record
    set
      time=?,
      checkpoints=?,
      record_date=?,
      player_name=?,
      metadata=?,
      run=?,
      run_sanitized=?
    where
      season_id=? and
      map=? and
      run_sanitized=? and
      user_id=?;
  )" << record.time
                 << StringUtils::join(record.checkpoints, ",") << record.recordDate.toDateTimeString()
                 << record.playerName << serializeMetadata(record.metadata) << canonicalRunDisplay(record.run)
                 << canonicalRunKey(record.run) << record.seasonId << canonicalMap(record.map)
                 << canonicalRunKey(record.run) << record.userId;
}

std::map<int32_t, std::vector<Timerun::BestSegmentUpdate>>
TimerunRepository::recordCompletion(const std::vector<Timerun::RecordCompletion> &completions) {
  DatabaseV2::TransactionGuard txn(*_database);

  std::map<int32_t, std::vector<Timerun::BestSegmentUpdate>> updates;

  for (const auto &completion : completions) {
    if (completion.isNewRecord) {
      if (completion.insert) {
        insertRecordRow(completion.record);
      } else {
        updateRecordRow(completion.record);
      }

      insertRecordHistory(completion.record);
    }

    // every completion feeds the best segments, new record or not
    auto segmentUpdates = applyBestSegments(completion.record, /*appendHistory=*/true,
                                            /*skipRemovedSegments=*/false);

    if (!segmentUpdates.empty()) {
      updates[completion.record.seasonId] = std::move(segmentUpdates);
    }
  }

  txn.commit();

  return updates;
}

std::vector<Timerun::BestSegmentUpdate> TimerunRepository::applyBestSegments(const Timerun::Record &record,
                                                                             const bool appendHistory,
                                                                             const bool skipRemovedSegments) {
  std::vector<Timerun::BestSegmentUpdate> updates;

  const auto segments = TimerunSegments::computeSegmentTimes(record.checkpoints, record.time);

  // a run with no usable checkpoint data has no segments to record
  if (segments.empty()) {
    return updates;
  }

  const auto recordDate   = record.recordDate.toDateTimeString();
  const auto map          = canonicalMap(record.map);
  const auto run          = canonicalRunDisplay(record.run);
  const auto runSanitized = canonicalRunKey(record.run);

  // splits removed standalone are excluded when re-deriving a run on restore,
  // so a restore cannot resurrect a split that was independently removed
  std::set<int32_t> excludedSegments;

  if (skipRemovedSegments) {
    _database->sql << R"(
      select
        segment
      from removed_segments
      where
        season_id=? and
        map=? and
        run_sanitized=? and
        user_id=? and
        record_date=?;
    )" << record.seasonId
                   << map << runSanitized << record.userId << recordDate >>
      [&excludedSegments](const int32_t segment) {
        excludedSegments.insert(segment);
      };
  }

  // Read what these segments are about to beat, before the upserts overwrite
  // it, so a completion can report what it improved (and stay quiet about
  // segments it set for the first time, which beat nothing). Scoped so the
  // binders are closed before the upserts run.
  std::map<int32_t, int32_t> personalPriors;
  std::map<int32_t, int32_t> globalPriors;

  {
    auto binder    = _database->sql << R"(
      select
        segment, time
      from player_best_segments where
        season_id=? and
        map=? and
        run_sanitized=? and
        user_id=?;
    )" << record.seasonId << map << runSanitized
                                    << record.userId;
    personalPriors = segmentTimesFromRows(binder);
  }

  {
    auto binder  = _database->sql << R"(
      select
        segment, time
      from best_segments
      where
        season_id=? and
        map=? and
        run_sanitized=?;
    )" << record.seasonId << map << runSanitized;
    globalPriors = segmentTimesFromRows(binder);
  }

  for (size_t i = 0; i < segments.size(); ++i) {
    // 1-based: segment i is the leg ending at checkpoint i, and the finish is
    // the last segment
    const auto segment = static_cast<int32_t>(i) + 1;

    // a leg that could not be measured is a placeholder for its segment
    // number, and has no meaningful best
    if (segments[i] <= 0) {
      continue;
    }

    if (excludedSegments.count(segment) > 0) {
      continue;
    }

    // improve-only: the new time must beat the stored one, ties going to the
    // earlier record date (and, for the global, the lower user ID), so the
    // holder matches what the seed would have picked
    _database->sql << R"(
      insert into player_best_segments (
        season_id,
        map,
        run,
        run_sanitized,
        user_id,
        segment,
        time,
        record_date,
        player_name,
        metadata
      ) values (
        ?,
        ?,
        ?,
        ?,
        ?,
        ?,
        ?,
        ?,
        ?,
        ?
      )
      on conflict (season_id, map, run_sanitized, user_id, segment) do update
      set
        run = excluded.run,
        time = excluded.time,
        record_date = excluded.record_date,
        player_name = excluded.player_name,
        metadata = excluded.metadata
      where
        excluded.time < time or
        (excluded.time = time and excluded.record_date < record_date);
    )" << record.seasonId
                   << map << run << runSanitized << record.userId << segment << segments[i] << recordDate
                   << record.playerName << serializeMetadata(record.metadata);

    const bool personal = _database->sql.rows_modified() > 0;

    // a personal improvement is also the next step in the progression, but a
    // restore re-admits a value without writing history
    if (appendHistory && personal) {
      _database->sql << R"(
        insert into player_best_segments_history (
          season_id,
          map,
          run,
          run_sanitized,
          user_id,
          segment,
          time,
          rank,
          record_date,
          player_name,
          metadata
        ) values (
          ?,
          ?,
          ?,
          ?,
          ?,
          ?,
          ?,
          (select count(*) + 1
             from player_best_segments
            where season_id = ? and map = ? and run_sanitized = ? and segment = ?
              and time < ?),
          ?,
          ?,
          ?
        );
      )" << record.seasonId
                     << map << run << runSanitized << record.userId << segment << segments[i] << record.seasonId << map
                     << runSanitized << segment << segments[i] << recordDate << record.playerName
                     << serializeMetadata(record.metadata);
    }

    _database->sql << R"(
      insert into best_segments (
        season_id,
        map,
        run,
        run_sanitized,
        segment,
        time,
        user_id,
        record_date,
        player_name
      ) values (
        ?,
        ?,
        ?,
        ?,
        ?,
        ?,
        ?,
        ?,
        ?
      )
      on conflict (season_id, map, run_sanitized, segment) do update
      set
        run = excluded.run,
        time = excluded.time,
        user_id = excluded.user_id,
        record_date = excluded.record_date,
        player_name = excluded.player_name
      where
        excluded.time < time or
        (excluded.time = time and
         (excluded.record_date < record_date or
          (excluded.record_date = record_date and excluded.user_id < user_id)));
    )" << record.seasonId
                   << map << run << runSanitized << segment << segments[i] << record.userId << recordDate
                   << record.playerName;

    const bool global = _database->sql.rows_modified() > 0;

    if (personal || global) {
      Timerun::BestSegmentUpdate update{segment, segments[i], personal, global};

      const auto personalIt = personalPriors.find(segment);
      if (personalIt != personalPriors.end()) {
        update.previousPersonal = personalIt->second;
      }

      const auto globalIt = globalPriors.find(segment);
      if (globalIt != globalPriors.end()) {
        update.previousGlobal = globalIt->second;
      }

      updates.push_back(std::move(update));
    }
  }

  return updates;
}

void TimerunRepository::recomputeGlobalSegments(int32_t seasonId, const std::string &map, const std::string &run,
                                                const std::vector<int32_t> &segments) {
  const auto canonicalMapName = canonicalMap(map);

  for (const int32_t segment : segments) {
    // delete first, so a segment with no surviving personal row loses its
    // global entry entirely instead of keeping the removed time
    _database->sql << R"(
      delete from best_segments
      where
        season_id=? and
        map=? and
        run_sanitized=? and
        segment=?;
    )" << seasonId << canonicalMapName
                   << run << segment;

    // re-materialise the global from the fastest surviving personal row,
    // using the same tie-break as the completion path and the seed
    _database->sql << R"(
      insert into best_segments (
        season_id,
        map,
        run,
        run_sanitized,
        segment,
        time,
        user_id,
        record_date,
        player_name
      )
      select
        season_id,
        map,
        run,
        run_sanitized,
        segment,
        time,
        user_id,
        record_date,
        player_name
      from player_best_segments
      where
        season_id=? and
        map=? and
        run_sanitized=? and
        segment=?
      order by time asc, record_date asc, user_id asc
      limit 1;
    )" << seasonId << canonicalMapName
                   << run << segment;
  }
}

void TimerunRepository::voidBestSegments(AffectedSegments &affected, int32_t seasonId, const std::string &map,
                                         const std::string &run, int32_t userId, const TimeUtils::Time &recordDate) {
  const auto date             = recordDate.toDateTimeString();
  const auto canonicalMapName = canonicalMap(map);
  const auto runKey           = canonicalRunKey(run);

  std::vector<int32_t> segments;

  _database->sql << R"(
    select distinct segment from player_best_segments
    where
      season_id=? and
      map=? and
      run_sanitized=? and
      user_id=? and
      record_date=?;
  )" << seasonId << canonicalMapName
                 << runKey << userId << date >>
    [&segments](int32_t segment) {
      segments.push_back(segment);
    };

  if (segments.empty()) {
    return;
  }

  _database->sql << R"(
    delete from player_best_segments
    where
      season_id=? and
      map=? and
      run_sanitized=? and
      user_id=? and
      record_date=?;
  )" << seasonId << canonicalMapName
                 << runKey << userId << date;

  auto &affectedSegments = affected[std::make_tuple(seasonId, canonicalMapName, runKey)];

  for (const int32_t segment : segments) {
    affectedSegments.insert(segment);
  }
}

void TimerunRepository::recomputeAffectedSegments(const AffectedSegments &affected) {
  for (const auto &[key, segments] : affected) {
    const auto &[seasonId, map, run] = key;

    recomputeGlobalSegments(seasonId, map, run, std::vector<int32_t>(segments.begin(), segments.end()));
  }
}

std::vector<Timerun::Record> TimerunRepository::getTopRecords(const std::vector<int> &seasonIds, const std::string &map,
                                                              const std::string &run) const {
  auto seasonIdsPlaceholder = DatabaseV2::createPlaceholderString(seasonIds);

  std::string query = StringUtils::format(
    R"(
        select *
        from (select season_id,
                     map,
                     run,
                     user_id,
                     time,
                     checkpoints,
                     record_date,
                     player_name,
                     metadata,
                     rank() over (partition by season_id, map, run_sanitized order by time asc) as rank
              FROM record
              where season_id in (%s)
                and map = ?
                and run_sanitized = ?) as ranked_records
        where rank = 1;
      )",
    seasonIdsPlaceholder);

  auto binder = _database->sql << query;

  for (const auto &seasonId : seasonIds) {
    binder << seasonId;
  }

  binder << canonicalMap(map) << canonicalRunKey(run);

  std::vector<Timerun::Record> records;
  binder >> [&records](int seasonId, std::string map, std::string runName, int userId, int time,
                       std::string checkpointsString, std::string recordDate, std::string playerName,
                       std::string metadataString, int rank) {
    records.push_back(getRecordFromStandardQueryResult(seasonId, std::move(map), std::move(runName), userId, time,
                                                       std::move(checkpointsString), std::move(recordDate),
                                                       std::move(playerName), std::move(metadataString)));
  };

  return records;
}

void TimerunRepository::editSeason(const Timerun::EditSeasonParams &params) {
  int seasonId = -1;
  TimeUtils::Time startTime;
  std::optional<TimeUtils::Time> endTime;

  _database->sql << R"(
    select
      id,
      start_time,
      end_time
    from season
    where name=?
    collate nocase
  )" << params.name >>
    [&](int sid, std::string s, std::unique_ptr<std::string> e) {
      seasonId  = sid;
      startTime = TimeUtils::Time::fromString(s);
      if (e) {
        endTime = TimeUtils::Time(TimeUtils::Time::fromString(*e));
      }
    };

  if (seasonId < 0) {
    throw std::runtime_error(buildSeasonNotFoundError(params.name));
  }

  if (seasonId == Timerun::DEFAULT_SEASON_ID) {
    throw std::runtime_error("The default season cannot be edited.");
  }

  std::vector<std::string> updatedFields;
  std::vector<std::string> updatedParams;
  bool anythingToUpdate = false;

  TimeUtils::Time newStartTime              = std::move(startTime);
  std::optional<TimeUtils::Time> newEndTime = std::move(endTime);

  if (params.startTime.has_value()) {
    newStartTime     = params.startTime.value();
    anythingToUpdate = true;
    updatedFields.emplace_back("start_time");
    updatedParams.push_back(params.startTime.value().toDateTimeString());
  }
  if (params.endTime.has_value()) {
    newEndTime       = params.endTime;
    anythingToUpdate = true;
    updatedFields.emplace_back("end_time");
    updatedParams.push_back(params.endTime.value().toDateTimeString());
  }

  if (newEndTime.has_value() && newEndTime.value() < newStartTime) {
    throw std::runtime_error("Season end time cannot be before start time.");
  }

  if (!anythingToUpdate) {
    return;
  }

  std::string updatedFieldsString = StringUtils::join(Container::map(updatedFields,
                                                                     [](auto a) {
                                                                       return a + "=?";
                                                                     }),
                                                      ",");

  auto query = StringUtils::format(R"(
    update
      season
    set
      %s
    where
      id=?
  )",
                                   updatedFieldsString);

  auto q = _database->sql << query;

  for (const auto &p : updatedParams) {
    q << p;
  }
  q << seasonId;
}

std::vector<std::string> TimerunRepository::getMapsForName(const std::string &map, bool exact, bool fromHistory) {
  const std::string table           = fromHistory ? "record_history" : "record";
  const std::string normalizedMap   = canonicalMap(map);
  const std::string mapFilter       = exact ? "map=?" : "map like ?";
  const std::string mapSearchString = exact ? normalizedMap : "%" + normalizedMap + "%";

  std::vector<std::string> maps;
  _database->sql << StringUtils::format(R"(
    select
      distinct map
    from %s
    where %s
  )",
                                        table, mapFilter)
                 << mapSearchString >>
    [&maps](std::string map) {
      maps.push_back(map);
    };
  return maps;
}

std::vector<std::string> TimerunRepository::getRunsForName(const std::string &map, const std::string &run, bool exact,
                                                           bool sanitizeResults, bool fromHistory) {
  const std::string table           = fromHistory ? "record_history" : "record";
  const std::string sanitizedRun    = canonicalRunKey(run);
  const std::string runFilter       = exact ? "run_sanitized=?" : "run_sanitized like ?";
  const std::string runSearchString = exact ? sanitizedRun : "%" + sanitizedRun + "%";

  std::vector<std::string> runs;
  _database->sql << StringUtils::format(R"(
    select
      distinct run
    from %s
    where %s
      and map = ?
  )",
                                        table, runFilter)
                 << runSearchString << canonicalMap(map) >>
    [&runs, sanitizeResults](const std::string &run) {
      runs.push_back(sanitizeResults ? StringUtils::sanitize(run, true) : run);
    };
  return runs;
}

std::string TimerunRepository::resolveMapName(const std::string &map, bool exact, bool fromHistory) {
  const auto maps = getMapsForName(map, exact, fromHistory);

  if (maps.size() > 1 && !Container::isIn(maps, canonicalMap(map))) {
    throw std::runtime_error(buildMatchSuggestionsError("map", map, maps));
  }

  return maps.empty() ? canonicalMap(map) : maps[0];
}

std::string TimerunRepository::resolveRunName(const std::string &map, const std::string &run, bool exact,
                                              bool fromHistory) {
  const auto runs = getRunsForName(map, run, exact, true, fromHistory);

  // One logical run can have several stored display spellings,
  // so an exact lookup can return multiple rows that all share 'run_sanitized'.
  // Treat that as an exact match instead of degrading it into a partial search.
  if ((exact && !runs.empty()) || runs.size() == 1) {
    return runs[0];
  }

  return "%" + canonicalRunKey(run) + "%";
}

// resolves a run name for the segment listings, where a required run must
// resolve to exactly one match: exact first, then a unique partial match.
// Searches the segment tables rather than 'record', since a run can hold a
// best segment without holding a record or appearing in record history
std::string TimerunRepository::resolveSegmentRunName(const std::string &map, const std::string &run,
                                                     const bool allowPartial) {
  const std::string sanitizedRun  = canonicalRunKey(run);
  const std::string normalizedMap = canonicalMap(map);

  const auto findRuns = [this, &normalizedMap, &sanitizedRun](bool exact) {
    const std::string runFilter = exact ? "run_sanitized=?" : "run_sanitized like ?";
    const std::string runSearch = exact ? sanitizedRun : "%" + sanitizedRun + "%";

    std::vector<std::string> runs;

    _database->sql << StringUtils::format(R"(
      select distinct run_sanitized as run
      from player_best_segments
      where
        map=? and
        %s
      union
      select distinct run_sanitized
      from best_segments
      where
        map=? and
        %s
      union
      select distinct run_sanitized
      from player_best_segments_history
      where
        map=? and
        %s;
    )",
                                          runFilter, runFilter, runFilter)
                   << normalizedMap << runSearch << normalizedMap << runSearch << normalizedMap << runSearch >>
      [&runs](const std::string &runName) {
        runs.push_back(runName);
      };

    return runs;
  };

  auto runs = findRuns(true);

  if (!runs.empty()) {
    return runs[0];
  }

  // removal commands require the run to match exactly,
  // partial matches are only used to list what the user could have meant
  if (!allowPartial) {
    throw std::runtime_error(StringUtils::format("No run named ^3'%s'^7 found on map ^3'%s'^7. "
                                                 "Run names must match exactly for this command.",
                                                 run, map));
  }

  runs = findRuns(false);

  if (runs.empty()) {
    throw std::runtime_error(StringUtils::format("No run found matching ^3'%s'^7 on map ^3'%s'^7. "
                                                 "Check the map and run names.",
                                                 run, map));
  }

  if (runs.size() > 1) {
    throw std::runtime_error(buildMatchSuggestionsError("run", run, runs));
  }

  return runs[0];
}

int32_t TimerunRepository::resolveSeasonForRemoval(const std::string &season) {
  const auto seasons = getSeasonsForName(season, true);

  if (!seasons.empty()) {
    return seasons[0].id;
  }

  // No exact match: fail, but give suggestions for partial matches.
  // A single partial match is still not the season the caller asked for, so it is an error too.
  const auto partial = getSeasonsForName(season, false);

  if (partial.empty()) {
    throw std::runtime_error(buildSeasonNotFoundError(season));
  }

  if (partial.size() == 1) {
    throw std::runtime_error(
      StringUtils::format("No season found matching ^3'%s'^7. Did you mean ^3'%s'^7?", season, partial.front().name));
  }

  const auto seasonNames = Container::map(partial, [](const Timerun::Season &s) {
    return s.name;
  });

  throw std::runtime_error(buildMatchSuggestionsError("season", season, seasonNames));
}

std::vector<Timerun::Season> TimerunRepository::getSeasonsFromQuery(sqlite::database_binder &binder) {
  std::vector<Timerun::Season> seasons;

  binder >>
    [&seasons](int id, const std::string &name, const std::string &startTime, std::unique_ptr<std::string> endTime) {
      seasons.push_back(Timerun::Season{
        id, name, TimeUtils::Time::fromString(startTime),
        endTime ? std::make_optional<TimeUtils::Time>(TimeUtils::Time::fromString(*endTime)) : std::nullopt});
    };

  return seasons;
}

std::vector<Timerun::Record> TimerunRepository::getRecords() {
  auto binder = _database->sql << R"(
    select
      season_id,
      map,
      run,
      user_id,
      time,
      checkpoints,
      record_date,
      player_name,
      metadata
    from record
    order by season_id, map, run, time asc, record_date asc, user_id asc;
  )";

  return getRecordsFromQuery(binder);
}

std::vector<Timerun::Record> TimerunRepository::getRecords(const Timerun::PrintRecordsParams &params) {
  const auto season       = params.season.value_or("Default");
  const std::string &map  = params.map;
  const std::string &run  = params.run.value_or("");
  const bool runSpecified = !run.empty();

  const auto seasons = getSeasonsForName(season, false);

  if (seasons.empty()) {
    throw std::runtime_error(buildSeasonNotFoundError(season));
  }

  const std::string resolvedMap = resolveMapName(map, params.exactMap);

  // try to match a single run, so in scenarios where a map has runs
  // 'foo' and 'foobar' and query has 'foo' as the run param,
  // we get the exact match for the run 'foo' instead of exact and
  // partial matches to both 'foo' and 'foobar'
  std::string runPlaceholder;
  std::string runBinder;

  if (runSpecified) {
    runPlaceholder = "and run_sanitized like ?";
    runBinder      = resolveRunName(resolvedMap, run, true);
  }

  const std::string seasonPlaceholders = createSeasonPredicate(seasons);

  const std::string query = StringUtils::format(R"(
    select
      season_id,
      map,
      run,
      user_id,
      time,
      checkpoints,
      record_date,
      player_name,
      metadata
    from record
    where
      (%s) and
      map=?
      %s
    order by season_id, map, run, time asc, record_date asc, user_id asc
  )",
                                                seasonPlaceholders, runPlaceholder);

  auto binder = _database->sql << query;

  for (const auto &s : seasons) {
    binder << s.id;
  }

  binder << canonicalMap(resolvedMap);

  if (runSpecified) {
    binder << runBinder;
  }

  return getRecordsFromQuery(binder);
}

std::vector<Timerun::Season> TimerunRepository::getSeasonsForName(const std::string &name, bool exact) {
  const std::string query =
    exact ? R"(select id, name, start_time, end_time from season where name=? collate nocase;)"
          : R"(select id, name, start_time, end_time from season where name like ? collate nocase;)";
  const std::string searchString = exact ? name : "%" + name + "%";

  auto binder = _database->sql << query << searchString;

  return getSeasonsFromQuery(binder);
}

std::optional<Timerun::Record> TimerunRepository::getRecord(const std::string &map, const std::string &run, int rank) {
  std::optional<Timerun::Record> record;

  _database->sql << R"(
    select *
      from (
        select
          season_id,
          map,
          run,
          user_id,
          time,
          checkpoints,
          record_date,
          player_name,
          metadata,
          row_number() over (partition by season_id, map, run_sanitized
                             order by time asc, record_date asc, user_id asc) as rank
        FROM record
        where season_id=1 and map=? and run_sanitized=?
      ) as ranked_records
      where rank = ?;
  )" << canonicalMap(map)
                 << canonicalRunKey(run) << rank >>
    [&record](int seasonId, std::string map, std::string runName, int userId, int time, std::string checkpointsString,
              std::string recordDate, std::string playerName, std::string metadataString, int rank) {
      record = getRecordFromStandardQueryResult(seasonId, std::move(map), std::move(runName), userId, time,
                                                std::move(checkpointsString), std::move(recordDate),
                                                std::move(playerName), std::move(metadataString));
    };

  return record;
}

std::vector<Timerun::Record> TimerunRepository::getRecordFromSeason(const int32_t seasonId, const std::string &map,
                                                                    const std::string &run, const int32_t rank,
                                                                    const bool exactMap) {
  std::vector<Timerun::Record> records;

  const std::string resolvedMap = resolveMapName(map, exactMap);

  const std::string runPlaceHolder = "run_sanitized like ?";
  const std::string runBinder      = resolveRunName(resolvedMap, run, false);

  const std::string query = StringUtils::format(R"(
  select *
    from (
      select
        season_id,
        map,
        run,
        user_id,
        time,
        checkpoints,
        record_date,
        player_name,
        metadata,
        row_number() over (partition by season_id, map, run_sanitized
                           order by time asc, record_date asc, user_id asc) as record_rank
      FROM record
      where
        season_id=? and map=? and %s
    ) as ranked_records
    where record_rank = ?;
  )",
                                                runPlaceHolder);

  auto binder = _database->sql << query;
  binder << seasonId << canonicalMap(resolvedMap) << runBinder << rank;

  binder >> [&records](int32_t seasonId, const std::string &map, const std::string &runName, int32_t userId,
                       int32_t time, const std::string &checkpointsString, const std::string &recordDate,
                       const std::string &playerName, const std::string &metadataString) {
    records.emplace_back(getRecordFromStandardQueryResult(seasonId, map, runName, userId, time, checkpointsString,
                                                          recordDate, playerName, metadataString));
  };

  return records;
}

std::vector<Timerun::HistoricalRecord>
TimerunRepository::getHistoricalRecords(const Timerun::RecordHistoryParams &params) {
  const auto seasons = getSeasonsForName(params.season, false);

  if (seasons.empty()) {
    throw std::runtime_error(buildSeasonNotFoundError(params.season));
  }

  const std::string resolvedMap = resolveMapName(params.map, params.exactMap, true);

  // match runs the same way '/records' does: prefer a single exact match,
  // otherwise fall back to partial matches
  const std::string runPlaceholder = "run_sanitized like ?";
  const std::string runBinder      = resolveRunName(resolvedMap, params.run, true, true);

  const std::string seasonPlaceholders = createSeasonPredicate(seasons);

  const std::string query = StringUtils::format(R"(
    select
      season_id,
      map,
      run,
      user_id,
      time,
      rank,
      checkpoints,
      record_date,
      player_name,
      metadata,
      exists(select 1 from removed_records rr
              where rr.season_id = rh.season_id
                and rr.map = rh.map
                and rr.run_sanitized = rh.run_sanitized
                and rr.user_id = rh.user_id
                and rr.record_date = rh.record_date) as removed
    from record_history rh
    where
      (%s) and
      map=? and
      %s and
      user_id=?
    order by season_id, map, run, record_date desc, id desc;
  )",
                                                seasonPlaceholders, runPlaceholder);

  auto binder = _database->sql << query;

  for (const auto &s : seasons) {
    binder << s.id;
  }

  binder << canonicalMap(resolvedMap);
  binder << runBinder;
  binder << params.userId;

  std::vector<Timerun::HistoricalRecord> records;

  binder >> [&records](int32_t seasonId, const std::string &map, const std::string &runName, int32_t userId,
                       int32_t time, int32_t rank, const std::string &checkpointsString, const std::string &recordDate,
                       const std::string &playerName, const std::string &metadataString, int32_t removed) {
    Timerun::HistoricalRecord historicalRecord;
    historicalRecord.r = getRecordFromStandardQueryResult(seasonId, map, runName, userId, time, checkpointsString,
                                                          recordDate, playerName, metadataString);
    // 'rank' is null for records seeded from 'removed_records', which
    // sqlite_modern_cpp reads as 0
    historicalRecord.rank    = rank;
    historicalRecord.removed = removed != 0;
    records.emplace_back(std::move(historicalRecord));
  };

  return records;
}

std::vector<Timerun::BestSegmentDetails>
TimerunRepository::getBestSegmentDetails(const Timerun::BestSegmentsParams &params) {
  const auto seasons = getSeasonsForName(params.season, false);

  if (seasons.empty()) {
    throw std::runtime_error(buildSeasonNotFoundError(params.season));
  }

  const std::string resolvedMap     = resolveMapName(params.map, params.exactMap);
  const std::string resolvedRun     = resolveSegmentRunName(resolvedMap, params.run);
  const std::string seasonPredicate = createSeasonPredicate(seasons);

  const std::string baseQuery = params.global ? R"(
    select
      season_id,
      map,
      run,
      segment,
      time,
      user_id,
      player_name,
      record_date,
      0 as rank
    from best_segments
    where
      (%s) and
      map=? and
      run_sanitized=?
    order by season_id, segment asc;
  )"
                                              : R"(
    select
      pbs.season_id,
      pbs.map,
      pbs.run,
      pbs.segment,
      pbs.time,
      pbs.user_id,
      pbs.player_name,
      pbs.record_date,
      (select count(*) + 1
         from player_best_segments pbs2
        where pbs2.season_id = pbs.season_id
          and pbs2.map = pbs.map
          and pbs2.run_sanitized = pbs.run_sanitized
          and pbs2.segment = pbs.segment
          and pbs2.time < pbs.time) as rank
    from player_best_segments pbs
    where
      (%s) and
      pbs.map=? and
      pbs.run_sanitized=? and
      pbs.user_id=?
    order by pbs.season_id, pbs.segment asc;
  )";

  auto binder = _database->sql << StringUtils::format(baseQuery, seasonPredicate);

  for (const auto &season : seasons) {
    binder << season.id;
  }

  binder << canonicalMap(resolvedMap) << canonicalRunKey(resolvedRun);

  if (!params.global) {
    binder << params.userId;
  }

  std::vector<Timerun::BestSegmentDetails> segments;

  binder >> [&segments](int32_t seasonId, const std::string &map, const std::string &run, int32_t segment, int32_t time,
                        int32_t userId, const std::string &playerName, const std::string &recordDate, int32_t rank) {
    Timerun::BestSegmentDetails details;
    details.seasonId   = seasonId;
    details.map        = map;
    details.run        = run;
    details.segment    = segment;
    details.time       = time;
    details.userId     = userId;
    details.playerName = playerName;
    details.recordDate = TimeUtils::Time::fromString(recordDate);
    details.rank       = rank;

    segments.push_back(std::move(details));
  };

  return segments;
}

std::vector<Timerun::BestSegmentHistoryEntry>
TimerunRepository::getBestSegmentHistory(const Timerun::BestSegmentHistoryParams &params) {
  const auto seasons = getSeasonsForName(params.season, false);

  if (seasons.empty()) {
    throw std::runtime_error(buildSeasonNotFoundError(params.season));
  }

  const std::string resolvedMap     = resolveMapName(params.map, params.exactMap);
  const std::string resolvedRun     = resolveSegmentRunName(resolvedMap, params.run);
  const std::string seasonPredicate = createSeasonPredicate(seasons);

  auto binder = _database->sql << StringUtils::format(R"(
    select
      h.season_id,
      h.map,
      h.run,
      h.segment,
      h.time,
      h.rank,
      h.player_name,
      h.record_date,
      (
        exists (select 1 from removed_records rr
                where
                  rr.season_id = h.season_id and
                  rr.map = h.map and
                  rr.run_sanitized = h.run_sanitized and
                  rr.user_id = h.user_id and
                  rr.record_date = h.record_date)
        or
        exists (select 1 from removed_segments rs
                where
                  rs.season_id = h.season_id and
                  rs.map = h.map and
                  rs.run_sanitized = h.run_sanitized and
                  rs.user_id = h.user_id and
                  rs.segment = h.segment and
                  rs.record_date = h.record_date)
      ) as removed
    from player_best_segments_history h
    where
      (%s) and
      h.map=? and
      h.run_sanitized=? and
      h.user_id=? and
      h.segment=?
    order by h.season_id, h.record_date desc, h.id desc;
  )",
                                                      seasonPredicate);

  for (const auto &season : seasons) {
    binder << season.id;
  }

  binder << canonicalMap(resolvedMap) << canonicalRunKey(resolvedRun) << params.userId << params.segment;

  std::vector<Timerun::BestSegmentHistoryEntry> entries;

  binder >> [&entries](int32_t seasonId, const std::string &map, const std::string &run, int32_t segment, int32_t time,
                       int32_t rank, const std::string &playerName, const std::string &recordDate, int32_t removed) {
    entries.push_back(Timerun::BestSegmentHistoryEntry{seasonId, map, run, segment, time, rank, playerName,
                                                       TimeUtils::Time::fromString(recordDate), removed != 0});
  };

  return entries;
}

std::optional<Timerun::BestSegmentDetails> TimerunRepository::getBestSegmentRow(int32_t seasonId,
                                                                                const std::string &map,
                                                                                const std::string &run, int32_t userId,
                                                                                int32_t segment) {
  auto binder = _database->sql << R"(
    select map, run, time, record_date, player_name, metadata
    from player_best_segments
    where season_id=? and map=? and run_sanitized=?
      and user_id=? and segment=?;
  )" << seasonId << canonicalMap(map)
                               << canonicalRunKey(run) << userId << segment;

  std::optional<Timerun::BestSegmentDetails> result;

  binder >> [&result, seasonId, userId, segment](const std::string &mapName, const std::string &runName, int32_t time,
                                                 const std::string &recordDate, const std::string &playerName,
                                                 const std::string &metadata) {
    result = Timerun::BestSegmentDetails{seasonId,
                                         mapName,
                                         runName,
                                         segment,
                                         time,
                                         userId,
                                         playerName,
                                         TimeUtils::Time::fromString(recordDate),
                                         deserializeMetadata(metadata)};
  };

  return result;
}

std::vector<Timerun::Season> TimerunRepository::getSeasons() {
  auto binder = _database->sql << R"(select id, name, start_time, end_time from season;)";

  return getSeasonsFromQuery(binder);
}

void TimerunRepository::deleteSeason(const std::string &name) {
  if (name == "default") {
    throw std::runtime_error("The default season cannot be deleted.");
  }
  int id = 0;
  _database->sql << "select coalesce((select id from season where name=? "
                    "collate nocase), -1);"
                 << name >>
    id;
  if (id < 0) {
    throw std::runtime_error(StringUtils::format(
      "Season ^3'%s'^7 does not exist. Use ^3'seasons' ^7command to list available seasons.", name));
  }

  // for some reason someone named it something else
  if (id == 1) {
    throw std::runtime_error("The default season cannot be deleted.");
  }

  constexpr std::array<const char *, 7> purgedTables = {
    "record",           "record_history",       "removed_records",
    "best_segments",    "player_best_segments", "player_best_segments_history",
    "removed_segments",
  };

  DatabaseV2::TransactionGuard txn(*_database);

  // delete season is a destructive operation - we purge all records from all
  // tables that match the season ID, leaving nothing behind
  for (const auto &table : purgedTables) {
    _database->sql << StringUtils::format("delete from %s where season_id=?;", table) << id;
  }

  // all tables purged, finally delete the actual season
  _database->sql << "delete from season where id=?" << id;

  txn.commit();
}

std::vector<Timerun::Record> TimerunRepository::removeRecord(const Timerun::RemoveRecordParams &params,
                                                             const TimeUtils::Time &removedAt) {
  // If a record is present in multiple seasons, and the caller did not specify
  // the season to target, we find the record on the overall season,
  // and cascade the removal to every other season that contains that
  // specific record, as identified by the record date. If season is explicitly
  // targeted, we only remove the record from that season.
  const bool cascade = params.season.empty();

  // resolve the targeted season name -> id
  int32_t targetSeasonId = 0;

  if (cascade) {
    targetSeasonId = Timerun::DEFAULT_SEASON_ID;
  } else {
    targetSeasonId = resolveSeasonForRemoval(params.season);
  }

  const std::string resolvedMap = canonicalMap(params.map);

  // if we don't get an exact match, we always fail, but give suggestions
  // for partial matches to the user regardless
  if (getMapsForName(resolvedMap, true).empty()) {
    const auto maps = getMapsForName(resolvedMap, false);

    if (maps.empty()) {
      throw std::runtime_error(
        StringUtils::format("No map found matching ^3'%s'^7. Check the map name and try again.", params.map));
    }

    if (maps.size() == 1) {
      throw std::runtime_error(
        StringUtils::format("No map found matching ^3'%s'^7. Did you mean ^3'%s'^7?", params.map, maps.front()));
    }

    throw std::runtime_error(buildMatchSuggestionsError("map", params.map, maps));
  }

  const std::string resolvedRun = canonicalRunKey(params.run);

  if (getRunsForName(resolvedMap, resolvedRun, true, true).empty()) {
    throw std::runtime_error(StringUtils::format("No run found matching ^3'%s'^7 on map ^3'%s'^7. "
                                                 "Run names must match exactly for this command.",
                                                 params.run, params.map));
  }

  // fetch the record(s) for the targeted season
  const std::string basePredicate = "map=? and run_sanitized=? and user_id=?";

  std::vector<Timerun::Record> targetRecords;
  {
    auto binder   = _database->sql << StringUtils::format("select %s from record where season_id=? and %s;",
                                                          _defaultRecordFieldsStr, basePredicate)
                                   << targetSeasonId << resolvedMap << resolvedRun << params.userId;
    targetRecords = getRecordsFromQuery(binder);
  }

  if (targetRecords.empty()) {
    throw std::runtime_error(StringUtils::format("No record found for run ^3'%s'^7 by user ID ^3'%i'^7. "
                                                 "Check the map, run, season, and user ID.",
                                                 params.run, params.userId));
  }

  // expand to the set of season ids we will remove from
  std::vector<int> seasonIds;

  if (cascade) {
    // the targeted row is the Default season copy; find every other season
    // that holds a copy of the same completion (same record_date)
    const auto dates = Container::map(targetRecords, [](const auto &r) {
      return r.recordDate.toDateTimeString();
    });

    auto binder = _database->sql << StringUtils::format("select distinct season_id from record "
                                                        "where %s and record_date in (%s);",
                                                        basePredicate, DatabaseV2::createPlaceholderString(dates))
                                 << resolvedMap << resolvedRun << params.userId;

    for (const auto &date : dates) {
      binder << date;
    }

    binder >> [&seasonIds](int seasonId) {
      seasonIds.push_back(seasonId);
    };
  } else {
    seasonIds.push_back(targetSeasonId);
  }

  // final predicate shared by insert-select / remove
  const std::string predicate =
    StringUtils::format("season_id in (%s) and %s", DatabaseV2::createPlaceholderString(seasonIds), basePredicate);

  const std::string archiveQuery = StringUtils::format(
    R"(
    insert into removed_records (
      season_id,
      map,
      run,
      run_sanitized,
      user_id,
      time,
      checkpoints,
      record_date,
      player_name,
      metadata,
      removed_by,
      removed_at,
      reason
    )
    select
      season_id,
      map,
      run,
      run_sanitized,
      user_id,
      time,
      checkpoints,
      record_date,
      player_name,
      metadata,
      ?,
      ?,
      ?
    from record
    where %s
  )",
    predicate);

  const std::string removeQuery = StringUtils::format(
    R"(
    delete from record
    where %s
  )",
    predicate);

  const auto bind = [&seasonIds, &resolvedMap, &resolvedRun, &params](auto &binder) {
    for (const auto &seasonId : seasonIds) {
      binder << seasonId;
    }
    binder << resolvedMap << resolvedRun << params.userId;
  };

  // fetch all records that are about to be removed, so the result
  // reflects cascaded seasons too, not just the targeted season
  std::vector<Timerun::Record> removedRecords;
  {
    auto binder =
      _database->sql << StringUtils::format("select %s from record where %s;", _defaultRecordFieldsStr, predicate);
    bind(binder);
    removedRecords = getRecordsFromQuery(binder);
  }

  DatabaseV2::TransactionGuard txn(*_database);

  auto archiveBinder = _database->sql << archiveQuery;
  archiveBinder << params.removedBy << removedAt.toDateTimeString();

  if (params.reason.has_value()) {
    archiveBinder << params.reason.value();
  } else {
    archiveBinder << nullptr;
  }

  bind(archiveBinder);
  archiveBinder++; // execute the archive now, inside the transaction

  auto removeBinder = _database->sql << removeQuery;
  bind(removeBinder);
  removeBinder++; // execute the removal now, inside the transaction

  // void the personal splits held by each removed run and re-derive the
  // global rows from the survivors
  AffectedSegments affectedSegments;

  for (const auto &record : removedRecords) {
    voidBestSegments(affectedSegments, record.seasonId, record.map, record.run, record.userId, record.recordDate);
  }

  recomputeAffectedSegments(affectedSegments);

  txn.commit();

  return removedRecords;
}

Timerun::RestoreRecordResult TimerunRepository::restoreRecord(const Timerun::RestoreRecordParams &params,
                                                              const TimeUtils::Time &restoredAt) {
  // load the removed record the caller is targeting
  std::vector<Timerun::RemovedRecord> removedRecords;
  {
    auto binder    = _database->sql << R"(
        select
          id,
          season_id,
          map,
          run,
          user_id,
          time,
          checkpoints,
          record_date,
          player_name,
          metadata,
          removed_by,
          removed_at,
          reason
        from removed_records
        where id=?;
      )" << params.recordId;
    removedRecords = getRemovedRecordsFromQuery(binder);
  }

  if (removedRecords.empty()) {
    throw std::runtime_error(StringUtils::format("No removed record found with ID ^3%i^7. "
                                                 "Use ^3'list-removed-records' ^7command to find the correct ID.",
                                                 params.recordId));
  }

  // the targeted record is a single season copy of a completion; find every
  // other season copy of the same completion so the restoration cascades
  const auto &base              = removedRecords[0].record;
  const std::string resolvedRun = canonicalRunKey(base.run);

  {
    auto binder    = _database->sql << R"(
        select
          id,
          season_id,
          map,
          run,
          user_id,
          time,
          checkpoints,
          record_date,
          player_name,
          metadata,
          removed_by,
          removed_at,
          reason
        from removed_records
        where map=? and run_sanitized=?
          and user_id=? and record_date=?
        order by season_id;
      )" << canonicalMap(base.map)
                                    << resolvedRun << base.userId << base.recordDate.toDateTimeString();
    removedRecords = getRemovedRecordsFromQuery(binder);
  }

  // non-admins can only restore the records they removed themselves; any
  // other season copies of the completion are skipped and stay archived
  std::vector<Timerun::RemovedRecord> restorable;
  std::vector<Timerun::RemovedRecord> skipped;

  for (auto &removedRecord : removedRecords) {
    if (params.isAdmin || removedRecord.removedBy == params.callerId) {
      restorable.emplace_back(std::move(removedRecord));
    } else {
      skipped.emplace_back(std::move(removedRecord));
    }
  }

  if (restorable.empty()) {
    throw std::runtime_error(StringUtils::format("You do not have permission to restore %s. "
                                                 "You can only restore records that you removed yourself.",
                                                 skipped.size() == 1 ? "this record" : "these records"));
  }

  Timerun::RestoreRecordResult result;
  // the cascade set is the total number of records this restore targets
  // 'removedRecords' still holds all of them, the split only moves them out
  result.numTargeted = static_cast<int32_t>(removedRecords.size());
  result.skipped     = std::move(skipped);

  // find the record currently occupying a given slot, if any
  const auto findOccupant = [this](const Timerun::Record &record) {
    const std::string run = canonicalRunKey(record.run);

    std::vector<Timerun::Record> existing;
    {
      auto binder = _database->sql << StringUtils::format("select %s from record where season_id=? and "
                                                          "map=? and run_sanitized=? "
                                                          "and user_id=?;",
                                                          _defaultRecordFieldsStr)
                                   << record.seasonId << canonicalMap(record.map) << run << record.userId;
      existing    = getRecordsFromQuery(binder);
    }

    if (existing.empty()) {
      return std::optional<Timerun::Record>{};
    }

    return std::optional<Timerun::Record>{std::move(existing[0])};
  };

  DatabaseV2::TransactionGuard txn(*_database);

  // detect all conflicts up front; if any exist and we're not forcing the
  // restore, we abort without touching anything, so the same record ID can
  // be used to retry the restore with --force
  std::vector<Timerun::RestoreConflict> conflicts;

  for (auto &removedRecord : restorable) {
    const auto &record = removedRecord.record;
    auto occupant      = findOccupant(record);

    if (occupant.has_value()) {
      conflicts.emplace_back(Timerun::RestoreConflict{std::move(*occupant), record});
    }
  }

  if (!conflicts.empty() && !params.force) {
    result.conflicts = std::move(conflicts);
    return result;
  }

  AffectedSegments affectedSegments;

  for (auto &removedRecord : restorable) {
    const auto &record    = removedRecord.record;
    const std::string run = canonicalRunKey(record.run);
    auto occupant         = findOccupant(record);

    if (occupant.has_value()) {
      // void the personal splits the occupant held and remember the affected
      // global rows
      voidBestSegments(affectedSegments, occupant->seasonId, occupant->map, occupant->run, occupant->userId,
                       occupant->recordDate);

      // force: archive the occupant in place of the restored record
      _database->sql << R"(
        insert into removed_records (
          season_id,
          map,
          run,
          run_sanitized,
          user_id,
          time,
          checkpoints,
          record_date,
          player_name,
          metadata,
          removed_by,
          removed_at,
          reason
        )
        select
          season_id,
          map,
          run,
          run_sanitized,
          user_id,
          time,
          checkpoints,
          record_date,
          player_name,
          metadata,
          ?,
          ?,
          ?
        from record
        where season_id=? and map=? and run_sanitized=?
          and user_id=?;
      )" << params.callerId
                     << restoredAt.toDateTimeString()
                     << "Automatically removed by 'restore-record' (conflict resolution)" << record.seasonId
                     << canonicalMap(record.map) << run << record.userId;

      // free up the slot for the restored record
      _database->sql << R"(
        delete from record
        where season_id=? and map=? and run_sanitized=?
          and user_id=?;
      )" << record.seasonId
                     << canonicalMap(record.map) << run << record.userId;

      result.swapped.emplace_back(std::move(*occupant));
    }

    // restore the record into 'record'
    _database->sql << R"(
      insert into record (
        season_id,
        map,
        run,
        run_sanitized,
        user_id,
        time,
        checkpoints,
        record_date,
        player_name,
        metadata
      ) values (
        ?,
        ?,
        ?,
        ?,
        ?,
        ?,
        ?,
        ?,
        ?,
        ?
      );
    )" << record.seasonId
                   << canonicalMap(record.map) << canonicalRunDisplay(record.run) << canonicalRunKey(record.run)
                   << record.userId << record.time << StringUtils::join(record.checkpoints, ",")
                   << record.recordDate.toDateTimeString() << record.playerName << serializeMetadata(record.metadata);

    // remove the archived copy
    _database->sql << "delete from removed_records where id=?;" << removedRecord.id;

    // re-derive the restored run's splits, excluding independently removed
    // segments and without appending to the progression
    applyBestSegments(record, /*appendHistory=*/false,
                      /*skipRemovedSegments=*/true);

    result.restored.emplace_back(record);
  }

  recomputeAffectedSegments(affectedSegments);

  txn.commit();

  return result;
}

Timerun::RemovedRecordsPage TimerunRepository::getRemovedRecords(const Timerun::ListRemovedRecordsParams &params) {
  std::vector<Timerun::Season> seasons;

  if (!params.season.empty()) {
    seasons = getSeasonsForName(params.season, false);

    if (seasons.empty()) {
      throw std::runtime_error(buildSeasonNotFoundError(params.season));
    }
  }

  std::vector<std::string> whereClauses;

  if (!params.season.empty()) {
    whereClauses.emplace_back("(" + createSeasonPredicate(seasons) + ")");
  }

  if (!params.map.empty()) {
    whereClauses.emplace_back("map like ?");
  }

  if (!params.run.empty()) {
    whereClauses.emplace_back("run_sanitized like ?");
  }

  if (params.userId.has_value()) {
    whereClauses.emplace_back("user_id=?");
  }

  if (params.removedBy.has_value()) {
    whereClauses.emplace_back("removed_by=?");
  }

  const std::string whereString = whereClauses.empty() ? "" : " where " + StringUtils::join(whereClauses, " and ");

  const auto bindFilters = [&params, &seasons](auto &binder) {
    if (!params.season.empty()) {
      for (const auto &season : seasons) {
        binder << season.id;
      }
    }

    if (!params.map.empty()) {
      binder << "%" + canonicalMap(params.map) + "%";
    }

    if (!params.run.empty()) {
      binder << "%" + canonicalRunKey(params.run) + "%";
    }

    if (params.userId.has_value()) {
      binder << params.userId.value();
    }

    if (params.removedBy.has_value()) {
      binder << params.removedBy.value();
    }
  };

  const std::string query = StringUtils::format(R"(
    select
      id,
      season_id,
      map,
      run,
      user_id,
      time,
      checkpoints,
      record_date,
      player_name,
      metadata,
      removed_by,
      removed_at,
      reason
    from removed_records%s
    order by removed_at desc, id desc;
  )",
                                                whereString);

  auto binder = _database->sql << query;
  bindFilters(binder);

  std::vector<Timerun::RemovedRecord> records = getRemovedRecordsFromQuery(binder);

  // group the season copies of the same completion into a single entry,
  // unless a season was explicitly targeted, in which case each record is
  // listed on its own. rows are ordered by 'removed_at' desc, so the first
  // time a group key appears also gives the most recently removed first.
  std::vector<Timerun::RemovedRecordEntry> entries;

  if (params.season.empty()) {
    std::map<std::tuple<std::string, std::string, int32_t, std::string>, size_t> groupIndex;

    for (auto &record : records) {
      const auto key = std::make_tuple(canonicalMap(record.record.map), canonicalRunKey(record.record.run),
                                       record.record.userId, record.record.recordDate.toDateTimeString());

      const auto [it, inserted] = groupIndex.emplace(key, entries.size());

      if (inserted) {
        entries.emplace_back();
      }

      entries[it->second].records.emplace_back(std::move(record));
    }
  } else {
    entries.reserve(records.size());

    for (auto &record : records) {
      entries.emplace_back();
      entries.back().records.emplace_back(std::move(record));
    }
  }

  // sort the season copies within each entry by season id, so the Default
  // season is always first and 'entry.records[0]' is the representative
  // "base" record for all the copies of a given record
  for (auto &entry : entries) {
    std::sort(entry.records.begin(), entry.records.end(), [](const auto &a, const auto &b) {
      return a.record.seasonId < b.record.seasonId;
    });
  }

  // cap the requested page so we never return an empty page,
  // and instead return the last page of entries
  const auto totalCount  = static_cast<int32_t>(entries.size());
  const int32_t pageSize = std::max(params.pageSize, 1);
  const int32_t numPages = std::max(1, (totalCount + pageSize - 1) / pageSize);
  const int32_t page     = std::clamp(params.page, 1, numPages);
  const int32_t start    = (page - 1) * pageSize;
  const int32_t end      = std::min(start + pageSize, static_cast<int32_t>(entries.size()));

  Timerun::RemovedRecordsPage result;
  result.page     = page;
  result.numPages = numPages;
  result.entries.insert(result.entries.end(), std::make_move_iterator(entries.begin() + start),
                        std::make_move_iterator(entries.begin() + end));

  return result;
}

std::vector<Timerun::RemovedSegment> TimerunRepository::removeSegment(const Timerun::RemoveSegmentParams &params,
                                                                      const TimeUtils::Time &removedAt) {
  // removal commands require exact matches,
  // partial matches only provide suggestions in the error message
  const std::string resolvedMap = canonicalMap(params.map);

  if (getMapsForName(resolvedMap, true).empty()) {
    const auto maps = getMapsForName(resolvedMap, false);

    if (maps.empty()) {
      throw std::runtime_error(
        StringUtils::format("No map found matching ^3'%s'^7. Check the map name and try again.", params.map));
    }

    if (maps.size() == 1) {
      throw std::runtime_error(
        StringUtils::format("No map found matching ^3'%s'^7. Did you mean ^3'%s'^7?", params.map, maps.front()));
    }

    throw std::runtime_error(buildMatchSuggestionsError("map", params.map, maps));
  }

  const std::string resolvedRun = resolveSegmentRunName(resolvedMap, params.run, false);

  int32_t targetSeasonId = Timerun::DEFAULT_SEASON_ID;

  if (!params.season.empty()) {
    targetSeasonId = resolveSeasonForRemoval(params.season);
  }

  DatabaseV2::TransactionGuard txn(*_database);

  // the default-season row anchors a no-season cascade; an explicit season
  // targets only that season's row
  const auto target = getBestSegmentRow(targetSeasonId, resolvedMap, resolvedRun, params.userId, params.segment);

  if (!target.has_value()) {
    throw std::runtime_error(StringUtils::format("No segment ^3%i^7 found for user ID ^3%i^7 on map ^3'%s'^7 "
                                                 "for run ^3'%s'^7. Check the season, segment, and user ID.",
                                                 params.segment, params.userId, resolvedMap, resolvedRun));
  }

  std::vector<int32_t> seasonIds;

  if (params.season.empty()) {
    // cascade to every season holding a copy of this same split value
    _database->sql << R"(
      select distinct season_id from player_best_segments
      where map=? and run_sanitized=?
        and user_id=? and segment=? and record_date=?
      order by season_id;
    )" << resolvedMap
                   << canonicalRunKey(resolvedRun) << params.userId << params.segment
                   << target->recordDate.toDateTimeString() >>
      [&seasonIds](int32_t seasonId) {
        seasonIds.push_back(seasonId);
      };
  } else {
    seasonIds.push_back(targetSeasonId);
  }

  std::vector<Timerun::RemovedSegment> removed;
  AffectedSegments affectedSegments;

  for (const int32_t seasonId : seasonIds) {
    const auto row = getBestSegmentRow(seasonId, resolvedMap, resolvedRun, params.userId, params.segment);

    if (!row.has_value()) {
      if (params.season.empty()) {
        continue;
      }

      throw std::runtime_error(StringUtils::format("No segment ^3%i^7 found for user ID ^3%i^7. "
                                                   "Check the segment number and user ID.",
                                                   params.segment, params.userId));
    }

    {
      auto binder = _database->sql << R"(
        insert into removed_segments (
          season_id, map, run, run_sanitized, user_id, segment, time,
          record_date, player_name, metadata, removed_by, removed_at, reason
        ) values (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);
      )";

      binder << row->seasonId << canonicalMap(row->map) << canonicalRunDisplay(row->run) << canonicalRunKey(row->run)
             << row->userId << row->segment << row->time << row->recordDate.toDateTimeString() << row->playerName
             << serializeMetadata(row->metadata) << params.removedBy << removedAt.toDateTimeString();

      if (params.reason.has_value()) {
        binder << params.reason.value();
      } else {
        binder << nullptr;
      }

      binder++;
    }

    int32_t id = 0;
    _database->sql << "select last_insert_rowid();" >> id;

    _database->sql << R"(
      delete from player_best_segments
      where season_id=? and map=? and run_sanitized=?
        and user_id=? and segment=?;
    )" << row->seasonId
                   << canonicalMap(row->map) << canonicalRunKey(row->run) << row->userId << row->segment;

    Timerun::RemovedSegment archived;
    archived.id         = id;
    archived.seasonId   = row->seasonId;
    archived.map        = row->map;
    archived.run        = row->run;
    archived.userId     = row->userId;
    archived.segment    = row->segment;
    archived.time       = row->time;
    archived.recordDate = row->recordDate;
    archived.playerName = row->playerName;
    archived.metadata   = row->metadata;
    archived.removedBy  = params.removedBy;
    archived.removedAt  = removedAt;
    archived.reason     = params.reason;

    removed.emplace_back(std::move(archived));

    affectedSegments[std::make_tuple(row->seasonId, canonicalMap(row->map), canonicalRunKey(row->run))].insert(
      row->segment);
  }

  if (removed.empty()) {
    throw std::runtime_error(StringUtils::format("No segment ^3%i^7 found for user ID ^3%i^7. "
                                                 "Check the segment number and user ID.",
                                                 params.segment, params.userId));
  }

  recomputeAffectedSegments(affectedSegments);

  txn.commit();

  return removed;
}

Timerun::RemovedSegmentsPage TimerunRepository::getRemovedSegments(const Timerun::ListRemovedSegmentsParams &params) {
  std::vector<Timerun::Season> seasons;

  if (!params.season.empty()) {
    seasons = getSeasonsForName(params.season, false);

    if (seasons.empty()) {
      throw std::runtime_error(buildSeasonNotFoundError(params.season));
    }
  }

  std::vector<std::string> whereClauses;

  if (!params.season.empty()) {
    whereClauses.emplace_back("(" + createSeasonPredicate(seasons) + ")");
  }

  if (!params.map.empty()) {
    whereClauses.emplace_back("map like ?");
  }

  if (!params.run.empty()) {
    whereClauses.emplace_back("run_sanitized like ?");
  }

  if (params.userId.has_value()) {
    whereClauses.emplace_back("user_id=?");
  }

  if (params.removedBy.has_value()) {
    whereClauses.emplace_back("removed_by=?");
  }

  if (params.segment.has_value()) {
    whereClauses.emplace_back("segment=?");
  }

  const std::string whereString = whereClauses.empty() ? "" : " where " + StringUtils::join(whereClauses, " and ");

  auto binder = _database->sql << StringUtils::format(R"(
    select
      id,
      season_id,
      map,
      run,
      user_id,
      segment,
      time,
      record_date,
      player_name,
      metadata,
      removed_by,
      removed_at,
      reason
    from removed_segments%s
    order by removed_at desc, id desc;
  )",
                                                      whereString);

  if (!params.season.empty()) {
    for (const auto &season : seasons) {
      binder << season.id;
    }
  }

  if (!params.map.empty()) {
    binder << "%" + canonicalMap(params.map) + "%";
  }

  if (!params.run.empty()) {
    binder << "%" + canonicalRunKey(params.run) + "%";
  }

  if (params.userId.has_value()) {
    binder << params.userId.value();
  }

  if (params.removedBy.has_value()) {
    binder << params.removedBy.value();
  }

  if (params.segment.has_value()) {
    binder << params.segment.value();
  }

  auto segments = getRemovedSegmentsFromQuery(binder);

  std::vector<Timerun::RemovedSegmentEntry> entries;

  if (params.season.empty()) {
    std::map<std::tuple<std::string, std::string, int32_t, int32_t, std::string>, size_t> groupIndex;

    for (auto &segment : segments) {
      const auto key = std::make_tuple(canonicalMap(segment.map), canonicalRunKey(segment.run), segment.userId,
                                       segment.segment, segment.recordDate.toDateTimeString());
      const auto [it, inserted] = groupIndex.emplace(key, entries.size());

      if (inserted) {
        entries.emplace_back();
      }

      entries[it->second].segments.emplace_back(std::move(segment));
    }
  } else {
    entries.reserve(segments.size());

    for (auto &segment : segments) {
      entries.emplace_back();
      entries.back().segments.emplace_back(std::move(segment));
    }
  }

  // sort the season copies within each entry by season id, so the Default
  // season is always first and 'entry.segments[0]' is the representative
  // base segment for the group
  for (auto &entry : entries) {
    std::sort(entry.segments.begin(), entry.segments.end(), [](const auto &a, const auto &b) {
      return a.seasonId < b.seasonId;
    });
  }

  const auto totalCount  = static_cast<int32_t>(entries.size());
  const int32_t pageSize = std::max(params.pageSize, 1);
  const int32_t numPages = std::max(1, (totalCount + pageSize - 1) / pageSize);
  const int32_t page     = std::clamp(params.page, 1, numPages);
  const int32_t start    = (page - 1) * pageSize;
  const int32_t end      = std::min(start + pageSize, totalCount);

  Timerun::RemovedSegmentsPage result;
  result.page     = page;
  result.numPages = numPages;
  result.entries.insert(result.entries.end(), std::make_move_iterator(entries.begin() + start),
                        std::make_move_iterator(entries.begin() + end));

  return result;
}

Timerun::RestoreSegmentResult TimerunRepository::restoreSegment(const Timerun::RestoreSegmentParams &params,
                                                                const TimeUtils::Time &restoredAt) {
  std::vector<Timerun::RemovedSegment> removedSegments;
  {
    auto binder     = _database->sql << R"(
      select
        id, season_id, map, run, user_id, segment, time, record_date,
        player_name, metadata, removed_by, removed_at, reason
      from removed_segments
      where id=?;
    )" << params.segmentId;
    removedSegments = getRemovedSegmentsFromQuery(binder);
  }

  if (removedSegments.empty()) {
    throw std::runtime_error(StringUtils::format("No removed segment found with ID ^3%i^7. "
                                                 "Use ^3'list-removed-segments' ^7command to find the correct ID.",
                                                 params.segmentId));
  }

  // 'removedSegments' is replaced below when the removal cascades to other seasons,
  // so this is a copy rather than a reference into the vector.
  // Reference would be safe here today as this was written, but a future footgun waiting to fire.
  const auto base = removedSegments[0];

  // only a default-season copy cascades to every season holding the same
  // split value (same source run date); targeting a specific season restores
  // only that season's copy
  if (base.seasonId == Timerun::DEFAULT_SEASON_ID) {
    auto binder     = _database->sql << R"(
      select
        id, season_id, map, run, user_id, segment, time, record_date,
        player_name, metadata, removed_by, removed_at, reason
      from removed_segments
      where map=? and run_sanitized=?
        and user_id=? and segment=? and record_date=?
      order by season_id;
    )" << canonicalMap(base.map) << canonicalRunKey(base.run)
                                     << base.userId << base.segment << base.recordDate.toDateTimeString();
    removedSegments = getRemovedSegmentsFromQuery(binder);
  }

  // non-admins can only restore the splits they removed themselves,
  // any other season copies stay archived
  std::vector<Timerun::RemovedSegment> restorable;
  std::vector<Timerun::RemovedSegment> skipped;

  for (auto &removed : removedSegments) {
    if (params.isAdmin || removed.removedBy == params.callerId) {
      restorable.emplace_back(std::move(removed));
    } else {
      skipped.emplace_back(std::move(removed));
    }
  }

  if (restorable.empty()) {
    throw std::runtime_error(StringUtils::format("You do not have permission to restore %s. "
                                                 "You can only restore segments that you removed yourself.",
                                                 skipped.size() == 1 ? "this segment" : "these segments"));
  }

  // a segment cannot be restored while its source run is archived. only
  // copies that are actually being restored are checked: a skipped copy is
  // left archived for an admin to handle and must not block this restore
  for (const auto &removed : restorable) {
    int32_t blocked = 0;

    _database->sql << R"(
      select exists(select 1 from removed_records
        where season_id=? and map=?
          and run_sanitized=?
          and user_id=? and record_date=?);
    )" << removed.seasonId
                   << canonicalMap(removed.map) << canonicalRunKey(removed.run) << removed.userId
                   << removed.recordDate.toDateTimeString() >>
      blocked;

    if (blocked != 0) {
      throw std::runtime_error(StringUtils::format("The run that set segment ^3%i^7 is still removed. "
                                                   "Restore the record first with ^3'restore-record'^7.",
                                                   removed.segment));
    }
  }

  Timerun::RestoreSegmentResult result;
  result.numTargeted = static_cast<int32_t>(removedSegments.size());
  result.skipped     = std::move(skipped);

  DatabaseV2::TransactionGuard txn(*_database);

  // detect all conflicts up front; if any exist and we're not forcing the
  // restore, abort without touching anything, so the same archive ID can be
  // used to retry the restore with --force
  std::vector<Timerun::RestoreSegmentConflict> conflicts;

  for (const auto &removed : restorable) {
    auto occupant = getBestSegmentRow(removed.seasonId, removed.map, removed.run, removed.userId, removed.segment);

    if (occupant.has_value()) {
      conflicts.emplace_back(Timerun::RestoreSegmentConflict{removed, *occupant});
    }
  }

  if (!conflicts.empty() && !params.force) {
    result.conflicts = std::move(conflicts);
    return result;
  }

  AffectedSegments affectedSegments;

  for (auto &removed : restorable) {
    auto occupant = getBestSegmentRow(removed.seasonId, removed.map, removed.run, removed.userId, removed.segment);

    if (occupant.has_value()) {
      // force: archive the occupant in place of the restored split
      {
        auto binder = _database->sql << R"(
          insert into removed_segments (
            season_id, map, run, run_sanitized, user_id, segment, time,
            record_date, player_name, metadata, removed_by, removed_at, reason
          ) values (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);
        )";

        binder << occupant->seasonId << canonicalMap(occupant->map) << canonicalRunDisplay(occupant->run)
               << canonicalRunKey(occupant->run) << occupant->userId << occupant->segment << occupant->time
               << occupant->recordDate.toDateTimeString() << occupant->playerName
               << serializeMetadata(occupant->metadata) << params.callerId << restoredAt.toDateTimeString()
               << std::string("Automatically removed by 'restore-segment' "
                              "(conflict resolution)");
        binder++;
      }

      _database->sql << R"(
        delete from player_best_segments
        where season_id=? and map=? and run_sanitized=?
          and user_id=? and segment=?;
      )" << occupant->seasonId
                     << canonicalMap(occupant->map) << canonicalRunKey(occupant->run) << occupant->userId
                     << occupant->segment;

      result.swapped.emplace_back(std::move(*occupant));
    }

    // install the archived split
    _database->sql << R"(
      insert into player_best_segments (
        season_id, map, run, run_sanitized, user_id, segment, time,
        record_date, player_name, metadata
      ) values (?, ?, ?, ?, ?, ?, ?, ?, ?, ?);
    )" << removed.seasonId
                   << canonicalMap(removed.map) << canonicalRunDisplay(removed.run) << canonicalRunKey(removed.run)
                   << removed.userId << removed.segment << removed.time << removed.recordDate.toDateTimeString()
                   << removed.playerName << serializeMetadata(removed.metadata);

    _database->sql << "delete from removed_segments where id=?;" << removed.id;

    affectedSegments[std::make_tuple(removed.seasonId, canonicalMap(removed.map), canonicalRunKey(removed.run))].insert(
      removed.segment);

    result.restored.emplace_back(removed);
  }

  recomputeAffectedSegments(affectedSegments);

  txn.commit();

  return result;
}

std::vector<Timerun::Checkpoints> TimerunRepository::getCheckpoints(const Timerun::ListCheckpointsParams &params) {
  std::vector<Timerun::Checkpoints> checkpoints;

  const std::string season = params.season.value_or("Default");
  const auto seasons       = getSeasonsForName(season, false);

  if (seasons.empty()) {
    throw std::runtime_error(buildSeasonNotFoundError(season));
  }

  const std::string map         = params.map;
  const std::string resolvedMap = resolveMapName(map, params.exactMap);

  const std::string runPlaceHolder = "and run_sanitized like ?";
  const std::string runBinder      = resolveRunName(resolvedMap, params.run, true);

  const std::string seasonPlaceholders = createSeasonPredicate(seasons);

  std::string query = StringUtils::format(R"(
    select *
      from (
        select
          season_id,
          map,
          run,
          time,
          checkpoints,
          player_name,
          row_number() over (partition by season_id, map, run_sanitized
                             order by time asc, record_date asc, user_id asc) as rank
        FROM record
        where (%s) and map=? %s
      ) as ranked_records
      where rank = ?;
  )",
                                          seasonPlaceholders, runPlaceHolder);

  sqlite::database_binder binder = _database->sql << query;

  for (const auto &s : seasons) {
    binder << s.id;
  }

  binder << canonicalMap(resolvedMap);
  binder << runBinder;
  binder << params.rank;

  binder >> [&checkpoints](const int32_t seasonID, const std::string &map, const std::string &run,
                           const int32_t runTime, const std::string &checkpointsStr, const std::string &playerName) {
    Timerun::Checkpoints cp;

    cp.seasonID = seasonID;
    cp.map      = map;
    cp.run      = run;
    cp.runTime  = runTime;

    for (const auto &time : StringUtils::split(checkpointsStr, ",")) {
      // not Q_atoi(), so that the repository does not depend on q_shared.cpp
      cp.checkpoints.emplace_back(static_cast<int32_t>(std::strtol(time.c_str(), nullptr, 10)));
    }

    cp.playerName = playerName;

    checkpoints.emplace_back(cp);
  };

  return checkpoints;
}

void TimerunRepository::tryToMigrateRecords() {
  int32_t existingRecords = 0;

  _database->sql << "select exists(select 1 from record);" >> existingRecords;

  // records already migrated
  if (existingRecords > 0) {
    return;
  }

  _oldDatabase->sql << R"(select exists(select 1 from sqlite_master where tbl_name='records');)" >> existingRecords;

  // no old records to migrate
  if (existingRecords == 0) {
    return;
  }

  std::vector<Timerun::Record> oldRecords;

  _oldDatabase->sql << R"(
    select
        id,
        time,
        record_date,
        map,
        run,
        user_id,
        player_name
    from records
    order by id asc;
  )" >>
    [&oldRecords](int id, int time, int recordDate, std::string map, std::string run, int userId,
                  std::string playerName) {
      Timerun::Record r{};
      r.seasonId    = 1;
      r.map         = std::move(map);
      r.run         = std::move(run);
      r.time        = time;
      r.recordDate  = TimeUtils::Time::fromInt(recordDate);
      r.userId      = userId;
      r.playerName  = std::move(playerName);
      r.checkpoints = std::vector<int>(MAX_TIMERUN_CHECKPOINTS, TIMERUN_CHECKPOINT_NOT_SET);
      r.metadata    = {
        {"mod_version", "unknown(imported)"}
      };
      oldRecords.push_back(std::move(r));
    };

  using LegacyGroupKey = std::tuple<int32_t, std::string, std::string, int32_t>;
  std::map<LegacyGroupKey, std::vector<Timerun::Record>> groups;

  for (auto &record : oldRecords) {
    auto key = LegacyGroupKey{record.seasonId, canonicalMap(record.map), canonicalRunKey(record.run), record.userId};
    groups[std::move(key)].push_back(std::move(record));
  }

  std::string removedAt;
  _database->sql << "select datetime('now');" >> removedAt;

  DatabaseV2::TransactionGuard txn(*_database);

  for (auto &[key, records] : groups) {
    std::stable_sort(records.begin(), records.end(), [](const auto &lhs, const auto &rhs) {
      if (lhs.time != rhs.time) {
        return lhs.time < rhs.time;
      }
      return lhs.recordDate < rhs.recordDate;
    });

    const auto &winner = records.front();
    insertRecordRow(winner);

    for (size_t i = 1; i < records.size(); ++i) {
      const auto &loser        = records[i];
      const std::string reason = "Automatically removed during legacy record import (collided with existing record)";
      archiveRecordRow(loser, loser.userId, removedAt, reason);
    }
  }

  txn.commit();
}

void TimerunRepository::archiveRecordRow(const Timerun::Record &record, const int32_t removedBy,
                                         const std::string &removedAt, const std::string &reason) {
  _database->sql << R"(
    insert into removed_records (
      season_id,
      map,
      run,
      run_sanitized,
      user_id,
      time,
      checkpoints,
      record_date,
      player_name,
      metadata,
      removed_by,
      removed_at,
      reason
    ) values (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);
  )" << record.seasonId
                 << canonicalMap(record.map) << canonicalRunDisplay(record.run) << canonicalRunKey(record.run)
                 << record.userId << record.time << StringUtils::join(record.checkpoints, ",")
                 << record.recordDate.toDateTimeString() << record.playerName << serializeMetadata(record.metadata)
                 << removedBy << removedAt << reason;
}

void TimerunRepository::migrateRunNameSanitization() {
  constexpr const char *MIGRATION_NAME = "run_sanitized_data";

  int32_t alreadyApplied = 0;
  _database->sql << "select exists(select 1 from migrations where name=?);" << MIGRATION_NAME >> alreadyApplied;

  if (alreadyApplied != 0) {
    return;
  }

  std::string removedAt;
  _database->sql << "select datetime('now');" >> removedAt;

  DatabaseV2::TransactionGuard txn(*_database);

  struct RecordCollision {
    int32_t seasonId;
    std::string map;
    std::string runSanitized;
    int32_t userId;
  };

  std::vector<RecordCollision> recordCollisions;
  _database->sql << R"(
    select
      season_id,
      lsanitize(map),
      lsanitize(netsanitize(run)),
      user_id
    from record
    group by
      season_id,
      lsanitize(map),
      lsanitize(netsanitize(run)),
      user_id
    having count(*) > 1;
  )" >>
    [&recordCollisions](int32_t seasonId, std::string map, std::string runSanitized, int32_t userId) {
      recordCollisions.push_back(RecordCollision{seasonId, std::move(map), std::move(runSanitized), userId});
    };

  for (const auto &group : recordCollisions) {
    struct RecordRow {
      int64_t rowid;
      std::string map;
      std::string run;
      int32_t time;
      std::string checkpoints;
      std::string recordDate;
      std::string playerName;
      std::string metadata;
    };

    std::vector<RecordRow> rows;
    _database->sql << R"(
      select
        rowid,
        map,
        run,
        time,
        checkpoints,
        record_date,
        player_name,
        metadata
      from record
      where
        season_id=? and
        lsanitize(map)=? and
        lsanitize(netsanitize(run))=? and
        user_id=?
      order by time asc, record_date asc, rowid asc;
    )" << group.seasonId
                   << group.map << group.runSanitized << group.userId >>
      [&rows](int64_t rowid, std::string map, std::string run, int32_t time, std::string checkpoints,
              std::string recordDate, std::string playerName, std::string metadata) {
        rows.push_back(RecordRow{rowid, std::move(map), std::move(run), time, std::move(checkpoints),
                                 std::move(recordDate), std::move(playerName), std::move(metadata)});
      };

    if (rows.size() < 2) {
      continue;
    }

    for (size_t i = 1; i < rows.size(); ++i) {
      const auto &loser = rows[i];

      Timerun::Record record;
      record.seasonId    = group.seasonId;
      record.map         = loser.map;
      record.run         = loser.run;
      record.userId      = group.userId;
      record.time        = loser.time;
      record.checkpoints = parseCheckpoints(loser.checkpoints);
      record.recordDate  = TimeUtils::Time::fromString(loser.recordDate);
      record.playerName  = loser.playerName;
      record.metadata    = deserializeMetadata(loser.metadata);

      const std::string reason =
        "Automatically removed during run name sanitization migration (collided with existing record)";
      archiveRecordRow(record, record.userId, removedAt, reason);

      // Void the personal splits held by the losing completion before names are canonicalized.
      // The global splits are rebuilt from the survivors below.
      _database->sql << R"(
        delete from player_best_segments
        where
          season_id=? and
          lsanitize(map)=? and
          run_sanitized=? and
          user_id=? and
          record_date=?;
      )" << group.seasonId
                     << group.map << group.runSanitized << group.userId << loser.recordDate;

      _database->sql << "delete from record where rowid=?;" << loser.rowid;
    }
  }

  struct PersonalSegmentCollision {
    int32_t seasonId;
    std::string map;
    std::string runSanitized;
    int32_t userId;
    int32_t segment;
  };

  std::vector<PersonalSegmentCollision> personalSegmentCollisions;
  _database->sql << R"(
    select
      season_id,
      lsanitize(map),
      lsanitize(netsanitize(run)),
      user_id,
      segment
    from player_best_segments
    group by
      season_id,
      lsanitize(map),
      lsanitize(netsanitize(run)),
      user_id,
      segment
    having count(*) > 1;
  )" >>
    [&personalSegmentCollisions](int32_t seasonId, std::string map, std::string runSanitized, int32_t userId,
                                 int32_t segment) {
      personalSegmentCollisions.push_back(
        PersonalSegmentCollision{seasonId, std::move(map), std::move(runSanitized), userId, segment});
    };

  for (const auto &group : personalSegmentCollisions) {
    std::vector<int64_t> rowids;
    _database->sql << R"(
      select
        rowid
      from player_best_segments
      where
        season_id=? and
        lsanitize(map)=? and
        lsanitize(netsanitize(run))=? and
        user_id=? and
        segment=?
      order by time asc, record_date asc, rowid asc;
    )" << group.seasonId
                   << group.map << group.runSanitized << group.userId << group.segment >>
      [&rowids](int64_t rowid) {
        rowids.push_back(rowid);
      };

    for (size_t i = 1; i < rowids.size(); ++i) {
      _database->sql << "delete from player_best_segments where rowid=?;" << rowids[i];
    }
  }

  struct RemovedSegmentCollision {
    int32_t seasonId;
    std::string map;
    std::string runSanitized;
    int32_t userId;
    std::string recordDate;
    int32_t segment;
  };

  std::vector<RemovedSegmentCollision> removedSegmentCollisions;
  _database->sql << R"(
    select
      season_id,
      lsanitize(map),
      lsanitize(netsanitize(run)),
      user_id,
      record_date,
      segment
    from removed_segments
    group by
      season_id,
      lsanitize(map),
      lsanitize(netsanitize(run)),
      user_id,
      record_date,
      segment
    having count(*) > 1;
  )" >>
    [&removedSegmentCollisions](int32_t seasonId, std::string map, std::string runSanitized, int32_t userId,
                                std::string recordDate, int32_t segment) {
      removedSegmentCollisions.push_back(RemovedSegmentCollision{seasonId, std::move(map), std::move(runSanitized),
                                                                 userId, std::move(recordDate), segment});
    };

  for (const auto &group : removedSegmentCollisions) {
    std::vector<int32_t> ids;
    _database->sql << R"(
      select
        id
      from removed_segments
      where
        season_id=? and
        lsanitize(map)=? and
        lsanitize(netsanitize(run))=? and
        user_id=? and
        record_date=? and
        segment=?
      order by id asc;
    )" << group.seasonId
                   << group.map << group.runSanitized << group.userId << group.recordDate << group.segment >>
      [&ids](int32_t id) {
        ids.push_back(id);
      };

    for (size_t i = 1; i < ids.size(); ++i) {
      _database->sql << "delete from removed_segments where id=?;" << ids[i];
    }
  }

  for (const auto *table : {"record", "record_history", "removed_records", "player_best_segments",
                            "player_best_segments_history", "removed_segments"}) {
    _database->sql << StringUtils::format(
      "update %s set map=lsanitize(map), run=netsanitize(run), run_sanitized=lsanitize(netsanitize(run));", table);
  }

  // Global splits are derived from the surviving personal splits.
  // Rebuild them so voided collisions and canonicalized names are reflected consistently.
  _database->sql << "delete from best_segments;";
  _database->sql << R"(
    insert into best_segments (
      season_id,
      map,
      run,
      run_sanitized,
      segment,
      time,
      user_id,
      record_date,
      player_name
    )
    select
      season_id,
      map,
      run,
      run_sanitized,
      segment,
      time,
      user_id,
      record_date,
      player_name
    from (
      select
        season_id,
        map,
        run,
        run_sanitized,
        segment,
        time,
        user_id,
        record_date,
        player_name,
        row_number() over (
          partition by season_id, map, run_sanitized, segment
          order by time asc, record_date asc, user_id asc, run asc
        ) as rank
      from player_best_segments
    )
    where rank = 1;
  )";

  _database->sql << "insert into migrations (name) values (?);" << MIGRATION_NAME;

  txn.commit();
}

void TimerunRepository::seedRecordHistory() {
  // this must run after tryToMigrateRecords(), which imports the legacy
  // 'records' table into 'record'. as a plain migration statement it would run
  // during applyMigrations(), before that import, and seed an empty table
  int32_t haveHistory = 0;

  _database->sql << "select exists(select 1 from record_history)" >> haveHistory;

  // history already seeded
  if (haveHistory > 0) {
    return;
  }

  DatabaseV2::TransactionGuard txn(*_database);

  _database->sql << StringUtils::format(R"(
    insert into record_history (
      season_id,
      map,
      run,
      run_sanitized,
      user_id,
      time,
      rank,
      checkpoints,
      record_date,
      player_name,
      metadata
    )
    select
      r.season_id,
      r.map,
      r.run,
      r.run_sanitized,
      r.user_id,
      r.time,
%s,
      r.checkpoints,
      r.record_date,
      r.player_name,
      r.metadata
    from record r
    where not exists (
      select 1 from record_history h
       where h.season_id = r.season_id
         and h.map = r.map
         and h.run_sanitized = r.run_sanitized
         and h.user_id = r.user_id
         and h.record_date = r.record_date
    );
  )",
                                        RECORD_RANK_SQL);

  _database->sql << R"(
    insert into record_history (
      season_id, map, run, run_sanitized, user_id, time, rank,
      checkpoints, record_date, player_name, metadata
    )
    select
      rr.season_id, rr.map, rr.run, rr.run_sanitized, rr.user_id, rr.time,
      null,
      rr.checkpoints, rr.record_date, rr.player_name, rr.metadata
    from removed_records rr
    where not exists (
      select 1 from record_history h
       where h.season_id = rr.season_id
         and h.map = rr.map
         and h.run_sanitized = rr.run_sanitized
         and h.user_id = rr.user_id
         and h.record_date = rr.record_date
    );
  )";

  txn.commit();
}

void TimerunRepository::seedBestSegments() {
  // Guarded by an "is the table empty?" check, the same sentinel the other
  // seeds use: the best segments are derived, and a server whose runs have no
  // checkpoints simply has nothing to seed, so re-deriving is a no-op there.
  // The tables only stay empty until the first checkpointed completion lands,
  // after which this skips forever.
  //
  // Seeds the personal and global tables and the initial history rows, from
  // 'record_history' minus removed runs ('removed_records') minus individually
  // removed splits ('removed_segments').
  int32_t haveBest = 0;

  _database->sql << "select exists(select 1 from player_best_segments);" >> haveBest;

  if (haveBest > 0) {
    return;
  }

  // Per-player bests, keyed by (season_id, map, run, user_id), each holding a
  // map of segment index -> the fastest time seen for that segment and the run
  // that set it. Held in memory while we scan history, so the tables are never
  // read and written through the same open cursor. Removed runs and removed
  // splits never contribute - history is immutable, so removal is a filter here
  // rather than a mutation.
  struct SegmentBest {
    int32_t time;
    std::string run;
    std::string recordDate;
    std::string playerName;
    // serialized metadata of the run that set the split, so removals can be
    // audited against the mod version that produced it
    std::string metadata;
  };

  using PlayerKey = std::tuple<int32_t, std::string, std::string, int32_t>;
  std::map<PlayerKey, std::map<int32_t, SegmentBest>> personal;

  // Splits removed standalone are excluded per segment. Whole removed runs are
  // filtered out of the history scan below through 'removed_records'; this
  // covers the other archive, so a rebuild cannot re-admit a voided split.
  using RemovedSegmentKey = std::tuple<int32_t, std::string, std::string, int32_t, std::string, int32_t>;
  std::set<RemovedSegmentKey> removedSegments;

  _database->sql << R"(
    select season_id, map, run_sanitized, user_id, record_date, segment
    from removed_segments;
  )" >>
    [&removedSegments](int32_t seasonId, std::string map, std::string runKey, int32_t userId, std::string recordDate,
                       int32_t segment) {
      removedSegments.emplace(seasonId, canonicalMap(map), std::move(runKey), userId, std::move(recordDate), segment);
    };

  _database->sql << R"(
    select
      h.season_id,
      h.map,
      h.run,
      h.user_id,
      h.checkpoints,
      h.time,
      h.record_date,
      h.player_name,
      h.metadata
    from record_history h
    where not exists (
      select 1 from removed_records rr
      where rr.season_id = h.season_id
        and rr.map = h.map
        and rr.run_sanitized = h.run_sanitized
        and rr.user_id = h.user_id
        and rr.record_date = h.record_date
    );
  )" >>
    [&personal, &removedSegments](int32_t seasonId, std::string map, std::string run, int32_t userId,
                                  const std::string &checkpointsString, int32_t completionTime,
                                  const std::string &recordDate, const std::string &playerName,
                                  const std::string &metadata) {
      const auto segments = TimerunSegments::computeSegmentTimes(parseCheckpoints(checkpointsString), completionTime);

      // a run with no usable checkpoint data contributes no segments - bail
      // before touching 'personal', since operator[] would otherwise create
      // an entry for it, and the fold would then write rows with no segments
      if (segments.empty()) {
        return;
      }

      const auto mapKey     = canonicalMap(map);
      const auto runKey     = canonicalRunKey(run);
      const auto runDisplay = canonicalRunDisplay(run);

      auto &playerSegments = personal[std::make_tuple(seasonId, mapKey, runKey, userId)];

      for (size_t i = 0; i < segments.size(); ++i) {
        // 1-based: segment i is the leg ending at checkpoint i, and the
        // finish is the last segment
        const auto segment = static_cast<int32_t>(i) + 1;

        // a leg that could not be measured has no meaningful best
        if (segments[i] <= 0) {
          continue;
        }

        // a split removed standalone never contributes, whatever the run
        // that set it
        if (removedSegments.find(RemovedSegmentKey{seasonId, mapKey, runKey, userId, recordDate, segment}) !=
            removedSegments.end()) {
          continue;
        }

        const auto it = playerSegments.find(segment);

        // lower time wins; ties break to the earlier record date, so the
        // source run is deterministic
        if (it == playerSegments.end() || segments[i] < it->second.time ||
            (segments[i] == it->second.time && recordDate < it->second.recordDate)) {
          playerSegments[segment] = {segments[i], runDisplay, recordDate, playerName, metadata};
        }
      }
    };

  // The global best is a materialised min over the per-player bests: for each
  // segment, whichever player holds the fastest time, breaking ties by the
  // earlier record date and then the lower user ID.
  struct GlobalBest {
    int32_t time;
    int32_t userId;
    std::string run;
    std::string recordDate;
    std::string playerName;
  };

  using RunKey = std::tuple<int32_t, std::string, std::string>;
  std::map<RunKey, std::map<int32_t, GlobalBest>> global;

  for (const auto &[playerKey, playerSegments] : personal) {
    const auto &[seasonId, map, runKey, userId] = playerKey;
    auto &runSegments                           = global[std::make_tuple(seasonId, map, runKey)];

    for (const auto &[segment, best] : playerSegments) {
      const auto it     = runSegments.find(segment);
      const bool better = it == runSegments.end() || best.time < it->second.time ||
                          (best.time == it->second.time &&
                           std::tie(best.recordDate, userId) < std::tie(it->second.recordDate, it->second.userId));

      if (better) {
        runSegments[segment] = {best.time, userId, best.run, best.recordDate, best.playerName};
      }
    }
  }

  DatabaseV2::TransactionGuard txn(*_database);

  for (const auto &[key, segments] : personal) {
    const auto &[seasonId, map, runKey, userId] = key;

    for (const auto &[segment, best] : segments) {
      _database->sql << R"(
        insert into player_best_segments (
          season_id,
          map,
          run,
          run_sanitized,
          user_id,
          segment,
          time,
          record_date,
          player_name,
          metadata
        ) values (
          ?,
          ?,
          ?,
          ?,
          ?,
          ?,
          ?,
          ?,
          ?,
          ?
        );
      )" << seasonId << map
                     << best.run << runKey << userId << segment << best.time << best.recordDate << best.playerName
                     << best.metadata;

      // the initial bests become the initial history rows, so the progression
      // starts from what the live tables started from. seeded rows are
      // unranked: the rank they held is not known retroactively, and the first
      // live improvement records the rank it beat
      _database->sql << R"(
        insert into player_best_segments_history (
          season_id,
          map,
          run,
          run_sanitized,
          user_id,
          segment,
          time,
          rank,
          record_date,
          player_name,
          metadata
        ) values (
          ?,
          ?,
          ?,
          ?,
          ?,
          ?,
          ?,
          null,
          ?,
          ?,
          ?
        );
      )" << seasonId << map
                     << best.run << runKey << userId << segment << best.time << best.recordDate << best.playerName
                     << best.metadata;
    }
  }

  for (const auto &[key, segments] : global) {
    const auto &[seasonId, map, runKey] = key;

    for (const auto &[segment, best] : segments) {
      _database->sql << R"(
        insert into best_segments (
          season_id,
          map,
          run,
          run_sanitized,
          segment,
          time,
          user_id,
          record_date,
          player_name
        ) values (
          ?,
          ?,
          ?,
          ?,
          ?,
          ?,
          ?,
          ?,
          ?
        );
      )" << seasonId << map
                     << best.run << runKey << segment << best.time << best.userId << best.recordDate << best.playerName;
    }
  }

  txn.commit();
}

void TimerunRepository::migrate() {
  _database->addMigration(
    // clang-format off
      "initial",
      {R"(
          create table season (
              id integer primary key autoincrement,
              name text not null,
              start_time timestamp not null,
              end_time timestamp null
          );
        )",
       R"(
            insert into season (
              id,
              name,
              start_time,
              end_time
            ) values (
              1,
              'Default',
              '2000-01-01 00:00:00',
              null
            );
          )",
       R"(
            create table record (
              season_id integer not null,
              map text not null,
              run text not null,
              user_id int not null,
              time int not null,
              checkpoints text not null,
              record_date timestamp not null,
              player_name text not null,
              metadata text not null default '',
              primary key (season_id, map, run, user_id),
              foreign key (season_id) references season(id)
            );
          )",
       "create index idx_season_id_map on record(season_id, map);",
       "create index idx_season_id_map_run on record(season_id, map, run);",
       "create index idx_season_id_map_run_user_id on record(season_id, map, run, user_id);"});

  _database->addMigration(
      // clang-format off
      "removed_records",
      {R"(
          create table removed_records (
            id integer primary key autoincrement,
            season_id integer not null,
            map text not null,
            run text not null,
            user_id int not null,
            time int not null,
            checkpoints text not null,
            record_date timestamp not null,
            player_name text not null,
            metadata text not null default '',
            removed_by int not null,
            removed_at timestamp not null,
            reason text null
          );
        )",
       "create index idx_removed_records_user_id on removed_records(user_id);"});
  // clang-format on

  _database->addMigration(
    "record_history",
    {R"(
        create table record_history (
          id integer primary key autoincrement,
          season_id integer not null,
          map text not null,
          run text not null,
          user_id int not null,
          time int not null,
          rank int null,
          checkpoints text not null,
          record_date timestamp not null,
          player_name text not null,
          metadata text not null default '',
          foreign key (season_id) references season(id)
        );
      )",
     R"(create index idx_record_history_user on record_history(user_id, season_id, map, run, record_date);)",
     R"(create index idx_record_history_lookup on record_history(season_id, map, run, record_date);)"});

  _database->addMigration(
    // clang-format off
      "best_segments",
      {R"(
        create table player_best_segments (
          season_id integer not null,
          map text not null,
          run text not null,
          run_sanitized text not null default '',
          user_id int not null,
          segment integer not null,
          time int not null,
          record_date timestamp not null,
          player_name text not null,
          metadata text not null default '',
          primary key (season_id, map, run, user_id, segment),
          foreign key (season_id) references season(id)
        );
      )",
       R"(
        create table player_best_segments_history (
          id integer primary key autoincrement,
          season_id integer not null,
          map text not null,
          run text not null,
          run_sanitized text not null default '',
          user_id int not null,
          segment integer not null,
          time int not null,
          rank integer null,
          record_date timestamp not null,
          player_name text not null,
          metadata text not null default ''
        );
      )",
       R"(
        create index idx_player_best_segments_global
          on player_best_segments(season_id, map, run, segment, time, record_date, user_id);
      )",
       R"(
        create index idx_player_best_segments_user
          on player_best_segments(season_id, map, user_id, run_sanitized, segment, time, run);
      )",
       R"(
        create index idx_player_best_segments_history_listing
          on player_best_segments_history(user_id, map, run_sanitized, segment, season_id, record_date desc, id desc);
      )",
       R"(
        create index idx_player_best_segments_history_lookup
          on player_best_segments_history(season_id, map, run, segment, record_date);
      )",
       R"(
        create table best_segments (
          season_id integer not null,
          map text not null,
          run text not null,
          run_sanitized text not null default '',
          segment integer not null,
          time int not null,
          user_id int not null,
          record_date timestamp not null,
          player_name text not null,
          primary key (season_id, map, run, segment),
          foreign key (season_id) references season(id)
        );
      )",
       R"(
        create table removed_segments (
          id integer primary key autoincrement,
          season_id integer not null,
          map text not null,
          run text not null,
          run_sanitized text not null default '',
          user_id int not null,
          segment integer not null,
          time int not null,
          record_date timestamp not null,
          player_name text not null,
          metadata text not null default '',
          removed_by int not null,
          removed_at timestamp not null,
          reason text null
        );
      )",
       R"(
        create unique index idx_removed_segments_identity
          on removed_segments(season_id, map, run, user_id, record_date, segment);
      )",
       R"(
        create index idx_removed_segments_user_id on removed_segments(user_id);
      )"});
  // clang-format on

  _database->addMigration(
    // clang-format off
      "run_sanitized_columns",
      {
       // The lookup/identity indices on 'run_sanitized' are created after
       // 'migrateRunNameSanitization()' has canonicalized and deduplicated the existing data.
       // The old raw-run indexes are dropped here since all logical run lookups move to 'run_sanitized'.
       R"(alter table record add column run_sanitized text not null default '';)",
       R"(alter table record_history add column run_sanitized text not null default '';)",
       R"(alter table removed_records add column run_sanitized text not null default '';)",

       R"(drop index if exists idx_season_id_map;)",
       R"(drop index if exists idx_season_id_map_run;)",
       R"(drop index if exists idx_season_id_map_run_user_id;)",
       R"(drop index if exists idx_record_history_user;)",
       R"(drop index if exists idx_record_history_lookup;)",
       R"(drop index if exists idx_player_best_segments_global;)",
       R"(drop index if exists idx_player_best_segments_history_lookup;)",
       R"(drop index if exists idx_removed_segments_identity;)"});
  // clang-format on

  _database->applyMigrations();

  tryToMigrateRecords();
  migrateRunNameSanitization();

  _database->addMigration(
    // clang-format off
      "run_sanitized_indices",
      {
       R"(create unique index idx_record_identity
            on record(season_id, map, run_sanitized, user_id);)",
       R"(create index idx_record_season_map_user
            on record(season_id, map, user_id);)",
       R"(create index idx_record_map_run_sanitized
            on record(map, run_sanitized);)",

       R"(create index idx_record_history_user
            on record_history(user_id, season_id, map, run_sanitized, record_date);)",
       R"(create index idx_record_history_lookup
            on record_history(season_id, map, run_sanitized, record_date);)",
       R"(create index idx_record_history_map_run_sanitized
            on record_history(map, run_sanitized);)",

       R"(create index idx_removed_records_lookup
            on removed_records(map, run_sanitized, user_id, record_date);)",

       R"(create unique index idx_player_best_segments_identity
            on player_best_segments(season_id, map, run_sanitized, user_id, segment);)",
       R"(create index idx_player_best_segments_global
            on player_best_segments(season_id, map, run_sanitized, segment, time, record_date, user_id);)",
       R"(create index idx_player_best_segments_history_lookup
            on player_best_segments_history(season_id, map, run_sanitized, segment, record_date);)",

       R"(create unique index idx_best_segments_identity
            on best_segments(season_id, map, run_sanitized, segment);)",
       R"(create unique index idx_removed_segments_identity
            on removed_segments(season_id, map, run_sanitized, user_id, record_date, segment);)"});
  // clang-format on

  _database->applyMigrations();

  seedRecordHistory();
  seedBestSegments();
}

std::string TimerunRepository::serializeMetadata(const std::map<std::string, std::string> &metadata) {
  std::string result;

  for (const auto &[key, value] : metadata) {
    if (!result.empty()) {
      result += ',';
    }

    result += key;
    result += '=';
    result += value;
  }

  return result;
}

std::map<std::string, std::string> TimerunRepository::deserializeMetadata(const std::string &metadataStr) {
  std::map<std::string, std::string> metadata;

  for (const auto &kvp : StringUtils::split(metadataStr, ",")) {
    const auto pos = kvp.find('=');

    if (pos == std::string::npos) {
      continue;
    }

    metadata[kvp.substr(0, pos)] = kvp.substr(pos + 1);
  }

  return metadata;
}

std::vector<Timerun::Record> TimerunRepository::getRecordsFromQuery(sqlite::database_binder &binder) {
  std::vector<Timerun::Record> records;
  binder >> [&records](int seasonId, std::string map, std::string runName, int userId, int time,
                       std::string checkpointsString, std::string recordDate, std::string playerName,
                       std::string metadataString) {
    auto record = getRecordFromStandardQueryResult(seasonId, std::move(map), std::move(runName), userId, time,
                                                   std::move(checkpointsString), std::move(recordDate),
                                                   std::move(playerName), std::move(metadataString));

    records.push_back(std::move(record));
  };

  return records;
}

std::vector<Timerun::RemovedRecord> TimerunRepository::getRemovedRecordsFromQuery(sqlite::database_binder &binder) {
  std::vector<Timerun::RemovedRecord> records;

  binder >> [&records](int32_t id, int32_t seasonId, std::string map, std::string run, int32_t userId, int32_t time,
                       std::string checkpointsString, std::string recordDate, std::string playerName,
                       std::string metadataString, int32_t removedBy, const std::string &removedAt,
                       std::unique_ptr<std::string> reason) {
    Timerun::RemovedRecord removedRecord;

    removedRecord.id        = id;
    removedRecord.record    = getRecordFromStandardQueryResult(seasonId, std::move(map), std::move(run), userId, time,
                                                               std::move(checkpointsString), std::move(recordDate),
                                                               std::move(playerName), std::move(metadataString));
    removedRecord.removedBy = removedBy;
    removedRecord.removedAt = TimeUtils::Time::fromString(removedAt);

    if (reason) {
      removedRecord.reason = *reason;
    }

    records.emplace_back(std::move(removedRecord));
  };

  return records;
}

std::vector<Timerun::RemovedSegment> TimerunRepository::getRemovedSegmentsFromQuery(sqlite::database_binder &binder) {
  std::vector<Timerun::RemovedSegment> segments;

  binder >> [&segments](int32_t id, int32_t seasonId, std::string map, std::string run, int32_t userId, int32_t segment,
                        int32_t time, const std::string &recordDate, std::string playerName,
                        const std::string &metadata, int32_t removedBy, const std::string &removedAt,
                        std::unique_ptr<std::string> reason) {
    Timerun::RemovedSegment removed;

    removed.id         = id;
    removed.seasonId   = seasonId;
    removed.map        = std::move(map);
    removed.run        = std::move(run);
    removed.userId     = userId;
    removed.segment    = segment;
    removed.time       = time;
    removed.recordDate = TimeUtils::Time::fromString(recordDate);
    removed.playerName = std::move(playerName);
    removed.metadata   = deserializeMetadata(metadata);
    removed.removedBy  = removedBy;
    removed.removedAt  = TimeUtils::Time::fromString(removedAt);

    if (reason) {
      removed.reason = *reason;
    }

    segments.emplace_back(std::move(removed));
  };

  return segments;
}
} // namespace ETJump
