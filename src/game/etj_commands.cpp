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

#include "etj_commands.h"

#include <bitset>

#include "etj_chat_replay.h"
#include "etj_command_parser.h"
#include "etj_custom_map_votes.h"
#include "etj_filesystem.h"
#include "etj_local.h"
#include "etj_map_statistics.h"
#include "etj_printer.h"
#include "etj_save_system.h"
#include "etj_savepos_command_handler.h"
#include "etj_session.h"
#include "etj_string_utilities.h"
#include "etj_timerun_v2.h"
#include "etj_tokens.h"
#include "etj_utilities.h"
#include "etj_worldspawn.h"
#include "g_local.h"

#ifdef NEW_AUTH
  #include "etj_session_v2.h"
#endif

typedef std::function<bool(gentity_t *ent, Arguments argv)> Command;
typedef std::pair<std::function<bool(gentity_t *ent, Arguments argv)>, char> AdminCommandPair;
typedef std::map<std::string, std::function<bool(gentity_t *ent, Arguments argv)>>::const_iterator ConstCommandIterator;
typedef std::map<std::string, std::pair<std::function<bool(gentity_t *ent, Arguments argv)>, char>>::const_iterator
  ConstAdminCommandIterator;
typedef std::map<std::string, std::function<bool(gentity_t *ent, Arguments argv)>>::iterator CommandIterator;
typedef std::map<std::string, std::pair<std::function<bool(gentity_t *ent, Arguments argv)>, char>>::iterator
  AdminCommandIterator;

namespace ETJump {
std::optional<CommandParser::Command> getOptCommand(const std::string &commandPrefix, int clientNum,
                                                    const CommandParser::CommandDefinition &def, Arguments args) {
  auto command = ETJump::CommandParser(def, *args).parse();

  if (command.helpRequested) {
    Printer::chat(clientNum, "^3%s: ^7check console for help.", commandPrefix);
    Printer::console(clientNum, def.help());
    return std::nullopt;
  }

  if (!command.errors.empty()) {
    Printer::chat(clientNum, "^3%s: ^7operation failed. Check console for more information.", commandPrefix);
    Printer::console(clientNum, command.getErrorMessage() + "\n");

    return std::nullopt;
  }

  return command;
}
} // namespace ETJump

