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

#include "etj_scoreboard.h"

#include "cg_local.h"
#include "etj_cvar_update_handler.h"
#include "etj_scoreboard_boards.h"
#include "etj_scoreboard_canvas.h"
#include "etj_scoreboard_layout.h"

#include "../game/etj_string_utilities.h"

namespace ETJump {
Scoreboard::Scoreboard(const std::shared_ptr<CvarUpdateHandler> &cvarUpdate)
  : boards{std::make_unique<DefaultScoreboard>(), std::make_unique<AltScoreboard1>(),
           std::make_unique<AltScoreboard2>(), std::make_unique<AltScoreboard3>()},
    cvarUpdate(cvarUpdate) {
  startListeners();
  setScale(etj_scoreboardScale);
}

Scoreboard::~Scoreboard() {
  cvarUpdate->unsubscribe(&etj_scoreboardScale);
}

void Scoreboard::startListeners() {
  cvarUpdate->subscribe(&etj_scoreboardScale, [this](const vmCvar_t *cvar) {
    setScale(*cvar);
  });
}

void Scoreboard::setScale(const vmCvar_t &cvar) {
  scale = CvarValueParser::parse<CvarValue::Scale>(cvar, 0.1f, 2);
}

bool Scoreboard::draw() const {
  // don't draw anything if the menu or console is up
  if (cg_paused.integer) {
    return false;
  }

  // OSP - also for pesky scoreboards in demos
  if (cg.demoPlayback && cg.snap->ps.pm_type != PM_INTERMISSION && !cg.showScores) {
    return false;
  }

  if (cg.cameraMode) {
    return true;
  }

  const auto fade = getFade();

  if (!fade.has_value()) {
    return false;
  }

  const int32_t selected = etj_altScoreboard.integer;
  const bool valid       = selected >= 0 && selected < static_cast<int32_t>(boards.size());
  const auto &board      = boards[valid ? selected : 0];

  const auto data = getData();
  const auto transform =
    ScoreboardLayout::fitToScreen(board->getBounds(data), SCREEN_WIDTH, SCREEN_HEIGHT, scale.x, scale.y);

  board->draw(ScoreboardCanvas(fade.value(), transform), data);
  return true;
}

std::optional<float> Scoreboard::getFade() {
  if (cg.showScores || cg.predictedPlayerState.pm_type == PM_INTERMISSION) {
    return 1.0f;
  }

  const float *fadeColor = CG_FadeColor(cg.scoreFadeTime, FADE_TIME);

  if (!fadeColor) {
    return std::nullopt;
  }

  return fadeColor[3];
}

static ScoreboardRow::Status getStatus(const score_t &score, const clientInfo_t &ci) {
  if (ci.team != TEAM_SPECTATOR) {
    return ScoreboardRow::Status::Playing;
  }

  if (score.ping == -1) {
    return ScoreboardRow::Status::Connecting;
  }

  return score.followedClient == ci.clientNum ? ScoreboardRow::Status::Spectating : ScoreboardRow::Status::Following;
}

static ScoreboardRow::SpecLock getSpecLock(const score_t &score, const clientInfo_t &ci) {
  if (score.client == cg.clientNum) {
    const bool active = ci.specLocked || ci.specLockExceptions[0] || ci.specLockExceptions[1];
    return active ? ScoreboardRow::SpecLock::Own : ScoreboardRow::SpecLock::None;
  }

  const bool blocked = ci.specLocked != COM_BitCheck(ci.specLockExceptions.data(), cg.clientNum);
  return blocked ? ScoreboardRow::SpecLock::Blocked : ScoreboardRow::SpecLock::None;
}

ScoreboardData Scoreboard::getData() {
  ScoreboardData data{};

  data.hostName          = StringUtils::format("^7%s", Info_ValueForKey(CG_ConfigString(CS_SERVERINFO), "sv_hostname"));
  data.ipAddress         = StringUtils::format("^7%s", cg.ipAddr[0] ? cg.ipAddr : "localhost");
  data.mapName           = StringUtils::format("^7%s", cgs.rawmapname);
  data.mapNameWithCheats = data.mapName + (cgs.cheats ? " ^9(cheats)" : "");
  data.cheats            = cgs.cheats;

  for (int32_t i = 0; i < cg.numScores; i++) {
    const score_t &score   = cg.scores[i];
    const clientInfo_t &ci = cgs.clientinfo[score.client];

    if (ci.team != TEAM_AXIS && ci.team != TEAM_ALLIES && ci.team != TEAM_SPECTATOR) {
      continue;
    }

    ScoreboardRow row{};
    row.scoreIndex    = i;
    row.team          = ci.team;
    row.status        = getStatus(score, ci);
    row.name          = ci.name;
    row.followedName  = cgs.clientinfo[score.followedClient].name;
    row.playerClass   = ci.cls;
    row.maxFPS        = ci.maxFPS;
    row.ping          = score.ping;
    row.pmoveFixed    = ci.pmoveFixed;
    row.cgaz          = ci.CGaz;
    row.snaphud       = ci.snaphud;
    row.hideMe        = ci.hideMe;
    row.specLock      = getSpecLock(score, ci);
    row.timerunActive = ci.timerunActive;
    row.idle          = etj_drawScoreboardInactivity.integer && ci.clientIsInactive;
    row.highlighted   = score.client == cg.snap->ps.clientNum;

    auto &rows = ci.team == TEAM_SPECTATOR ? data.spectators : data.players;
    rows.emplace_back(std::move(row));
  }

  return data;
}
} // namespace ETJump
