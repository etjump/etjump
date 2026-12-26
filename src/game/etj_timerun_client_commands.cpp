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
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include "etj_printer.h"
#include "etj_timerun_repository.h"
#include "etj_timerun_v2.h"

namespace ETJump {
namespace {
struct PageWindow {
  int32_t start; // zero-based, inclusive
  int32_t end;   // zero-based, exclusive
};

PageWindow getPageWindow(const int32_t total, const int32_t page, const int32_t pageSize) {
  const int32_t size          = std::max(pageSize, 1);
  const int32_t numPages      = std::max(1, (total + size - 1) / size);
  const int32_t effectivePage = std::clamp(page, 1, numPages);
  const int32_t start         = (effectivePage - 1) * size;

  return {start, std::min(start + size, total)};
}

std::string rankToString(int rank) {
  switch (rank) {
    case 1:
      return "^3#1";
    case 2:
      return "^z#2";
    case 3:
      return "^l#3";
    default:
      return "^7#" + std::to_string(rank);
  }
}

std::string getRankingsStringFor(const std::vector<TimerunV2::Ranking> *rankings,
                                 const Timerun::PrintRankingsParams &params) {
  std::string message;
  message += "^gRank  Player                                      Score\n";

  for (size_t i = 0, len = rankings->size(); i < len; ++i) {
    unsigned rank               = i + 1;
    const auto *r               = &(*rankings)[i];
    auto isOnVisiblePage        = static_cast<int32_t>(rank) > params.page * params.pageSize &&
                                  static_cast<int32_t>(rank) <= (params.page + 1) * params.pageSize;
    auto isOwnRanking           = r->userId == params.userId;
    constexpr int32_t rankWidth = 5;
    constexpr int32_t youWidth  = 5; // '(you)' appended to your name

    if (isOnVisiblePage) {
      const std::string rankString  = rankToString(static_cast<int32_t>(i) + 1);
      const int32_t rankStringWidth = StringUtils::countExtraPadding(rankString, rankWidth);

      const std::string name        = isOwnRanking ? (r->name + " ^g(You)") : r->name;
      const int32_t nameStringWidth = StringUtils::countExtraPadding(name, MAX_NAME_LENGTH + 1 + youWidth);

      const std::string formatString =
        StringUtils::format("^7%%-%ds ^7%%-%ds  ^7%%.0f\n", rankStringWidth, nameStringWidth);

      message += StringUtils::format(formatString, rankString, name, r->score);
    }

    if (isOwnRanking && !isOnVisiblePage) {
      const std::string rankString  = rankToString(static_cast<int32_t>(i) + 1);
      const int32_t rankStringWidth = StringUtils::countExtraPadding(rankString, rankWidth);
      const std::string name        = r->name + " ^g(You)";
      const int32_t nameStringWidth = StringUtils::countExtraPadding(name, MAX_NAME_LENGTH + 1 + youWidth);

      const std::string formatString =
        StringUtils::format("\n^7%%-%ds ^7%%-%ds  ^7%%.0f\n", rankStringWidth, nameStringWidth);

      message += StringUtils::format(formatString, rankString, name, r->score);
    }
  }

  return message;
}

// builds a comparable dataset for checkpoints from two sets of records
std::vector<std::pair<Timerun::Checkpoints, Timerun::Checkpoints>>
getCheckpointsForComparison(const std::vector<Timerun::Checkpoints> &base,
                            const std::vector<Timerun::Checkpoints> &cmp) {
  std::vector<std::pair<Timerun::Checkpoints, Timerun::Checkpoints>> processedRecords;

  for (const auto &baseData : base) {
    // no checkpoint data, throw away
    if (baseData.checkpoints[0] == TIMERUN_CHECKPOINT_NOT_SET) {
      continue;
    }

    for (const auto &cmpData : cmp) {
      // no checkpoint data, throw away
      if (cmpData.checkpoints[0] == TIMERUN_CHECKPOINT_NOT_SET) {
        continue;
      }

      if (baseData.seasonID == cmpData.seasonID && baseData.map == cmpData.map && baseData.run == cmpData.run) {
        processedRecords.emplace_back(baseData, cmpData);
        break;
      }
    }
  }

  return processedRecords;
}

// the repository returns history ordered by season, map and run,
// so records belonging to a single run are contiguous and can be grouped in one pass
std::vector<Timerun::HistoricalSeasonGroup> groupHistoricalRecords(std::vector<Timerun::HistoricalRecord> records) {
  std::vector<Timerun::HistoricalSeasonGroup> seasons;

  for (auto &record : records) {
    if (seasons.empty() || seasons.back().seasonId != record.r.seasonId) {
      seasons.push_back({record.r.seasonId, {}});
    }

    auto &runs = seasons.back().runs;

    if (runs.empty() || runs.back().map != record.r.map || runs.back().run != record.r.run) {
      runs.push_back({record.r.map, record.r.run, {}});
    }

    runs.back().records.push_back(std::move(record));
  }

  return seasons;
}

// resolves the season name for the given id, falling back to the raw id if the season no longer exists,
// so a stale 'season_id' in the database can never throw out of a callback
std::string getSeasonName(const std::map<int32_t, std::string> &seasonNames, int32_t seasonId) {
  const auto it = seasonNames.find(seasonId);
  return it != seasonNames.end() ? it->second : std::to_string(seasonId);
}

struct ConflictComparisonRow {
  std::string label;
  std::string current;
  std::string restore;
};

// renders one header and then a divider-prefixed block of rows per group,
// so multi-copy conflicts share a single table header
std::string buildConflictComparisonTable(const std::string &currentHeader, const std::string &restoreHeader,
                                         const std::vector<std::vector<ConflictComparisonRow>> &groups) {
  constexpr int32_t columnPad = 28;
  const std::string line      = " ^2%-11s ^g| ^7%*s ^g| ^7%-*s\n";

  std::string msg = StringUtils::format("               ^7%28s ^g| ^7%-28s\n", currentHeader, restoreHeader);

  for (const auto &rows : groups) {
    msg += "^g--------------------------------------------------------------------------\n";

    for (const auto &row : rows) {
      msg += StringUtils::format(line, row.label, StringUtils::countExtraPadding(row.current, columnPad), row.current,
                                 StringUtils::countExtraPadding(row.restore, columnPad), row.restore);
    }
  }

  return msg;
}

std::pair<std::string, std::string> annotateConflictTime(int32_t current, int32_t restore) {
  if (current > restore) {
    return {"(^1slower^7) " + TimeUtils::millisToString(current), TimeUtils::millisToString(restore) + " (^2faster^7)"};
  }

  if (restore > current) {
    return {"(^2faster^7) " + TimeUtils::millisToString(current), TimeUtils::millisToString(restore) + " (^1slower^7)"};
  }

  return {"(tied) " + TimeUtils::millisToString(current), TimeUtils::millisToString(restore) + " (tied)"};
}

std::pair<std::string, std::string> annotateConflictDate(const TimeUtils::Time &current,
                                                         const TimeUtils::Time &restore) {
  if (current > restore) {
    return {"(newer) " + current.toDateTimeString(), restore.toDateTimeString() + " (older) "};
  }

  if (restore > current) {
    return {"(older) " + current.toDateTimeString(), restore.toDateTimeString() + " (newer) "};
  }

  return {"(same) " + current.toDateTimeString(), restore.toDateTimeString() + " (same)"};
}

std::string buildRestoreRecordSummary(const std::vector<Timerun::Record> &restored,
                                      const std::vector<Timerun::Record> &swapped,
                                      const std::vector<Timerun::RemovedRecord> &skipped,
                                      const std::map<int32_t, std::string> &seasonNames) {
  std::string msg;
  const auto numRestored = static_cast<int32_t>(restored.size());
  const auto numSwapped  = static_cast<int32_t>(swapped.size());
  const auto numSkipped  = static_cast<int32_t>(skipped.size());

  // if we did not have to do any conflict resolution, the message is simple
  if (swapped.empty()) {
    const auto seasonStrings = Container::map(restored, [&seasonNames](const Timerun::Record &r) {
      return getSeasonName(seasonNames, r.seasonId);
    });

    const std::string seasons = StringUtils::join(seasonStrings, ", ");
    // these are all the same run, just different seasons
    const auto &rec = restored[0];

    msg += StringUtils::format("The following record%s been restored for run ^3'%s' ^7on map ^3'%s':\n\n",
                               numRestored == 1 ? " has" : "s have", rec.run, rec.map);

    msg +=
      StringUtils::format(" ^2Season%s: ^7%s\n ^2Time: ^7%s\n ^2Record date: ^7%s\n\n", numRestored == 1 ? "" : "s",
                          seasons, TimeUtils::millisToString(rec.time), rec.recordDate.toDateTimeString());

    if (numSkipped > 0) {
      msg += StringUtils::format("^3%i ^7record%s not restored (removed by an administrator).\n", numSkipped,
                                 numSkipped == 1 ? " was" : "s were");
    }

    return msg;
  }

  msg += StringUtils::format("The following record%s been restored for run ^3'%s' ^7on map ^3'%s'^7.\n"
                             "Existing record%s prior to the restore %s been removed.\n\n",
                             numRestored == 1 ? " has" : "s have", restored[0].run, restored[0].map,
                             numSwapped == 1 ? "" : "s", numSwapped == 1 ? "has" : "have");

  msg += StringUtils::format("               ^7%30s ^g| ^7%-30s\n", "Restored record", "Removed record");

  const std::string line = " ^2%-11s ^g| ^7%30s ^g| ^z%-30s\n";

  // map the restored <-> swapped records by season ID
  std::map<int32_t, const Timerun::Record *> swappedBySeason;

  for (const auto &s : swapped) {
    swappedBySeason[s.seasonId] = &s;
  }

  for (const auto &rec : restored) {
    const auto it      = swappedBySeason.find(rec.seasonId);
    const bool hasSwap = it != swappedBySeason.end();

    msg += "^g--------------------------------------------------------------------------\n";

    msg += StringUtils::format(line, "Season", getSeasonName(seasonNames, rec.seasonId),
                               hasSwap ? getSeasonName(seasonNames, it->second->seasonId) : "-");
    msg += StringUtils::format(line, "Time", TimeUtils::millisToString(rec.time),
                               hasSwap ? TimeUtils::millisToString(it->second->time) : "-");
    msg += StringUtils::format(line, "Record date", rec.recordDate.toDateTimeString(),
                               hasSwap ? it->second->recordDate.toDateTimeString() : "-");
  }

  if (numSkipped > 0) {
    msg += StringUtils::format("^3%i ^7record%s not restored (removed by an administrator).\n", numSkipped,
                               numSkipped == 1 ? " was" : "s were");
  }

  return msg;
}

std::string buildRestoreRecordConflictMessage(const std::vector<Timerun::RestoreConflict> &conflicts,
                                              const std::map<int32_t, std::string> &seasonNames) {
  const auto numConflicts        = static_cast<int32_t>(conflicts.size());
  const std::string headerPrefix = numConflicts == 1 ? "" : "s";

  std::string msg =
    StringUtils::format("^3%i ^7record%s could not be restored due to a conflict.\n"
                        "Run the command again with ^3'--force' ^7option to remove the existing record%s,\n"
                        "and replace %s with the one%s you're trying to restore.\n\n",
                        numConflicts, headerPrefix, headerPrefix, numConflicts == 1 ? "it" : "them", headerPrefix);
  msg += StringUtils::format("Conflicting record%s on run ^3'%s' ^7in map ^3'%s':\n\n", headerPrefix,
                             conflicts[0].existing.run, conflicts[0].existing.map);

  std::vector<std::vector<ConflictComparisonRow>> groups;

  for (const auto &[existing, toRestore] : conflicts) {
    auto [timeCurrent, timeRestore] = annotateConflictTime(existing.time, toRestore.time);
    auto [dateCurrent, dateRestore] = annotateConflictDate(existing.recordDate, toRestore.recordDate);

    groups.push_back({
      {"Season", getSeasonName(seasonNames, existing.seasonId), getSeasonName(seasonNames, toRestore.seasonId)},
      {"Time", std::move(timeCurrent), std::move(timeRestore)},
      {"Record date", std::move(dateCurrent), std::move(dateRestore)},
    });
  }

  msg += buildConflictComparisonTable("Current record", "Record to restore", groups);

  return msg + "\nNo changes have been made due to the unresolved conflict.\n";
}

std::string buildRestoreSegmentSummary(const std::vector<Timerun::RemovedSegment> &restored,
                                       const std::vector<Timerun::BestSegmentDetails> &swapped,
                                       const std::vector<Timerun::RemovedSegment> &skipped,
                                       const std::map<int32_t, std::string> &seasonNames) {
  std::string msg;
  const auto numRestored = static_cast<int32_t>(restored.size());
  const auto numSwapped  = static_cast<int32_t>(swapped.size());
  const auto numSkipped  = static_cast<int32_t>(skipped.size());
  const auto &first      = restored[0];

  if (swapped.empty()) {
    msg += StringUtils::format("The following segment%s been restored for segment ^3%i^7 on run "
                               "^3'%s' ^7on map ^3'%s':\n\n",
                               numRestored == 1 ? " has" : "s have", first.segment, first.run, first.map);

    const auto seasonStrings  = Container::map(restored, [&seasonNames](const Timerun::RemovedSegment &r) {
      return getSeasonName(seasonNames, r.seasonId);
    });
    const std::string seasons = StringUtils::join(seasonStrings, ", ");

    // every restored copy comes from the same split value, so the time and
    // record date are identical across seasons
    msg +=
      StringUtils::format(" ^2Season%s: ^7%s\n ^2Time: ^7%s\n ^2Record date: ^7%s\n\n", restored.size() == 1 ? "" : "s",
                          seasons, TimeUtils::millisToString(first.time), first.recordDate.toDateTimeString());

    if (numSkipped > 0) {
      msg += StringUtils::format("\n^3%i ^7segment%s not restored (removed by an administrator).\n", numSkipped,
                                 numSkipped == 1 ? " was" : "s were");
    }

    return msg;
  }

  msg +=
    StringUtils::format("The following segment%s been restored for segment ^3%i^7 on run ^3'%s' ^7on map ^3'%s'^7.\n"
                        "Existing segment%s prior to the restore %s been removed.\n\n",
                        numRestored == 1 ? " has" : "s have", first.segment, first.run, first.map,
                        numSwapped == 1 ? "" : "s", numSwapped == 1 ? "has" : "have");

  msg += StringUtils::format("               ^7%30s ^g| ^7%-30s\n", "Restored segment", "Removed segment");

  const std::string line = " ^2%-11s ^g| ^7%30s ^g| ^z%-30s\n";

  std::map<int32_t, const Timerun::BestSegmentDetails *> swappedBySeason;

  for (const auto &s : swapped) {
    swappedBySeason[s.seasonId] = &s;
  }

  for (const auto &r : restored) {
    const auto it      = swappedBySeason.find(r.seasonId);
    const bool hasSwap = it != swappedBySeason.end();

    msg += "^g-----------------------------------------------------------------"
           "---------\n";

    msg += StringUtils::format(line, "Season", getSeasonName(seasonNames, r.seasonId),
                               hasSwap ? getSeasonName(seasonNames, it->second->seasonId) : "-");
    msg += StringUtils::format(line, "Time", TimeUtils::millisToString(r.time),
                               hasSwap ? TimeUtils::millisToString(it->second->time) : "-");
    msg += StringUtils::format(line, "Record date", r.recordDate.toDateTimeString(),
                               hasSwap ? it->second->recordDate.toDateTimeString() : "-");
  }

  if (numSkipped > 0) {
    msg += StringUtils::format("\n^3%i ^7segment%s not restored (removed by an administrator).\n", numSkipped,
                               numSkipped == 1 ? " was" : "s were");
  }

  return msg;
}

std::string buildRestoreSegmentConflictMessage(const std::vector<Timerun::RestoreSegmentConflict> &conflicts,
                                               const std::map<int32_t, std::string> &seasonNames) {
  const auto numConflicts        = static_cast<int32_t>(conflicts.size());
  const std::string headerPrefix = numConflicts == 1 ? "" : "s";
  const auto &first              = conflicts[0];

  std::string msg =
    StringUtils::format("^3%i ^7segment%s could not be restored due to a conflict.\n"
                        "Run the command again with ^3'--force' ^7option to remove the existing segment%s,\n"
                        "and replace %s with the one%s you're trying to restore.\n\n",
                        numConflicts, headerPrefix, headerPrefix, numConflicts == 1 ? "it" : "them", headerPrefix);

  msg += StringUtils::format("Conflicting segment ^3%i^7 on run ^3'%s' ^7in map ^3'%s':\n\n", first.toRestore.segment,
                             first.toRestore.run, first.toRestore.map);

  std::vector<std::vector<ConflictComparisonRow>> groups;

  for (const auto &conflict : conflicts) {
    const auto &current             = conflict.occupant;
    const auto &restore             = conflict.toRestore;
    auto [timeCurrent, timeRestore] = annotateConflictTime(current.time, restore.time);
    auto [dateCurrent, dateRestore] = annotateConflictDate(current.recordDate, restore.recordDate);

    groups.push_back({
      {"Season", getSeasonName(seasonNames, current.seasonId), getSeasonName(seasonNames, restore.seasonId)},
      {"Time", std::move(timeCurrent), std::move(timeRestore)},
      {"Record date", std::move(dateCurrent), std::move(dateRestore)},
    });
  }

  msg += buildConflictComparisonTable("Current segment", "Segment to restore", groups);

  return msg + "\nNo changes have been made due to the unresolved conflict.\n";
}

std::string buildRemovedSegmentSummary(const std::vector<Timerun::RemovedSegment> &removed,
                                       const std::map<int32_t, std::string> &seasonNames) {
  // remove-segment always removes one segment's value,
  // the archived copies differ only by season
  const auto seasonStrings  = Container::map(removed, [&seasonNames](const Timerun::RemovedSegment &r) {
    return getSeasonName(seasonNames, r.seasonId);
  });
  const std::string seasons = StringUtils::join(seasonStrings, ", ");
  const auto &base          = removed[0];

  std::string msg  = "^g------------------------------------------------------------\n";
  msg             += StringUtils::format(" ^2Map: ^7%s\n"
                                         " ^2Run: ^7%s\n"
                                         " ^2Segment: ^7%i\n"
                                         " ^2Time: ^7%s\n"
                                         " ^2Season%s: ^7%s\n"
                                         " ^2Record date: ^7%s\n\n",
                                         base.map, base.run, base.segment, TimeUtils::millisToString(base.time),
                                         removed.size() == 1 ? "" : "s", seasons, base.recordDate.toDateTimeString());

  return msg;
}
} // namespace

// ============================================================================
//
// SEASONS
//
// ============================================================================
namespace {
class PrintSeasonsResult : public SynchronizationContext::ResultBase {
public:
  explicit PrintSeasonsResult(std::string message) : message(std::move(message)) {}