namespace ClientCommands {

bool BackupLoad(gentity_t *ent, Arguments argv) {
  ETJump::saveSystem->loadBackupPosition(ent);
  return true;
}

bool Load(gentity_t *ent, Arguments argv) {
  ETJump::saveSystem->load(ent);
  return true;
}

bool Save(gentity_t *ent, Arguments argv) {
  ETJump::saveSystem->save(ent);
  return true;
}

bool Unload(gentity_t *ent, Arguments argv) {
  ETJump::saveSystem->unload(ent);
  return true;
}

bool listCustomVotes(gentity_t *ent, Arguments argv) {
  const int clientNum    = ClientNum(ent);
  const std::string &cmd = argv->at(0);

  if (argv->size() != 2) {
    const auto types = game.customMapVotes->getCustomVoteTypes();

    if (types.empty()) {
      Printer::console(clientNum, "No custom map votes found on the server.\n");
      return true;
    }

    std::string msg = "Available custom map vote lists:\n\n";
    size_t count    = 0;

    for (const auto &type : types) {
      msg += StringUtils::format("^7%-20s", type);
      count++;

      if (count % 3 == 0 || count == types.size()) {
        msg += "\n";
      }
    }

    msg += StringUtils::format("\n^7Use ^3%s [listname] ^7to view maps in the specified list.\n", cmd);
    Printer::console(ent, msg);
    return true;
  }

  const auto &type          = argv->at(1);
  const std::string maplist = game.customMapVotes->listInfo(type);

  if (maplist.empty()) {
    Printer::console(clientNum, "^3%s: ^7could not find list ^3'%s'\n", cmd, type);
    return false;
  }

  Printer::console(clientNum, maplist);
  return true;
}

bool Rankings(gentity_t *ent, Arguments argv) {
  // these are console commands but to make them more accessible
  // they were also made admin commands
  // server can't call these as they expect clientNum
  if (!ent) {
    return false;
  }
  auto args = Container::skipFirstN(*argv, 1);

  auto optCommand = getOptCommand("rankings", ClientNum(ent),
                                  ETJump::CommandParser::CommandDefinition::create(
                                    "rankings", "Displays the player rankings for a specific season. Uses the "
                                                "overall as the default.\n\n    /rankings --season <season> --page "
                                                "<page> --page-size <page size>\n\n    Has a shorthand format of:\n  "
                                                "  /rankings <season>")
                                    .addOption("season", "s", "Name of the season to list rankings for",
                                               ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                                    .addOption("page", "p", "Which page of rankings to show",
                                               ETJump::CommandParser::OptionDefinition::Type::Integer, false)
                                    .addOption("page-size", "ps", "How many rankings to show per page",
                                               ETJump::CommandParser::OptionDefinition::Type::Integer, false),
                                  &args);

  if (!optCommand.has_value()) {
    return true;
  }

  auto command = optCommand.value();

  auto optSeason   = command.getOptional("season");
  auto optPage     = command.getOptional("page");
  auto optPageSize = command.getOptional("page-size");

  std::string season;

  if (!command.extraArgs.empty()) {
    season = command.extraArgs[0];
  }

  if (season.empty()) {
    season = optSeason.has_value() ? optSeason.value().text : "Default";
  }
  auto page     = optPage.has_value() ? optPage.value().integer - 1 : 0;
  auto pageSize = optPageSize.has_value() ? optPageSize.value().integer : 20;

  pageSize = std::clamp(pageSize, 1, 100);

#ifdef NEW_AUTH
  const int32_t userId = game.sessionV2->getID(ClientNum(ent));
#else
  auto userId = ETJump::session->GetId(ent);
#endif

  ETJump::Timerun::PrintRankingsParams params{ClientNum(ent), userId, std::move(season), page, pageSize};

  game.timerunV2->printRankings(params);
  return true;
}

bool ListSeasons(gentity_t *ent, Arguments argv) {
  // these are console commands but to make them more accessible
  // they were also made admin commands
  // server can't call these as they expect clientNum
  if (!ent) {
    return false;
  }
  game.timerunV2->printSeasons(ClientNum(ent));
  return true;
}

static bool listCheckpoints(gentity_t *ent, Arguments argv) {
  if (!ent) {
    return false;
  }

  const int32_t clientNum = ClientNum(ent);
  const std::string desc  = R"(Print checkpoint times for a run.
    /listcheckpoints --season <season name> --map <map name> --run <run name> --rank <rank>

    Has a shorthand format of:
    /listcheckpoints <run name>
    /listcheckpoints <run name> <rank>
    /listcheckpoints <map name> <run name> <rank>
    /listcheckpoints <season name> <map name> <run name> <rank>)";

  const auto args = Container::skipFirstN(*argv, 1);
  auto optCommand =
    ETJump::getOptCommand("listcheckpoints", clientNum,
                          ETJump::CommandParser::CommandDefinition::create("listcheckpoints", desc)
                            .addOption("season", "s",
                                       "Name of the season to list checkpoint times from. "
                                       "Default is the overall season.",
                                       ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                            .addOption("map", "m",
                                       "Name of the map to list checkpoints from. Default is the "
                                       "current map.",
                                       ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                            .addOption("run", "r", "Name of the run to list checkpoint times from.",
                                       ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                            .addOption("rank", "rk", "Rank from which to list checkpoints from. Default is rank 1.",
                                       ETJump::CommandParser::OptionDefinition::Type::Integer, false),
                          &args);

  if (!optCommand.has_value()) {
    return false;
  }

  const auto optSeason = optCommand.value().getOptional("season");
  const auto optMap    = optCommand.value().getOptional("map");
  const auto optRun    = optCommand.value().getOptional("run");
  const auto optRank   = optCommand.value().getOptional("rank");

  std::string season;
  std::string map;
  std::string run;
  int32_t rank  = 0;
  bool exactMap = false;

  if (!optCommand->extraArgs.empty()) {
    switch (optCommand->extraArgs.size()) {
      case 1:
        run = optCommand->extraArgs[0];
        break;
      case 2:
        run  = optCommand->extraArgs[0];
        rank = Q_atoi(optCommand->extraArgs[1]);
        break;
      case 3:
        map  = optCommand->extraArgs[0];
        run  = optCommand->extraArgs[1];
        rank = Q_atoi(optCommand->extraArgs[2]);
        break;
      default: // >= 4
        season = optCommand->extraArgs[0];
        map    = optCommand->extraArgs[1];
        run    = optCommand->extraArgs[2];
        rank   = Q_atoi(optCommand->extraArgs[3]);
    }
  }

  if (run.empty()) {
    // this is a bit awkward, but because we can use shorthand format
    // for specifying the run, we can't make it a required option,
    // so we can end up with a command with no run specified,
    // in which case mimic the error that an invalid command would print out
    // TODO: this should probably be a callable function in the command itself,
    // or we should make the parser use 'extraArgs' as the required option(s)
    if (!optRun.has_value()) {
      Printer::chat(clientNum, "^3listcheckpoints: ^7operation failed. Check "
                               "console for more information.");
      Printer::console(clientNum, "Required option `run` was not specified.\n");
      return false;
    }

    run = optRun.value().text;
  }

  if (season.empty()) {
    season = optSeason.has_value() ? optSeason.value().text : "Default";
  }

  if (map.empty()) {
    map      = optMap.has_value() ? optMap.value().text : level.rawmapname;
    exactMap = !optMap.has_value();
  }

  if (rank == 0) {
    rank = optRank.has_value() ? optRank.value().integer : 1;
  }

  game.timerunV2->listCheckpoints({clientNum, season, std::move(map), std::move(run), rank, exactMap});
  return true;
}

static bool compareCheckpoints(gentity_t *ent, Arguments argv) {
  if (!ent) {
    return false;
  }

  const int32_t clientNum = ClientNum(ent);
  const std::string desc  = R"(Compares checkpoint times for a run.
    /comparecheckpoints --season <season name> --map <map name> --run <run name> --rank-1 <rank> --rank-2 <rank>

    Has a shorthand format of:
    /comparecheckpoints <run name> <rank-2>
    /comparecheckpoints <run name> <rank-1> <rank-2>)";

  const auto args = Container::skipFirstN(*argv, 1);
  auto optCommand =
    ETJump::getOptCommand("comparecheckpoints", clientNum,
                          ETJump::CommandParser::CommandDefinition::create("comparecheckpoints", desc)
                            .addOption("season", "s",
                                       "Name of the season to compare checkpoint times from. "
                                       "Default is the overall season.",
                                       ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                            .addOption("map", "m",
                                       "Name of the map to compare checkpoints from. Default is "
                                       "the current map.",
                                       ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                            .addOption("run", "r", "Name of the run to compare checkpoint times from.",
                                       ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                            .addOption("rank-1", "rk1", "Rank to compare checkpoint times to. Default is rank 1.",
                                       ETJump::CommandParser::OptionDefinition::Type::Integer, false)
                            .addOption("rank-2", "rk2", "Rank to compare against the base checkpoint times.",
                                       ETJump::CommandParser::OptionDefinition::Type::Integer, false),
                          &args);

  if (!optCommand.has_value()) {
    return false;
  }

  const auto optSeason   = optCommand.value().getOptional("season");
  const auto optMap      = optCommand.value().getOptional("map");
  const auto optRun      = optCommand.value().getOptional("run");
  const auto optRankBase = optCommand.value().getOptional("rank-1");
  const auto optRankCmp  = optCommand.value().getOptional("rank-2");

  std::string season;
  std::string map;
  std::string run;
  int32_t rankBase = 0;
  int32_t rankCmp  = 0;
  bool exactMap    = false;

  // shorthand commands need at least 2 arguments
  if (optCommand->extraArgs.size() > 1) {
    if (optCommand->extraArgs.size() == 2) {
      run     = optCommand->extraArgs[0];
      rankCmp = Q_atoi(optCommand->extraArgs[1]);
    } else if (optCommand->extraArgs.size() >= 3) {
      run      = optCommand->extraArgs[0];
      rankBase = Q_atoi(optCommand->extraArgs[1]);
      rankCmp  = Q_atoi(optCommand->extraArgs[2]);
    }
  }

  // manual error handling like in 'listcheckpoints', more details there
  if (run.empty() || rankCmp == 0) {
    if (!optRun.has_value() || !optRankCmp.has_value()) {
      Printer::chat(clientNum, "^3comparecheckpoints: ^7operation failed. Check "
                               "console for more information.");
      if (!optRun.has_value()) {
        Printer::console(clientNum, "Required option `run` was not specified.\n");
      }

      if (!optRankCmp.has_value()) {
        Printer::console(clientNum, "Required option `rank-2` was not specified.\n");
      }

      return false;
    }

    run     = optRun.value().text;
    rankCmp = optRankCmp.value().integer;
  }

  if (season.empty()) {
    season = optSeason.has_value() ? optSeason.value().text : "Default";
  }

  if (map.empty()) {
    map      = optMap.has_value() ? optMap.value().text : level.rawmapname;
    exactMap = !optMap.has_value();
  }

  if (rankBase == 0) {
    rankBase = optRankBase.has_value() ? optRankBase.value().integer : 1;
  }

  game.timerunV2->compareCheckpoints({clientNum, season, std::move(map), std::move(run), rankBase, rankCmp, exactMap});
  return true;
}

bool Records(gentity_t *ent, Arguments argv) {
  // these are console commands but to make them more accessible
  // they were also made admin commands
  // server can't call these as they expect clientNum
  if (!ent) {
    return false;
  }
  auto args       = Container::skipFirstN(*argv, 1);
  auto optCommand = getOptCommand("records", ClientNum(ent),
                                  ETJump::CommandParser::CommandDefinition::create(
                                    "records", "Print the timerun records.\n    /records --season <season name> "
                                               "--map <map name> --run <run name>\n\n    Has a shorthand format "
                                               "of:\n    /records <run name>\n    /records <map name> <run "
                                               "name>\n  "
                                               "  /records <season name> <map name> <run name>")
                                    .addOption("season", "s",
                                               "Name of the season to print the records for. Default is "
                                               "the overall season.",
                                               ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                                    .addOption("map", "m",
                                               "Name of the map to print the records for. Default is the "
                                               "current map.",
                                               ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                                    .addOption("run", "r",
                                               "Name of the run to print the records for. Default will print "
                                               "top 3 records for all runs on specified map and your record.",
                                               ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                                    .addOption("page", "p", "Which page to display starting at 1",
                                               ETJump::CommandParser::OptionDefinition::Type::Integer, false)
                                    .addOption("page-size", "ps",
                                               "How many records to show on a single page. Max page size "
                                               "is 100 if a run is specified, otherwise 10.",
                                               ETJump::CommandParser::OptionDefinition::Type::Integer, false),
                                  &args);

  if (!optCommand.has_value()) {
    return true;
  }

  auto command = optCommand.value();

  auto optSeason   = command.getOptional("season");
  auto optMap      = command.getOptional("map");
  auto optRun      = command.getOptional("run");
  auto optPage     = command.getOptional("page");
  auto optPageSize = command.getOptional("page-size");

  std::string season;
  std::string map;
  std::optional<std::string> run;

  if (command.extraArgs.size() >= 3) {
    season = command.extraArgs[0];
    map    = command.extraArgs[1];
    run    = command.extraArgs[2];
  } else if (command.extraArgs.size() >= 2) {
    map = command.extraArgs[0];
    run = command.extraArgs[1];
  } else if (!command.extraArgs.empty()) {
    run = command.extraArgs[0];
  }

  if (season.empty()) {
    season = optSeason.has_value() ? optSeason.value().text : "Default";
  }
  bool exactMap{};
  if (map.empty()) {
    map      = optMap.has_value() ? optMap.value().text : level.rawmapname;
    exactMap = !optMap.has_value();
  } else {
    exactMap = false;
  }
  if (!run.has_value()) {
    run = optRun.has_value() ? std::make_optional<std::string>(optRun.value().text) : std::nullopt;
  }

  ETJump::Timerun::PrintRecordsParams params;
  params.clientNum = ClientNum(ent);
  params.season    = std::move(season);
  params.map       = std::move(map);
  // use exact map search if user did not specify the map
  params.exactMap = exactMap;
  params.run      = std::move(run);
  params.page     = optPage.has_value() ? std::max(optPage.value().integer, 1) : 1;
  if (!params.run.has_value()) {
    params.pageSize = optPageSize.has_value()
                        ? std::clamp(optPageSize.value().integer, 1, ETJump::Timerun::MAX_PAGE_SIZE_ALL_RUNS)
                        : ETJump::Timerun::DEFAULT_PAGE_SIZE_ALL_RUNS;
  } else {
    params.pageSize = optPageSize.has_value()
                        ? std::clamp(optPageSize.value().integer, 1, ETJump::Timerun::MAX_PAGE_SIZE_SINGLE_RUN)
                        : ETJump::Timerun::DEFAULT_PAGE_SIZE_SINGLE_RUN;
  }

#ifdef NEW_AUTH
  params.userId = game.sessionV2->getID(ClientNum(ent));
#else
  params.userId = ETJump::session->GetId(ent);
#endif

  game.timerunV2->printRecords(params);

  return true;
}

static bool bestSegments(gentity_t *ent, Arguments argv) {
  if (!ent) {
    return false;
  }

  const int32_t clientNum = ClientNum(ent);

  const auto *const desc = R"(Prints the best segments for a timerun.

    /best-segments --season <season name> --map <map name> --run <run name>
                   --user <user ID> [--global]

    Has a shorthand format of:
    /best-segments <run name>
    /best-segments <map name> <run name>
    /best-segments <season name> <map name> <run name>)";

  const auto def = std::move(ETJump::CommandParser::CommandDefinition::create("best-segments", desc)
                               .addOption("season", "s",
                                          "Season to print the best segments from. A partial match "
                                          "prints every matching season. Default is the overall season.",
                                          ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                               .addOption("map", "m",
                                          "Map to print the best segments from. Default is the "
                                          "current map.",
                                          ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                               .addOption("run", "r", "Run to print the best segments from.",
                                          ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                               .addOption("user", "u",
                                          "User ID to print the best segments for. Default is your "
                                          "own user ID. Ignored if --global is given.",
                                          ETJump::CommandParser::OptionDefinition::Type::Integer, false)
                               .addOption("global", "g", "Print the server-wide best segments instead of your own.",
                                          ETJump::CommandParser::OptionDefinition::Type::Boolean, false));

  const auto args       = Container::skipFirstN(*argv, 1);
  const auto optCommand = ETJump::getOptCommand("best-segments", clientNum, def, &args);

  if (!optCommand.has_value()) {
    return false;
  }

  const auto &command = optCommand.value();

  const auto optSeason = command.getOptional("season");
  const auto optMap    = command.getOptional("map");
  const auto optRun    = command.getOptional("run");
  const auto optUser   = command.getOptional("user");
  const auto optGlobal = command.getOptional("global");

  std::string season;
  std::string map;
  std::optional<std::string> run;

  if (command.extraArgs.size() >= 3) {
    season = command.extraArgs[0];
    map    = command.extraArgs[1];
    run    = command.extraArgs[2];
  } else if (command.extraArgs.size() >= 2) {
    map = command.extraArgs[0];
    run = command.extraArgs[1];
  } else if (!command.extraArgs.empty()) {
    run = command.extraArgs[0];
  }

  if (season.empty()) {
    season = optSeason.has_value() ? optSeason.value().text : "Default";
  }

  bool exactMap{};

  if (map.empty()) {
    map      = optMap.has_value() ? optMap.value().text : level.rawmapname;
    exactMap = !optMap.has_value();
  }

  if (!run.has_value()) {
    run = optRun.has_value() ? std::make_optional<std::string>(optRun.value().text) : std::nullopt;
  }

  if (!run.has_value() || run.value().empty()) {
    Printer::chat(clientNum, "^3best-segments: ^7operation failed. Check "
                             "console for more information.");
    Printer::console(clientNum, "Required option 'run' was not specified.\n");
    return false;
  }

#ifdef NEW_AUTH
  const int32_t callerId = game.sessionV2->getID(clientNum);
#else
  const int32_t callerId = ETJump::session->GetId(ent);
#endif

  if (callerId <= 0) {
    Printer::chat(clientNum, "^3best-segments: ^7Failed to fetch user ID - try reconnecting. If "
                             "the problem persists, please report this to the developers.\n");
    return false;
  }

  int32_t userId = callerId;

  if (optUser.has_value()) {
    if (optUser.value().integer <= 0) {
      Printer::chat(clientNum, "^3best-segments: ^7user ID must be a positive number.");
      return false;
    }

    userId = optUser.value().integer;
  }

  const bool global = optGlobal.has_value() && optGlobal.value().boolean;

  if (global && optUser.has_value()) {
    Printer::chat(clientNum, "^3best-segments: ^7'--user' is ignored when "
                             "'--global' is specified.");
    userId = callerId;
  }

  ETJump::Timerun::BestSegmentsParams params;
  params.clientNum = clientNum;
  params.season    = std::move(season);
  params.map       = std::move(map);
  params.exactMap  = exactMap;
  params.run       = std::move(run.value());
  params.userId    = userId;
  params.global    = global;

  game.timerunV2->printBestSegments(params);

  return true;
}

static bool bestSegmentHistory(gentity_t *ent, Arguments argv) {
  if (!ent) {
    return false;
  }

  const int32_t clientNum = ClientNum(ent);

  const auto *const desc = R"(Prints the history of a single best segment.

    /best-segments-history --season <season name> --map <map name> --run <run name> --segment <segment number>
                           --user <user ID> --page <page> --page-size <page size>

    Has a shorthand format of:
    /best-segments-history <run name> <segment>
    /best-segments-history <map name> <run name> <segment>
    /best-segments-history <season name> <map name> <run name> <segment>)";

  const auto def = std::move(ETJump::CommandParser::CommandDefinition::create("best-segments-history", desc)
                               .addOption("season", "s",
                                          "Season to print the history from. A partial match prints "
                                          "every matching season. Default is the overall season.",
                                          ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                               .addOption("map", "m", "Map to print the history from. Default is the current map.",
                                          ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                               .addOption("run", "r", "Run to print the history from.",
                                          ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                               .addOption("segment", "sg", "The segment to print the history from.",
                                          ETJump::CommandParser::OptionDefinition::Type::Integer, false)
                               .addOption("user", "u", "User ID to print the history for. Default is your own user ID.",
                                          ETJump::CommandParser::OptionDefinition::Type::Integer, false)
                               .addOption("page", "p", "Which page of history to show, starting at 1.",
                                          ETJump::CommandParser::OptionDefinition::Type::Integer, false)
                               .addOption("page-size", "ps",
                                          "How many records to show per page for each season. "
                                          "Default is 20, max is 100.",
                                          ETJump::CommandParser::OptionDefinition::Type::Integer, false));

  const auto args       = Container::skipFirstN(*argv, 1);
  const auto optCommand = ETJump::getOptCommand("best-segments-history", clientNum, def, &args);

  if (!optCommand.has_value()) {
    return false;
  }

  const auto &command = optCommand.value();

  const auto optSeason   = command.getOptional("season");
  const auto optMap      = command.getOptional("map");
  const auto optRun      = command.getOptional("run");
  const auto optSegment  = command.getOptional("segment");
  const auto optUser     = command.getOptional("user");
  const auto optPage     = command.getOptional("page");
  const auto optPageSize = command.getOptional("page-size");

  std::string season;
  std::string map;
  std::optional<std::string> run;
  std::optional<int32_t> segment;

  if (command.extraArgs.size() >= 4) {
    season  = command.extraArgs[0];
    map     = command.extraArgs[1];
    run     = command.extraArgs[2];
    segment = Q_atoi(command.extraArgs[3]);
  } else if (command.extraArgs.size() >= 3) {
    map     = command.extraArgs[0];
    run     = command.extraArgs[1];
    segment = Q_atoi(command.extraArgs[2]);
  } else if (command.extraArgs.size() >= 2) {
    run     = command.extraArgs[0];
    segment = Q_atoi(command.extraArgs[1]);
  } else if (!command.extraArgs.empty()) {
    run = command.extraArgs[0];
  }

  if (season.empty()) {
    season = optSeason.has_value() ? optSeason.value().text : "Default";
  }

  bool exactMap{};

  if (map.empty()) {
    map      = optMap.has_value() ? optMap.value().text : level.rawmapname;
    exactMap = !optMap.has_value();
  }

  if (!run.has_value()) {
    run = optRun.has_value() ? std::make_optional<std::string>(optRun.value().text) : std::nullopt;
  }

  if (!segment.has_value()) {
    segment = optSegment.has_value() ? std::make_optional<int32_t>(optSegment.value().integer) : std::nullopt;
  }

  if (!run.has_value() || run.value().empty()) {
    Printer::chat(clientNum, "^3best-segments-history: ^7operation failed. "
                             "Check console for more information.");
    Printer::console(clientNum, "Required option 'run' was not specified.\n");
    return false;
  }

  if (!segment.has_value()) {
    Printer::chat(clientNum, "^3best-segments-history: ^7operation failed. "
                             "Check console for more information.");
    Printer::console(clientNum, "Required option 'segment' was not specified.\n");
    return false;
  }

  if (segment.value() <= 0) {
    Printer::chat(clientNum, "^3best-segments-history: ^7segment must be a "
                             "positive number.");
    return false;
  }

#ifdef NEW_AUTH
  const int32_t callerId = game.sessionV2->getID(clientNum);
#else
  const int32_t callerId = ETJump::session->GetId(ent);
#endif

  if (callerId <= 0) {
    Printer::chat(clientNum, "^3best-segments-history: ^7Failed to fetch user ID - try "
                             "reconnecting. If the problem persists, please report this to the "
                             "developers.\n");
    return false;
  }

  int32_t userId = callerId;

  if (optUser.has_value()) {
    if (optUser.value().integer <= 0) {
      Printer::chat(clientNum, "^3best-segments-history: ^7user ID must be a positive "
                               "number.");
      return false;
    }

    userId = optUser.value().integer;
  }

  ETJump::Timerun::BestSegmentHistoryParams params;
  params.clientNum = clientNum;
  params.season    = std::move(season);
  params.map       = std::move(map);
  params.exactMap  = exactMap;
  params.run       = std::move(run.value());
  params.userId    = userId;
  params.segment   = segment.value();
  params.page      = optPage.has_value() ? std::max(optPage.value().integer, 1) : 1;
  params.pageSize  = optPageSize.has_value()
                       ? std::clamp(optPageSize.value().integer, 1, ETJump::Timerun::MAX_PAGE_SIZE_HISTORY)
                       : ETJump::Timerun::DEFAULT_PAGE_SIZE_HISTORY;

  game.timerunV2->printBestSegmentHistory(params);

  return true;
}

static bool recordDetails(gentity_t *ent, Arguments argv) {
  if (!ent) {
    return false;
  }

  const int32_t clientNum = ClientNum(ent);

  const auto *const desc = R"(Prints details about a timerun record.
    /record-details --season <season name> --map <map name> --run <run name> --rank <rank>

    Has a shorthand format of:
    /record-details <run name>
    /record-details <run name> <rank>
    /record-details <map name> <run name> <rank>
    /record-details <season name> <map name> <run name> <rank>)";

  const auto def = std::move(ETJump::CommandParser::CommandDefinition::create("record-details", desc)
                               .addOption("season", "s",
                                          "Season to print record details from. Default is the "
                                          "overall season.",
                                          ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                               .addOption("map", "m", "Map to print record details from. Default is the current map.",
                                          ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                               .addOption("run", "r", "Run to print record details from.",
                                          ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                               .addOption("rank", "rk", "Rank to print record details from. Default is rank 1.",
                                          ETJump::CommandParser::OptionDefinition::Type::Integer, false));

  const auto args       = Container::skipFirstN(*argv, 1);
  const auto optCommand = ETJump::getOptCommand("record-details", clientNum, def, &args);

  if (!optCommand.has_value()) {
    return false;
  }

  const auto &command = optCommand.value();

  const auto optSeason = command.getOptional("season");
  const auto optMap    = command.getOptional("map");
  const auto optRun    = command.getOptional("run");
  const auto optRank   = command.getOptional("rank");

  std::string season;
  std::string map;
  std::string run;
  int32_t rank = 1;

  if (command.extraArgs.size() >= 4) {
    season = command.extraArgs[0];
    map    = command.extraArgs[1];
    run    = command.extraArgs[2];
    rank   = Q_atoi(command.extraArgs[3]);
  } else if (command.extraArgs.size() >= 3) {
    map  = command.extraArgs[0];
    run  = command.extraArgs[1];
    rank = Q_atoi(command.extraArgs[2]);
  } else if (command.extraArgs.size() >= 2) {
    run  = command.extraArgs[0];
    rank = Q_atoi(command.extraArgs[1]);
  } else if (command.extraArgs.size() >= 1) {
    run = command.extraArgs[0];
  }

  if (run.empty()) {
    if (!optRun.has_value()) {
      Printer::chat(clientNum, "^3record-details: ^7operation failed. Check "
                               "console for more information.");
      Printer::console(clientNum, "Required option `run` was not specified.\n");
      return false;
    }

    run = optRun.value().text;
  }

  if (season.empty()) {
    season = optSeason.has_value() ? optSeason.value().text : "default";
  }

  // if the user provided no map, we want to set the query to use exact
  // map name, so no partial matches are implicitly done against the current map
  bool exactMap = false;

  if (map.empty()) {
    map      = optMap.has_value() ? optMap.value().text : level.rawmapname;
    exactMap = !optMap.has_value();
  }

  if (optRank.has_value()) {
    rank = optRank.value().integer;
  }

  game.timerunV2->recordDetails({clientNum, std::move(season), std::move(map), std::move(run), rank, exactMap});

  return true;
}

static bool recordHistory(gentity_t *ent, Arguments argv) {
  if (!ent || !ent->client) {
    return false;
  }

  const int32_t clientNum = ClientNum(ent);

  const auto *const desc = R"(Prints historical details for a timerun record.
    /record-history --season <season name> --map <map name> --run <run name> --user <user ID>
                    --page <page> --page-size <page size>

    Has a shorthand format of:
    /record-history <run name>
    /record-history <map name> <run name>
    /record-history <season name> <map name> <run name>
    /record-history <season name> <map name> <run name> <user ID>
  )";

  const auto def = std::move(ETJump::CommandParser::CommandDefinition::create("record-history", desc)
                               .addOption("season", "s",
                                          "Season to print record history from. Default is the "
                                          "overall season.",
                                          ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                               .addOption("map", "m", "Map to print record history from. Default is the current map.",
                                          ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                               .addOption("run", "r", "Run to print record details from.",
                                          ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                               .addOption("user", "u",
                                          "User ID to print record history from. Default is your "
                                          "own user ID.",
                                          ETJump::CommandParser::OptionDefinition::Type::Integer, false)
                               .addOption("page", "p", "Which page of history to show, starting at 1.",
                                          ETJump::CommandParser::OptionDefinition::Type::Integer, false)
                               .addOption("page-size", "ps",
                                          "How many records to show per page for each run. Default "
                                          "is 20, max is 100.",
                                          ETJump::CommandParser::OptionDefinition::Type::Integer, false));

  const auto args       = Container::skipFirstN(*argv, 1);
  const auto optCommand = ETJump::getOptCommand("record-history", clientNum, def, &args);

  if (!optCommand.has_value()) {
    return false;
  }

  const auto &command = optCommand.value();

  const auto optSeason   = command.getOptional("season");
  const auto optMap      = command.getOptional("map");
  const auto optRun      = command.getOptional("run");
  const auto optUser     = command.getOptional("user");
  const auto optPage     = command.getOptional("page");
  const auto optPageSize = command.getOptional("page-size");

  std::string season;
  std::string map;
  std::string run;

  std::optional<int32_t> userId;
  const int32_t page     = optPage.has_value() ? std::max(optPage.value().integer, 1) : 1;
  const int32_t pageSize = optPageSize.has_value()
                             ? std::clamp(optPageSize.value().integer, 1, ETJump::Timerun::MAX_PAGE_SIZE_HISTORY)
                             : ETJump::Timerun::DEFAULT_PAGE_SIZE_HISTORY;

  if (command.extraArgs.size() >= 4) {
    season = command.extraArgs[0];
    map    = command.extraArgs[1];
    run    = command.extraArgs[2];
    userId = Q_atoi(command.extraArgs[3]);
  } else if (command.extraArgs.size() >= 3) {
    season = command.extraArgs[0];
    map    = command.extraArgs[1];
    run    = command.extraArgs[2];
  } else if (command.extraArgs.size() >= 2) {
    map = command.extraArgs[0];
    run = command.extraArgs[1];
  } else if (command.extraArgs.size() >= 1) {
    run = command.extraArgs[0];
  }

  if (run.empty()) {
    if (!optRun.has_value()) {
      Printer::chat(clientNum, "^3record-history: ^7operation failed. Check "
                               "console for more information.");
      Printer::console(clientNum, "^7Required option ^3'run' ^7was not specified.\n");
      return false;
    }

    run = optRun.value().text;
  }

  if (season.empty()) {
    season = optSeason.has_value() ? optSeason.value().text : "default";
  }

  // if the user provided no map, we want to set the query to use exact
  // map name, so no partial matches are implicitly done against the current map
  bool exactMap = false;

  if (map.empty()) {
    map      = optMap.has_value() ? optMap.value().text : level.rawmapname;
    exactMap = !optMap.has_value();
  }

  if (optUser.has_value()) {
    userId = optUser.value().integer;
  }

  if (!userId.has_value()) {
#ifdef NEW_AUTH
    const int32_t callerId = game.sessionV2->getID(clientNum);
#else
    const int32_t callerId = ETJump::session->GetId(ent);
#endif

    if (callerId <= 0) {
      Printer::chat(clientNum, "^3record-history: ^7Failed to fetch user ID - try reconnecting. If "
                               "the problem persists, please report this to the developers.\n");
      return false;
    }

    userId = callerId;
  }

  if (userId.value() <= 0) {
    Printer::chat(clientNum, "^3record-history: ^7user ID must be a positive number.");
    return false;
  }

  game.timerunV2->recordHistory(
    {clientNum, userId.value(), std::move(season), std::move(map), std::move(run), page, pageSize, exactMap});

  return true;
}

static bool removeRecord(gentity_t *ent, Arguments argv) {
  // these are console commands but to make them more accessible
  // they were also made admin commands
  // server can't call these as they expect clientNum
  if (!ent) {
    return false;
  }

  const int32_t clientNum = ClientNum(ent);

  const auto *const desc = R"(Removes a timerun record.
    Removed records are archived in the timerun database, not completely removed.

    Records are stored per season. When no season is given, the record is
    removed from the overall season and from any other season that holds the
    same completion. When a season is given, only that season's copy is
    removed.

    All parameters on this command must be an exact match,
    partially matching the parameters is not supported.

    /remove-record [--season <season name>] [--map <map name>] [--user <user ID>] [--reason <reason>] <run name>

    Has a shorthand format of:
    /remove-record <run name>
    /remove-record <map name> <run name>
    /remove-record <season name> <map name> <run name>

    Administrators with the timerun management flag can remove another
    player's record with:
    /remove-record <run name> --user <user id> --reason <reason>
    A reason is required when removing another player's record.)";

  const auto def = std::move(ETJump::CommandParser::CommandDefinition::create("remove-record", desc)
                               .addOption("season", "s",
                                          "Season to remove the record from. Default is the "
                                          "overall season, cascading into any other season which "
                                          "has the targeted record.",
                                          ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                               .addOption("map", "m", "Map to remove the record from. Default is the current map.",
                                          ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                               .addOption("run", "r", "Run to remove the record from.",
                                          ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                               .addOption("user", "u",
                                          "User ID of the record owner. Only administrators (flag 'T') "
                                          "can remove other players' records. Default is your own user ID.",
                                          ETJump::CommandParser::OptionDefinition::Type::Integer, false)
                               .addOption("reason", "re",
                                          "Reason for the removal. Optional when removing your own "
                                          "records, required when removing another player's record.",
                                          ETJump::CommandParser::OptionDefinition::Type::MultiToken, false));

  const auto args       = Container::skipFirstN(*argv, 1);
  const auto optCommand = ETJump::getOptCommand("remove-record", clientNum, def, &args);

  if (!optCommand.has_value()) {
    return false;
  }

  const auto &command = optCommand.value();

  const auto optSeason = command.getOptional("season");
  const auto optMap    = command.getOptional("map");
  const auto optRun    = command.getOptional("run");
  const auto optUser   = command.getOptional("user");
  const auto optReason = command.getOptional("reason");

  std::string season;
  std::string map;
  std::string run;

  if (command.extraArgs.size() >= 3) {
    season = command.extraArgs[0];
    map    = command.extraArgs[1];
    run    = command.extraArgs[2];
  } else if (command.extraArgs.size() == 2) {
    map = command.extraArgs[0];
    run = command.extraArgs[1];
  } else if (command.extraArgs.size() == 1) {
    run = command.extraArgs[0];
  }

  if (run.empty()) {
    if (!optRun.has_value()) {
      Printer::chat(clientNum, "^3remove-record: ^7operation failed. Check "
                               "console for more information.");
      Printer::console(clientNum, "Required option 'run' was not specified.\n");
      return false;
    }

    run = optRun.value().text;
  }

  if (season.empty()) {
    season = optSeason.has_value() ? optSeason.value().text : "";
  }

  if (map.empty()) {
    map = optMap.has_value() ? optMap.value().text : level.rawmapname;
  }

#ifdef NEW_AUTH
  const int32_t callerId = game.sessionV2->getID(clientNum);
#else
  const int32_t callerId = ETJump::session->GetId(ent);
#endif

  // should not happen, console can't call this
  if (callerId <= 0) {
    Printer::chat(clientNum, "^3remove-record: ^7Failed to fetch user ID - try reconnecting. If the "
                             "problem persists, please report this to the developers.\n");
    return false;
  }

#ifdef NEW_AUTH
  const bool isAdmin = game.sessionV2->hasPermission(ent, CommandFlags::TIMERUN_MANAGEMENT);
#else
  const bool isAdmin = ETJump::session->HasPermission(ent, CommandFlags::TIMERUN_MANAGEMENT);
#endif

  if (optUser.has_value() && optUser.value().integer != callerId && !isAdmin) {
    Printer::chat(clientNum, "^3remove-record: ^7you must be an administrator "
                             "to remove another player's record.");
    return false;
  }

  int32_t userId = callerId;

  if (optUser.has_value()) {
    userId = optUser.value().integer;

    if (userId <= 0) {
      Printer::chat(clientNum, "^3remove-record: ^7user ID must be a positive number.");
      return false;
    }
  }

  std::optional<std::string> reason;

  if (optReason.has_value()) {
    const std::string text = StringUtils::trim(optReason.value().text);

    if (!text.empty()) {
      reason = text;
    }
  }

  if (userId != callerId && !reason.has_value()) {
    Printer::chat(clientNum, "^3remove-record: ^7a reason is required when "
                             "removing another player's record.");
    return false;
  }

  game.timerunV2->removeRecord(
    {clientNum, std::move(season), std::move(map), std::move(run), userId, callerId, std::move(reason)});

  return true;
}

static bool listRemovedRecords(gentity_t *ent, Arguments argv) {
  // these are console commands but to make them more accessible
  // they were also made admin commands
  // server can't call these as they expect clientNum
  if (!ent) {
    return false;
  }

  const int32_t clientNum = ClientNum(ent);

  const auto *const desc = R"(Lists removed timerun records.

    /list-removed-records [--user <user ID>] [--removed-by <user ID>] [--map <map>] [--run <run>] [--season <season>]

    Has a shorthand format of:
    /list-removed-records <user ID>
    /list-removed-records <map> <user ID>
    /list-removed-records <map> <run> <user ID>
    /list-removed-records <season> <map> <run> <user ID>)";

  const auto def =
    std::move(ETJump::CommandParser::CommandDefinition::create("list-removed-records", desc)
                .addOption("user", "u", "Only list the records belonging to this user ID.",
                           ETJump::CommandParser::OptionDefinition::Type::Integer, false)
                .addOption("removed-by", "rb", "Only list the records removed by this user ID.",
                           ETJump::CommandParser::OptionDefinition::Type::Integer, false)
                .addOption("map", "m", "Only list removed records from given map.",
                           ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                .addOption("run", "r", "Only list removed records from given run.",
                           ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                .addOption("season", "s", "Only list removed records from given season.",
                           ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                .addOption("page", "p", "Which page of removed records to show.",
                           ETJump::CommandParser::OptionDefinition::Type::Integer, false)
                .addOption("page-size", "ps", "How many records to show per page. Default is 10, max is 25.",
                           ETJump::CommandParser::OptionDefinition::Type::Integer, false));

  const auto args       = Container::skipFirstN(*argv, 1);
  const auto optCommand = ETJump::getOptCommand("list-removed-records", clientNum, def, &args);

  if (!optCommand.has_value()) {
    return false;
  }

  const auto &command = optCommand.value();

  const auto optSeason    = command.getOptional("season");
  const auto optMap       = command.getOptional("map");
  const auto optRun       = command.getOptional("run");
  const auto optUser      = command.getOptional("user");
  const auto optRemovedBy = command.getOptional("removed-by");
  const auto optPage      = command.getOptional("page");
  const auto optPageSize  = command.getOptional("page-size");

#ifdef NEW_AUTH
  const int32_t callerId = game.sessionV2->getID(clientNum);
#else
  const int32_t callerId = ETJump::session->GetId(clientNum);
#endif

  // should not happen, console can't call this
  if (callerId <= 0) {
    Printer::chat(clientNum, "^3list-removed-records: ^7Failed to fetch user ID - try reconnecting. "
                             "If the problem persists, please report this to the developers.\n");
    return false;
  }

  std::string season;
  std::string map;
  std::string run;
  std::optional<int32_t> userID;
  std::optional<int32_t> removedBy;

  if (command.extraArgs.size() >= 4) {
    season = command.extraArgs[0];
    map    = command.extraArgs[1];
    run    = command.extraArgs[2];
    userID = Q_atoi(command.extraArgs[3]);
  } else if (command.extraArgs.size() == 3) {
    map    = command.extraArgs[0];
    run    = command.extraArgs[1];
    userID = Q_atoi(command.extraArgs[2]);
  } else if (command.extraArgs.size() == 2) {
    map    = command.extraArgs[0];
    userID = Q_atoi(command.extraArgs[1]);
  } else if (command.extraArgs.size() == 1) {
    userID = Q_atoi(command.extraArgs[0]);
  }

  if (season.empty()) {
    season = optSeason.has_value() ? optSeason.value().text : "";
  }

  if (map.empty()) {
    map = optMap.has_value() ? optMap.value().text : "";
  }

  if (run.empty()) {
    run = optRun.has_value() ? optRun.value().text : "";
  }

  if ((optUser.has_value() && optUser.value().integer <= 0) || (userID.has_value() && userID.value() <= 0)) {
    Printer::chat(clientNum, "^3list-removed-records: ^7user ID must be a positive number.");
    return false;
  }

  if (optUser.has_value()) {
    userID = optUser.value().integer;
  }

  if (optRemovedBy.has_value()) {
    removedBy = optRemovedBy.value().integer;

    if (removedBy <= 0) {
      Printer::chat(clientNum, "^3list-removed-records: ^7removed-by must be a positive number.");
      return false;
    }
  }

  const int32_t page     = std::max(optPage.has_value() ? optPage.value().integer : 1, 1);
  const int32_t pageSize = std::clamp(optPageSize.has_value() ? optPageSize.value().integer : 10, 1, 25);

  game.timerunV2->listRemovedRecords(
    {clientNum, callerId, std::move(season), std::move(map), std::move(run), userID, removedBy, page, pageSize});

  return true;
}

static bool restoreRecord(gentity_t *ent, Arguments argv) {
  // these are console commands but to make them more accessible
  // they were also made admin commands
  // server can't call these as they expect clientNum
  if (!ent) {
    return false;
  }

  const int32_t clientNum = ClientNum(ent);

  const auto *const desc = R"(Restores a removed timerun record.

    When targeting a record that is present in multiple seasons, the restoration
    cascades and restores all the copies of the record present in other seasons.

    If restoration results in a conflict, using --force will restore the removed
    record in place of the conflicting one(s), and moves the record(s) being replaced
    to the removed records database.

    You can only restore records you have removed yourself, unless you have the
    timerun management admin flag.

    /restore-record [--id <ID>] [--force]

    Has a shorthand format of:
    /restore-record <ID>)";

  const auto def = std::move(ETJump::CommandParser::CommandDefinition::create("restore-record", desc)
                               .addOption("id", "i", "The record ID to restore.",
                                          ETJump::CommandParser::OptionDefinition::Type::Integer, true, 0)
                               .addOption("force", "f",
                                          "Force the restoration in case of a conflict, moving the "
                                          "conflicting record to the removed records in place of "
                                          "the restored one.",
                                          ETJump::CommandParser::OptionDefinition::Type::Boolean, false));

  const auto args       = Container::skipFirstN(*argv, 1);
  const auto optCommand = ETJump::getOptCommand("restore-record", clientNum, def, &args);

  if (!optCommand.has_value()) {
    return false;
  }

  const auto &command = optCommand.value();

  const int32_t recordId = command.getOptional("id").value().integer;
  const auto optForce    = command.getOptional("force");
  const bool force       = optForce.has_value() ? optForce.value().boolean : false;

#ifdef NEW_AUTH
  const int32_t callerId = game.sessionV2->getID(clientNum);
#else
  const int32_t callerId = ETJump::session->GetId(clientNum);
#endif

  // should not happen, console can't call this
  if (callerId <= 0) {
    Printer::chat(clientNum, "^3restore-record: ^7Failed to fetch user ID - try reconnecting. If "
                             "the problem persists, please report this to the developers.\n");
    return false;
  }

#ifdef NEW_AUTH
  const bool isAdmin = game.sessionV2->hasPermission(ent, CommandFlags::TIMERUN_MANAGEMENT);
#else
  const bool isAdmin = ETJump::session->HasPermission(ent, CommandFlags::TIMERUN_MANAGEMENT);
#endif

  game.timerunV2->restoreRecord({clientNum, callerId, recordId, force, isAdmin});

  return true;
}

static bool removeSegment(gentity_t *ent, Arguments argv) {
  if (!ent) {
    return false;
  }

  const int32_t clientNum = ClientNum(ent);

  const auto *const desc = R"(Removes a recorded best timerun segment.
    Removed segments are archived in the timerun database, not completely removed.

    Segments are stored per season. When no season is given, the segment is
    removed from the default season and from any other season that holds a copy
    of the same split. When a season is given, only that season's copy is
    removed.

    /remove-segment --season <season name> --map <map name> --run <run name> --segment <segment>
    --user <user ID> --reason <reason>

    Map, run and season names must match exactly. Partially matching the
    parameters is not supported.

    Has a shorthand format of:
    /remove-segment <run name> <segment>
    /remove-segment <map name> <run name> <segment>
    /remove-segment <season name> <map name> <run name> <segment>

    Administrators with the timerun management flag can remove another
    player's segment with:
    /remove-segment <run name> <segment> --user <user id> --reason <reason>
    A reason is required when removing another player's segment.)";

  const auto def = std::move(ETJump::CommandParser::CommandDefinition::create("remove-segment", desc)
                               .addOption("season", "s",
                                          "Season to remove the segment from. Default is the "
                                          "overall season, cascading the removal to any season that "
                                          "also holds a copy of the same segment.",
                                          ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                               .addOption("map", "m", "Map to remove the segment from. Default is the current map.",
                                          ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                               .addOption("run", "r", "Run to remove the segment from.",
                                          ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                               .addOption("user", "u",
                                          "User ID of the segment owner. Only administrators (flag "
                                          "'T') can remove other players' segments. Default is your "
                                          "own user ID.",
                                          ETJump::CommandParser::OptionDefinition::Type::Integer, false)
                               .addOption("reason", "re",
                                          "Reason for the removal. Optional when removing your own "
                                          "segments, required when removing another player's segment.",
                                          ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                               .addOption("segment", "sg", "The segment to remove.",
                                          ETJump::CommandParser::OptionDefinition::Type::Integer, false));

  const auto args       = Container::skipFirstN(*argv, 1);
  const auto optCommand = ETJump::getOptCommand("remove-segment", clientNum, def, &args);

  if (!optCommand.has_value()) {
    return false;
  }

  const auto &command = optCommand.value();

  const auto optSeason  = command.getOptional("season");
  const auto optMap     = command.getOptional("map");
  const auto optRun     = command.getOptional("run");
  const auto optUser    = command.getOptional("user");
  const auto optReason  = command.getOptional("reason");
  const auto optSegment = command.getOptional("segment");

  std::string season;
  std::string map;
  std::string run;
  std::optional<int32_t> segment;

  if (command.extraArgs.size() >= 4) {
    season  = command.extraArgs[0];
    map     = command.extraArgs[1];
    run     = command.extraArgs[2];
    segment = Q_atoi(command.extraArgs[3]);
  } else if (command.extraArgs.size() == 3) {
    map     = command.extraArgs[0];
    run     = command.extraArgs[1];
    segment = Q_atoi(command.extraArgs[2]);
  } else if (command.extraArgs.size() == 2) {
    run     = command.extraArgs[0];
    segment = Q_atoi(command.extraArgs[1]);
  } else if (command.extraArgs.size() == 1) {
    run = command.extraArgs[0];
  }

  if (season.empty()) {
    season = optSeason.has_value() ? optSeason.value().text : "";
  }

  if (map.empty()) {
    map = optMap.has_value() ? optMap.value().text : level.rawmapname;
  }

  if (run.empty() && optRun.has_value()) {
    run = optRun.value().text;
  }

  if (!segment.has_value() && optSegment.has_value()) {
    segment = optSegment.value().integer;
  }

  if (run.empty()) {
    Printer::chat(clientNum, "^3remove-segment: ^7operation failed. Check "
                             "console for more information.");
    Printer::console(clientNum, "Required option 'run' was not specified.\n");
    return false;
  }

  if (!segment.has_value()) {
    Printer::chat(clientNum, "^3remove-segment: ^7operation failed. Check "
                             "console for more information.");
    Printer::console(clientNum, "Required option 'segment' was not specified.\n");
    return false;
  }

  if (segment.value() <= 0) {
    Printer::chat(clientNum, "^3remove-segment: ^7segment must be a positive number.");
    return false;
  }

#ifdef NEW_AUTH
  const int32_t callerId = game.sessionV2->getID(clientNum);
#else
  const int32_t callerId = ETJump::session->GetId(ent);
#endif

  if (callerId <= 0) {
    Printer::chat(clientNum, "^3remove-segment: ^7Failed to fetch user ID - try reconnecting. If "
                             "the problem persists, please report this to the developers.\n");
    return false;
  }

#ifdef NEW_AUTH
  const bool isAdmin = game.sessionV2->hasPermission(ent, CommandFlags::TIMERUN_MANAGEMENT);
#else
  const bool isAdmin = ETJump::session->HasPermission(ent, CommandFlags::TIMERUN_MANAGEMENT);
#endif

  if (optUser.has_value() && optUser.value().integer != callerId && !isAdmin) {
    Printer::chat(clientNum, "^3remove-segment: ^7you must be an administrator "
                             "to remove another player's segment.");
    return false;
  }

  int32_t userId = callerId;

  if (optUser.has_value()) {
    userId = optUser.value().integer;

    if (userId <= 0) {
      Printer::chat(clientNum, "^3remove-segment: ^7user ID must be a positive number.");
      return false;
    }
  }

  std::optional<std::string> reason;

  if (optReason.has_value()) {
    const std::string text = StringUtils::trim(optReason.value().text);

    if (!text.empty()) {
      reason = text;
    }
  }

  if (userId != callerId && !reason.has_value()) {
    Printer::chat(clientNum, "^3remove-segment: ^7a reason is required when "
                             "removing another player's segment.");
    return false;
  }

  game.timerunV2->removeSegment({clientNum, std::move(season), std::move(map), std::move(run), userId, segment.value(),
                                 callerId, std::move(reason)});

  return true;
}

static bool restoreSegment(gentity_t *ent, Arguments argv) {
  if (!ent) {
    return false;
  }

  const int32_t clientNum = ClientNum(ent);

  const auto *const desc = R"(Restores a removed best timerun segment.

    Restoring the default season's copy cascades and restores the copies of that
    same split present in other seasons. Targeting a specific season's copy
    restores only that season.

    If restoration results in a conflict, using --force will restore the removed
    segment in place of the conflicting one(s), and moves the segment being
    replaced to the removed segments database.

    You can only restore segments you have removed yourself, unless you have the
    timerun management admin flag.

    /restore-segment --id <ID> --force

    Has a shorthand format of:
    /restore-segment <ID>)";

  const auto def = std::move(ETJump::CommandParser::CommandDefinition::create("restore-segment", desc)
                               .addOption("id", "i", "The segment ID to restore.",
                                          ETJump::CommandParser::OptionDefinition::Type::Integer, true, 0)
                               .addOption("force", "f",
                                          "Force the restoration in case of a conflict, moving the "
                                          "conflicting segment to the removed segments database in "
                                          "place of the restored one.",
                                          ETJump::CommandParser::OptionDefinition::Type::Boolean, false));

  const auto args       = Container::skipFirstN(*argv, 1);
  const auto optCommand = ETJump::getOptCommand("restore-segment", clientNum, def, &args);

  if (!optCommand.has_value()) {
    return false;
  }

  const auto &command = optCommand.value();

  const int32_t segmentId = command.getOptional("id").value().integer;
  const auto optForce     = command.getOptional("force");
  const bool force        = optForce.has_value() ? optForce.value().boolean : false;

#ifdef NEW_AUTH
  const int32_t callerId = game.sessionV2->getID(clientNum);
#else
  const int32_t callerId = ETJump::session->GetId(clientNum);
#endif

  if (callerId <= 0) {
    Printer::chat(clientNum, "^3restore-segment: ^7Failed to fetch user ID - try reconnecting. If "
                             "the problem persists, please report this to the developers.\n");
    return false;
  }

#ifdef NEW_AUTH
  const bool isAdmin = game.sessionV2->hasPermission(ent, CommandFlags::TIMERUN_MANAGEMENT);
#else
  const bool isAdmin = ETJump::session->HasPermission(ent, CommandFlags::TIMERUN_MANAGEMENT);
#endif

  game.timerunV2->restoreSegment({clientNum, callerId, segmentId, force, isAdmin});

  return true;
}

static bool listRemovedSegments(gentity_t *ent, Arguments argv) {
  if (!ent) {
    return false;
  }

  const int32_t clientNum = ClientNum(ent);

  const auto *const desc = R"(Lists removed best timerun segments.

    /list-removed-segments --season <season>  --map <map name> --run <run name> --segment <segment>
    --user <user ID> --removed-by <user ID>

    Has a shorthand format of:
    /list-removed-segments <user ID>
    /list-removed-segments <map> <user ID>
    /list-removed-segments <map> <run> <user ID>
    /list-removed-segments <season> <map> <run> <user ID>)";

  const auto def =
    std::move(ETJump::CommandParser::CommandDefinition::create("list-removed-segments", desc)
                .addOption("user", "u", "Only list the segments belonging to this user ID.",
                           ETJump::CommandParser::OptionDefinition::Type::Integer, false)
                .addOption("removed-by", "rb", "Only list the segments removed by this user ID.",
                           ETJump::CommandParser::OptionDefinition::Type::Integer, false)
                .addOption("map", "m", "Only list removed segments from given map.",
                           ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                .addOption("run", "r", "Only list removed segments from given run.",
                           ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                .addOption("season", "s", "Only list removed segments from given season.",
                           ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
                .addOption("segment", "sg", "Only list this segment.",
                           ETJump::CommandParser::OptionDefinition::Type::Integer, false)
                .addOption("page", "p", "Which page of removed segments to show.",
                           ETJump::CommandParser::OptionDefinition::Type::Integer, false)
                .addOption("page-size", "ps", "How many segments to show per page. Default is 10, max is 25.",
                           ETJump::CommandParser::OptionDefinition::Type::Integer, false));

  const auto args       = Container::skipFirstN(*argv, 1);
  const auto optCommand = ETJump::getOptCommand("list-removed-segments", clientNum, def, &args);

  if (!optCommand.has_value()) {
    return false;
  }

  const auto &command = optCommand.value();

  const auto optSeason    = command.getOptional("season");
  const auto optMap       = command.getOptional("map");
  const auto optRun       = command.getOptional("run");
  const auto optUser      = command.getOptional("user");
  const auto optRemovedBy = command.getOptional("removed-by");
  const auto optSegment   = command.getOptional("segment");
  const auto optPage      = command.getOptional("page");
  const auto optPageSize  = command.getOptional("page-size");

#ifdef NEW_AUTH
  const int32_t callerId = game.sessionV2->getID(clientNum);
#else
  const int32_t callerId = ETJump::session->GetId(clientNum);
#endif

  if (callerId <= 0) {
    Printer::chat(clientNum, "^3list-removed-segments: ^7Failed to fetch user ID - try "
                             "reconnecting. "
                             "If the problem persists, please report this to the developers.\n");
    return false;
  }

  std::string season;
  std::string map;
  std::string run;
  std::optional<int32_t> userId;
  std::optional<int32_t> removedBy;
  std::optional<int32_t> segment;

  if (command.extraArgs.size() >= 4) {
    season = command.extraArgs[0];
    map    = command.extraArgs[1];
    run    = command.extraArgs[2];
    userId = Q_atoi(command.extraArgs[3]);
  } else if (command.extraArgs.size() == 3) {
    map    = command.extraArgs[0];
    run    = command.extraArgs[1];
    userId = Q_atoi(command.extraArgs[2]);
  } else if (command.extraArgs.size() == 2) {
    map    = command.extraArgs[0];
    userId = Q_atoi(command.extraArgs[1]);
  } else if (command.extraArgs.size() == 1) {
    userId = Q_atoi(command.extraArgs[0]);
  }

  if (season.empty()) {
    season = optSeason.has_value() ? optSeason.value().text : "";
  }

  if (map.empty()) {
    map = optMap.has_value() ? optMap.value().text : "";
  }

  if (run.empty()) {
    run = optRun.has_value() ? optRun.value().text : "";
  }

  if ((optUser.has_value() && optUser.value().integer <= 0) || (userId.has_value() && userId.value() <= 0)) {
    Printer::chat(clientNum, "^3list-removed-segments: ^7user ID must be a positive number.");
    return false;
  }

  if (optUser.has_value()) {
    userId = optUser.value().integer;
  }

  if (optRemovedBy.has_value()) {
    removedBy = optRemovedBy.value().integer;

    if (removedBy <= 0) {
      Printer::chat(clientNum, "^3list-removed-segments: ^7removed-by must be a positive number.");
      return false;
    }
  }

  if (optSegment.has_value()) {
    segment = optSegment.value().integer;

    if (segment <= 0) {
      Printer::chat(clientNum, "^3list-removed-segments: ^7segment must be a positive number.");
      return false;
    }
  }

  const int32_t page     = std::max(optPage.has_value() ? optPage.value().integer : 1, 1);
  const int32_t pageSize = std::clamp(optPageSize.has_value() ? optPageSize.value().integer : 10, 1, 25);

  game.timerunV2->listRemovedSegments({clientNum, callerId, std::move(season), std::move(map), std::move(run), userId,
                                       removedBy, segment, page, pageSize});

  return true;
}

bool LoadCheckpoints(gentity_t *ent, Arguments argv) {
  // these are console commands but to make them more accessible
  // they were also made admin commands
  // server can't call these as they expect clientNum
  if (!ent) {
    return false;
  }
  auto args = Container::skipFirstN(*argv, 1);
  auto optCommand =
    getOptCommand("loadcheckpoints", ClientNum(ent),
                  ETJump::CommandParser::CommandDefinition::create(
                    "loadcheckpoints", "Load checkpoints from an existing record.\n    /loadcheckpoints "
                                       "--run <run name> --rank <rank>\n\n"
                                       "    Has a shorthand format of:\n"
                                       "    /loadcheckpoints <run name> <rank>\n"
                                       "    /loadcheckpoints <run name>")
                    .addOption("run", "r", "Name of the run to load the records from.",
                               ETJump::CommandParser::OptionDefinition::Type::Token, true, 0)
                    .addOption("rank", "rk",
                               "Rank to load checkpoints from. Defaults to 1. Value -1 "
                               "clears loaded checkpoints.",
                               ETJump::CommandParser::OptionDefinition::Type::Integer, false, 1),
                  &args);

  if (!optCommand.has_value()) {
    return true;
  }

  const auto &runName = optCommand.value().options.at("run").text;
  auto optRank        = optCommand.value().getOptional("rank");
  auto rank           = optRank.has_value() ? optRank.value().integer : 1;

  game.timerunV2->loadCheckpoints(ClientNum(ent), level.rawmapname, runName, rank);

  return true;
}

bool GetChatReplay(gentity_t *ent, Arguments argv) {
  game.chatReplay->sendChatMessages(ent);
  return true;
}

static bool sendMaplist(gentity_t *ent, Arguments argv) {
  std::string mapList      = StringUtils::join(game.mapStatistics->getMaps(), " ");
  const std::string prefix = "maplist ";
  const size_t msgLen      = Printer::BYTES_PER_PACKET - prefix.length() - 1;

  // split to multiple commands to ensure client gets the full list
  // each command is prefixed with 'maplist' so client recognizes
  // this command is part of the map list, and parses it correctly
  auto splits = StringUtils::wrapWords(mapList, ' ', msgLen);
  for (auto &split : splits) {
    split.insert(0, prefix);
    trap_SendServerCommand(ClientNum(ent), std::string(split + '\n').c_str());
  }

  return true;
}

static bool sendNumCustomvotes(gentity_t *ent, Arguments argv) {
  const auto numlists = static_cast<int>(game.customMapVotes->getNumVotelists());
  trap_SendServerCommand(ClientNum(ent), va("numcustomvotes %i\n", numlists));
  return true;
}

static bool sendCustomvoteInfo(gentity_t *ent, Arguments argv) {
  if (argv->size() < 2) {
    Printer::console(ent, "^3%s: ^7no list given as an argument.\n", __func__);
    return false;
  }

  const int index        = Q_atoi(argv->at(1).c_str());
  const auto *const list = game.customMapVotes->getVotelistByIndex(index);

  if (list == nullptr) {
    Printer::console(ent, "^3%s: ^7no list with a given index ^3'%i'^7.\n", __func__, index);
    return false;
  }

  const std::string prefix = "customvotelist";
  const int clientNum      = ClientNum(ent);

  /* The commands sent to client consist of following fields:
   *
   * cmd <type> <field> <data>
   *
   * Each command includes the list type as the first argument, so client
   * knows which list the data in this command belongs to. This way we can
   * ensure the client can construct the complete struct for any given list,
   * regardless of the order in which the packets arrive in. They *should*
   * arrive sequentially in the order we send them, this is just extra
   * guarantee.
   */

  const std::string cmd = StringUtils::format("%s \"%s\"", prefix, list->type);

  // we could omit the type from the end here, but this simplifies parsing
  const std::string typeCmd = StringUtils::format("%s %s \"%s\"\n", cmd, ETJump::CUSTOMVOTE_TYPE, list->type);
  const std::string cvTextCmd =
    StringUtils::format("%s %s \"%s\"\n", cmd, ETJump::CUSTOMVOTE_CVTEXT, list->callvoteText);

  trap_SendServerCommand(clientNum, typeCmd.c_str());
  trap_SendServerCommand(clientNum, cvTextCmd.c_str());

  const std::string serverMapsCmd = StringUtils::format("%s %s ", cmd, ETJump::CUSTOMVOTE_SERVERMAPS);
  const std::string otherMapsCmd  = StringUtils::format("%s %s ", cmd, ETJump::CUSTOMVOTE_OTHERMAPS);

  const std::string serverMaps = StringUtils::join(list->mapsOnServer, " ");
  const std::string otherMaps  = StringUtils::join(list->otherMaps, " ");

  // we have to check if the combined string would be over max message length,
  // because we need to always attach the command prefix in front
  if (serverMapsCmd.length() + serverMaps.length() > Printer::BYTES_PER_PACKET - 1) {
    const auto splits = StringUtils::wrapWords(serverMaps, ' ', Printer::BYTES_PER_PACKET - serverMapsCmd.length() - 1);

    for (const auto &split : splits) {
      trap_SendServerCommand(clientNum, (serverMapsCmd + split + '\n').c_str());
    }
  } else {
    trap_SendServerCommand(clientNum, (serverMapsCmd + serverMaps + '\n').c_str());
  }

  if (otherMapsCmd.length() + otherMaps.length() > Printer::BYTES_PER_PACKET) {
    const auto splits = StringUtils::wrapWords(otherMaps, ' ', Printer::BYTES_PER_PACKET - otherMapsCmd.length() - 1);

    for (const auto &split : splits) {
      trap_SendServerCommand(clientNum, (otherMapsCmd + split + '\n').c_str());
    }
  } else {
    trap_SendServerCommand(clientNum, (otherMapsCmd + otherMaps + '\n').c_str());
  }

  return true;
}

static bool loadPos(gentity_t *ent, Arguments argv) {
  if (argv->size() < 2) {
    Printer::center(ent, "Invalid ^3loadpos ^7command");
    return false;
  }

  if (!g_cheats.integer) {
    Printer::center(ent, "^3loadpos ^7cannot be used without cheats");
    return false;
  }

  if (ent->client->sess.sessionTeam == TEAM_SPECTATOR) {
    Printer::center(ent, "^3loadpos ^7cannot be used while spectating");
    return false;
  }

  ETJump::SavePosHandler::execSaveposCommand(ent, Container::skipFirstN(*argv, 1));
  return true;
}
} // namespace ClientCommands

void PrintManual(gentity_t *ent, const std::string &command) {
  if (ent) {
    Printer::chat(ent, "^3%s: ^7check console for more information.", command);
    trap_SendServerCommand(ClientNum(ent), va("manual %s", command.c_str()));
  } else {
    int i   = 0;
    int len = sizeof(commandManuals) / sizeof(commandManuals[0]);
    for (i = 0; i < len; i++) {
      if (!Q_stricmp(commandManuals[i].cmd, command.c_str())) {
        G_Printf("%s\n\nUsage:\n%s\n\nDescription:\n%s\n", commandManuals[i].cmd, commandManuals[i].usage,
                 commandManuals[i].description);
        return;
      }
    }
    if (i == len) {
      G_Printf("Couldn't find manual for command \"%s\"\n", command.c_str());
    }
  }
}

static bool IsTargetHigherLevel(gentity_t *ent, gentity_t *target, bool equalIsHigher) {
  if (!ent) {
    return false;
  }

  if (equalIsHigher) {
#ifdef NEW_AUTH
    return game.sessionV2->getLevel(ent) <= game.sessionV2->getLevel(target);
#else
    return ETJump::session->GetLevel(ent) <= ETJump::session->GetLevel(target);
#endif
  }

#ifdef NEW_AUTH
  return game.sessionV2->getLevel(ent) < game.sessionV2->getLevel(target);
#else
  return ETJump::session->GetLevel(ent) < ETJump::session->GetLevel(target);
#endif
}

#ifndef NEW_AUTH
// only used by the old auth system's commands
bool IsTargetHigherLevel(gentity_t *ent, unsigned id, bool equalIsHigher) {
  if (equalIsHigher) {
    return ETJump::session->GetLevel(ent) <= ETJump::session->GetLevelById(id);
  }

  return ETJump::session->GetLevel(ent) < ETJump::session->GetLevelById(id);
}
#endif

namespace AdminCommands {
const int CMDS_OPEN     = 1;
const int GREETING_OPEN = 2;
const int TITLE_OPEN    = 4;

namespace Updated {
/*
const unsigned NONE      = 0;
const unsigned LEVEL     = 0x00001;
const unsigned LAST_SEEN = 0x00002;
const unsigned NAME      = 0x00004;
*/
const unsigned TITLE    = 0x00008;
const unsigned COMMANDS = 0x00010;
const unsigned GREETING = 0x00020;
} // namespace Updated

bool Admintest(gentity_t *ent, Arguments argv) {
  if (!ent) {
    // TODO: remove? this is kinda useless
    Printer::chatAll("^3admintest: ^7console is a level ? user.");
    return true;
  }

#ifdef NEW_AUTH
  const int32_t clientNum = ClientNum(ent);

  const auto *const user  = game.sessionV2->getUser(clientNum);
  const auto *const level = game.sessionV2->getLevel(clientNum);

  if (!user || !level) {
    Printer::chat(clientNum, "^3admintest: ^7failed to get user and/or level. This is a "
                             "bug, please report this to the developers.");
    return true;
  }

  Printer::chatAll(StringUtils::format("^3admintest: ^7%s^7 is a level ^3%i ^7user (%s^7).", ent->client->pers.netname,
                                       level->level, !user->title.empty() ? user->title : level->name));
#else
  ETJump::session->PrintAdmintest(ent);
#endif
  return true;
}

bool AddLevel(gentity_t *ent, Arguments argv) {
  // !addlevel [level] -cmds [commands] -greeting [greeting] -title [title]
  if (argv->size() < 2) {
    PrintManual(ent, "addlevel");
    return false;
  }
  int open = 0;

  int level = 0;
  std::string commands;
  std::string greeting;
  std::string title;

  if (!ToInt(argv->at(1), level)) {
    Printer::chat(ent, "^3addlevel: ^7'%s^7' is not an integer.", argv->at(1));
    return false;
  }

  if (argv->size() > 2) {
    auto it = argv->begin() + 2;

    while (it != argv->end()) {
      if (*it == "-cmds" && it + 1 != argv->end()) {
        open = CMDS_OPEN;
      } else if (*it == "-greeting" && it + 1 != argv->end()) {
        open = GREETING_OPEN;
      } else if (*it == "-title" && it + 1 != argv->end()) {
        open = TITLE_OPEN;
      } else {
        switch (open) {
          case 0:
            Printer::chat(ent, "^3addlevel: ^7ignored argument '%s^7'.", *it);
            break;
          case CMDS_OPEN:
            commands += *it;
            break;
          case GREETING_OPEN:
            greeting += *it + " ";
            break;
          case TITLE_OPEN:
            title += *it + " ";
            break;
          default:
            break;
        }
      }

      it++;
    }

    greeting = StringUtils::trimEnd(greeting);
    title    = StringUtils::trimEnd(title);
  }

  if (!game.levels->Add(level, std::move(title), std::move(commands), std::move(greeting))) {
    Printer::chat(ent, "^3addlevel: ^7" + game.levels->ErrorMessage());
    return false;
  }

  Printer::chat(ent, "^3addlevel: ^7added level %d.", level);

  return true;
}

bool Ball8(gentity_t *ent, Arguments argv) {
  static const std::string Magical8BallResponses[] = {"It is certain",
                                                      "It is decidedly so",
                                                      "Without a doubt",
                                                      "Yes - definitely",
                                                      "You may rely on it",

                                                      "As I see it, yes",
                                                      "Most likely",
                                                      "Outlook good",
                                                      "Signs point to yes",
                                                      "Yes",

                                                      "Reply hazy, try again",
                                                      "Ask again later",
                                                      "Better not tell you now",
                                                      "Cannot predict now",
                                                      "Concentrate and ask again",

                                                      "Don't count on it",
                                                      "My reply is no",
                                                      "My sources say no",
                                                      "Outlook not so good",
                                                      "Very doubtful"};

  constexpr int DELAY_8BALL = 3000; // in milliseconds

  if (ent && ent->client->last8BallTime + DELAY_8BALL > level.time) {
    const int remainingSeconds = std::ceil((ent->client->last8BallTime + DELAY_8BALL - level.time) / 1000.0);
    Printer::chat(ent, "^3!8ball: ^7you must wait %s before using !8ball again.",
                  StringUtils::getSecondsString(remainingSeconds));
    return false;
  }

  if (argv->size() == 1) {
    PrintManual(ent, "8ball");
    return false;
  }

  int random         = rand() % 20;
  const int POSITIVE = 10;
  const int NO_IDEA  = 15;
  std::string msg;

  if (random < POSITIVE) {
    msg += "^3Magical 8 Ball: ^2" + Magical8BallResponses[random];
  } else if (random < NO_IDEA) {
    msg += "^3Magical 8 Ball: ^3" + Magical8BallResponses[random];
  } else {
    msg += "^3Magical 8 Ball: ^1" + Magical8BallResponses[random];
  }

  Printer::chatAll(msg);

  if (ent) {
    ent->client->last8BallTime = level.time;
  }
  return true;
}

bool Ban(gentity_t *ent, Arguments argv) {
  if (argv->size() == 1) {
    PrintManual(ent, "ban");
    return false;
  }

#ifdef NEW_AUTH
  int32_t id        = -1;
  gentity_t *target = nullptr;
  std::string err;
  int32_t timeArg   = 2;
  int32_t reasonArg = 3;

  // offline ban, target by user id
  if (StringUtils::iEqual(argv->at(1), "-id")) {
    if (argv->size() < 3) {
      PrintManual(ent, "ban");
      return false;
    }

    id = Q_atoi(argv->at(2));
    timeArg++;
    reasonArg++;
  } else {
    target = PlayerGentityFromString(argv->at(1), err);

    if (!target) {
      Printer::chat(ent, "^3ban: ^7no player with name " + argv->at(1));
      return false;
    }

    id = game.sessionV2->getID(ClientNum(target));

    if (id == -1) {
      Printer::chat(
        ent, StringUtils::format("^3ban: ^7failed to get user ID for player %s^7.", target->client->pers.netname));
      return false;
    }
  }

  int64_t expires = 0;

  if (argv->size() > timeArg) {
    try {
      expires = std::stoll(argv->at(timeArg));

      if (expires < 0) {
        Printer::chat(ent, "^3ban: ^7time cannot be negative.");
        return false;
      }
    } catch (const std::invalid_argument &e) {
      Printer::chat(ent, "^3ban: ^7time is not a number.");
      return false;
    } catch (const std::out_of_range &e) {
      Printer::chat(ent, "^3ban: ^7time is out of range.");
      return false;
    }
  }

  std::string reason = "Banned by admin.";

  // concatenate the rest of the arguments as a 'reason',
  // so it works even when not typed in quotes
  if (argv->size() > reasonArg) {
    reason = StringUtils::join(Container::skipFirstN(*argv, reasonArg), " ");
  }

  ETJump::UserModels::BanParams params{};

  params.id       = id;
  params.bannedBy = ent ? ent->client->pers.netname : "Server console";
  params.expires  = expires;
  params.reason   = reason;

  if (target) {
    params.targetClientNum = ClientNum(target);
  }

  game.sessionV2->ban(ent, params);

#else

  // ban permanently
  time_t t;
  time(&t);
  std::string err;
  gentity_t *player = PlayerGentityFromString(argv->at(1).c_str(), err);

  if (!player) {
    Printer::chat(ent, "^3ban: ^7no player with name " + argv->at(1));
    return false;
  }

  if (IsTargetHigherLevel(ent, player, true)) {
    Printer::chat(ent, "^3ban: ^7you cannot ban a fellow admin.");
    return false;
  }

  unsigned expires   = 0;
  std::string reason = "Banned by admin.";

  // !ban <name> <time> <reason>
  if (argv->size() >= 3) {
    if (!ToUnsigned(argv->at(2), expires)) {
      // TODO: 10m, 2h etc.
      Printer::chat(ent, "^3ban: ^7time was not a number.");
      return false;
    }

    if (expires != 0) {
      expires = static_cast<unsigned>(t) + expires;
    }
  }

  if (argv->size() >= 4) {
    reason = "";
    for (size_t i = 3; i < argv->size(); i++) {
      if (i + 1 == argv->size()) {
        reason += argv->at(i);
      } else {
        reason += argv->at(i) + " ";
      }
    }
  }
  if (!ETJump::session->Ban(ent, player, expires, std::move(reason))) {
    Printer::chat(ent, "^3ban: ^7" + ETJump::session->GetMessage());
    return false;
  }

  trap_DropClient(ClientNum(player), "You are banned", 0);
#endif

  return true;
}

bool Cancelvote(gentity_t *ent, Arguments argv) {
  if (level.voteInfo.voteTime) {
    level.voteInfo.voteCanceled = qtrue;
    Printer::chatAll("^3cancelvote: ^7vote has been canceled.");
  } else {
    Printer::chat(ent, "^3cancelvote: ^7no vote in progress.");
  }
  return true;
}

bool DeleteLevel(gentity_t *ent, Arguments argv) {
  if (argv->size() != 2) {
    PrintManual(ent, "deletelevel");
    return false;
  }

  int level = 0;
  if (!ToInt(argv->at(1), level)) {
    Printer::chat(ent, "^3deletelevel: ^7'%s^7' is not an integer.", argv->at(1));
    return false;
  }

  // calling 'game.levels->Delete()' here isn't really compatible
  // with the new session handling as we need to be able to dereference
  // the level pointer at a later time, so instead we explicitly
  // check jf the level exists here, and call delete later when it's safe
#ifdef NEW_AUTH
  if (level == 0) {
    Printer::chat(ent, "^3deletelevel: ^7you may not delete the default level.");
    return false;
  }

  if (!game.levels->LevelExists(level)) {
    Printer::chat(ent, StringUtils::format("^3deletelevel: ^7level ^3%i ^7doesn't exist.", level));
    return false;
  }

  game.sessionV2->deleteLevel(ent, level);
#else
  if (!game.levels->Delete(level)) {
    Printer::chat(ent, "^3deletelevel: ^7couldn't find level.");
    return false;
  }

  int usersWithLevel = ETJump::session->LevelDeleted(level);

  Printer::chat(ent, "^3deletelevel: ^7deleted level. Set %s to level 0.",
                StringUtils::getPluralizedString(usersWithLevel, "user"));

#endif
  return true;
}

bool EditCommands(gentity_t *ent, Arguments argv) {
  // !editcommands level +command|-command +command|-command etc.
  if (argv->size() < 3) {
    PrintManual(ent, "editcommands");
    return false;
  }

  int level = 0;
  if (!ToInt(argv->at(1), level)) {
    Printer::chat(ent, "^3editcommands: ^7defined level '%s' is not an integer.", (*argv)[1]);
    return false;
  }

  if (!game.levels->LevelExists(level)) {
    Printer::chat(ent, "^3editcommands: ^7level %s does not exist.", (*argv)[1]);
    return false;
  }

  auto it  = argv->begin() + 2;
  auto end = argv->end();

  std::string currentPermissions = game.levels->GetLevel(level)->commands;

  bool add = true;
  std::string currentCommand;
  std::string addCommands    = "+";
  std::string deleteCommands = "-";
  for (; it != end; it++) {
    if ((*it)[0] == '-') {
      add            = false;
      currentCommand = (*it).substr(1);
    } else if ((*it)[0] == '+') {
      add            = true;
      currentCommand = (*it).substr(1);
    } else {
      add            = true;
      currentCommand = (*it);
    }
    char flag = game.commands->FindCommandFlag(currentCommand);
    if (flag == 0) {
      Printer::chat(ent, "^3editcommands: ^7command '%s' doesn't match any known command.", currentCommand);
      continue;
    }
    if (add) {
      addCommands += flag;
    } else {
      deleteCommands += flag;
    }
  }

  std::string duplicateFlags;
  for (char addCommand : addCommands) {
    if (deleteCommands.find(addCommand) != std::string::npos) {
      Printer::chat(ent,
                    "^3editcommands: ^7ignoring command flag '%c'. Are you "
                    "trying to add or delete it?",
                    addCommand);
      duplicateFlags.push_back(addCommand);
    }
  }

  if (duplicateFlags.length() > 0) {
    std::string temp;
    for (char addCommand : addCommands) {
      if (duplicateFlags.find(addCommand) == std::string::npos) {
        temp += addCommand;
      }
    }
    addCommands = temp;

    temp.clear();
    for (char deleteCommand : deleteCommands) {
      if (duplicateFlags.find(deleteCommand) == std::string::npos) {
        temp += deleteCommand;
      }
    }
    deleteCommands = std::move(temp);
  }

  // always has + in it
  if (addCommands.length() > 1) {
    currentPermissions += addCommands;
  }
  // always has - in it
  if (deleteCommands.length() > 1) {
    currentPermissions += deleteCommands;
  }
  game.levels->Edit(level, "", currentPermissions, "", 1);

  Printer::chat(ent, "^3editcommands: ^7edited level %s permissions. New permissions are: %s", (*argv)[1],
                game.levels->GetLevel(level)->commands);
  return true;
}

bool EditLevel(gentity_t *ent, Arguments argv) {
  if (argv->size() < 4) {
    PrintManual(ent, "editlevel");
    return false;
  }

  int updated = 0;
  int open    = 0;

  int adminLevel = 0;
  std::string commands;
  std::string greeting;
  std::string title;

  if (!ToInt(argv->at(1), adminLevel)) {
    Printer::chat(ent, "^3editlevel: ^7'%s^7' is not an integer.", argv->at(1));
    return false;
  }

  if (argv->size() > 2) {
    ConstArgIter it = argv->begin() + 2;

    while (it != argv->end()) {
      if (*it == "-cmds" && it + 1 != argv->end()) {
        open     = CMDS_OPEN;
        updated |= CMDS_OPEN;
      } else if (*it == "-greeting" && it + 1 != argv->end()) {
        open     = GREETING_OPEN;
        updated |= GREETING_OPEN;
      } else if (*it == "-title" && it + 1 != argv->end()) {
        open     = TITLE_OPEN;
        updated |= TITLE_OPEN;
      } else if (*it == "-clear" && it + 1 != argv->end()) {
        ConstArgIter nextIt = it + 1;
        if (*nextIt == "cmds") {
          commands  = "";
          updated  |= CMDS_OPEN;

        } else if (*nextIt == "greeting") {
          greeting  = "";
          updated  |= GREETING_OPEN;
        } else if (*nextIt == "title") {
          title    = "";
          updated |= TITLE_OPEN;
        } else {
          it++;
        }
      } else {
        switch (open) {
          case 0:
            if (updated == 0) {
              Printer::chat(ent, "^3editlevel: ^7ignored argument '%s^7'.", *it);
            }

            break;
          case CMDS_OPEN:
            commands += *it;
            break;
          case GREETING_OPEN:
            greeting += *it + " ";
            break;
          case TITLE_OPEN:
            title += *it + " ";
            break;
          default:
            break;
        }
      }

      it++;
    }

    greeting = StringUtils::trimEnd(greeting);
    title    = StringUtils::trimEnd(title);
  }

  game.levels->Edit(adminLevel, title, commands, greeting, updated);

  for (int i = 0; i < level.numConnectedClients; i++) {
    int num = level.sortedClients[i];

#ifdef NEW_AUTH
    game.sessionV2->parsePermissions(num);
#else
    ETJump::session->ParsePermissions(num);
#endif
  }

  Printer::chat(ent, "^3editlevel: ^7updated level %d.", adminLevel);
  return true;
}

bool EditUser(gentity_t *ent, Arguments argv) {
  if (argv->size() < 4) {
    PrintManual(ent, "edituser");
    return false;
  }

  unsigned id = 0;
  if (!ToUnsigned(argv->at(1), id)) {
    Printer::chat(ent, "^3edituser: ^7invalid id " + argv->at(1));
    return false;
  }

// We can't really do this here, as we no longer hold all users in memory.
// This means we're doing the command parsing before we verify that the
// given ID is valid, which is of course a slight inefficiency, but I'd
// rather not move all this logic away from here for now and handle parsing
// elsewhere, where we could do a threaded task for the database access.
#ifndef NEW_AUTH
  if (!ETJump::database->UserExists(id)) {
    Printer::chat(ent, "^3edituser: ^7user does not exist.");
    return false;
  }
#endif

  int updated = 0;
  int open    = 0;

  std::string commands;
  std::string greeting;
  std::string title;

  ConstArgIter it = argv->begin() + 2;
  while (it != argv->end()) {
    if (*it == "-cmds" && it + 1 != argv->end()) {
      open     = CMDS_OPEN;
      updated |= Updated::COMMANDS;
    } else if (*it == "-greeting" && it + 1 != argv->end()) {
      open     = GREETING_OPEN;
      updated |= Updated::GREETING;
    } else if (*it == "-title" && it + 1 != argv->end()) {
      open     = TITLE_OPEN;
      updated |= Updated::TITLE;
    } else if (*it == "-clear" && it + 1 != argv->end()) {
      ConstArgIter nextIt = it + 1;
      if (*nextIt == "cmds") {
        commands  = "";
        updated  |= Updated::COMMANDS;
      } else if (*nextIt == "greeting") {
        greeting  = "";
        updated  |= Updated::GREETING;
      } else if (*nextIt == "title") {
        title    = "";
        updated |= Updated::TITLE;
      }
      it++;
    } else {
      switch (open) {
        case 0:
          Printer::chat(ent, "^3edituser: ^7ignored argument '%s^7'.", *it);
          break;
        case CMDS_OPEN:
          commands += *it;
          break;
        case GREETING_OPEN:
          greeting += *it + " ";
          break;
        case TITLE_OPEN:
          title += *it + " ";
          break;
        default:
          break;
      }
    }

    it++;
  }

  greeting = StringUtils::trimEnd(greeting);
  title    = StringUtils::trimEnd(title);

#ifdef NEW_AUTH
  ETJump::UserModels::EditUserParams params{};
  params.id = static_cast<int32_t>(id);

  if (updated & Updated::TITLE) {
    params.title = title;
  }

  if (updated & Updated::COMMANDS) {
    params.commands = commands;
  }

  if (updated & Updated::GREETING) {
    params.greeting = greeting;
  }

  game.sessionV2->editUser(ent, params);
  return true;
#else
  Printer::chat(ent, "^3edituser: ^7updating user %d", id);
  return ETJump::database->UpdateUser(ent, id, commands, greeting, title, updated);
#endif
}

bool FindUser(gentity_t *ent, Arguments argv) {
  if (argv->size() != 2) {
    Printer::chat(ent, "^3usage: ^7!finduser <name>");
    return false;
  }

#ifdef NEW_AUTH
  game.sessionV2->findUser(ent, argv->at(1));
#else
  ETJump::database->FindUser(ent, argv->at(1));
#endif

  return true;
}

bool FindMap(gentity_t *ent, Arguments argv) {
  if (argv->size() < 2) {
    Printer::chat(ent, "^3usage: ^7!findmap <map> [maps per row]");
    return false;
  }

  auto perRow = 3;
  if (argv->size() == 3) {
    try {
      perRow = std::stoi(argv->at(2));
    } catch (...) {
      perRow = 3;
    }

    if (perRow <= 0) {
      Printer::chat(ent, "^3findmap: ^7third argument must be over 0");
      return false;
    }

    if (perRow > 5) {
      perRow = 5;
    }
  }

  auto maps = game.mapStatistics->getMaps();
  std::sort(maps.begin(), maps.end());
  std::vector<std::string> matching;
  for (auto &map : maps) {
    if (map.find(argv->at(1)) != std::string::npos) {
      matching.push_back(map);
    }
  }

  auto mapsOnCurrentRow = 0;
  std::string buffer    = "^zFound ^3" + StringUtils::getPluralizedString(matching.size(), "^zmap") + " matching ^3" +
                          argv->at(1) + "^z:\n^7";
  for (auto &map : matching) {
    // color every other column grey for readability
    buffer += mapsOnCurrentRow % 2 == 0 ? "^7" : "^z";

    ++mapsOnCurrentRow;
    if (mapsOnCurrentRow > perRow) {
      mapsOnCurrentRow  = 1;
      buffer           += StringUtils::format("\n^7%-23s", map);
    } else {
      buffer += StringUtils::format("%-23s", map);
    }
  }

  buffer += "\n";

  Printer::console(ent, buffer);
  return true;
}

bool ListUserNames(gentity_t *ent, Arguments argv) {
  if (argv->size() != 2) {
    Printer::chat(ent, "^3usage: ^7!listusernames <id>");
    return false;
  }

  int id                = 0;
  const std::string arg = StringUtils::sanitize(argv->at(1));

  if (!ToInt(arg, id)) {
    Printer::chat(ent, "^3listusernames: ^7'%s' is not an id", arg);
    return false;
  }

#ifdef NEW_AUTH
  game.sessionV2->listUsernames(ent, id);
#else
  ETJump::database->ListUserNames(ent, id);
#endif
  return true;
}

bool AdminCommands(gentity_t *ent, Arguments argv) {
  Printer::chat(ent, "AdminCommands is not implemented.");
  return true;
}

bool Finger(gentity_t *ent, Arguments argv) {
  if (argv->size() != 2) {
    PrintManual(ent, "finger");
    return false;
  }

  std::string err;
  gentity_t *target = PlayerGentityFromString(argv->at(1), err);
  if (!target) {
    Printer::chat(ent, "^3finger: ^7" + err);
    return false;
  }

#ifdef NEW_AUTH
  const int32_t clientNum = ClientNum(target);

  const auto *const user  = game.sessionV2->getUser(clientNum);
  const auto *const level = game.sessionV2->getLevel(clientNum);

  // we don't have valid user or level if '!finger' is used
  // on a client that hasn't fully connected yet (or if there's a bug ":D")
  if (!user || !level) {
    Printer::chat(ent, "^3finger: ^7please wait until the user has finished connecting.");
    return true;
  }

  Printer::chat(ent, "^3finger: ^7check console for more information.");
  Printer::console(ent, StringUtils::format("^7Name: %s\n"
                                            "^7Original name: %s\n"
                                            "^7ID: %i\n"
                                            "^7Level: %i\n"
                                            "^7Title: %s\n",
                                            target->client->pers.netname, user->name, user->id, level->level,
                                            !user->title.empty() ? user->title : level->name));
#else
  ETJump::session->PrintFinger(ent, target);
#endif
  return true;
}

bool Help(gentity_t *ent, Arguments argv) {
  if (argv->size() == 1) {
    game.commands->List(ent);
  } else {
    PrintManual(ent, argv->at(1));
  }

  return true;
}

bool Kick(gentity_t *ent, Arguments argv) {
  const unsigned MIN_ARGS = 2;
  if (argv->size() < MIN_ARGS) {
    PrintManual(ent, "kick");
    return false;
  }

  std::string error;
  gentity_t *target = PlayerGentityFromString(argv->at(1), error);
  if (!target) {
    Printer::chat(ent, "^3kick: " + error);
    return false;
  }

  if (ent) {
    if (ent == target) {
      Printer::chat(ent, "^3kick: ^7you can't kick yourself.");
      return false;
    }

    if (IsTargetHigherLevel(ent, target, true)) {
      Printer::chat(ent, "^3kick: ^7you can't kick a fellow admin.");
      return false;
    }
  }

  int timeout = 0;
  if (argv->size() >= 3) {
    const std::string timeoutArg = StringUtils::sanitize(argv->at(2));
    if (!ToInt(timeoutArg, timeout)) {
      Printer::chat(ent, "^3kick: ^7invalid timeout '%s' specified.", timeoutArg);
      return false;
    }
  }

  std::string reason;

  if (argv->size() >= 4) {
    const auto reasonArgs = Container::skipFirstN(*argv, 3);
    reason                = StringUtils::join(reasonArgs, " ");
  }

  trap_DropClient(ClientNum(target), reason.c_str(), timeout);
  return true;
}

std::string playedTimeFmtString(int seconds) {
  auto minutes  = seconds / 60;
  seconds      -= minutes * 60;
  auto hours    = minutes / 60;
  minutes      -= hours * 60;
  auto days     = hours / 24;
  hours        -= days * 24;
  auto weeks    = days / 7;
  days         -= weeks * 7;

  std::string str;
  if (weeks) {
    str = StringUtils::getWeeksString(weeks);
  } else if (days) {
    str = StringUtils::getDaysString(days);
  } else if (hours || minutes || seconds) {
    str = StringUtils::getHoursString(hours) + " " + StringUtils::getMinutesString(minutes) + " " +
          StringUtils::getSecondsString(seconds);
  }

  if (str.length() == 0) {
    str = "never";
  }
  return str;
}

bool LeastPlayed(gentity_t *ent, Arguments argv) {
  auto mapsToList = 10;
  if (argv->size() == 2) {
    try {
      mapsToList = std::stoi(argv->at(1), nullptr, 10);
    } catch (const std::invalid_argument &) {
      Printer::chat(ent, "^3Error: ^7'%s^7' is not a number", argv->at(1));
      return false;
    } catch (const std::out_of_range &) {
      mapsToList = 10;
    }

    if (mapsToList <= 0) {
      Printer::chat(ent, "^3leastplayed: ^7second argument must be over 0");
      return false;
    }

    if (mapsToList > 100) {
      mapsToList = 100;
    }
  }

  auto leastPlayed   = game.mapStatistics->getLeastPlayed();
  auto listedMaps    = 0;
  std::string buffer = "^zLeast played maps are:\n"
                       "^gMap                    Played                        "
                       " Last played       Times played\n";
  auto green         = false;
  for (auto &map : leastPlayed) {
    if (listedMaps >= mapsToList) {
      break;
    }

    buffer += green ? "^g" : "^7";
    buffer += StringUtils::format("%-22s %-30s %-17s     %d\n", map->name, playedTimeFmtString(map->secondsPlayed),
                                  Utilities::timestampToString(map->lastPlayed), map->timesPlayed);
    green   = !green;

    ++listedMaps;
  }

  Printer::console(ent, buffer);
  return true;
}

bool LevelInfo(gentity_t *ent, Arguments argv) {
  if (argv->size() == 1) {
    game.levels->PrintLevelInfo(ent);
  } else {
    int level = 0;
    if (!ToInt(argv->at(1), level)) {
      Printer::chat(ent, "^3levelinfo: ^7invalid level.");
      return false;
    }

    game.levels->PrintLevelInfo(ent, level);
  }
  return true;
}

bool ListBans(gentity_t *ent, Arguments argv) {
  int page = 1;

  if (argv->size() > 1) {
    if (!ToInt(argv->at(1), page)) {
      Printer::chat(ent, "^3listbans: ^7page is not a number.");
      return false;
    }
  }

  if (page < 1) {
    page = 1;
  }

#ifdef NEW_AUTH
  game.sessionV2->listBans(ent, page);
#else
  ETJump::database->ListBans(ent, page);
#endif

  return true;
}

bool ListFlags(gentity_t *ent, Arguments argv) {
  game.commands->ListCommandFlags(ent);
  return true;
}

bool ListMaps(gentity_t *ent, Arguments argv) {
  auto perRow = 5;

  if (argv->size() == 2) {
    try {
      perRow = std::stoi(argv->at(1), nullptr, 10);
    } catch (const std::invalid_argument &) {
      Printer::chat(ent, "^3listmaps: ^7'%s^7' is not a number", argv->at(1));
      return false;
    } catch (const std::out_of_range &) {
      perRow = 5;
    }

    if (perRow <= 0) {
      Printer::chat(ent, "^3listmaps: ^7second argument must be over 0");
      return false;
    }

    if (perRow > 5) {
      perRow = 5;
    }
  }

  std::string buffer = "^zListing all maps on server:\n^7";
  auto maps          = game.mapStatistics->getMaps();
  std::sort(maps.begin(), maps.end());
  auto mapsOnCurrentRow = 0;
  for (auto &map : maps) {
    // color every other column grey for readability
    buffer += mapsOnCurrentRow % 2 == 0 ? "^7" : "^z";

    ++mapsOnCurrentRow;
    if (mapsOnCurrentRow > perRow) {
      mapsOnCurrentRow  = 1;
      buffer           += StringUtils::format("\n^7%-23s", map);
    } else {
      buffer += StringUtils::format("%-23s", map);
    }
  }

  buffer += "\n";

  buffer += "\n^zFound ^3" + StringUtils::getPluralizedString(maps.size(), "^zmap") + " on the server.\n";

  Printer::console(ent, buffer);
  return true;
}

bool ListUsers(gentity_t *ent, Arguments argv) {
  int page = 1;

  if (argv->size() > 1) {
    if (!ToInt(argv->at(1), page)) {
      Printer::chat(ent, "^3listusers: ^7page was not a number.");
      return false;
    }
  }

#ifdef NEW_AUTH
  game.sessionV2->listUsers(ent, page);
#else
  ETJump::database->ListUsers(ent, page);
#endif
  return true;
}

bool ListPlayers(gentity_t *ent, Arguments argv) {
  if (argv->size() != 1) {
    return false;
  }

  if (!level.numConnectedClients) {
    Printer::console(ent, "There are currently no connected players.\n");
    return true;
  }

  if (level.numConnectedClients == 1) {
    Printer::console(ent, "^7There is currently 1 connected player.\n");
  } else {
    Printer::console(ent, "^7There are currently %d connected players.\n", level.numConnectedClients);
  }

  std::string msg = "#  ETJumpID  Level  Player\n";

  for (int i = 0; i < level.numConnectedClients; i++) {
    const int clientNum = level.sortedClients[i];
    gentity_t *player   = g_entities + clientNum;

#ifdef NEW_AUTH
    const int32_t id = game.sessionV2->getID(clientNum);
#else
    const int id = ETJump::session->GetId(player);
#endif

    msg += StringUtils::format("^7%-2d %-9s %-6d %-s\n", clientNum, id == -1 ? "-" : std::to_string(id),
#ifdef NEW_AUTH
                               game.sessionV2->getLevel(player),
#else
                               ETJump::session->GetLevel(player),
#endif
                               player->client->pers.netname);
  }

  Printer::console(ent, msg);
  return true;
}

static bool Map(gentity_t *ent, Arguments argv) {
  if (argv->size() != 2) {
    // PrintManual(ent, "map");
    return false;
  }

  const std::string requestedMap = StringUtils::sanitize(argv->at(1), true);

  if (!FileSystem::exists("maps/" + requestedMap + ".bsp")) {
    Printer::chat(ent, "^3map: ^7%s is not on the server.", requestedMap);
    return false;
  }

  if (ETJump::MapStatistics::isBlockedMap(requestedMap)) {
    Printer::chat(ent, "^3map: ^7%s cannot be played on this server.", requestedMap);
    return false;
  }

  trap_SendConsoleCommand(EXEC_APPEND, va("map %s\n", requestedMap.c_str()));
  return true;
}

bool MapInfo(gentity_t *ent, Arguments argv) {
  auto mi         = game.mapStatistics->getMapInformation(argv->size() > 1 ? argv->at(1) : level.rawmapname);
  auto currentMap = game.mapStatistics->getCurrentMap();

  if (mi == nullptr) {
    Printer::chat(ent, "^3mapinfo: ^7Could not find the map");
    return false;
  }

  int seconds = mi->secondsPlayed;
  int minutes = seconds / 60;
  seconds     = seconds - minutes * 60;
  int hours   = minutes / 60;
  minutes     = minutes - hours * 60;
  int days    = hours / 24;
  hours       = hours - days * 24;

  std::string message;
  if (mi == currentMap) {
    message = "^3mapinfo: ^7" + mi->name +
              " is the current map on the server. It has been played for a "
              "total of " +
              StringUtils::getDaysString(days) + " " + StringUtils::getHoursString(hours) + " " +
              StringUtils::getMinutesString(minutes) + " " + StringUtils::getSecondsString(seconds);
  } else {
    if (mi->lastPlayed == 0) {
      message = StringUtils::format("^3mapinfo: ^7%s has never been played.", mi->name);
    } else {
      message = "^3mapinfo: ^7" + mi->name + " was last played on " + Utilities::timestampToString(mi->lastPlayed) +
                ". It has been played for a total of " + StringUtils::getDaysString(days) + " " +
                StringUtils::getHoursString(hours) + " " + StringUtils::getMinutesString(minutes) + " " +
                StringUtils::getSecondsString(seconds);
    }
  }

  Printer::chat(ent, message);
  return true;
}

bool MostPlayed(gentity_t *ent, Arguments argv) {
  auto mapsToList = 10;
  if (argv->size() == 2) {
    try {
      mapsToList = std::stoi(argv->at(1), nullptr, 10);
    } catch (const std::invalid_argument &) {
      Printer::chat(ent, "^3Error: ^7'%s^7' is not a number", argv->at(1));
      return false;
    } catch (const std::out_of_range &) {
      mapsToList = 10;
    }

    if (mapsToList <= 0) {
      Printer::chat(ent, "^3mostplayed: ^7second argument must be over 0");
      return false;
    }

    if (mapsToList > 100) {
      mapsToList = 100;
    }
  }

  auto mostPlayed    = game.mapStatistics->getMostPlayed();
  auto listedMaps    = 0;
  std::string buffer = "^zMost played maps are:\n"
                       "^gMap                    Played                        "
                       " Last played       Times played\n";
  auto green         = false;
  for (auto &map : mostPlayed) {
    if (listedMaps >= mapsToList) {
      break;
    }

    buffer += green ? "^g" : "^7";
    buffer += StringUtils::format("%-22s %-30s %-17s     %d\n", map->name, playedTimeFmtString(map->secondsPlayed),
                                  Utilities::timestampToString(map->lastPlayed), map->timesPlayed);
    green   = !green;

    ++listedMaps;
  }

  Printer::console(ent, buffer);

  return true;
}

void MutePlayer(gentity_t *target) {
  target->client->sess.muted = qtrue;

#ifdef NEW_AUTH
  game.sessionV2->addMute(ClientNum(target));
#else
  char userinfo[MAX_INFO_STRING] = "\0";
  char *ip                       = NULL;

  trap_GetUserinfo(target - g_entities, userinfo, sizeof(userinfo));
  ip = Info_ValueForKey(userinfo, "ip");

  G_AddIpMute(ip);
#endif
}

bool Mute(gentity_t *ent, Arguments argv) {
  if (argv->size() != 2) {
    PrintManual(ent, "mute");
    return false;
  }

  std::string errorMsg;

  gentity_t *target = PlayerGentityFromString(argv->at(1), errorMsg);

  if (!target) {
    Printer::chat(ent, "^3!mute: ^7" + errorMsg);
    return false;
  }

  if (ent) {
    if (ent == target) {
      Printer::chat(ent, "^3mute: ^7you cannot mute yourself.");
      return false;
    }

    if (IsTargetHigherLevel(ent, target, true)) {
      Printer::chat(ent, "^3mute: ^7you cannot mute a fellow admin.");
      return false;
    }
  }

  if (target->client->sess.muted == qtrue) {
    Printer::chat(ent, "^3mute: %s ^7is already muted.", target->client->pers.netname);
    return false;
  }

  MutePlayer(target);
  Printer::center(target, "^5You've been muted");
  Printer::chat(ent, "%s ^7has been muted.", target->client->pers.netname);
  return true;
}

static bool Noclip(gentity_t *ent, Arguments argv) {
  if (!g_cheats.integer &&
      game.worldspawn->resolvedKeysForClient(ent).noNoclip == ETJump::AreaOpts::FORBID_EVERYWHERE) {
    Printer::chat(ent, "^3noclip: ^7noclip is disabled on this map.");
    return false;
  }

  if (argv->size() == 1) {
    if (!ent) {
      return false;
    }

    if (!g_cheats.integer) {
      if (ent->client->sess.timerunActive) {
        Printer::chat(ent, "^3noclip: ^7cheats are disabled while timerun is active.");
        return false;
      }

      if (Utilities::inNoNoclipArea(ent)) {
        Printer::chat(ent, "^3noclip: ^7not allowed inside this area.\n");
        return false;
      }
    }

    ent->client->noclip = ent->client->noclip ? qfalse : qtrue;
  } else {
    int count = 1;
    if (argv->size() == 3) {
      if (!ToInt(argv->at(2), count)) {
        count = 1;
      }
    }
    std::string err;
    gentity_t *other = PlayerGentityFromString(argv->at(1), err);
    if (!other) {
      Printer::chat(ent, "^3noclip: ^7" + err);
      return false;
    }

    if (!g_cheats.integer && other->client->sess.timerunActive) {
      Printer::chat(other, "^3noclip: ^7cheats are disabled while timerun is active.");
      return false;
    }

    if (count > 1) {
      Printer::chat(other, "^3noclip: ^7you can use /noclip %d times.", count);
      Printer::chat(ent, "^3noclip: ^7%s^7 can use /noclip %d times.", other->client->pers.netname, count);
    } else if (count < 0) {
      Printer::chat(other, "^3noclip: ^7you can use /noclip infinitely.");
      Printer::chat(ent, "^3noclip: ^7%s^7 can use /noclip infinitely.", other->client->pers.netname);
    } else {
      Printer::chat(other, "^3noclip: ^7you can use /noclip once.");
      Printer::chat(ent, "^3noclip: ^7%s^7 can use /noclip once.", other->client->pers.netname);
    }

    other->client->pers.noclipCount = count;
  }

  return true;
}

bool Passvote(gentity_t *ent, Arguments argv) {
  if (level.voteInfo.voteTime) {
    if (level.voteInfo.vote_fn == ETJump::G_RockTheVote_v) {
      Printer::chat(ent, "^3passvote:^7 %s cannot be force passed.", level.voteInfo.voteString);
    } else {
      level.voteInfo.forcePass = qtrue;
      Printer::chatAll("^3passvote:^7 vote has been passed.");
    }
  } else {
    Printer::chat(ent, "^3passvote:^7 no vote in progress.");
  }
  return qtrue;
}

bool ReadConfig(gentity_t *ent, Arguments argv) {
  Printer::chat(ent, "ReadConfig is not implemented.");
  return true;
}

bool Rename(gentity_t *ent, Arguments argv) {
  if (argv->size() < 3) {
    PrintManual(ent, "rename");
    return false;
  }

  std::string err;
  gentity_t *target = PlayerGentityFromString(argv->at(1), err);
  if (!target) {
    Printer::chat(ent, "^3rename: ^7" + err);
    return false;
  }

  if (ent) {
    if (IsTargetHigherLevel(ent, target, true)) {
      if (ent != target) {
        Printer::chat(ent, "^3rename: ^7you cannot rename a fellow admin.");
        return false;
      }
    }

    if (ent != target) {
      target->client->forceRename = true;
    }
  }

  const std::string newName = StringUtils::join(Container::skipFirstN(*argv, 2), " ");

  if (newName.length() > MAX_NETNAME) {
    Printer::chat(ent, "^3rename: ^7new name is too long (%i > %i)", newName.length(), MAX_NETNAME);
    return false;
  }

  char userinfo[MAX_INFO_STRING] = "\0";
  const int cn                   = ClientNum(target);
  trap_GetUserinfo(cn, userinfo, sizeof(userinfo));

  const char *oldName = Info_ValueForKey(userinfo, "name");
  Printer::chatAll("^3rename: ^7%s^7 has been renamed to %s", oldName, newName);
  Info_SetValueForKey(userinfo, "name", newName.c_str());
  trap_SetUserinfo(cn, userinfo);
  ClientUserinfoChanged(cn);
  trap_SendServerCommand(cn, va("set_name %s", newName.c_str()));
  return true;
}

bool Restart(gentity_t *ent, Arguments argv) {
  Svcmd_ResetMatch_f(qtrue);
  return true;
}

bool SetLevel(gentity_t *ent, Arguments argv) {
  // !setlevel <player> <level>
  // !setlevel -id id level

#ifdef NEW_AUTH
  if (argv->size() < 3) {
    PrintManual(ent, "setlevel");
    return false;
  }

  gentity_t *target = nullptr;
  uint32_t id       = 0;

  if (argv->size() == 3) {
    std::string err;
    target = PlayerGentityFromString(argv->at(1), err);

    if (!target) {
      Printer::chat(ent, err);
      return false;
    }
  } else {
    if (!StringUtils::iEqual(argv->at(1), "-id")) {
      PrintManual(ent, "setlevel");
      return false;
    }

    if (!ToUnsigned(argv->at(2), id)) {
      Printer::chat(ent, "^3setlevel: ^7invalid id " + argv->at(2));
      return false;
    }
  }

  int32_t level    = 0;
  int32_t levelArg = (argv->size() == 3) ? 2 : 3;

  if (!ToInt(argv->at(levelArg), level)) {
    Printer::chat(ent, "^3setlevel: ^7invalid level " + argv->at(levelArg));
    return false;
  }

  if (!game.levels->LevelExists(level)) {
    Printer::chat(ent, "^3setlevel: ^7level does not exist.");
    return false;
  }

  if (ent && level > game.sessionV2->getLevel(ent)) {
    Printer::chat(ent, "^3setlevel: ^7you're not allowed to setlevel higher "
                       "than your own level.");
    return false;
  }

  ETJump::UserModels::SetLevelParams params{};

  params.level = level;

  if (target) {
    params.targetClientNum = ClientNum(target);
  }

  if (id > 0) {
    params.id = id;
  }

  game.sessionV2->setLevel(ent, params);
#else
  if (argv->size() == 3) {
    std::string err;
    gentity_t *target = PlayerGentityFromString(argv->at(1), err);

    if (!target) {
      Printer::chat(ent, err);
      return false;
    }

    int level = 0;
    if (!ToInt(argv->at(2), level)) {
      Printer::chat(ent, "^3setlevel: ^7invalid level %s", argv->at(2));
      return false;
    }

    if (ent) {
      if (IsTargetHigherLevel(ent, target, false)) {
        Printer::chat(ent, "^3setlevel: ^7you can't set the level of a fellow admin.");
        return false;
      }

      if (level > ETJump::session->GetLevel(ent)) {
        Printer::chat(ent, "^3setlevel: ^7you're not allowed to setlevel "
                           "higher than your own level.");
        return false;
      }
    }

    if (!game.levels->LevelExists(level)) {
      Printer::chat(ent, "^3setlevel: ^7level does not exist.");
      return false;
    }

    if (!ETJump::session->SetLevel(target, level)) {
      Printer::chat(ent, "^3setlevel: ^7%s", ETJump::session->GetMessage());
      return false;
    }

    Printer::chat(ent, "^3setlevel: ^7%s^7 is now a level %d user.", target->client->pers.netname, level);
    Printer::chat(target, "^3setlevel: ^7you are now a level %d user.", level);

    return true;
  }

  if (argv->size() == 4) {
    unsigned id = 0;
    if (!ToUnsigned(argv->at(2), id)) {
      Printer::chat(ent, "^3setlevel: ^7invalid id %s", argv->at(2));
      return false;
    }

    if (!ETJump::session->UserExists(id)) {
      Printer::chat(ent, "^3setlevel: ^7user with id %s doesn't exist.", argv->at(2));
      return false;
    }

    int level = 0;
    if (!ToInt(argv->at(3), level)) {
      Printer::chat(ent, "^3setlevel: ^7invalid level %s", argv->at(2));
      return false;
    }

    if (ent) {
      if (IsTargetHigherLevel(ent, id, false)) {
        Printer::chat(ent, "^3setlevel: ^7you can't set the level of a fellow admin.");
        return false;
      }

      if (level > ETJump::session->GetLevel(ent)) {
        Printer::chat(ent, "^3setlevel: ^7you're not allowed to setlevel "
                           "higher than your own level.");
        return false;
      }
    }

    if (!game.levels->LevelExists(level)) {
      Printer::chat(ent, "^3setlevel: ^7level does not exist.");
      return false;
    }

    if (!ETJump::session->SetLevel(id, level)) {
      Printer::chat(ent, "^3setlevel: ^7%s", ETJump::session->GetMessage());
      return false;
    }

    Printer::chat(ent, "^3setlevel: ^7user with id %d is now a level %d user.", id, level);
  }

#endif
  return true;
}

bool Spectate(gentity_t *ent, Arguments argv) {
  if (!ent) {
    return qfalse;
  }

  if (argv->size() != 2) {
    if (ent->client->sess.sessionTeam != TEAM_SPECTATOR) {
      SetTeam(ent, "spectator", qfalse, static_cast<weapon_t>(-1), static_cast<weapon_t>(-1), qfalse);
    }

    return qtrue;
  }

  std::string error;
  // ETJump: match only players that are in game, filter out spectators
  gentity_t *target = PlayerGentityFromString(argv->at(1), error, TEAM_SPECTATOR);

  if (!target) {
    Printer::chat(ent, "^3spectate: ^7" + error);
    return false;
  }

  if (target->client->sess.sessionTeam == TEAM_SPECTATOR) {
    Printer::chat(ent, "^3!spectate:^7 you can't spectate a spectator.");
    return qfalse;
  }

  if (!G_AllowFollow(ent, target)) {
    Printer::chat(ent, "^3!spectate: %s ^7is locked from spectators.", target->client->pers.netname);
    return qfalse;
  }

  if (ent->client->sess.sessionTeam != TEAM_SPECTATOR) {
    SetTeam(ent, "spectator", qfalse, static_cast<weapon_t>(-1), static_cast<weapon_t>(-1), qfalse);
  }

  ent->client->sess.spectatorState  = SPECTATOR_FOLLOW;
  ent->client->sess.spectatorClient = target->client->ps.clientNum;
  return qtrue;
}

bool createToken(gentity_t *ent, Arguments argv) {
  if (ent) {
    if (argv->size() != 3) {
      Printer::chat(ent, "^3usage: ^7!tokens create <easy (e)|medium (m)|hard (h)>");
      return false;
    }
  } else {
    if (argv->size() != 6) {
      Printer::chat(ent, "^3usage: ^7!tokens create <easy (e)|medium (m)|hard "
                         "(h)> <x> <y> <z>");
      return false;
    }
  }

  std::array<float, 3> coordinates{};
  if (argv->size() < 6) {
    VectorCopy(ent->r.currentOrigin, coordinates);
    // move closer to ground, but not quite to ground level
    // to avoid clipping into slopes a bit
    coordinates[2] += ent->client->ps.mins[2] + 2;
  } else {
    try {
      coordinates[0] = std::stof((*argv)[3]);
      coordinates[1] = std::stof((*argv)[4]);
      coordinates[2] = std::stof((*argv)[5]);
    } catch (const std::invalid_argument &) {
      Printer::chat(ent, "^3tokens: ^7coordinates are not numbers.");
      return false;
    } catch (const std::out_of_range &) {
      Printer::chat(ent, "^3tokens: ^7coordinates are out of range.");
      return false;
    }

    if (abs(coordinates[0]) > MAX_MAP_SIZE) {
      Printer::chat(ent, "^3tokens: ^7x coordinate is out of range.");
      return false;
    }
    if (abs(coordinates[1]) > MAX_MAP_SIZE) {
      Printer::chat(ent, "^3tokens: ^7y coordinate is out of range.");
      return false;
    }
    if (abs(coordinates[2]) > MAX_MAP_SIZE) {
      Printer::chat(ent, "^3tokens: ^7z coordinate is out of range.");
      return false;
    }
  }

  ETJump::Tokens::Difficulty difficulty;
  if ((*argv)[2] == "easy" || ((*argv)[2]) == "e") {
    difficulty = ETJump::Tokens::Easy;
  } else if ((*argv)[2] == "medium" || ((*argv)[2]) == "m") {
    difficulty = ETJump::Tokens::Medium;
  } else if ((*argv)[2] == "hard" || ((*argv)[2]) == "h") {
    difficulty = ETJump::Tokens::Hard;
  } else {
    Printer::chat(ent, "^3tokens: ^7difficulty must be either easy (e), medium "
                       "(m) or hard (h)");
    return false;
  }

  Printer::chat(ent, "Creating a token at (%f, %f, %f) for difficulty '%s'", coordinates[0], coordinates[1],
                coordinates[2], ETJump::Tokens::tokenDifficultyToString(difficulty));

  auto result = game.tokens->createToken(difficulty, coordinates);
  if (!result.first) {
    Printer::chat(ent, "^3error: ^7" + result.second);
    return false;
  }
  return true;
}

bool moveToken(gentity_t *ent) {
  if (!ent) {
    Printer::chat(ent, "^3usage: ^7!tokens move can only be used by players.");
    return false;
  }
  std::array<float, 3> coordinates{};
  VectorCopy(ent->r.currentOrigin, coordinates);
  // move closer to ground, but not quite to ground level
  // to avoid clipping into slopes a bit
  coordinates[2] += ent->client->ps.mins[2] + 2;

  const auto result = game.tokens->moveNearestToken(coordinates);
  if (!result.first) {
    Printer::chat(ent, "^3error: ^7" + result.second);
    return false;
  }

  Printer::chat(ent, "^3tokens: ^7" + result.second);

  return true;
}

bool deleteToken(gentity_t *ent, Arguments argv) {
  if (!ent) {
    if (argv->size() != 4) {
      Printer::chat(ent, "^3usage: ^7!tokens <delete> <easy (e)|medium (m)|hard (h)> <1-6>");
      return false;
    }
  }

  if (argv->size() == 2) {
    std::array<float, 3> coordinates{};
    VectorCopy(ent->r.currentOrigin, coordinates);
    const auto result = game.tokens->deleteNearestToken(coordinates);
    if (!result.first) {
      Printer::chat(ent, "^3error: ^7" + result.second);
      return false;
    }

    Printer::chat(ent, "^3tokens: ^7" + result.second);

    return true;
  }

  if (argv->size() == 4) {
    ETJump::Tokens::Difficulty difficulty;
    if ((*argv)[2] == "easy" || ((*argv)[2]) == "e") {
      difficulty = ETJump::Tokens::Easy;
    } else if ((*argv)[2] == "medium" || ((*argv)[2]) == "m") {
      difficulty = ETJump::Tokens::Medium;
    } else if ((*argv)[2] == "hard" || ((*argv)[2]) == "h") {
      difficulty = ETJump::Tokens::Hard;
    } else {
      Printer::chat(ent, "^3tokens: ^7difficulty must be either easy (e), "
                         "medium (m) or hard (h)");
      return false;
    }

    auto num                 = 1;
    const std::string numArg = StringUtils::sanitize((*argv)[3]);

    try {
      num = std::stoi(numArg);
    } catch (const std::invalid_argument &) {
      Printer::chat(ent, "^3tokens: ^7%s is not a number.", numArg);
      return false;
    } catch (const std::out_of_range &) {
      Printer::chat(ent, "^3tokens: ^7%s is out of range (too large).", numArg);
      return false;
    }

    if (num < 1 || num > ETJump::MAX_TOKENS_PER_DIFFICULTY) {
      Printer::chat(
        ent, StringUtils::format("^3tokens: ^7number should be between 1 and %i.", ETJump::MAX_TOKENS_PER_DIFFICULTY));
      return false;
    }

    Printer::chat(ent, "^3tokens: ^7deleting token %s #%d", (*argv)[2], num);
    auto result = game.tokens->deleteToken(difficulty, num - 1);

    if (!result.first) {
      Printer::chat(ent, "^3error: ^7" + result.second);
      return false;
    }

    Printer::chat(ent, "^3tokens: ^7" + result.second);

    return true;
  }
  return true;
}

bool Tokens(gentity_t *ent, Arguments argv) {
  if (!g_tokensMode.integer) {
    Printer::chat(ent, "^3tokens: ^7tokens mode is disabled. Set g_tokensMode "
                       "'1' and restart map to enable tokens mode.");
    return false;
  }

  if (ent) {
    if (argv->size() < 2) {
      Printer::chat(ent, "^3usage: ^7check console for more information");
      Printer::console(ent, "^7!tokens create <easy (e)|medium (m)|hard (h)> ^9| Creates a "
                            "new token\n"
                            "^7!tokens move ^9| Moves nearest token to your location\n"
                            "^7!tokens delete ^9| Deletes nearest token to your location\n"
                            "^7!tokens delete <easy (e)|medium (m)|hard (h)> <1-6> ^9| "
                            "Deletes specified token\n");
      return false;
    }
  } else {
    if (argv->size() < 4) {
      Printer::console(ent, "^3usage: \n"
                            "^7!tokens <easy (e)|medium (m)|hard (h)> <difficulty> <x> <y> <z>\n"
                            "!tokens <delete> <easy (e)|medium (m)|hard (h)> <1-6>\n");
      return false;
    }
  }

  if ((*argv)[1] == "create") {
    return createToken(ent, argv);
  }

  if ((*argv)[1] == "move") {
    return moveToken(ent);
  }

  if ((*argv)[1] == "delete") {
    return deleteToken(ent, argv);
  }

  return true;
}

bool Unban(gentity_t *ent, Arguments argv) {
  if (argv->size() == 1) {
    PrintManual(ent, "unban");
    return false;
  }

  int id;
  if (!ToInt(argv->at(1), id)) {
    Printer::chat(ent, "^3unban: ^7id is not a number.");
    return false;
  }

#ifdef NEW_AUTH

  game.sessionV2->unban(ent, id);

#else

  if (!ETJump::database->Unban(ent, id)) {
    Printer::chat(ent, "^3unban: ^7%s", ETJump::database->GetMessage());
    return false;
  }

  Printer::chat(ent, "^3unban: ^7removed ban with id %s", argv->at(1));
#endif

  return true;
}

bool Unmute(gentity_t *ent, Arguments argv) {
  if (argv->size() != 2) {
    PrintManual(ent, "unmute");
    return false;
  }

  std::string error;
  gentity_t *target = PlayerGentityFromString(argv->at(1), error);
  if (!target) {
    Printer::chat(ent, "^3unmute: ^7" + error);
    return false;
  }

  if (!target->client->sess.muted) {
    Printer::chat(ent, "^3unmute: ^7target is not muted.");
    return false;
  }

  target->client->sess.muted = qfalse;

#ifdef NEW_AUTH
  game.sessionV2->removeMute(ClientNum(target));
#else
  char *ip                       = NULL;
  char userinfo[MAX_INFO_STRING] = "\0";
  trap_GetUserinfo(ClientNum(target), userinfo, sizeof(userinfo));
  ip = Info_ValueForKey(userinfo, "ip");

  G_RemoveIPMute(ip);
#endif

  Printer::center(target, "^5You've been unmuted.");
  Printer::chatAll("%s ^7has been unmuted.", target->client->pers.netname);

  return true;
}

bool UserInfo(gentity_t *ent, Arguments argv) {
  if (argv->size() == 1) {
    PrintManual(ent, "userinfo");
    return false;
  }

  int id;
  if (!ToInt(argv->at(1), id)) {
    Printer::chat(ent, "^3userinfo: ^7id was not a number.");
    return false;
  }

#ifdef NEW_AUTH
  game.sessionV2->userInfo(ent, id);
#else
  ETJump::database->UserInfo(ent, id);
#endif

  return true;
}

#ifdef NEW_AUTH
bool MigrateUser(gentity_t *ent, Arguments argv) {
  if (argv->size() != 3) {
    PrintManual(ent, "migrate-user");
    return false;
  }

  int oldId = 0;
  int newId = 0;

  if (!ToInt(argv->at(1), oldId) || oldId <= 0) {
    Printer::chat(ent, "^3migrate-user: ^7invalid user ID " + argv->at(1));
    return false;
  }

  if (!ToInt(argv->at(2), newId) || newId <= 0) {
    Printer::chat(ent, "^3migrate-user: ^7invalid user ID " + argv->at(2));
    return false;
  }

  if (oldId == newId) {
    Printer::chat(ent, "^3migrate-user: ^7user IDs must be different.");
    return false;
  }

  game.sessionV2->migrateUser(ent, oldId, newId);
  return true;
}
#endif

bool MoverScale(gentity_t *ent, Arguments argv) {
  auto moverScaleValue = g_moverScale.value;
  if (argv->size() > 1) {
    if (!ToFloat(argv->at(1), moverScaleValue)) {
      moverScaleValue = 1.0f;
    }
    // scale range 0.1 - 5.0
    if (moverScaleValue > 5.0f) {
      moverScaleValue = 5.0f;
    } else if (moverScaleValue < 0.1f) {
      moverScaleValue = 0.1f;
    }
    trap_Cvar_Set("g_moverScale", va("%f", moverScaleValue));
  }

  Printer::chat(ent, "^3Mover scale is set to: ^7%f", moverScaleValue);
  return true;
}

bool NewMaps(gentity_t *ent, Arguments argv) {
  auto numMaps = 5;
  if (argv->size() > 1) {
    try {
      numMaps = std::stoi(argv->at(1), nullptr, 10);
    } catch (const std::invalid_argument &) {
      Printer::chat(ent, "^3newmaps: ^7%s^7 is not a number", argv->at(1));
      return false;
    } catch (const std::out_of_range &) {
      numMaps = 5;
    }

    if (numMaps <= 0) {
      Printer::chat(ent, "^3newmaps: ^7second argument must be over 0");
      return false;
    }

    if (numMaps > 50) {
      numMaps = 50;
    }
  }

  auto maps     = game.mapStatistics->getMaps();
  int totalMaps = static_cast<int>(maps.size());

  // very unlikely but can potentially happen
  if (numMaps > totalMaps) {
    numMaps = totalMaps;
  }

  std::string buffer = "^zLatest ^3" + StringUtils::getPluralizedString(numMaps, "^zmap") + " added to server:\n\n";
  int lines          = 0;
  for (int i = numMaps; i > 0; i--) {
    buffer += lines % 2 == 0 ? "^7" : "^z";
    buffer += StringUtils::format("%s\n", maps.at(totalMaps - i));
    lines++;
  }

  Printer::console(ent, buffer);
  return true;
}

static bool TimerunAddSeason(gentity_t *ent, Arguments argv) {
  const int clientNum = ent ? ClientNum(ent) : Printer::CONSOLE_CLIENT_NUMBER;

  // All commands should be refactored to use this but will do this like
  // this for now
  auto def = std::move(
    ETJump::CommandParser::CommandDefinition::create("add-season", "Adds a new timerun season\n    !add-season --name "
                                                                   "<name> --start-date <2000-01-01>")
      .addOption("name", "n", "Name of the season to add", ETJump::CommandParser::OptionDefinition::Type::MultiToken,
                 true)
      .addOption("start-date", "sd",
                 "Start date for the timerun season in YYYY-MM-DD format "
                 "(e.g. 2000-01-01)",
                 ETJump::CommandParser::OptionDefinition::Type::Date, true)
      .addOption("end-date-exclusive", "ed",
                 "End date for the timerun season in YYYY-MM-DD format "
                 "(e.g. 2000-01-01)",
                 ETJump::CommandParser::OptionDefinition::Type::Date, false));
  auto optCommand = getOptCommand("add-season", clientNum, def, argv);

  if (!optCommand.has_value()) {
    return true;
  }

  auto command = std::move(optCommand.value());

  const auto &name = command.options.at("name").text;
  auto start       = command.options.at("start-date").date;
  auto end =
    command.options.count("end-date-exclusive") > 0
      ? std::make_optional<TimeUtils::Time>(TimeUtils::Time::fromDate(command.options.at("end-date-exclusive").date))
      : std::nullopt;

  if (end.has_value()) {
    if ((*end).date < start) {
      Printer::chat(clientNum, "^3addseason: ^7Start time `%s` is after end time `%s`", start.toDateString(),
                    end.value().date.toDateString());
      return true;
    }
  }

  ETJump::Timerun::AddSeasonParams params{};
  params.clientNum = clientNum;
  params.startTime = TimeUtils::Time::fromDate(start);
  params.endTime   = std::move(end);
  params.name      = name;

  game.timerunV2->addSeason(params);

  return true;
}

static bool TimerunEditSeason(gentity_t *ent, Arguments argv) {
  const int clientNum = ent ? ClientNum(ent) : Printer::CONSOLE_CLIENT_NUMBER;

  auto def =
    std::move(ETJump::CommandParser::CommandDefinition::create("edit-season", "Edit an existing timerun season")
                .addOption("name", "n", "Name of the season to edit",
                           ETJump::CommandParser::OptionDefinition::Type::MultiToken, true)
                .addOption("start-date", "sd",
                           "Start date for the timerun season in YYYY-MM-DD format "
                           "(e.g. 2000-01-01)",
                           ETJump::CommandParser::OptionDefinition::Type::Date, false)
                .addOption("end-date", "ed",
                           "End date for the timerun season in YYYY-MM-DD format "
                           "(e.g. 2000-01-01)",
                           ETJump::CommandParser::OptionDefinition::Type::Date, false));

  auto optCommand = getOptCommand("edit-season", clientNum, def, argv);

  if (!optCommand.has_value()) {
    return true;
  }

  auto command = std::move(optCommand.value());

  const auto &name = command.options["name"].text;
  auto start       = command.getOptional("start-date");
  auto end         = command.getOptional("end-date");

  const auto &startTime = start.has_value()
                            ? std::make_optional<TimeUtils::Time>(TimeUtils::Time::fromDate(start.value().date))
                            : std::nullopt;
  const auto &endTime =
    end.has_value() ? std::make_optional<TimeUtils::Time>(TimeUtils::Time::fromDate(end.value().date)) : std::nullopt;

  game.timerunV2->editSeason({clientNum, name, startTime, endTime});

  return true;
}

static bool TimerunDeleteSeason(gentity_t *ent, Arguments argv) {
  const int clientNum = ent ? ClientNum(ent) : Printer::CONSOLE_CLIENT_NUMBER;

  auto def = std::move(ETJump::CommandParser::CommandDefinition::create(
                         "delete-season", "Delete a season. This will delete all the records "
                                          "within the season, including the records that have "
                                          "been removed via /remove-record.")
                         .addOption("name", "n", "Exact name of the season to delete",
                                    ETJump::CommandParser::OptionDefinition::Type::MultiToken, true));

  auto optCommand = getOptCommand("delete-season", clientNum, def, argv);
  if (!optCommand.has_value()) {
    return true;
  }

  auto command     = std::move(optCommand.value());
  const auto &name = command.options["name"].text;

  game.timerunV2->deleteSeason(clientNum, StringUtils::toLowerCase(name));

  return true;
}

static bool RockTheVote(gentity_t *ent, Arguments argv) {
  if (!ent) {
    return false;
  }

  std::string cmd = "callvote rtv";

  if (argv->size() > 1) {
    cmd += " " + argv->at(1);
  }

  trap_SendServerCommand(ClientNum(ent), cmd.c_str());
  return true;
}

// ensures custom vote command options are valid
bool validateCustomVoteCommand(const std::string &cmdName, const int &clientNum,
                               const ETJump::CommandParser::Command &command) {
  bool commandOk = true;

  for (const auto &op : command.options) {
    if (StringUtils::sanitize(op.second.text).empty()) {
      Printer::chat(clientNum, "^3%s: ^7'%s' cannot be empty.", cmdName, op.first);
      commandOk = false;
    }

    if (op.first == "name" && !ETJump::isValidVoteString(op.second.text)) {
      Printer::chat(clientNum, "^3%s: ^7%s '%s' contains invalid characters.", cmdName, op.first, op.second.text);
      commandOk = false;
    }
  }

  return commandOk;
}

static bool addCustomVote(gentity_t *ent, Arguments argv) {
  const int clientNum = ent ? ClientNum(ent) : Printer::CONSOLE_CLIENT_NUMBER;

  const auto def =
    std::move(ETJump::CommandParser::CommandDefinition::create("add-customvote", "Creates a new custom map vote list.")
                .addOption("name", "n", "Name of the custom vote list",
                           ETJump::CommandParser::OptionDefinition::Type::Token, true)
                .addOption("full-name", "fn", "Full name, displayed in the callvote text.",
                           ETJump::CommandParser::OptionDefinition::Type::MultiToken, true)
                .addOption("maps", "m", "Maps to include in the list, space delimited.",
                           ETJump::CommandParser::OptionDefinition::Type::MultiToken, true));

  const auto optCommand = ETJump::getOptCommand("add-customvote", clientNum, def, argv);

  if (!optCommand.has_value()) {
    return false;
  }

  auto command = optCommand.value();

  const std::string &name     = command.options["name"].text;
  const std::string &fullName = command.options["full-name"].text;
  const std::string &maps     = command.options["maps"].text;

  if (!validateCustomVoteCommand(def.name, clientNum, command)) {
    return false;
  }

  game.customMapVotes->addCustomvoteList(clientNum, name, fullName, maps);
  return true;
}

static bool deleteCustomVote(gentity_t *ent, Arguments argv) {
  const int clientNum = ent ? ClientNum(ent) : Printer::CONSOLE_CLIENT_NUMBER;

  auto def =
    std::move(ETJump::CommandParser::CommandDefinition::create("delete-customvote", "Deletes a custom map vote list.")
                .addOption("name", "n", "Name of the list to delete.",
                           ETJump::CommandParser::OptionDefinition::Type::Token, true));

  const auto optCommand = ETJump::getOptCommand("delete-customvote", clientNum, def, argv);

  if (!optCommand.has_value()) {
    return false;
  }

  auto command            = optCommand.value();
  const std::string &name = command.options["name"].text;

  game.customMapVotes->deleteCustomvoteList(clientNum, name);
  return true;
}

static bool editCustomVote(gentity_t *ent, Arguments argv) {
  const int clientNum = ent ? ClientNum(ent) : Printer::CONSOLE_CLIENT_NUMBER;

  auto def = std::move(
    ETJump::CommandParser::CommandDefinition::create("edit-customvote", "Edits a custom map vote list.")
      .addOption("list", "l", "Name of the list to edit.", ETJump::CommandParser::OptionDefinition::Type::Token, true)
      .addOption("name", "n", "Name of the custom vote list.", ETJump::CommandParser::OptionDefinition::Type::Token,
                 false)
      .addOption("full-name", "fn", "Full name, displayed in the callvote text.",
                 ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
      .addOption("add-maps", "am", "Maps to add to the list, space delimited.",
                 ETJump::CommandParser::OptionDefinition::Type::MultiToken, false)
      .addOption("remove-maps", "rm", "Maps to remove from the list, space delimited.",
                 ETJump::CommandParser::OptionDefinition::Type::MultiToken, false));

  const auto optCommand = ETJump::getOptCommand("edit-customvote", clientNum, def, argv);

  if (!optCommand.has_value()) {
    return false;
  }

  auto command = optCommand.value();

  const std::string &list  = command.options["list"].text;
  const auto optName       = command.getOptional("name");
  const auto optFullName   = command.getOptional("full-name");
  const auto optAddMaps    = command.getOptional("add-maps");
  const auto optRemoveMaps = command.getOptional("remove-maps");

  const std::string &name       = optName.has_value() ? optName.value().text : "";
  const std::string &fullName   = optFullName.has_value() ? optFullName.value().text : "";
  const std::string &addMaps    = optAddMaps.has_value() ? optAddMaps.value().text : "";
  const std::string &removeMaps = optRemoveMaps.has_value() ? optRemoveMaps.value().text : "";

  if (!validateCustomVoteCommand(def.name, clientNum, command)) {
    return false;
  }

  game.customMapVotes->editCustomvoteList(clientNum, list, name, fullName, addMaps, removeMaps);
  return true;
}

} // namespace AdminCommands

Commands::Commands() {
  // using AdminCommands::AdminCommand;
  // adminCommands_["addlevel"] = AdminCommand(AdminCommands::AddLevel,
  // 'a');

  adminCommands_["addlevel"]    = AdminCommandPair(AdminCommands::AddLevel, CommandFlags::EDIT);
  adminCommands_["admintest"]   = AdminCommandPair(AdminCommands::Admintest, CommandFlags::BASIC);
  adminCommands_["8ball"]       = AdminCommandPair(AdminCommands::Ball8, CommandFlags::BASIC);
  adminCommands_["ban"]         = AdminCommandPair(AdminCommands::Ban, CommandFlags::BAN);
  adminCommands_["cancelvote"]  = AdminCommandPair(AdminCommands::Cancelvote, CommandFlags::CANCELVOTE);
  adminCommands_["deletelevel"] = AdminCommandPair(AdminCommands::DeleteLevel, CommandFlags::EDIT);
  // adminCommands_["deleteuser"] =
  // AdminCommandPair(AdminCommands::DeleteUser, CommandFlags::EDIT);
  adminCommands_["editcommands"]  = AdminCommandPair(AdminCommands::EditCommands, CommandFlags::EDIT);
  adminCommands_["editlevel"]     = AdminCommandPair(AdminCommands::EditLevel, CommandFlags::EDIT);
  adminCommands_["edituser"]      = AdminCommandPair(AdminCommands::EditUser, CommandFlags::EDIT);
  adminCommands_["finduser"]      = AdminCommandPair(AdminCommands::FindUser, CommandFlags::EDIT);
  adminCommands_["listusernames"] = AdminCommandPair(AdminCommands::ListUserNames, CommandFlags::EDIT);
  adminCommands_["finger"]        = AdminCommandPair(AdminCommands::Finger, CommandFlags::FINGER);
  adminCommands_["findmap"]       = AdminCommandPair(AdminCommands::FindMap, CommandFlags::BASIC);
  adminCommands_["help"]          = AdminCommandPair(AdminCommands::Help, CommandFlags::BASIC);
  adminCommands_["kick"]          = AdminCommandPair(AdminCommands::Kick, CommandFlags::KICK);
  adminCommands_["leastplayed"]   = AdminCommandPair(AdminCommands::LeastPlayed, CommandFlags::BASIC);
  adminCommands_["levelinfo"]     = AdminCommandPair(AdminCommands::LevelInfo, CommandFlags::EDIT);
  adminCommands_["listbans"]      = AdminCommandPair(AdminCommands::ListBans, CommandFlags::LISTBANS);
  // adminCommands_["listcmds"] =
  // AdminCommandPair(AdminCommands::ListCommands, CommandFlags::BASIC);
  adminCommands_["listflags"]   = AdminCommandPair(AdminCommands::ListFlags, CommandFlags::EDIT);
  adminCommands_["listmaps"]    = AdminCommandPair(AdminCommands::ListMaps, CommandFlags::BASIC);
  adminCommands_["listplayers"] = AdminCommandPair(AdminCommands::ListPlayers, CommandFlags::LISTPLAYERS);
  adminCommands_["listusers"]   = AdminCommandPair(AdminCommands::ListUsers, CommandFlags::EDIT);
  adminCommands_["map"]         = AdminCommandPair(AdminCommands::Map, CommandFlags::MAP);
  adminCommands_["mapinfo"]     = AdminCommandPair(AdminCommands::MapInfo, CommandFlags::BASIC);
#ifdef NEW_AUTH
  adminCommands_["migrate-user"] = AdminCommandPair(AdminCommands::MigrateUser, CommandFlags::USER_MANAGEMENT);
#endif
  adminCommands_["mostplayed"] = AdminCommandPair(AdminCommands::MostPlayed, CommandFlags::BASIC);
  adminCommands_["mute"]       = AdminCommandPair(AdminCommands::Mute, CommandFlags::MUTE);
  adminCommands_["noclip"]     = AdminCommandPair(AdminCommands::Noclip, CommandFlags::NOCLIP);
  adminCommands_["passvote"]   = AdminCommandPair(AdminCommands::Passvote, CommandFlags::PASSVOTE);
  //    adminCommands_["readconfig"] =
  //    AdminCommandPair(AdminCommands::ReadConfig,
  //    CommandFlags::READCONFIG);
  adminCommands_["rename"]      = AdminCommandPair(AdminCommands::Rename, CommandFlags::RENAME);
  adminCommands_["restart"]     = AdminCommandPair(AdminCommands::Restart, CommandFlags::RESTART);
  adminCommands_["setlevel"]    = AdminCommandPair(AdminCommands::SetLevel, CommandFlags::SETLEVEL);
  adminCommands_["spectate"]    = AdminCommandPair(AdminCommands::Spectate, CommandFlags::BASIC);
  adminCommands_["tokens"]      = AdminCommandPair(AdminCommands::Tokens, CommandFlags::TOKENS);
  adminCommands_["unban"]       = AdminCommandPair(AdminCommands::Unban, CommandFlags::BAN);
  adminCommands_["unmute"]      = AdminCommandPair(AdminCommands::Unmute, CommandFlags::MUTE);
  adminCommands_["userinfo"]    = AdminCommandPair(AdminCommands::UserInfo, CommandFlags::EDIT);
  adminCommands_["moverscale"]  = AdminCommandPair(AdminCommands::MoverScale, CommandFlags::MOVERSCALE);
  adminCommands_["newmaps"]     = AdminCommandPair(AdminCommands::NewMaps, CommandFlags::BASIC);
  adminCommands_["add-season"]  = AdminCommandPair(AdminCommands::TimerunAddSeason, CommandFlags::TIMERUN_MANAGEMENT);
  adminCommands_["edit-season"] = AdminCommandPair(AdminCommands::TimerunEditSeason, CommandFlags::TIMERUN_MANAGEMENT);
  adminCommands_["delete-season"] =
    AdminCommandPair(AdminCommands::TimerunDeleteSeason, CommandFlags::TIMERUN_MANAGEMENT);
  adminCommands_["records"]               = AdminCommandPair(ClientCommands::Records, CommandFlags::BASIC);
  adminCommands_["ranks"]                 = AdminCommandPair(ClientCommands::Records, CommandFlags::BASIC);
  adminCommands_["times"]                 = AdminCommandPair(ClientCommands::Records, CommandFlags::BASIC);
  adminCommands_["top"]                   = AdminCommandPair(ClientCommands::Records, CommandFlags::BASIC);
  adminCommands_["record-details"]        = AdminCommandPair(ClientCommands::recordDetails, CommandFlags::BASIC);
  adminCommands_["record-history"]        = AdminCommandPair(ClientCommands::recordHistory, CommandFlags::BASIC);
  adminCommands_["best-segments"]         = AdminCommandPair(ClientCommands::bestSegments, CommandFlags::BASIC);
  adminCommands_["best-segments-history"] = AdminCommandPair(ClientCommands::bestSegmentHistory, CommandFlags::BASIC);
  adminCommands_["remove-record"]         = AdminCommandPair(ClientCommands::removeRecord, CommandFlags::BASIC);
  adminCommands_["list-removed-records"]  = AdminCommandPair(ClientCommands::listRemovedRecords, CommandFlags::BASIC);
  adminCommands_["restore-record"]        = AdminCommandPair(ClientCommands::restoreRecord, CommandFlags::BASIC);
  adminCommands_["remove-segment"]        = AdminCommandPair(ClientCommands::removeSegment, CommandFlags::BASIC);
  adminCommands_["list-removed-segments"] = AdminCommandPair(ClientCommands::listRemovedSegments, CommandFlags::BASIC);
  adminCommands_["restore-segment"]       = AdminCommandPair(ClientCommands::restoreSegment, CommandFlags::BASIC);
  adminCommands_["rankings"]              = AdminCommandPair(ClientCommands::Rankings, CommandFlags::BASIC);
  adminCommands_["loadcheckpoints"]       = AdminCommandPair(ClientCommands::LoadCheckpoints, CommandFlags::BASIC);
  adminCommands_["seasons"]               = AdminCommandPair(ClientCommands::ListSeasons, CommandFlags::BASIC);
  adminCommands_["rtv"]                   = AdminCommandPair(AdminCommands::RockTheVote, CommandFlags::BASIC);
  adminCommands_["listcheckpoints"]       = AdminCommandPair(ClientCommands::listCheckpoints, CommandFlags::BASIC);
  adminCommands_["comparecheckpoints"]    = AdminCommandPair(ClientCommands::compareCheckpoints, CommandFlags::BASIC);
  adminCommands_["add-customvote"]        = AdminCommandPair(AdminCommands::addCustomVote, CommandFlags::CUSTOMVOTES);
  adminCommands_["delete-customvote"] = AdminCommandPair(AdminCommands::deleteCustomVote, CommandFlags::CUSTOMVOTES);
  adminCommands_["edit-customvote"]   = AdminCommandPair(AdminCommands::editCustomVote, CommandFlags::CUSTOMVOTES);

  commands_["backup"] = ClientCommands::BackupLoad;
  commands_["save"]   = ClientCommands::Save;
  commands_["load"]   = ClientCommands::Load;
  commands_["unload"] = ClientCommands::Unload;
  //    commands_["race"] = ClientCommands::Race;
  commands_["listinfo"]              = ClientCommands::listCustomVotes;
  commands_["customvotes"]           = ClientCommands::listCustomVotes;
  commands_["records"]               = ClientCommands::Records;
  commands_["times"]                 = ClientCommands::Records;
  commands_["ranks"]                 = ClientCommands::Records;
  commands_["top"]                   = ClientCommands::Records;
  commands_["record-details"]        = ClientCommands::recordDetails;
  commands_["record-history"]        = ClientCommands::recordHistory;
  commands_["best-segments"]         = ClientCommands::bestSegments;
  commands_["best-segments-history"] = ClientCommands::bestSegmentHistory;
  commands_["remove-record"]         = ClientCommands::removeRecord;
  commands_["list-removed-records"]  = ClientCommands::listRemovedRecords;
  commands_["restore-record"]        = ClientCommands::restoreRecord;
  commands_["remove-segment"]        = ClientCommands::removeSegment;
  commands_["list-removed-segments"] = ClientCommands::listRemovedSegments;
  commands_["restore-segment"]       = ClientCommands::restoreSegment;
  commands_["loadcheckpoints"]       = ClientCommands::LoadCheckpoints;
  commands_["load-checkpoints"]      = ClientCommands::LoadCheckpoints;
  commands_["rankings"]              = ClientCommands::Rankings;
  commands_["seasons"]               = ClientCommands::ListSeasons;
  commands_["listcheckpoints"]       = ClientCommands::listCheckpoints;
  commands_["comparecheckpoints"]    = ClientCommands::compareCheckpoints;
  commands_["getchatreplay"]         = ClientCommands::GetChatReplay;
  commands_["requestmaplist"]        = ClientCommands::sendMaplist;
  commands_["requestnumcustomvotes"] = ClientCommands::sendNumCustomvotes;
  commands_["requestcustomvoteinfo"] = ClientCommands::sendCustomvoteInfo;
  commands_["loadpos"]               = ClientCommands::loadPos;
}

bool Commands::ClientCommand(gentity_t *ent, const std::string &commandStr) {
  G_DPrintf("Commands::ClientCommand called for %d\n", ClientNum(ent));

  ConstCommandIterator command = commands_.find(commandStr);
  if (command == commands_.end()) {
    return false;
  }

  command->second(ent, GetArgs());

  return true;
}

bool Commands::List(gentity_t *ent) {
  ConstAdminCommandIterator it = adminCommands_.begin(), end = adminCommands_.end();
  const int clienNum = ClientNum(ent);
  std::string helpMsg;

  Printer::chat(clienNum, "^3help: ^7check console for more information.");

  int i = 1;

#ifdef NEW_AUTH
  const auto perm = game.sessionV2->getPermissions(ent);
#else
  std::bitset<256> perm = ETJump::session->Permissions(ent);
#endif

  for (; it != end; it++) {
    if (!perm[it->second.second]) {
      continue;
    }

    helpMsg += va("%-28s ", it->first.c_str());
    if (i != 0 && i % 3 == 0) {
      helpMsg += "\n";
    }

    i++;
  }

  // Add a newline if last row is incomplete
  if (i % 3 != 1) {
    helpMsg += "\n";
  }

// Let client know if they have access to silent commands
#ifdef NEW_AUTH
  if (ent && game.sessionV2->hasPermission(ent, '/')) {
#else
  if (ent && ETJump::session->HasPermission(ent, '/')) {
#endif
    helpMsg += "\n^7Use admin commands silently with ^3/!command\n";
  }

  Printer::console(clienNum, helpMsg);
  return true;
}

bool Commands::AdminCommand(gentity_t *ent) {
  std::string command, arg = SayArgv(0);
  int skip = 0;

  if (arg == "say" || arg == "enc_say") {
    arg  = SayArgv(1);
    skip = 1;
  } else {
#ifdef NEW_AUTH
    if (ent && !game.sessionV2->hasPermission(ent, '/')) {
#else
    if (ent && !ETJump::session->HasPermission(ent, '/')) {
#endif
      return false;
    }
  }
  Arguments argv = GetSayArgs(skip);

  if (arg.length() == 0) {
    return false;
  }

  if (arg[0] == '!') {
    if (arg.length() == 1) {
      return false;
    }
    command = &arg[1];
  } else {
    return false;
  }

  command = StringUtils::toLowerCase(command);

  ConstAdminCommandIterator it = adminCommands_.lower_bound(command);

  if (it == adminCommands_.end()) {
    return false;
  }

#ifdef NEW_AUTH
  const auto permissions = game.sessionV2->getPermissions(ent);
#else
  std::bitset<256> permissions = ETJump::session->Permissions(ent);
#endif

  std::vector<ConstAdminCommandIterator> foundCommands;
  while (it != adminCommands_.end() && it->first.compare(0, command.length(), command) == 0) {
    if (permissions[it->second.second]) {
      if (it->first == command) {
        foundCommands.clear();
        foundCommands.push_back(it);
        break;
      }
      foundCommands.push_back(it);
    }
    ++it;
  }

  if (foundCommands.size() == 1) {
    foundCommands[0]->second.first(ent, argv);

    // check if we should log this command
    const char flag = FindCommandFlag(foundCommands[0]->first);

    if (std::find(std::begin(CommandFlags::loggedCommandFlags), std::end(CommandFlags::loggedCommandFlags), flag) !=
        std::end(CommandFlags::loggedCommandFlags)) {
      const std::string name = ent ? StringUtils::sanitize(ent->client->pers.netname) : "Console";

      // skip the first arg because we might have partially matched the command
      const std::string cmdArgs = StringUtils::join(Container::skipFirstN(*argv, 1), " ");
      Printer::logAdminLn("admincommand: %s%s used '%s%s'", ent ? std::to_string(ent->s.number) + " " : "", name,
                          foundCommands[0]->first, cmdArgs.empty() ? "" : " " + cmdArgs);
    }

    return true;
  }

  if (foundCommands.size() > 1) {
    Printer::chat(ent, "^3server: ^7multiple matching commands found. Check "
                       "console for more information");
    std::string msg;

    for (const auto &cmd : foundCommands) {
      msg += StringUtils::format("* %s\n", cmd->first);
    }

    Printer::console(ent, msg);
  }

  return false;
}

qboolean AdminCommandCheck(gentity_t *ent) {
  return game.commands->AdminCommand(ent) ? qtrue : qfalse;
}

void Commands::ListCommandFlags(gentity_t *ent) {
  Printer::chat(ent, "^3listflags: ^7check console for more information.");

  std::string msg;

  for (const auto &cmd : adminCommands_) {
    msg += StringUtils::format("%c %s\n", cmd.second.second, cmd.first);
  }

  // manually add this since it's not an actual command
  msg += "/ [silent commands]\n";

  Printer::console(ent, msg);
}

char Commands::FindCommandFlag(const std::string &command) {
  AdminCommandsIterator it  = adminCommands_.begin();
  AdminCommandsIterator end = adminCommands_.end();
  while (it != end) {
    if ((*it).first == command) {
      return (*it).second.second;
    }
    it++;
  }
  return 0;
}
