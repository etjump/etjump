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
#include "etj_timerun_shared.h"
#include "etj_timerun_v2.h"

namespace ETJump {
namespace {
std::array<int32_t, MAX_TIMERUN_CHECKPOINTS> toCheckpointsArray(const std::vector<int32_t> &v) {
  std::array<int32_t, MAX_TIMERUN_CHECKPOINTS> arr{};
  arr.fill(TIMERUN_CHECKPOINT_NOT_SET);

  const auto checkpointsToCopy = std::min(v.size(), arr.size());
  std::copy_n(begin(v), checkpointsToCopy, begin(arr));

  return arr;
}

std::array<int32_t, MAX_TIMERUN_CHECKPOINTS> getActiveCheckpoints(const TimerunV2::Player *player,
                                                                  const Timerun::Record *previousRecord) {
  std::array<int32_t, MAX_TIMERUN_CHECKPOINTS> checkpoints{};
  checkpoints.fill(TIMERUN_CHECKPOINT_NOT_SET);

  // loaded checkpoints are stored by sanitized run name
  const auto overridden = player->overriddenCheckpoints.find(StringUtils::sanitize(player->activeRunName, true));

  if (overridden != player->overriddenCheckpoints.cend()) {
    checkpoints = overridden->second;
  } else if (previousRecord) {
    checkpoints = toCheckpointsArray(previousRecord->checkpoints);
  } else {
    checkpoints = player->checkpointTimes;
  }

  return checkpoints;
}

void startNotify(TimerunV2::Player *player) {
  const auto *previousRecord = player->getRecord(Timerun::DEFAULT_SEASON_ID, player->activeRunName);

  const int32_t fastestCompletionTime = previousRecord ? previousRecord->time : -1;
  const auto checkpoints              = getActiveCheckpoints(player, previousRecord);

  Printer::commandAll(TimerunCommands::Start(player->clientNum, player->startTime.value(), player->activeRunName,
                                             fastestCompletionTime, player->runHasCheckpoints, checkpoints,
                                             player->checkpointTimes, player->bestPersonalSegments,
                                             player->bestGlobalSegments)
                        .serialize());
}
} // namespace

void TimerunV2::startTimer(const std::string &runName, int clientNum, const std::string &playerName,
                           int currentTimeMs) const {
  auto *const player = setupPlayerData(clientNum, runName, playerName, currentTimeMs);

  if (!player) {
    return;
  }

  startNotify(player);
  Utilities::startRun(clientNum);
}

void TimerunV2::stopTimer(const std::string_view runName, int clientNum, int currentTimeMs) {
  Player *player = _players[clientNum].get();

  if (player == nullptr) {
    return;
  }

  if (!player->running || player->activeRunName != runName) {
    return;
  }

  auto millis            = currentTimeMs - player->startTime.value();
  player->completionTime = millis;

  if (!g_cheats.integer && !isDebugging(clientNum)) {
    checkRecord(player);
  }

  player->running = false;

  // the finish closes the run, so its gold split verdict is sent here.
  // The last checkpoint time is still live here - no checkpoints means no
  // finish segment, and a zero-length one falls out as "not beaten"
  const auto finishDuration =
    player->nextCheckpointIdx > 0 ? millis - player->checkpointTimes[player->nextCheckpointIdx - 1] : 0;

  const auto [beatPersonal, beatGlobal] = TimerunSegments::bestSegmentBeaten(
    player->bestSegments, bestSegments, player->activeRunName, player->nextCheckpointIdx, finishDuration);

  Printer::commandAll(
    TimerunCommands::Stop(clientNum, millis, player->activeRunName, beatPersonal, beatGlobal).serialize());

  player->activeRunName.clear();
  Utilities::stopRun(clientNum);
}

void TimerunV2::checkpoint(const std::string_view runName, const int clientNum, const int checkpointIndex,
                           const int currentTimeMs) const {
  Player *player = _players[clientNum].get();

  if (player == nullptr) {
    return;
  }

  if (!player->running || player->activeRunName != runName) {
    return;
  }

  if (player->nextCheckpointIdx >= MAX_TIMERUN_CHECKPOINTS) {
    return;
  }

  if (checkpointIndex < 0 || checkpointIndex >= MAX_TIMERUN_CHECKPOINTS) {
    return;
  }

  if (player->checkpointIndicesHit[checkpointIndex]) {
    return;
  }

  player->checkpointIndicesHit[checkpointIndex] = true;

  const auto checkpointTime = currentTimeMs - player->startTime.value();
  const auto previousTime = player->nextCheckpointIdx > 0 ? player->checkpointTimes[player->nextCheckpointIdx - 1] : 0;

  const auto [beatPersonal, beatGlobal] =
    TimerunSegments::bestSegmentBeaten(player->bestSegments, bestSegments, player->activeRunName,
                                       player->nextCheckpointIdx, checkpointTime - previousTime);

  // remember the verdict for this split, so a mid-run resync can replay it
  player->bestPersonalSegments[player->nextCheckpointIdx] = beatPersonal;
  player->bestGlobalSegments[player->nextCheckpointIdx]   = beatGlobal;

  player->checkpointTimes[player->nextCheckpointIdx++] = checkpointTime;

  Printer::commandAll(TimerunCommands::Checkpoint(clientNum, player->nextCheckpointIdx - 1,
                                                  player->checkpointTimes[player->nextCheckpointIdx - 1],
                                                  player->activeRunName, checkpointIndex, beatPersonal, beatGlobal)
                        .serialize());
}

void TimerunV2::startSaveposTimer(int clientNum, const std::string &playerName, const int currentTimeMs,
                                  const SavePosData &data) const {
  auto *const player = setupPlayerData(clientNum, data.timerunInfo.runName, playerName, currentTimeMs);

  if (!player) {
    return;
  }

  Printer::commandAll(TimerunCommands::SavePosStart(player->clientNum, player->startTime.value(), player->activeRunName,
                                                    data.timerunInfo.previousRecord, player->runHasCheckpoints,
                                                    data.timerunInfo.previousRecordCheckpoints,
                                                    data.timerunInfo.checkpoints)
                        .serialize());

  Utilities::startRun(clientNum);
}

void TimerunV2::interrupt(int clientNum) {
  Player *player = _players[clientNum].get();

  if (player == nullptr || !player->running) {
    return;
  }

  player->running       = false;
  player->activeRunName = "";

  Utilities::stopRun(clientNum);
  Printer::commandAll(TimerunCommands::Interrupt(clientNum).serialize());
}

void TimerunV2::connectNotify(int clientNum) {
  for (int idx = 0; idx < MAX_CLIENTS; ++idx) {
    auto *const player = _players[idx].get();

    if (player && !player->activeRunName.empty()) {
      const auto *const previousRecord    = player->getRecord(Timerun::DEFAULT_SEASON_ID, player->activeRunName);
      const int32_t fastestCompletionTime = previousRecord ? previousRecord->time : -1;
      const auto checkpoints              = getActiveCheckpoints(player, previousRecord);

      // a savepos run can have a negative start time, which the client only accepts from 'saveposstart'
      if (player->startTime.value() < 0) {
        Printer::command(clientNum, TimerunCommands::SavePosStart(
                                      idx, player->startTime.value(), player->activeRunName,
                                      previousRecord ? std::make_optional(previousRecord->time) : std::nullopt,
                                      player->runHasCheckpoints, checkpoints, player->checkpointTimes)
                                      .serialize());
        continue;
      }

      Printer::command(clientNum, TimerunCommands::Start(idx, player->startTime.value(), player->activeRunName,
                                                         fastestCompletionTime, player->runHasCheckpoints, checkpoints,
                                                         player->checkpointTimes, player->bestPersonalSegments,
                                                         player->bestGlobalSegments)
                                    .serialize());
    }
  }
}
} // namespace ETJump