  std::string message;
};
} // namespace

// NOTE: this must read the seasons and process the message inside a worker thread!
// Even though this makes no database calls, add/edit/delete-season call 'updateSeasonStates()'
// inside a worker thread, so if the seasons are read in the main thread, they can race.
void TimerunV2::printSeasons(int clientNum) {
  const std::string func = __func__;

  auto task = [this]() {
    ensureInitialized();

    if (_activeSeasonsIds.size() <= 1 && _upcomingSeasonsIds.empty() && _pastSeasonsIds.empty()) {
      return std::make_unique<PrintSeasonsResult>("No seasons found.\n");
    }

    std::string message = "\n ^2Seasons\n"
                          "^g------------------------------------------------------------\n";

    constexpr int32_t seasonWidth  = 30;
    const std::string seasonHeader = StringUtils::format("\n^g %-30s %-15s%s\n", "Season", "Start Date", "End date");

    if (_activeSeasonsIds.size() > 1) {
      message += " ^gActive seasons\n" + seasonHeader;

      for (const auto &s : _activeSeasons) {
        // default season is always active and cannot be deleted, don't bother listing it
        if (s.id == Timerun::DEFAULT_SEASON_ID) {
          continue;
        }

        const std::string formatString =
          StringUtils::format(" ^7%%-%ds ^7%%-15s%%s\n", StringUtils::countExtraPadding(s.name, seasonWidth));

        message += StringUtils::format(formatString, s.name, s.startTime.toAbbrevMonthDateString(),
                                       s.endTime.has_value() ? s.endTime.value().toAbbrevMonthDateString() : "*");
      }
    }

    if (!_upcomingSeasonsIds.empty()) {
      message += "\n^g------------------------------------------------------------\n";
      message += " ^gUpcoming seasons\n" + seasonHeader;

      for (const auto &s : _upcomingSeasons) {
        const std::string formatString =
          StringUtils::format(" ^7%%-%ds ^7%%-15s%%s\n", StringUtils::countExtraPadding(s.name, seasonWidth));

        message += StringUtils::format(formatString, s.name, s.startTime.toAbbrevMonthDateString(),
                                       s.endTime.has_value() ? s.endTime.value().toAbbrevMonthDateString() : "*");
      }
    }

    if (!_pastSeasonsIds.empty()) {
      message += "\n^g------------------------------------------------------------\n";
      message += " ^gPast seasons\n" + seasonHeader;

      for (const auto &s : _pastSeasons) {
        const std::string formatString =
          StringUtils::format(" ^9%%-%ds ^9%%-15s%%s\n", StringUtils::countExtraPadding(s.name, seasonWidth));

        message += StringUtils::format(formatString, s.name, s.startTime.toAbbrevMonthDateString(),
                                       s.endTime.has_value() ? s.endTime.value().toAbbrevMonthDateString() : "*");
      }
    }

    return std::make_unique<PrintSeasonsResult>(message);
  };

  auto callback = [this, clientNum, func](const auto result) {
    const auto *const r = dynamic_cast<PrintSeasonsResult *>(result.get());

    if (r == nullptr) {
      _logger->error("%s: internal error: unexpected callback result type (expected PrintSeasonsResult)", func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. Please report this bug.", func));
    }

    Printer::console(clientNum, r->message);
  };

  auto error = [clientNum](const std::runtime_error &e) {
    Printer::console(clientNum, "%s\n", e.what());
  };

  _sc->postTask(std::move(task), std::move(callback), std::move(error));
}

namespace {
class AddSeasonResult : public SynchronizationContext::ResultBase {
public:
  explicit AddSeasonResult(std::string message) : message(std::move(message)) {}

  std::string message;
};
} // namespace

void TimerunV2::addSeason(const Timerun::AddSeasonParams &params) {
  const int32_t clientNum = params.clientNum;
  const std::string func  = __func__;

  auto task = [this, params]() {
    ensureInitialized();

    try {
      _repository->addSeason(params);
      updateSeasonStates();
      return std::make_unique<AddSeasonResult>(StringUtils::format("Successfully added season ^3'%s'", params.name));
    } catch (const std::runtime_error &e) {
      return std::make_unique<AddSeasonResult>(e.what());
    }
  };

  auto callback = [this, clientNum, func](const auto result) {
    const auto *const addSeasonResult = dynamic_cast<AddSeasonResult *>(result.get());

    if (addSeasonResult == nullptr) {
      _logger->error("%s: internal error: unexpected callback result type (expected AddSeasonResult)", func);
      throw std::runtime_error(StringUtils::format("%s: internal error: failed to process the task result. "
                                                   "The season may still have been added. Please report this bug.",
                                                   func));
    }

    Printer::console(clientNum, addSeasonResult->message + "\n");
  };

  auto error = [params](const std::runtime_error &e) {
    Printer::console(params.clientNum, "%s\n", e.what());
  };

  _sc->postTask(std::move(task), std::move(callback), std::move(error));
}

namespace {
class EditSeasonResult : public SynchronizationContext::ResultBase {
public:
  explicit EditSeasonResult(std::string message) : message(std::move(message)) {}

  std::string message;
};
} // namespace

void TimerunV2::editSeason(const Timerun::EditSeasonParams &params) {
  const int32_t clientNum = params.clientNum;
  const std::string func  = __func__;

  auto task = [this, params]() {
    ensureInitialized();

    try {
      _repository->editSeason(params);
      updateSeasonStates();
      return std::make_unique<EditSeasonResult>(StringUtils::format("Successfully edited season ^3'%s'", params.name));
    } catch (const std::runtime_error &e) {
      return std::make_unique<EditSeasonResult>(e.what());
    }
  };

  auto callback = [this, clientNum, func](const auto r) {
    const auto *const editSeasonResult = dynamic_cast<EditSeasonResult *>(r.get());

    if (editSeasonResult == nullptr) {
      _logger->error("%s: internal error: unexpected callback result type (expected EditSeasonResult)", func);
      throw std::runtime_error(StringUtils::format("%s: internal error: failed to process the task result. "
                                                   "The season may still have been edited. Please report this bug.",
                                                   func));
    }

    Printer::console(clientNum, editSeasonResult->message + "\n");
  };

  auto error = [clientNum](const std::runtime_error &e) {
    Printer::console(clientNum, "%s\n", e.what());
  };

  _sc->postTask(std::move(task), std::move(callback), std::move(error));
}

namespace {
class DeleteSeasonResult : public SynchronizationContext::ResultBase {
public:
  explicit DeleteSeasonResult(std::string message) : message(std::move(message)) {}

  std::string message;
};
} // namespace

void TimerunV2::deleteSeason(int clientNum, const std::string &name) {
  const std::string func = __func__;

  auto task = [this, name]() {
    ensureInitialized();

    try {
      _repository->deleteSeason(name);
      updateSeasonStates();
      return std::make_unique<DeleteSeasonResult>(StringUtils::format("Successfully deleted season '%s'", name));
    } catch (const std::runtime_error &e) {
      return std::make_unique<DeleteSeasonResult>(e.what());
    }
  };

  auto callback = [this, clientNum, func](const auto result) {
    const auto *const deleteSeasonResult = dynamic_cast<DeleteSeasonResult *>(result.get());

    if (deleteSeasonResult == nullptr) {
      _logger->error("%s: internal error: unexpected callback result type (expected DeleteSeasonResult)", func);
      throw std::runtime_error(StringUtils::format("%s: internal error: failed to process the task result. "
                                                   "The season may still have been deleted. Please report this bug.",
                                                   func));
    }

    Printer::console(clientNum, deleteSeasonResult->message + "\n");
  };

  auto error = [clientNum](const std::runtime_error &e) {
    Printer::console(clientNum, "%s\n", e.what());
  };

  _sc->postTask(std::move(task), std::move(callback), std::move(error));
}

// ============================================================================
//
// RANKINGS
//
// ============================================================================

namespace {
class PrintRankingsResult : public SynchronizationContext::ResultBase {
public:
  explicit PrintRankingsResult(std::optional<std::vector<Timerun::Season>> seasons) : seasons(std::move(seasons)) {}

  std::optional<std::vector<Timerun::Season>> seasons;
};
} // namespace

void TimerunV2::printRankings(const Timerun::PrintRankingsParams &params) {
  const int32_t clientNum = params.clientNum;
  const std::string func  = __func__;

  auto task = [this, params]() {
    ensureInitialized();

    if (params.season.has_value()) {
      auto seasons = _repository->getSeasonsForName(params.season.value(), false);
      return std::make_unique<PrintRankingsResult>(std::move(seasons));
    }

    return std::make_unique<PrintRankingsResult>(std::nullopt);
  };

  auto callback = [this, params, clientNum, func](const auto r) {
    const auto *const result = dynamic_cast<PrintRankingsResult *>(r.get());

    if (!result) {
      _logger->error("%s: internal error: unexpected callback result type (expected PrintRankingsResult)", func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. Please report this bug.", func));
    }

    std::string msg;

    if (!result->seasons.has_value()) {
      if (_rankingsPerSeason.count(Timerun::DEFAULT_SEASON_ID) == 0) {
        msg += "No overall records.\n";
      } else {
        msg += "^g=============================================================\n"
               " ^gOverall rankings^7\n"
               "^g=============================================================\n";
        msg += getRankingsStringFor(&_rankingsPerSeason[Timerun::DEFAULT_SEASON_ID], params);
      }
    } else {
      if (result->seasons.value().empty()) {
        msg += StringUtils::format("No matching season for name ^3'%s'\n", params.season.value());
      } else {
        for (const auto &season : result->seasons.value()) {
          if (_rankingsPerSeason.count(season.id) == 0) {
            msg += StringUtils::format("No records for season ^3'%s'\n", season.name);
            continue;
          }

          msg += StringUtils::format("^g=============================================================\n"
                                     " ^gRankings for season: ^2%s^7\n"
                                     "^g=============================================================\n",
                                     season.name);
          msg += getRankingsStringFor(&_rankingsPerSeason[season.id], params);
        }
      }
    }

    Printer::console(clientNum, msg);
  };

  auto error = [clientNum](const std::runtime_error &e) {
    Printer::console(clientNum, "%s\n", e.what());
  };

  _sc->postTask(std::move(task), std::move(callback), std::move(error));
}

// ============================================================================
//
// RECORDS
//
// ============================================================================

namespace {
class PrintRecordsResult : public SynchronizationContext::ResultBase {
public:
  PrintRecordsResult(std::vector<Timerun::Record> records, std::vector<Timerun::Season> seasons)
    : records(std::move(records)), seasons(std::move(seasons)) {}

  std::vector<Timerun::Record> records;
  std::vector<Timerun::Season> seasons;
};
} // namespace

void TimerunV2::printRecords(const Timerun::PrintRecordsParams &params) {
  const std::string func = __func__;

  auto task = [this, params]() {
    ensureInitialized();

    auto records = _repository->getRecords(params);
    auto seasons = _repository->getSeasonsForName(params.season.value(), false);
    return std::make_unique<PrintRecordsResult>(std::move(records), std::move(seasons));
  };

  auto callback = [this, params, func](const auto p) {
    const auto *const result = dynamic_cast<PrintRecordsResult *>(p.get());

    if (!result) {
      _logger->error("%s: internal error: unexpected callback result type (expected PrintRecordsResult)", func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. Please report this bug.", func));
    }

    if (result->records.empty()) {
      Printer::console(params.clientNum, "No records available.\n");
      return;
    }

    std::map<int, Timerun::Season> seasonIdToName{};
    for (const auto &s : result->seasons) {
      seasonIdToName[s.id] = s;
    }

    std::string message;

    using SeasonId = int;
    using MapName  = std::string;
    using RunName  = std::string;

    std::map<SeasonId, std::map<MapName, std::map<RunName, std::vector<const Timerun::Record *>>>> processedRecords;
    std::map<SeasonId, std::map<MapName, std::map<RunName, int>>> ownRecords;

    for (const auto &r : result->records) {
      if (processedRecords.count(r.seasonId) == 0) {
        processedRecords[r.seasonId] = {};
        ownRecords[r.seasonId]       = {};
      }

      if (processedRecords[r.seasonId].count(r.map) == 0) {
        processedRecords[r.seasonId][r.map] = {};
        ownRecords[r.seasonId][r.map]       = {};
      }

      if (processedRecords[r.seasonId][r.map].count(r.run) == 0) {
        processedRecords[r.seasonId][r.map][r.run] = std::vector<const Timerun::Record *>();
      }

      if (r.userId == params.userId) {
        ownRecords[r.seasonId][r.map][r.run] = r.time;
      }
      processedRecords[r.seasonId][r.map][r.run].push_back(&r);
    }

    for (const auto &[seasonId, maps] : processedRecords) {
      auto seasonIt                 = seasonIdToName.find(seasonId);
      const Timerun::Season *season = &seasonIt->second;

      if (seasonIt->first == Timerun::DEFAULT_SEASON_ID) {
        message += StringUtils::format("^2Overall records for map ^7%s\n", result->records[0].map);
      } else {
        message +=
          StringUtils::format("^2Records for map ^7%s ^2on season ^7%s\n", result->records[0].map, season->name);
      }

      for (const auto &[map, runs] : maps) {
        for (const auto &[run, records] : runs) {
          const auto &runName    = run;
          int rank               = 1;
          int rank1Time          = !records.empty() ? records[0]->time : 0;
          const bool haveOwnTime = ownRecords[season->id][map].count(runName) > 0;
          // FIXME: this is a terribly named variable, it's not necessarily our own time...
          int ownTime = haveOwnTime ? ownRecords[season->id][map][runName] : rank1Time;

          const auto numPages =
            static_cast<int32_t>(std::ceil(static_cast<float>(records.size()) / static_cast<float>(params.pageSize)));
          // cap the page paramater so we don't print empty pages
          const int32_t page = std::min(params.page, numPages);

          message += "^g-------------------------------------------------------------\n";
          message += StringUtils::format(" ^2Run: ^7%s\n\n", run);

          constexpr int rankWidth = 4;
          constexpr int timeWidth = 10;
          constexpr int diffWidth = 11;

          message += "^g Rank Time       Difference  Player\n";
          std::string ownRecordString;

          for (const auto &r : records) {
            auto isOnVisiblePage = rank > (page - 1) * params.pageSize && rank <= page * params.pageSize;
            auto isOwnRecord     = r->userId == params.userId;

            if (isOnVisiblePage || isOwnRecord) {
              auto ownRecord = r->userId == params.userId;

              std::string rankString;

              // if the current record has the same time as previous record,
              // don't display rank string at all
              if (rank != 1 && r->time == std::prev(r)->time) {
                // ... unless this is our record, and it's not visible on the current page,
                // in which case figure out the next faster time to get actual rank
                if (isOwnRecord && !isOnVisiblePage) {
                  int tmpRank    = rank;
                  const auto *it = r;

                  while (tmpRank > 1) {
                    if (ownTime > std::prev(it)->time) {
                      break;
                    }

                    --it;
                    --tmpRank;
                  }

                  rankString = rankToString(tmpRank);
                } else {
                  rankString = "";
                }
              } else {
                rankString = rankToString(rank);
              }

              auto millisString = TimeUtils::millisToString(r->time);

              const std::string diffString =
                ownRecord || (!haveOwnTime && rank == 1) ? "" : TimeUtils::diffToString(ownTime, r->time);

              auto playerNameString = ownRecord ? r->playerName + " ^g(You)" : r->playerName;

              const int32_t rankPadding   = StringUtils::countExtraPadding(rankString, rankWidth);
              const int32_t millisPadding = StringUtils::countExtraPadding(millisString, timeWidth);
              const int32_t diffPadding   = StringUtils::countExtraPadding(diffString, diffWidth);

              auto formatString =
                StringUtils::format("^7 %%-%ds^7 %%-%ds^7 %%-%ds^7 %%s^7\n", rankPadding, millisPadding, diffPadding);

              // we want to print our own record as the last one if it's not visible
              if (isOnVisiblePage) {
                message += StringUtils::format(formatString, rankString, millisString, diffString, playerNameString);
              } else {
                ownRecordString =
                  StringUtils::format(formatString, rankString, millisString, diffString, playerNameString);
              }
            }
            rank++;
          }

          if (!ownRecordString.empty()) {
            message += "\n" + ownRecordString;
          }

          // display the total amount of records if querying records for a single run,
          // and they don't fit on a single page
          const auto numRecords = static_cast<int32_t>(records.size());

          if (params.run.has_value() && numRecords > params.pageSize) {
            const int32_t start = (page * params.pageSize) - params.pageSize + 1;
            const int32_t end   = std::min(start + params.pageSize - 1, numRecords);

            message += StringUtils::format("\n ^7Showing ^2%i-%i ^7of ^2%i ^7total records\n", start, end, numRecords);

          } else {
            message += '\n';
          }

          if (processedRecords.size() > 1 && seasonId != std::prev(processedRecords.end())->first) {
            message += '\n';
          }
        }
      }
    }

    Printer::console(params.clientNum, message);
  };

  auto error = [params](const std::runtime_error &e) {
    Printer::console(params.clientNum, "%s\n", e.what());
  };

  _sc->postTask(std::move(task), std::move(callback), std::move(error));
}

namespace {
class RecordDetailsResult : public SynchronizationContext::ResultBase {
public:
  RecordDetailsResult(std::vector<Timerun::Season> seasons, std::vector<Timerun::Record> records)
    : seasons(std::move(seasons)), records(std::move(records)) {}

  std::vector<Timerun::Season> seasons;
  std::vector<Timerun::Record> records;
};
} // namespace

void TimerunV2::recordDetails(const Timerun::RecordDetailsParams &params) {
  const std::string func = __func__;

  auto task = [this, params]() {
    ensureInitialized();

    std::vector<Timerun::Record> records;
    std::vector<Timerun::Season> seasons = _repository->getSeasonsForName(params.season, false);

    // TODO: resolve map/run name here, instead of in 'getRecordFromSeason',
    // as we now run the same map/run matching code for each season
    for (const auto &season : seasons) {
      const auto seasonRecords =
        _repository->getRecordFromSeason(season.id, params.map, params.run, params.rank, params.exactMap);

      records.insert(records.end(), seasonRecords.cbegin(), seasonRecords.cend());
    }

    return std::make_unique<RecordDetailsResult>(seasons, records);
  };

  auto callback = [this, params, func](const std::unique_ptr<SynchronizationContext::ResultBase> result) {
    const auto *const r = dynamic_cast<RecordDetailsResult *>(result.get());

    if (r == nullptr) {
      _logger->error("%s: internal error: unexpected callback result type (expected RecordDetailsResult)", func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. Please report this bug.", func));
    }

    // 'records' is empty in this case too, but by checking 'seasons' first,
    // we can determine if the user provided incorrect season name
    if (r->seasons.empty()) {
      throw std::runtime_error(StringUtils::format(
        "No season found matching ^3'%s'^7. Use ^3'seasons' ^7command to list available seasons.", params.season));
    }

    if (r->records.empty()) {
      throw std::runtime_error("No records found matching the given parameters.\n"
                               "Ensure the map, run, season, and rank are valid and match an existing record.");
    }

    const auto seasonNameFromId = [this, &r, &func](const int32_t seasonId) -> const std::string & {
      for (const auto &season : r->seasons) {
        if (season.id == seasonId) {
          return season.name;
        }
      }

      // this should never happen
      _logger->error("%s: internal error: season ID %i is missing from the loaded season list", func, seasonId);
      throw std::runtime_error(StringUtils::format(
        "%s: internal error: season ID %i is missing from the loaded season list. Please report this bug.", func,
        seasonId));
    };

    std::string msg;
    constexpr int32_t MSG_PAD = 13;

    const auto getRow = [MSG_PAD](const std::string_view k, const std::string_view v) {
      return StringUtils::format(" ^2%-*s ^7%s\n", MSG_PAD, k, v);
    };

    for (const auto &record : r->records) {
      msg += "^2Detailed record information\n";
      msg += "^g-------------------------------------------------------------\n";

      msg += getRow("Player:", record.playerName);
      msg += getRow("User ID:", std::to_string(record.userId));
      msg += getRow("Season:", seasonNameFromId(record.seasonId));
      msg += getRow("Map:", record.map);
      msg += getRow("Run:", record.run);
      msg += getRow("Rank", rankToString(params.rank));
      msg += getRow("Time:", TimeUtils::millisToString(record.time));

      if (record.checkpoints[0] == TIMERUN_CHECKPOINT_NOT_SET) {
        msg += getRow("Checkpoints:", "N/A");
      } else {
        for (size_t i = 0; i < record.checkpoints.size(); i++) {
          if (record.checkpoints[i] == TIMERUN_CHECKPOINT_NOT_SET) {
            break;
          }

          if (i == 0) {
            msg += getRow("Checkpoints:", TimeUtils::millisToString(record.checkpoints[i]));
          } else {
            msg += getRow("", TimeUtils::millisToString(record.checkpoints[i]));
          }
        }
      }

      msg += getRow("Record date:", record.recordDate.toDateTimeString());

      // NOTE: this obviously needs updating if more metadata is added
      for (const auto &[name, data] : record.metadata) {
        if (name == "mod_version") {
          if (StringUtils::startsWith(data, "unknown")) {
            msg += getRow("Mod version:", "N/A");
          } else {
            msg += getRow("Mod version:", "ETJump " + data);
          }
        }
      }

      msg += '\n';
    }

    Printer::console(params.clientNum, msg);
  };

  auto error = [params](const std::runtime_error &e) {
    Printer::console(params.clientNum, "%s\n", e.what());
  };

  _sc->postTask(std::move(task), std::move(callback), std::move(error));
}

namespace {
class RecordHistoryResult : public SynchronizationContext::ResultBase {
public:
  RecordHistoryResult(std::vector<Timerun::HistoricalSeasonGroup> seasons, std::map<int32_t, std::string> seasonNames)
    : seasons(std::move(seasons)), seasonNames(std::move(seasonNames)) {}

  std::vector<Timerun::HistoricalSeasonGroup> seasons;
  std::map<int32_t, std::string> seasonNames;
};
} // namespace

void TimerunV2::recordHistory(const Timerun::RecordHistoryParams &params) {
  const int32_t clientNum = params.clientNum;
  const int32_t page      = params.page;
  const int32_t pageSize  = params.pageSize;
  const std::string func  = __func__;

  auto task = [this, params, page, pageSize]() {
    ensureInitialized();

    auto records = _repository->getHistoricalRecords(params);
    auto seasons = groupHistoricalRecords(std::move(records));

    // paging is applied per run: a partial run match can return several runs,
    // and each run gets its own page
    for (auto &season : seasons) {
      for (auto &run : season.runs) {
        const auto total  = static_cast<int32_t>(run.records.size());
        const auto window = getPageWindow(total, page, pageSize);

        run.numHidden = total - (window.end - window.start);
        run.records.erase(run.records.begin() + window.end, run.records.end());
        run.records.erase(run.records.begin(), run.records.begin() + window.start);
      }
    }

    // resolve season names for the listing
    std::map<int32_t, std::string> seasonNames;
    for (const auto &season : _repository->getSeasons()) {
      seasonNames[season.id] = season.name;
    }

    return std::make_unique<RecordHistoryResult>(std::move(seasons), std::move(seasonNames));
  };

  auto callback = [this, clientNum, page, pageSize,
                   func](const std::unique_ptr<SynchronizationContext::ResultBase> result) {
    const auto *const r = dynamic_cast<RecordHistoryResult *>(result.get());

    if (r == nullptr) {
      _logger->error("%s: internal error: unexpected callback result type (expected RecordHistoryResult)", func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. Please report this bug.", func));
    }

    if (r->seasons.empty()) {
      Printer::console(clientNum, "^7No historical records found matching the given parameters. "
                                  "Ensure the map, run, season, and user ID are valid.\n");
      return;
    }

    const std::string separator = "^g-------------------------------------------------------------\n";
    constexpr int32_t rankWidth = 4;

    std::string msg;

    for (const auto &season : r->seasons) {
      if (season.runs.empty()) {
        continue;
      }

      const auto &map = season.runs.front().map;

      if (season.seasonId == Timerun::DEFAULT_SEASON_ID) {
        msg += StringUtils::format("^2Overall record history for map ^7%s\n", map);
      } else {
        msg += StringUtils::format("^2Record history for map ^7%s ^2on season ^7%s\n", map,
                                   getSeasonName(r->seasonNames, season.seasonId));
      }

      for (const auto &run : season.runs) {
        if (run.records.empty()) {
          continue;
        }

        msg += separator;
        msg += StringUtils::format(" ^2User ID: ^7%i\n ^2Run: ^7%s\n\n", run.records.front().r.userId, run.run);

        msg += StringUtils::format(" ^2%-10s ^g| ^2%*s ^g| ^2%s\n", "Time", rankWidth, "Rank", "Record date");
        msg += separator;

        for (const auto &record : run.records) {
          // 'rank' is 0 when it's null in the database, which happens for
          // records seeded from 'removed_records'
          std::string rank;

          if (record.rank == 0) {
            rank = "N/A";
          } else if (record.removed) {
            // don't colorize removed records, so the whole row stays grey
            rank = "#" + std::to_string(record.rank);
          } else {
            rank = rankToString(record.rank);
          }

          const std::string rowColor = record.removed ? "^z" : "^7";
          const int32_t rankPadding  = StringUtils::countExtraPadding(rank, rankWidth);

          msg +=
            StringUtils::format(" %s%-10s ^g| %s%*s ^g| %s%s\n", rowColor, TimeUtils::millisToString(record.r.time),
                                rowColor, rankPadding, rank, rowColor, record.r.recordDate.toDateTimeString());
        }

        const auto total = static_cast<int32_t>(run.records.size()) + run.numHidden;

        if (total > std::max(pageSize, 1)) {
          const auto window = getPageWindow(total, page, pageSize);

          msg += StringUtils::format("\n ^7Showing ^2%i-%i ^7of ^2%i ^7total records\n", window.start + 1, window.end,
                                     total);
        }

        msg += '\n';
      }
    }

    Printer::console(clientNum, msg);
  };

  auto error = [clientNum](const std::runtime_error &e) {
    Printer::console(clientNum, "%s\n", e.what());
  };

  _sc->postTask(std::move(task), std::move(callback), std::move(error));
}

namespace {
class ListRemovedRecordsResult : public SynchronizationContext::ResultBase {
public:
  ListRemovedRecordsResult(Timerun::RemovedRecordsPage result, std::map<int32_t, std::string> seasonNames)
    : entries(std::move(result.entries)), seasonNames(std::move(seasonNames)), page(result.page),
      numPages(result.numPages) {}

  std::vector<Timerun::RemovedRecordEntry> entries;
  std::map<int32_t, std::string> seasonNames;
  int32_t page{};
  int32_t numPages{};
};
} // namespace

void TimerunV2::listRemovedRecords(const Timerun::ListRemovedRecordsParams &params) {
  const int32_t clientNum = params.clientNum;
  const int32_t callerId  = params.callerId;
  const std::string func  = __func__;

  auto task = [this, params]() {
    ensureInitialized();

    std::map<int32_t, std::string> seasonNames;
    for (const auto &season : _repository->getSeasons()) {
      seasonNames[season.id] = season.name;
    }

    return std::make_unique<ListRemovedRecordsResult>(_repository->getRemovedRecords(params), seasonNames);
  };

  auto callback = [this, clientNum, callerId, func](const std::unique_ptr<SynchronizationContext::ResultBase> result) {
    const auto *const r = dynamic_cast<ListRemovedRecordsResult *>(result.get());

    if (r == nullptr) {
      _logger->error("%s: internal error: unexpected callback result type (expected ListRemovedRecordsResult)", func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. Please report this bug.", func));
    }

    if (r->entries.empty()) {
      Printer::console(clientNum,
                       "^7No removed records found matching the given parameters. Check the filters and try again.\n");
      return;
    }

    // 94 chars
    constexpr char divider[] =
      "^g----------------------------------------------------------------------------------------------\n";

    static constexpr int32_t MRT_PAD = 50;
    // user ID padding + 3 extra for divider
    static constexpr int32_t REASON_PAD = MRT_PAD + 10 + 3;

    const std::string header = StringUtils::format(" ^2%-4s ^g| ^2%-10s ^g| ^2%-50s ^g| ^2%s\n"
                                                   "      ^g| ^2%-10s ^g| ^2%-50s ^g| ^2%s\n"
                                                   "      ^g| ^2%s\n",
                                                   "ID", "User", "Map/Run - Time", "Record date", "Removed by",
                                                   "Season(s)", "Removed at", "Reason");

    const std::string line1 = " ^7%-4i ^g| ^7%-*s ^g| ^7%-*s ^g| ^7%s\n";
    const std::string line2 = "      ^g| ^7%-*s ^g| ^7%-*s ^g| ^7%s\n";
    const std::string line3 = "      ^g| ^7%-*s\n";

    std::string message  = StringUtils::format("Listing removed timerun records (^3* ^7= you)\n"
                                               "Showing page ^3%i ^7of ^3%i\n\n",
                                               r->page, r->numPages);
    message             += header + divider;

    for (const auto &entry : r->entries) {
      // every record in the entry is the same completion - they differ only in 'season_id',
      // so the first one can be used to grab all the common data of a single entry
      const auto &base = entry.records[0];

      // combine the season names across the entry - no-op in case we're querying by season
      auto seasonStrings = Container::map(entry.records, [&r](const Timerun::RemovedRecord &dr) {
        return getSeasonName(r->seasonNames, dr.record.seasonId);
      });

      const std::string seasons = StringUtils::join(seasonStrings, ", ");

      // every other field name can be taken from the base record
      const std::string mrt = StringUtils::format("%s/%s ^7- %s", StringUtils::sanitize(base.record.map),
                                                  base.record.run, TimeUtils::millisToString(base.record.time));
      // TODO: this should maybe get similar treatment to the 'deleted_by' entry some day,
      // since the reason may vary between entries, but this is such a niche situation that I won't bother now.
      // Querying for season will show the reason for a given entry properly, if needed.
      const std::string reason = StringUtils::sanitize(base.reason.value_or("-"));
      std::string userId       = std::to_string(base.record.userId);

      if (base.record.userId == callerId) {
        userId += "^3*";
      }

      // an entry can hold copies removed by different users (e.g. the player removed some seasons,
      // an admin removed others) - show 'mixed' instead of a single ID, and mark it with '*' if the caller
      // is one of the removers, so they know they can still restore the records they removed themselves
      const bool mixedRemovedBy =
        std::any_of(entry.records.begin(), entry.records.end(), [&base](const Timerun::RemovedRecord &dr) {
          return dr.removedBy != base.removedBy;
        });

      const bool callerIsRemover =
        std::any_of(entry.records.begin(), entry.records.end(), [callerId](const Timerun::RemovedRecord &dr) {
          return dr.removedBy == callerId;
        });

      std::string removedById = mixedRemovedBy ? "Mixed" : std::to_string(base.removedBy);

      if (callerIsRemover) {
        removedById += "^3*";
      }

      const int32_t userIdPad      = StringUtils::countExtraPadding(userId, 10);
      const int32_t removedByIdPad = StringUtils::countExtraPadding(removedById, 10);

      message += StringUtils::format(line1, base.id, userIdPad, userId, StringUtils::countExtraPadding(mrt, MRT_PAD),
                                     mrt, base.record.recordDate.toDateTimeString());
      message +=
        StringUtils::format(line2, removedByIdPad, removedById, StringUtils::countExtraPadding(seasons, MRT_PAD),
                            seasons, base.removedAt.toDateTimeString());
      message += StringUtils::format(line3, StringUtils::countExtraPadding(reason, REASON_PAD), reason);
      message += divider;
    }

    Printer::console(clientNum, message + "\n");
  };

  auto error = [clientNum](const std::runtime_error &e) {
    Printer::console(clientNum, "%s\n", e.what());
  };

  _sc->postTask(std::move(task), std::move(callback), std::move(error));
}

namespace {
class RemoveRecordResult : public SynchronizationContext::ResultBase {
public:
  RemoveRecordResult(std::vector<Timerun::Record> removedRecords, std::map<int32_t, std::string> seasonNames,
                     Timerun::SegmentCacheSnapshot segmentCaches)
    : removedRecords(std::move(removedRecords)), seasonNames(std::move(seasonNames)),
      segmentCaches(std::move(segmentCaches)) {}

  std::vector<Timerun::Record> removedRecords;
  std::map<int32_t, std::string> seasonNames;
  Timerun::SegmentCacheSnapshot segmentCaches;
};
} // namespace

void TimerunV2::removeRecord(const Timerun::RemoveRecordParams &params) {
  const int32_t clientNum      = params.clientNum;
  const std::string callerName = (g_entities + clientNum)->client->pers.netname;
  const std::string func       = __func__;
  const bool isSelfRemoval     = params.removedBy == params.userId;

  auto task = [this, params]() {
    ensureInitialized();

    const auto removedAt = TimeUtils::getCurrentTime(false);
    auto removedRecords  = _repository->removeRecord(params, removedAt);

    // resolve season names for the confirmation output
    std::map<int32_t, std::string> seasonNames;
    for (const auto &season : _repository->getSeasons()) {
      seasonNames[season.id] = season.name;
    }

    // re-read the segment caches rather than trying to patch them, since the removal can cascade across seasons
    auto segmentCaches = readSegmentCaches(removedRecords.empty() ? "" : removedRecords.front().map, params.userId);

    return std::make_unique<RemoveRecordResult>(std::move(removedRecords), std::move(seasonNames),
                                                std::move(segmentCaches));
  };

  auto callback = [this, callerName, isSelfRemoval, func,
                   params](const std::unique_ptr<SynchronizationContext::ResultBase> result) {
    const auto *const r = dynamic_cast<RemoveRecordResult *>(result.get());

    if (r == nullptr) {
      _logger->error("%s: internal error: unexpected callback result type (expected RemoveRecordResult)", func);
      throw std::runtime_error(StringUtils::format("%s: internal error: failed to process the task result. "
                                                   "The record may still have been removed. Please report this bug.",
                                                   func));
    }

    // Update the loaded records for the player who's record was removed,
    // if the record was removed from the current map.
    // If the record is not from this map, see if they are connected,
    // so we can notify them about the removal anyway.

    auto *const player = findPlayerByUserId(params.userId);

    // record is not from this map, no need to purge cache
    if (player != nullptr && !r->removedRecords.empty() &&
        StringUtils::iEqual(r->removedRecords.front().map, _currentMap)) {
      const auto isRemoved = [&r](const Timerun::Record &cached) {
        return std::any_of(r->removedRecords.begin(), r->removedRecords.end(), [&](const Timerun::Record &removed) {
          return cached.isSameRunAs(&removed);
        });
      };

      player->records.erase(std::remove_if(player->records.begin(), player->records.end(), isRemoved),
                            player->records.end());
    }

    _logger->info("Record removed: %s for run '%s' on map '%s' (user ID %i) removed by user ID %i%s",
                  StringUtils::getPluralizedString(r->removedRecords.size(), "record"), params.run, params.map,
                  params.userId, params.removedBy,
                  params.reason.has_value() ? StringUtils::format(", reason: %s", params.reason.value()) : "");

    const auto numRemovedRecords = static_cast<int32_t>(r->removedRecords.size());

    // chat summary for the caller
    std::string chatMsg = StringUtils::format(
      "^3remove-record: ^7removed ^3%i ^7record%s%s^7, see console for details", numRemovedRecords,
      numRemovedRecords == 1 ? "" : "s", isSelfRemoval ? "" : StringUtils::format(" from user ^3%i", params.userId));

    Printer::chat(params.clientNum, chatMsg);

    // list out the removed records in console
    std::string consoleMsg =
      StringUtils::format("The following record%s removed%s^7:\n", numRemovedRecords == 1 ? " was" : "s were",
                          isSelfRemoval ? "" : " by you");
    consoleMsg += "^g------------------------------------------------------------\n";

    // because we can only target a specific record on a single map,
    // the only difference between the records is the season name,
    // so we just need to get those
    std::vector<std::string> seasonNames;
    seasonNames.reserve(numRemovedRecords);

    for (const auto &record : r->removedRecords) {
      const auto seasonIt = r->seasonNames.find(record.seasonId);
      seasonNames.emplace_back(seasonIt != r->seasonNames.end() ? seasonIt->second : std::to_string(record.seasonId));
    }

    const std::string details =
      StringUtils::format(" ^2Map: ^7%s\n"
                          " ^2Run: ^7%s\n"
                          " ^2Time: ^7%s\n"
                          " ^2Season%s: ^7%s\n"
                          " ^2Record date: ^7%s\n\n",
                          r->removedRecords[0].map, r->removedRecords[0].run,
                          TimeUtils::millisToString(r->removedRecords[0].time), numRemovedRecords == 1 ? "" : "s",
                          StringUtils::join(seasonNames, ", "), r->removedRecords[0].recordDate.toDateTimeString());

    Printer::console(params.clientNum, consoleMsg + details);

    const auto targetClientNum = applySegmentCaches(r->segmentCaches, params.userId);

    // notify the target if an admin removed their record
    if (!isSelfRemoval && targetClientNum.has_value()) {
      std::string targetMsg = StringUtils::format(
        "^3remove-record: ^7an administrator has removed ^3%i ^7of your timerun records, see console for details",
        numRemovedRecords);

      // let them know why we removed the records
      if (params.reason.has_value()) {
        targetMsg += StringUtils::format(". Reason: %s", params.reason.value());
      }

      Printer::chat(targetClientNum.value(), targetMsg);

      // let the target also know the details of the removed records
      consoleMsg = StringUtils::format("The following record%s removed by %s^7:\n",
                                       numRemovedRecords == 1 ? " was" : "s were", callerName);

      consoleMsg += "^g------------------------------------------------------------\n";
      Printer::console(targetClientNum.value(), consoleMsg + details);
    }

    clearOverriddenCheckpoints(r->removedRecords);
  };

  auto error = [clientNum](const std::runtime_error &e) {
    Printer::console(clientNum, "%s\n", e.what());
  };

  _sc->postTask(std::move(task), std::move(callback), std::move(error));
}

namespace {
class RestoreRecordResult : public SynchronizationContext::ResultBase {
public:
  RestoreRecordResult(Timerun::RestoreRecordResult result, std::map<int32_t, std::string> seasonNames,
                      Timerun::SegmentCacheSnapshot segmentCaches)
    : result(std::move(result)), seasonNames(std::move(seasonNames)), segmentCaches(std::move(segmentCaches)) {}

  Timerun::RestoreRecordResult result;
  std::map<int32_t, std::string> seasonNames;
  Timerun::SegmentCacheSnapshot segmentCaches;
};
} // namespace

void TimerunV2::restoreRecord(const Timerun::RestoreRecordParams &params) {
  const int32_t clientNum = params.clientNum;
  const int32_t callerId  = params.callerId;
  const std::string func  = __func__;

  auto task = [this, params]() {
    ensureInitialized();

    const auto restoredAt = TimeUtils::getCurrentTime(false);

    std::map<int32_t, std::string> seasonNames;
    for (const auto &season : _repository->getSeasons()) {
      seasonNames[season.id] = season.name;
    }

    auto restoreResult = _repository->restoreRecord(params, restoredAt);

    // re-read the segment caches rather than trying to patch them
    Timerun::SegmentCacheSnapshot segmentCaches;

    if (!restoreResult.restored.empty()) {
      const auto &restored = restoreResult.restored.front();
      segmentCaches        = readSegmentCaches(restored.map, restored.userId);
    }

    return std::make_unique<RestoreRecordResult>(std::move(restoreResult), std::move(seasonNames),
                                                 std::move(segmentCaches));
  };

  auto callback = [this, clientNum, callerId, func](const std::unique_ptr<SynchronizationContext::ResultBase> result) {
    const auto *const r = dynamic_cast<RestoreRecordResult *>(result.get());

    if (r == nullptr) {
      _logger->error("%s: internal error: unexpected callback result type (expected RestoreRecordResult)", func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. "
                            "Records may still have been restored or swapped. Please report this bug.",
                            func));
    }

    // any conflict will result in no changes to the database, so just print an error and exit
    if (!r->result.conflicts.empty()) {
      Printer::chat(clientNum,
                    "^3restore-record: ^7conflicts found while trying to restore the record%s, see console for details",
                    r->result.numTargeted == 1 ? "" : "s");
      Printer::console(clientNum, buildRestoreRecordConflictMessage(r->result.conflicts, r->seasonNames));
      return;
    }

    // repository throws an error if nothing can be restored,
    // so if we reached this point, we should have successfully restored something
    assert(!r->result.restored.empty());

    const int32_t targetId = r->result.restored[0].userId;
    // because we target a single record, the ID is always the same between them
    const bool isSelfRestore = targetId == callerId;

    Printer::chat(clientNum,
                  "^3restore-record: ^7restored ^3%i ^7of ^3%i ^7requested records%s, see console for details",
                  static_cast<int32_t>(r->result.restored.size()), r->result.numTargeted,
                  isSelfRestore ? "" : StringUtils::format(" for user ^3'%i'^7", targetId));

    const std::string consoleMsg =
      buildRestoreRecordSummary(r->result.restored, r->result.swapped, r->result.skipped, r->seasonNames);
    Printer::console(clientNum, consoleMsg);

    // update the loaded records for the player whose record was restored,
    // if the record is from the current map
    const auto targetClientNum = applySegmentCaches(r->segmentCaches, targetId);

    auto *const player = findPlayerByUserId(targetId);

    if (player != nullptr && StringUtils::iEqual(r->result.restored[0].map, _currentMap)) {
      for (const auto &restored : r->result.restored) {
        const auto it =
          std::find_if(player->records.begin(), player->records.end(), [&restored](const Timerun::Record &cached) {
            return cached.isSameRunAs(&restored);
          });

        if (it != player->records.end()) {
          *it = restored;
        } else {
          player->records.push_back(restored);
        }
      }
    }

    // notify the target about the restoration if they are connected
    if (!isSelfRestore && targetClientNum.has_value()) {
      Printer::chat(
        targetClientNum.value(),
        "^3restore-record: ^7an administrator has restored ^3%i ^7of your timerun records, see console for details",
        static_cast<int32_t>(r->result.restored.size()));
      Printer::console(targetClientNum.value(), consoleMsg);
    }

    clearOverriddenCheckpoints(r->result.restored);
  };

  auto error = [clientNum](const std::runtime_error &e) {
    Printer::console(clientNum, "%s\n", e.what());
  };

  _sc->postTask(std::move(task), std::move(callback), std::move(error));
}

// ============================================================================
//
// CHECKPOINTS
//
// ============================================================================

namespace {
class ListCheckpointsResult : public SynchronizationContext::ResultBase {
public:
  ListCheckpointsResult(std::vector<Timerun::Checkpoints> checkpoints, std::vector<Timerun::Season> seasons)
    : checkpoints(std::move(checkpoints)), seasons(std::move(seasons)) {}

  std::vector<Timerun::Checkpoints> checkpoints;
  std::vector<Timerun::Season> seasons;
};
} // namespace

void TimerunV2::listCheckpoints(const Timerun::ListCheckpointsParams &params) {
  const int32_t clientNum = params.clientNum;
  const int32_t rank      = params.rank;
  const std::string func  = __func__;

  auto task = [this, params]() {
    ensureInitialized();

    const auto checkpoints = _repository->getCheckpoints(params);
    const auto seasons     = _repository->getSeasonsForName(params.season.value(), false);
    return std::make_unique<ListCheckpointsResult>(checkpoints, seasons);
  };

  auto callback = [this, clientNum, rank, func](const auto results) {
    const auto *const r = dynamic_cast<ListCheckpointsResult *>(results.get());

    if (r == nullptr) {
      _logger->error("%s: internal error: unexpected callback result type (expected ListCheckpointsResult)", func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. Please report this bug.", func));
    }

    // ensure we have at least some valid checkpoint times
    bool anyValid = false;

    for (const auto &cp : r->checkpoints) {
      if (cp.checkpoints[0] != TIMERUN_CHECKPOINT_NOT_SET) {
        anyValid = true;
        break;
      }
    }

    if (!anyValid || r->checkpoints.empty()) {
      Printer::console(clientNum, "No checkpoints available.\n");
      return;
    }

    std::map<int32_t, Timerun::Season> seasonIdToName;

    for (const auto &s : r->seasons) {
      seasonIdToName[s.id] = s;
    }

    for (const auto &data : r->checkpoints) {
      // Don't print a result if it has no checkpoint times.
      // We potentially get multiple results back (e.g. partial match on multiple runs/seasons),
      // and it's possible that some of them have no checkpoint times.
      if (data.checkpoints[0] == TIMERUN_CHECKPOINT_NOT_SET) {
        continue;
      }

      const auto seasonIt = seasonIdToName.find(data.seasonID);

      // This can only ever happen in cases where a server owner goes and manually deletes
      // a season from the database, without also deleting the records associated with it.
      // If a season is deleted with '!delete-season' command, all the records associated
      // with that season area also deleted, so this should never happen.
      if (seasonIt == seasonIdToName.cend()) {
        Printer::console(clientNum,
                         "Malformed data received from the timerun database. "
                         "Please inform the server owner, more information is available in the server logs.\n");
        _logger->error(
          "Record on map %s, run %s by player %s with time %i contains invalid season ID '%i'. "
          "The database might have been manually modified, or is corrupted. "
          "If you have manually deleted a season on purpose from the database instead of using !delete-season command, "
          "please delete all records associated with the invalid season ID as well. "
          "If the database is intact and hasn't been modified by hand, please report this error to the developers.",
          data.map, data.run, data.playerName, data.runTime, data.seasonID);
        continue;
      }

      const Timerun::Season season = seasonIt->second;
      std::string s                = "\n";

      if (data.seasonID == Timerun::DEFAULT_SEASON_ID) {
        s += StringUtils::format("^2Checkpoint times for map ^7%s\n", data.map);
      } else {
        s += StringUtils::format("^2Checkpoint times on season ^7%s ^2for map ^7%s\n", season.name, data.map);
      }

      s += "^g-------------------------------------------------------------\n";
      s += StringUtils::format(" ^2Run: ^7%s\n ^2Player: ^7%s\n ^2Time: ^7%s (%s^7)\n\n", data.run, data.playerName,
                               TimeUtils::millisToString(data.runTime), rankToString(rank));

      for (size_t i = 0; i < data.checkpoints.size(); i++) {
        if (data.checkpoints[i] == TIMERUN_CHECKPOINT_NOT_SET) {
          break;
        }

        s += StringUtils::format(" ^g%2i. ^7%s", static_cast<int32_t>(i + 1),
                                 TimeUtils::millisToString(data.checkpoints[i]));

        // from 2nd checkpoint onwards, display the absolute time difference between checkpoints
        if (i > 0) {
          s += StringUtils::format(" ^z(%s)", TimeUtils::millisToString(data.checkpoints[i] - data.checkpoints[i - 1]));
        }

        s += '\n';
      }

      Printer::console(clientNum, s);
    }
  };

  auto error = [clientNum](const std::runtime_error &e) {
    Printer::console(clientNum, "%s\n", e.what());
  };

  _sc->postTask(std::move(task), std::move(callback), std::move(error));
}

namespace {
class CompareCheckpointsResult : public SynchronizationContext::ResultBase {
public:
  CompareCheckpointsResult(std::vector<Timerun::Checkpoints> baseCheckpoints,
                           std::vector<Timerun::Checkpoints> cmpCheckpoints, std::vector<Timerun::Season> seasons)
    : baseCheckpoints(std::move(baseCheckpoints)), cmpCheckpoints(std::move(cmpCheckpoints)),
      seasons(std::move(seasons)) {}

  std::vector<Timerun::Checkpoints> baseCheckpoints;
  std::vector<Timerun::Checkpoints> cmpCheckpoints;
  std::vector<Timerun::Season> seasons;
};
} // namespace

void TimerunV2::compareCheckpoints(const Timerun::CompareCheckpointsParams &params) {
  const int32_t clientNum = params.clientNum;
  const int32_t baseRank  = params.rankBase;
  const int32_t cmpRank   = params.rankCmp;
  const std::string func  = __func__;

  auto task = [this, params]() {
    ensureInitialized();

    // we can grab all the data we need for the comparison by using the same
    // query as 'listcheckpoints' uses, and just make sure the data matches
    const auto baseCheckpoints = _repository->getCheckpoints(
      {params.clientNum, params.season, params.map, params.run, params.rankBase, params.exactMap});
    const auto cmpCheckpoints = _repository->getCheckpoints(
      {params.clientNum, params.season, params.map, params.run, params.rankCmp, params.exactMap});

    const auto seasons = _repository->getSeasons();

    return std::make_unique<CompareCheckpointsResult>(baseCheckpoints, cmpCheckpoints, seasons);
  };

  auto callback = [this, clientNum, baseRank, cmpRank, func](const auto results) {
    const auto *const r = dynamic_cast<CompareCheckpointsResult *>(results.get());

    if (r == nullptr) {
      _logger->error("%s: internal error: unexpected callback result type (expected CompareCheckpointsResult)", func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. Please report this bug.", func));
    }

    if (r->baseCheckpoints.empty()) {
      Printer::console(clientNum, "No valid checkpoint times found for the base record.\n");
      return;
    }

    if (r->cmpCheckpoints.empty()) {
      Printer::console(clientNum, "No valid checkpoint times found for the comparison record.\n");
      return;
    }

    // build a comparable dataset - a pair will contain the checkpoints
    // from a run with same season/map/run, where both have checkpoints
    const auto processedCheckpoints = getCheckpointsForComparison(r->baseCheckpoints, r->cmpCheckpoints);

    if (processedCheckpoints.empty()) {
      Printer::console(
        clientNum,
        "The selected records have no matching season, map, and run, so their checkpoint times cannot be compared.\n");
      return;
    }

    std::map<int32_t, Timerun::Season> seasonIdToName;

    for (const auto &s : r->seasons) {
      seasonIdToName[s.id] = s;
    }

    for (const auto &[base, cmp] : processedCheckpoints) {
      const auto seasonIt = seasonIdToName.find(base.seasonID);

      // should not happen, see 'listCheckpoints()' for more info
      if (seasonIt == seasonIdToName.cend()) {
        Printer::console(clientNum,
                         "Malformed data received from the timerun database. "
                         "Please inform the server owner, more information is available in the server logs.\n");
        _logger->error(
          "Record on map %s, run %s by player %s with time %i contains invalid season ID '%i'. "
          "The database might have been manually modified, or is corrupted. "
          "If you have manually deleted a season on purpose from the database instead of using !delete-season command, "
          "please delete all records associated with the invalid season ID as well. "
          "If the database is intact and hasn't been modified by hand, please report this error to the developers.",
          base.map, base.run, base.playerName, base.runTime, base.seasonID);
        continue;
      }

      const Timerun::Season season = seasonIt->second;
      std::string s                = "\n";

      if (base.seasonID == Timerun::DEFAULT_SEASON_ID) {
        s += StringUtils::format("^2Comparing checkpoints for map ^7%s\n", base.map);
      } else {
        s += StringUtils::format("^2Comparing checkpoints on season ^7%s ^2for map ^7%s\n", season.name, base.map);
      }

      s += "^g-------------------------------------------------------------"
           "\n";
      s += StringUtils::format(" ^2Run: ^7%s\n\n", base.run);

      // minimum column width
      constexpr int32_t BASE_MIN_PADDING = 24;

      std::string tmpName;
      tmpName.insert(0, MAX_NETNAME, 'A');

      const std::string baseHeader = StringUtils::format("^7%s ^7(%s^7)", base.playerName, rankToString(baseRank));
      const std::string cmpHeader  = StringUtils::format("^7%s ^7(%s^7)", cmp.playerName, rankToString(cmpRank));

      const int32_t baseWidth =
        std::max(static_cast<int32_t>(StringUtils::sanitize(baseHeader).length()), BASE_MIN_PADDING);
      const int32_t cmpWidth =
        std::max(static_cast<int32_t>(StringUtils::sanitize(cmpHeader).length()), BASE_MIN_PADDING);

      const int32_t basePadding = StringUtils::countExtraPadding(baseHeader, baseWidth);

      s += StringUtils::format("     %-*s ^g| ^7%s\n", basePadding, baseHeader, cmpHeader);

      s += "     ^g";
      s.insert(s.length(), baseWidth + 1, '-');
      s += '|';
      s.insert(s.length(), cmpWidth + 1, '-');
      s += '\n';

      for (size_t i = 0; i < base.checkpoints.size(); i++) {
        // if both records have no time set, we've reached max checkpoints
        if (base.checkpoints[i] == TIMERUN_CHECKPOINT_NOT_SET && cmp.checkpoints[i] == TIMERUN_CHECKPOINT_NOT_SET) {
          break;
        }

        s += StringUtils::format(" ^g%2i. ", i + 1);

        // because checkpoints aren't mandatory, runs might have different
        // number of checkpoints, so ensure we only display valid times
        const std::string baseTime =
          base.checkpoints[i] != TIMERUN_CHECKPOINT_NOT_SET ? TimeUtils::millisToString(base.checkpoints[i]) : "^z-";
        const std::string cmpTime =
          cmp.checkpoints[i] != TIMERUN_CHECKPOINT_NOT_SET ? TimeUtils::millisToString(cmp.checkpoints[i]) : "^z-";

        // the minimum width for a column is wide enough that the checkpoint times
        // are never going to be wider than that, so we don't need to compare against the current column width
        const size_t baseTimePadding = StringUtils::countExtraPadding(baseTime, baseWidth);

        s += StringUtils::format("^7%-*s ^g| ^7%s", baseTimePadding, baseTime, cmpTime);

        // only display diff if both times are valid
        if (base.checkpoints[i] != TIMERUN_CHECKPOINT_NOT_SET && cmp.checkpoints[i] != TIMERUN_CHECKPOINT_NOT_SET) {
          s += StringUtils::format(" (%s^7)", TimeUtils::diffToString(cmp.checkpoints[i], base.checkpoints[i]));
        }

        s += '\n';
      }

      s += "     ^g";
      s.insert(s.length(), baseWidth + 1, '-');
      s += '|';
      s.insert(s.length(), cmpWidth + 1, '-');
      s += '\n';

      const std::string baseRunTime = TimeUtils::millisToString(base.runTime);
      const int32_t baseRunTimeWidth =
        std::max(static_cast<int32_t>(StringUtils::sanitize(baseRunTime).length()), baseWidth);
      const int32_t baseRunTimePadding = StringUtils::countExtraPadding(baseRunTime, baseRunTimeWidth);

      s +=
        StringUtils::format("     ^7%-*s ^g| ^7%s (%s^7)\n", baseRunTimePadding, baseRunTime,
                            TimeUtils::millisToString(cmp.runTime), TimeUtils::diffToString(cmp.runTime, base.runTime));

      Printer::console(clientNum, s);
    }
  };

  auto error = [clientNum](const std::runtime_error &e) {
    Printer::console(clientNum, "%s\n", e.what());
  };

  _sc->postTask(std::move(task), std::move(callback), std::move(error));
}

namespace {
constexpr int32_t CLEAR_CHECKPOINTS_RANK = -1;

class LoadCheckpointsResult : public SynchronizationContext::ResultBase {
public:
  enum class Status {
    LOADED,
    CLEARED,
    NOT_LOADED,
  };

  LoadCheckpointsResult(Status status, std::string message, std::optional<std::string> matchedRun = std::nullopt,
                        std::optional<std::vector<int32_t>> checkpoints = std::nullopt)
    : status(status), message(std::move(message)), matchedRun(std::move(matchedRun)),
      checkpoints(std::move(checkpoints)) {}

  Status status;
  // user-facing reason when status is 'NOT_LOADED'
  std::string message;
  std::optional<std::string> matchedRun;
  std::optional<std::vector<int32_t>> checkpoints;
};
} // namespace

void TimerunV2::loadCheckpoints(int clientNum, const std::string &mapName, const std::string &runName, int rank) {
  const std::string func = __func__;

  auto task = [this, mapName, runName, rank]() {
    ensureInitialized();

    std::string matchedRun;
    const std::string sanitizedRunName = StringUtils::sanitize(runName, true);
    std::string message;
    int matchedCount       = 0;
    const auto matchedRuns = _repository->getRunsForName(mapName, runName, false, true);
    auto it                = std::find(matchedRuns.cbegin(), matchedRuns.cend(), sanitizedRunName);

    if (it != matchedRuns.cend()) {
      matchedRun = *it;
    } else {
      // exact match not found, try partial match with sanitized name
      for (const auto &run : matchedRuns) {
        if (run.find(sanitizedRunName) != std::string::npos) {
          matchedCount++;
          matchedRun = run;
        }
      }
    }

    if (matchedCount > 1) {
      const int runsPerRow = 3;
      int runsOnCurrentRow = 0;
      message              = StringUtils::format("Multiple runs match ^3'%s'^7. Did you mean one of these?\n", runName);

      for (const auto &matches : matchedRuns) {
        ++runsOnCurrentRow;

        if (runsOnCurrentRow > runsPerRow) {
          runsOnCurrentRow  = 1;
          message          += StringUtils::format("\n%-16s", StringUtils::sanitize(matches, false));
        } else {
          message += StringUtils::format("%-16s", StringUtils::sanitize(matches, false));
        }
      }

      return std::make_unique<LoadCheckpointsResult>(LoadCheckpointsResult::Status::NOT_LOADED, std::move(message));
    }

    if (matchedRun.empty()) {
      return std::make_unique<LoadCheckpointsResult>(
        LoadCheckpointsResult::Status::NOT_LOADED,
        StringUtils::format("No run found matching ^3'%s'^7 on map ^3'%s'^7. "
                            "Use ^3'records' ^7command to list runs on this map.",
                            runName, mapName));
    }

    if (rank == CLEAR_CHECKPOINTS_RANK) {
      return std::make_unique<LoadCheckpointsResult>(LoadCheckpointsResult::Status::CLEARED, "", matchedRun);
    }

    const auto record = _repository->getRecord(mapName, matchedRun, rank);

    if (!record.has_value()) {
      return std::make_unique<LoadCheckpointsResult>(
        LoadCheckpointsResult::Status::NOT_LOADED,
        StringUtils::format("No record found for rank ^3'%d'^7 on run ^3'%s'^7 on map ^3'%s'^7. "
                            "Check ^3'records' ^7for available ranks.",
                            rank, matchedRun, mapName));
    }

    if (record.value().checkpoints.empty() || record.value().checkpoints[0] == TIMERUN_CHECKPOINT_NOT_SET) {
      return std::make_unique<LoadCheckpointsResult>(
        LoadCheckpointsResult::Status::NOT_LOADED,
        StringUtils::format("The record at rank ^3'%i'^7 on run ^3'%s'^7 has no recorded checkpoints. "
                            "Try loading checkpoints from a different rank.",
                            rank, matchedRun));
    }

    return std::make_unique<LoadCheckpointsResult>(LoadCheckpointsResult::Status::LOADED, "", matchedRun,
                                                   record.value().checkpoints);
  };

  auto callback = [this, clientNum, rank, func](const auto r) {
    auto *const result = dynamic_cast<LoadCheckpointsResult *>(r.get());

    if (result == nullptr) {
      _logger->error("%s: internal error: unexpected callback result type (expected LoadCheckpointsResult)", func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. Please report this bug.", func));
    }

    if (result->status == LoadCheckpointsResult::Status::NOT_LOADED) {
      Printer::console(clientNum, result->message + "\n");
      return;
    }

    // the client may have disconnected while the task was running
    auto *const player = _players[clientNum].get();

    if (!player) {
      return;
    }

    // if we are clearing or loading checkpoints, 'matchedRun' must always be valid
    assert(result->matchedRun.has_value());
    const auto &runName = result->matchedRun.value();

    if (result->status == LoadCheckpointsResult::Status::CLEARED) {
      player->overriddenCheckpoints.erase(result->matchedRun.value());
      Printer::console(
        clientNum, StringUtils::format("^7Cleared loaded checkpoints for run ^3'%s'^7.\n", result->matchedRun.value()));
      return;
    }

    // if we are loading checkpoints, 'checkpoints' must always be valid
    assert(result->checkpoints.has_value());
    const auto &checkpoints = result->checkpoints.value();

    player->overriddenCheckpoints[runName] = {};

    auto checkpointsToCopy = std::min(checkpoints.size(), player->overriddenCheckpoints[runName].size());

    std::copy_n(begin(checkpoints), checkpointsToCopy, begin(player->overriddenCheckpoints[runName]));

    Printer::console(clientNum, StringUtils::format(
                                  "^7Loaded checkpoints for run ^3'%s'^7 from rank ^3'%d'^7 record.\n", runName, rank));

    if (player->running) {
      Printer::console(clientNum, "^7You need to restart the run for the changes to take effect.\n");
    }
  };

  auto error = [clientNum](const std::runtime_error &e) {
    Printer::console(clientNum, "%s\n", e.what());
  };

  _sc->postTask(std::move(task), std::move(callback), std::move(error));
}

// ============================================================================
//
// SEGMENTS
//
// ============================================================================

namespace {
class PrintBestSegmentsResult : public SynchronizationContext::ResultBase {
public:
  PrintBestSegmentsResult(std::vector<Timerun::BestSegmentDetails> segments, std::vector<Timerun::Season> seasons)
    : segments(std::move(segments)), seasons(std::move(seasons)) {}

  std::vector<Timerun::BestSegmentDetails> segments;
  std::vector<Timerun::Season> seasons;
};
} // namespace

void TimerunV2::printBestSegments(const Timerun::BestSegmentsParams &params) {
  const int32_t clientNum = params.clientNum;
  const std::string func  = __func__;
  const bool global       = params.global;
  const int32_t userId    = params.userId;

  auto task = [this, params]() {
    ensureInitialized();

    auto segments = _repository->getBestSegmentDetails(params);
    auto seasons  = _repository->getSeasonsForName(params.season, false);

    return std::make_unique<PrintBestSegmentsResult>(std::move(segments), std::move(seasons));
  };

  auto callback = [this, func, clientNum, global,
                   userId](const std::unique_ptr<SynchronizationContext::ResultBase> result) {
    const auto *const r = dynamic_cast<PrintBestSegmentsResult *>(result.get());

    if (r == nullptr) {
      _logger->error("%s: internal error: unexpected callback result type (expected PrintBestSegmentsResult)", func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. Please report this bug.", func));
    }

    if (r->segments.empty()) {
      Printer::console(clientNum, "^7No best segments found matching the given parameters.\n");
      return;
    }

    const std::string &map = r->segments.front().map;
    const std::string &run = r->segments.front().run;

    constexpr int32_t PLAYER_MAX_CHARS = 32;
    constexpr int32_t RANK_WIDTH       = 4;
    constexpr const char *SEPARATOR    = "^g----------------------------------------------------------------"
                                         "------------------------\n";

    std::string tableHeader;
    std::string rowFmtStr;

    if (global) {
      tableHeader = StringUtils::format(" ^2Segment ^g| ^2%-9s ^g| ^2%-7s ^g| ^2%-*s ^g| ^2Date\n%s", "Time", "User ID",
                                        PLAYER_MAX_CHARS, "Player", SEPARATOR);
      rowFmtStr   = " ^7%7i ^g| ^7%s ^g| ^7%-7i ^g| ^7%-*s ^g| ^7%s\n";
    } else {
      tableHeader = StringUtils::format(" ^2Segment ^g| ^2%-9s ^g| ^2Rank ^g| ^2Date\n%s", "Time", SEPARATOR);
      rowFmtStr   = " ^7%7i ^g| ^7%s ^g| %*s ^g| ^7%s\n";
    }

    std::map<int32_t, std::string> seasonNames;

    for (const auto &season : r->seasons) {
      seasonNames[season.id] = season.name;
    }

    std::map<int32_t, int32_t> seasonTotals;

    for (const auto &seg : r->segments) {
      seasonTotals[seg.seasonId] += seg.time;
    }

    int32_t currentSeason = -1;
    std::string msg;

    for (const auto &seg : r->segments) {
      const std::string &seasonName = getSeasonName(seasonNames, seg.seasonId);

      if (seg.seasonId != currentSeason) {
        // end of season, end of rows - add an extra newline
        if (currentSeason != -1) {
          msg += '\n';
        }

        currentSeason = seg.seasonId;

        if (currentSeason == Timerun::DEFAULT_SEASON_ID) {
          msg += StringUtils::format("^2Overall best segments for map ^7%s\n", map);
        } else {
          msg += StringUtils::format("^2Best segments for map ^7%s ^2on season ^7%s\n", map, seasonName);
        }

        msg += SEPARATOR;

        if (global) {
          msg += StringUtils::format(" ^2Run: ^7%s\n ^2Sum of bests: ^7%s\n\n", run,
                                     TimeUtils::millisToString(seasonTotals[seg.seasonId]));
        } else {
          msg += StringUtils::format(" ^2User ID: ^7%i\n ^2Run: ^7%s\n ^2Sum of bests: ^7%s\n\n", userId, run,
                                     TimeUtils::millisToString(seasonTotals[seg.seasonId]));
        }

        msg += tableHeader;
      }

      if (global) {
        const std::string name = (seg.userId == userId) ? seg.playerName + " ^g(You)" : seg.playerName;

        msg += StringUtils::format(rowFmtStr, seg.segment, TimeUtils::millisToString(seg.time), seg.userId,
                                   StringUtils::countExtraPadding(name, PLAYER_MAX_CHARS), name,
                                   seg.recordDate.toDateTimeString());
      } else {
        const std::string rank = rankToString(seg.rank);

        msg += StringUtils::format(rowFmtStr, seg.segment, TimeUtils::millisToString(seg.time),
                                   StringUtils::countExtraPadding(rank, RANK_WIDTH), rank,
                                   seg.recordDate.toDateTimeString());
      }
    }

    msg += '\n';
    Printer::console(clientNum, msg);
  };

  auto error = [clientNum](const std::runtime_error &e) {
    Printer::console(clientNum, "%s\n", e.what());
  };

  _sc->postTask(std::move(task), std::move(callback), std::move(error));
}

namespace {
class BestSegmentHistoryListingResult : public SynchronizationContext::ResultBase {
public:
  BestSegmentHistoryListingResult(std::vector<Timerun::BestSegmentHistoryEntry> entries,
                                  std::vector<Timerun::Season> seasons, std::map<int32_t, int32_t> hiddenPerSeason)
    : entries(std::move(entries)), seasons(std::move(seasons)), hiddenPerSeason(std::move(hiddenPerSeason)) {}

  std::vector<Timerun::BestSegmentHistoryEntry> entries;
  std::vector<Timerun::Season> seasons;
  std::map<int32_t, int32_t> hiddenPerSeason;
};
} // namespace

void TimerunV2::printBestSegmentHistory(const Timerun::BestSegmentHistoryParams &params) {
  const int32_t clientNum = params.clientNum;
  const std::string func  = __func__;
  const int32_t userId    = params.userId;
  const int32_t segment   = params.segment;

  auto task = [this, params]() {
    ensureInitialized();

    auto entries = _repository->getBestSegmentHistory(params);
    auto seasons = _repository->getSeasonsForName(params.season, false);

    // paging is applied per season: a partial season match can return several
    // seasons, and each season gets its own page
    std::map<int32_t, int32_t> totalPerSeason;
    for (const auto &entry : entries) {
      ++totalPerSeason[entry.seasonId];
    }

    std::map<int32_t, PageWindow> windows;
    for (const auto &[seasonId, total] : totalPerSeason) {
      windows[seasonId] = getPageWindow(total, params.page, params.pageSize);
    }

    std::map<int32_t, int32_t> indexPerSeason;
    std::map<int32_t, int32_t> hiddenPerSeason;
    std::vector<Timerun::BestSegmentHistoryEntry> limited;

    for (auto &entry : entries) {
      const auto &window  = windows[entry.seasonId];
      const int32_t index = indexPerSeason[entry.seasonId]++;

      if (index >= window.start && index < window.end) {
        limited.push_back(std::move(entry));
      } else {
        ++hiddenPerSeason[entry.seasonId];
      }
    }

    entries = std::move(limited);

    return std::make_unique<BestSegmentHistoryListingResult>(std::move(entries), std::move(seasons),
                                                             std::move(hiddenPerSeason));
  };

  auto callback = [this, func, clientNum, userId, segment,
                   params](const std::unique_ptr<SynchronizationContext::ResultBase> result) {
    const auto *const r = dynamic_cast<BestSegmentHistoryListingResult *>(result.get());

    if (r == nullptr) {
      _logger->error("%s: internal error: unexpected callback result type (expected BestSegmentHistoryListingResult)",
                     func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. Please report this bug.", func));
    }

    if (r->entries.empty()) {
      Printer::console(clientNum,
                       StringUtils::format("^7No history found for segment %i on the given run.\n", segment));
      return;
    }

    const std::string &map     = r->entries.front().map;
    const std::string &run     = r->entries.front().run;
    const int32_t entrySegment = r->entries.front().segment;

    constexpr int32_t TIME_WIDTH    = 10;
    constexpr int32_t RANK_WIDTH    = 4;
    constexpr const char *SEPARATOR = "^g------------------------------------------------------------\n";

    const std::string tableHeader =
      StringUtils::format(" ^2%-*s ^g| ^2%-*s ^g| ^2Date\n%s", TIME_WIDTH, "Time", RANK_WIDTH, "Rank", SEPARATOR);

    std::map<int32_t, std::string> seasonNames;

    for (const auto &season : r->seasons) {
      seasonNames[season.id] = season.name;
    }

    int32_t currentSeason = -1;
    int32_t seasonShown   = 0;
    std::string msg;

    const auto printPaging = [&](const int32_t seasonId) {
      const auto it        = r->hiddenPerSeason.find(seasonId);
      const int32_t hidden = it != r->hiddenPerSeason.end() ? it->second : 0;
      const int32_t total  = seasonShown + hidden;

      if (total <= std::max(params.pageSize, 1)) {
        return;
      }

      const auto window = getPageWindow(total, params.page, params.pageSize);

      msg +=
        StringUtils::format("\n ^7Showing ^2%i-%i ^7of ^2%i ^7improvements\n", window.start + 1, window.end, total);
    };

    for (const auto &entry : r->entries) {
      if (entry.seasonId != currentSeason) {
        if (currentSeason != -1) {
          printPaging(currentSeason);
          msg += '\n';
        }

        currentSeason = entry.seasonId;
        seasonShown   = 0;

        const std::string &seasonName = getSeasonName(seasonNames, entry.seasonId);

        if (currentSeason == Timerun::DEFAULT_SEASON_ID) {
          msg += StringUtils::format("^2Overall best segment history for map ^7%s\n", map);
        } else {
          msg += StringUtils::format("^2Best segment history for map ^7%s ^2on season ^7%s\n", map, seasonName);
        }

        msg += SEPARATOR;
        msg += StringUtils::format(" ^2User ID: ^7%i\n ^2Run: ^7%s\n ^2Segment: ^7%i\n\n", userId, run, entrySegment);
        msg += tableHeader;
      }

      ++seasonShown;

      const char *rowColor = entry.removed ? "^z" : "^7";
      std::string rank;

      if (entry.rank == 0) {
        rank = "N/A";
      } else if (entry.removed) {
        // don't colorize removed records, so the whole row stays grey
        rank = "#" + std::to_string(entry.rank);
      } else {
        rank = rankToString(entry.rank);
      }

      msg += StringUtils::format(
        " %s%-*s ^g| %s%*s ^g| %s%s\n", rowColor, TIME_WIDTH, TimeUtils::millisToString(entry.time), rowColor,
        StringUtils::countExtraPadding(rank, RANK_WIDTH), rank, rowColor, entry.recordDate.toDateTimeString());
    }

    printPaging(currentSeason);

    msg += '\n';
    Printer::console(clientNum, msg);
  };

  auto error = [clientNum](const std::runtime_error &e) {
    Printer::console(clientNum, "%s\n", e.what());
  };

  _sc->postTask(std::move(task), std::move(callback), std::move(error));
}

namespace {
class ListRemovedSegmentsResult : public SynchronizationContext::ResultBase {
public:
  ListRemovedSegmentsResult(Timerun::RemovedSegmentsPage page, std::map<int32_t, std::string> seasonNames)
    : page(std::move(page)), seasonNames(std::move(seasonNames)) {}

  Timerun::RemovedSegmentsPage page;
  std::map<int32_t, std::string> seasonNames;
};
} // namespace

void TimerunV2::listRemovedSegments(const Timerun::ListRemovedSegmentsParams &params) {
  const int32_t clientNum = params.clientNum;
  const int32_t callerId  = params.callerId;
  const std::string func  = __func__;

  auto task = [this, params]() {
    ensureInitialized();

    std::map<int32_t, std::string> seasonNames;
    for (const auto &season : _repository->getSeasons()) {
      seasonNames[season.id] = season.name;
    }

    return std::make_unique<ListRemovedSegmentsResult>(_repository->getRemovedSegments(params), std::move(seasonNames));
  };

  auto callback = [this, clientNum, callerId, func](const std::unique_ptr<SynchronizationContext::ResultBase> result) {
    const auto *const r = dynamic_cast<ListRemovedSegmentsResult *>(result.get());

    if (r == nullptr) {
      _logger->error("%s: internal error: unexpected callback result type (expected ListRemovedSegmentsResult)", func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. Please report this bug.", func));
    }

    if (r->page.entries.empty()) {
      Printer::console(clientNum,
                       "^7No removed segments found matching the given parameters. Check the filters and try again.\n");
      return;
    }

    constexpr const char *DIVIDER =
      "^g----------------------------------------------------------------------------------------------\n";

    static constexpr int32_t MRT_PAD    = 50;
    static constexpr int32_t REASON_PAD = MRT_PAD + 10 + 3;

    const std::string header = StringUtils::format(" ^2%-4s ^g| ^2%-10s ^g| ^2%-50s ^g| ^2%s\n"
                                                   "      ^g| ^2%-10s ^g| ^2%-50s ^g| ^2%s\n"
                                                   "      ^g| ^2%s\n",
                                                   "ID", "User", "Map/Run - Time (Segment)", "Record date",
                                                   "Removed by", "Season(s)", "Removed at", "Reason");

    const std::string line1 = " ^7%-4i ^g| ^7%-*s ^g| ^7%-*s ^g| ^7%s\n";
    const std::string line2 = "      ^g| ^7%-*s ^g| ^7%-*s ^g| ^7%s\n";
    const std::string line3 = "      ^g| ^7%-*s\n";

    std::string message = StringUtils::format("Listing removed timerun segments (^3* ^7= you)\n"
                                              "Showing page ^3%i ^7of ^3%i\n\n",
                                              r->page.page, r->page.numPages);

    message += header + DIVIDER;

    for (const auto &entry : r->page.entries) {
      // every segment in the entry is the same split - they differ only in 'season_id',
      // so the first one (Default, when present) is the base
      const auto &base = entry.segments[0];

      std::string userId = std::to_string(base.userId);

      if (base.userId == callerId) {
        userId += "^3*";
      }

      const bool mixedRemovedBy =
        std::any_of(entry.segments.begin(), entry.segments.end(), [&base](const Timerun::RemovedSegment &s) {
          return s.removedBy != base.removedBy;
        });

      const bool callerIsRemover =
        std::any_of(entry.segments.begin(), entry.segments.end(), [callerId](const Timerun::RemovedSegment &s) {
          return s.removedBy == callerId;
        });

      std::string removedById = mixedRemovedBy ? "Mixed" : std::to_string(base.removedBy);

      if (callerIsRemover) {
        removedById += "^3*";
      }

      const auto seasonStrings = Container::map(entry.segments, [&r](const Timerun::RemovedSegment &s) {
        return getSeasonName(r->seasonNames, s.seasonId);
      });

      const std::string seasons = StringUtils::join(seasonStrings, ", ");
      const std::string mrt =
        StringUtils::format("%s/%s ^7- %s (%i)", StringUtils::sanitize(base.map), StringUtils::sanitize(base.run),
                            TimeUtils::millisToString(base.time), base.segment);
      const std::string reason = StringUtils::sanitize(base.reason.value_or("-"));

      const int32_t userIdPad      = StringUtils::countExtraPadding(userId, 10);
      const int32_t removedByIdPad = StringUtils::countExtraPadding(removedById, 10);
      const int32_t mrtPad         = StringUtils::countExtraPadding(mrt, MRT_PAD);
      const int32_t seasonPad      = StringUtils::countExtraPadding(seasons, MRT_PAD);

      message +=
        StringUtils::format(line1, base.id, userIdPad, userId, mrtPad, mrt, base.recordDate.toDateTimeString());
      message +=
        StringUtils::format(line2, removedByIdPad, removedById, seasonPad, seasons, base.removedAt.toDateTimeString());
      message += StringUtils::format(line3, StringUtils::countExtraPadding(reason, REASON_PAD), reason);
      message += DIVIDER;
    }

    Printer::console(clientNum, message + "\n");
  };

  auto error = [clientNum](const std::runtime_error &e) {
    Printer::console(clientNum, "%s\n", e.what());
  };

  _sc->postTask(std::move(task), std::move(callback), std::move(error));
}

namespace {
class RemoveSegmentResult : public SynchronizationContext::ResultBase {
public:
  RemoveSegmentResult(std::vector<Timerun::RemovedSegment> removedSegments, std::map<int32_t, std::string> seasonNames,
                      Timerun::SegmentCacheSnapshot segmentCaches)
    : removedSegments(std::move(removedSegments)), seasonNames(std::move(seasonNames)),
      segmentCaches(std::move(segmentCaches)) {}

  std::vector<Timerun::RemovedSegment> removedSegments;
  std::map<int32_t, std::string> seasonNames;
  Timerun::SegmentCacheSnapshot segmentCaches;
};
} // namespace

void TimerunV2::removeSegment(const Timerun::RemoveSegmentParams &params) {
  const int32_t clientNum                 = params.clientNum;
  const int32_t userId                    = params.userId;
  const std::optional<std::string> reason = params.reason;
  const std::string func                  = __func__;
  const bool isSelfRemoval                = params.removedBy == params.userId;
  const std::string callerName            = (g_entities + clientNum)->client->pers.netname;

  auto task = [this, params]() {
    ensureInitialized();

    const auto removedAt = TimeUtils::getCurrentTime(false);
    auto removedSegments = _repository->removeSegment(params, removedAt);

    std::map<int32_t, std::string> seasonNames;
    for (const auto &season : _repository->getSeasons()) {
      seasonNames[season.id] = season.name;
    }

    auto segmentCaches = readSegmentCaches(removedSegments.empty() ? "" : removedSegments.front().map, params.userId);

    return std::make_unique<RemoveSegmentResult>(std::move(removedSegments), std::move(seasonNames),
                                                 std::move(segmentCaches));
  };

  auto callback = [this, func, clientNum, userId, reason, isSelfRemoval,
                   callerName](const std::unique_ptr<SynchronizationContext::ResultBase> result) {
    const auto *const r = dynamic_cast<RemoveSegmentResult *>(result.get());

    if (r == nullptr) {
      _logger->error("%s: internal error: unexpected callback result type (expected RemoveSegmentResult)", func);
      throw std::runtime_error(StringUtils::format("%s: internal error: failed to process the task result. "
                                                   "The segment may still have been removed. Please report this bug.",
                                                   func));
    }

    const auto numRemoved = static_cast<int32_t>(r->removedSegments.size());
    const auto segment    = r->removedSegments.front().segment;

    std::string chatMsg = StringUtils::format(
      "^3remove-segment: ^7removed segment ^3%i^7 from ^3%i^7 season%s%s^7, see console for details", segment,
      numRemoved, numRemoved == 1 ? "" : "s", isSelfRemoval ? "" : StringUtils::format(" for user ^3%i", userId));
    Printer::chat(clientNum, chatMsg);

    std::string consoleMsg  = StringUtils::format("The following segment%s removed%s^7:\n",
                                                  numRemoved == 1 ? " was" : "s were", isSelfRemoval ? "" : " by you");
    consoleMsg             += buildRemovedSegmentSummary(r->removedSegments, r->seasonNames);
    Printer::console(clientNum, consoleMsg);

    const auto targetClientNum = applySegmentCaches(r->segmentCaches, userId);

    if (!isSelfRemoval && targetClientNum.has_value()) {
      std::string targetMsg = StringUtils::format(
        "^3remove-segment: ^7an administrator has removed ^3%i ^7of your best segments, see console for details",
        numRemoved);

      if (reason.has_value()) {
        targetMsg += StringUtils::format(". Reason: %s", reason.value());
      }

      Printer::chat(targetClientNum.value(), targetMsg);

      consoleMsg  = StringUtils::format("The following segment%s removed by %s^7:\n",
                                        numRemoved == 1 ? " was" : "s were", callerName);
      consoleMsg += buildRemovedSegmentSummary(r->removedSegments, r->seasonNames);
      Printer::console(targetClientNum.value(), consoleMsg);
    }
  };

  auto error = [clientNum](const std::runtime_error &e) {
    Printer::console(clientNum, "%s\n", e.what());
  };

  _sc->postTask(std::move(task), std::move(callback), std::move(error));
}

namespace {
class RestoreSegmentResult : public SynchronizationContext::ResultBase {
public:
  RestoreSegmentResult(Timerun::RestoreSegmentResult result, std::map<int32_t, std::string> seasonNames,
                       Timerun::SegmentCacheSnapshot segmentCaches)
    : result(std::move(result)), seasonNames(std::move(seasonNames)), segmentCaches(std::move(segmentCaches)) {}

  Timerun::RestoreSegmentResult result;
  std::map<int32_t, std::string> seasonNames;
  Timerun::SegmentCacheSnapshot segmentCaches;
};
} // namespace

void TimerunV2::restoreSegment(const Timerun::RestoreSegmentParams &params) {
  const int32_t clientNum = params.clientNum;
  const int32_t callerId  = params.callerId;
  const std::string func  = __func__;

  auto task = [this, params]() {
    ensureInitialized();

    const auto restoredAt = TimeUtils::getCurrentTime(false);
    auto restoreResult    = _repository->restoreSegment(params, restoredAt);

    std::map<int32_t, std::string> seasonNames;
    for (const auto &season : _repository->getSeasons()) {
      seasonNames[season.id] = season.name;
    }

    Timerun::SegmentCacheSnapshot segmentCaches;

    if (!restoreResult.restored.empty()) {
      const auto &restored = restoreResult.restored.front();
      segmentCaches        = readSegmentCaches(restored.map, restored.userId);
    }

    return std::make_unique<RestoreSegmentResult>(std::move(restoreResult), std::move(seasonNames),
                                                  std::move(segmentCaches));
  };

  auto callback = [this, clientNum, callerId, func](const std::unique_ptr<SynchronizationContext::ResultBase> result) {
    const auto *const r = dynamic_cast<RestoreSegmentResult *>(result.get());

    if (r == nullptr) {
      _logger->error("%s: internal error: unexpected callback result type (expected RestoreSegmentResult)", func);
      throw std::runtime_error(
        StringUtils::format("%s: internal error: failed to process the task result. "
                            "Segments may still have been restored or swapped. Please report this bug.",
                            func));
    }

    if (!r->result.conflicts.empty()) {
      Printer::chat(
        clientNum,
        StringUtils::format(
          "^3restore-segment: ^7conflicts found while trying to restore the segment%s, see console for details",
          r->result.numTargeted == 1 ? "" : "s"));

      Printer::console(clientNum, buildRestoreSegmentConflictMessage(r->result.conflicts, r->seasonNames));
      return;
    }

    if (r->result.restored.empty()) {
      Printer::console(clientNum, "^3restore-segment: ^7nothing was restored.\n");
      return;
    }

    const auto &target       = r->result.restored.front();
    const auto numRestored   = static_cast<int32_t>(r->result.restored.size());
    const auto numSwapped    = static_cast<int32_t>(r->result.swapped.size());
    const bool isSelfRestore = target.userId == callerId;

    std::string chatMsg =
      StringUtils::format("^3restore-segment: ^7restored ^3%i ^7of ^3%i ^7requested segment%s", numRestored,
                          r->result.numTargeted, r->result.numTargeted == 1 ? "" : "s");

    if (numSwapped > 0) {
      chatMsg += StringUtils::format(" (^3%i^7 displaced)", numSwapped);
    }

    if (!isSelfRestore) {
      chatMsg += StringUtils::format(" for user ^3'%i'^7", target.userId);
    }

    chatMsg += "^7, see console for details";
    Printer::chat(clientNum, chatMsg);

    const std::string consoleMsg =
      buildRestoreSegmentSummary(r->result.restored, r->result.swapped, r->result.skipped, r->seasonNames);
    Printer::console(clientNum, consoleMsg);

    const auto targetClientNum = applySegmentCaches(r->segmentCaches, target.userId);

    if (!isSelfRestore && targetClientNum.has_value()) {
      Printer::chat(
        targetClientNum.value(),
        StringUtils::format(
          "^3restore-segment: ^7an administrator has restored ^3%i ^7of your best segments, see console for details",
          numRestored));
      Printer::console(targetClientNum.value(), consoleMsg);
    }
  };

  auto error = [clientNum](const std::runtime_error &e) {
    Printer::console(clientNum, "%s\n", e.what());
  };

  _sc->postTask(std::move(task), std::move(callback), std::move(error));
}
} // namespace ETJump
