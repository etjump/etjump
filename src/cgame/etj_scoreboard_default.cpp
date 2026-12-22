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

#include <algorithm>

#include "cg_local.h"
#include "etj_scoreboard_boards.h"
#include "etj_scoreboard_canvas.h"

#include "../game/etj_string_utilities.h"

namespace ETJump {
static constexpr int32_t BOARD_Y       = 10;
static constexpr int32_t BOARD_WIDTH   = 600;
static constexpr int32_t HEADER_HEIGHT = 26;
static constexpr int32_t HEADER_GAP    = 5;

static constexpr int32_t TEAM_WIDTH        = 280;
static constexpr int32_t TEAM_TITLE_HEIGHT = 20;
static constexpr int32_t ROW_HEIGHT        = 16;
static constexpr int32_t MIN_ROWS          = 22;

static constexpr int32_t NAME_WIDTH  = 151;
static constexpr int32_t FPS_WIDTH   = 25;
static constexpr int32_t PMOVE_WIDTH = 39;
static constexpr int32_t CGAZ_WIDTH  = 33;
static constexpr int32_t PING_WIDTH  = 30;

static constexpr vec4_t BACK_COLOR       = {0.0f, 0.0f, 0.0f, 0.6f};
static constexpr vec4_t BAR_COLOR        = {0.16f, 0.2f, 0.17f, 0.8f};
static constexpr vec4_t BORDER_COLOR     = {0.0f, 0.0f, 0.0f, 1.0f};
static constexpr vec4_t ROW_BORDER_COLOR = {0.0f, 0.0f, 0.0f, 0.6f};
static constexpr vec4_t EVEN_ROW_COLOR   = {0.3f, 0.3f, 0.3f, 0.3f};
static constexpr vec4_t ODD_ROW_COLOR    = {0.0f, 0.0f, 0.0f, 0.3f};
static constexpr vec4_t HIGHLIGHT_COLOR  = {0.5f, 0.5f, 0.2f, 0.3f};
static constexpr vec4_t TEAM_TITLE_COLOR = {0.6f, 0.6f, 0.6f, 1.0f};

static ScoreboardFont rowFont() {
  return {&cgs.media.limboFont2, 0.23f, 0.25f, ITEM_TEXTSTYLE_NORMAL};
}

static qhandle_t classIcon(const int32_t playerClass) {
  switch (playerClass) {
    case PC_MEDIC:
      return cgs.media.skillPics[SK_FIRST_AID];
    case PC_ENGINEER:
      return cgs.media.skillPics[SK_EXPLOSIVES_AND_CONSTRUCTION];
    case PC_FIELDOPS:
      return cgs.media.skillPics[SK_SIGNALS];
    case PC_COVERTOPS:
      return cgs.media.skillPics[SK_MILITARY_INTELLIGENCE_AND_SCOPED_WEAPONS];
    default:
      return cgs.media.skillPics[SK_HEAVY_WEAPONS];
  }
}

static void drawHeader(const ScoreboardCanvas &canvas, const int32_t x, const int32_t y, const ScoreboardData &data) {
  const ScoreboardFont font = {&cgs.media.limboFont2, 0.25f, 0.25f, ITEM_TEXTSTYLE_NORMAL};
  const int32_t textY       = y + 17;

  canvas.fillRect(x, y, BOARD_WIDTH, HEADER_HEIGHT, BACK_COLOR);
  canvas.drawBox(x, y, BOARD_WIDTH, HEADER_HEIGHT, BAR_COLOR, BORDER_COLOR);

  canvas.drawText(x + 5, textY, font, colorMdGreen, GAME_TAG);
  canvas.drawText(x + BOARD_WIDTH / 2, textY, font, colorWhite, data.mapNameWithCheats,
                  ScoreboardCanvas::Align::Center);
  canvas.drawText(x + BOARD_WIDTH - 5, textY, font, colorMdGreen, GAME_URL, ScoreboardCanvas::Align::Right);
}

static void drawCell(const ScoreboardCanvas &canvas, const int32_t x, const int32_t y, const int32_t width,
                     const std::string &text) {
  const int32_t halfWidth = ScoreboardCanvas::textWidth(rowFont(), text) / 2;
  canvas.drawText(x + width / 2 - halfWidth - 1, y, rowFont(), colorWhite, text);
}

static void drawRow(const ScoreboardCanvas &canvas, int32_t x, const int32_t y, const ScoreboardRow &row) {
  const auto font     = rowFont();
  const int32_t textY = y + 12;
  int32_t nameX       = x + 4;
  int32_t nameLimit   = 18;

  if (row.highlighted) {
    canvas.fillRect(x, y, TEAM_WIDTH, ROW_HEIGHT, HIGHLIGHT_COLOR);
  }

  if (row.status == ScoreboardRow::Status::Playing) {
    canvas.drawIcon(nameX, y + 2, 12, classIcon(row.playerClass));
    nameX += 12 + 2;
  }

  if (row.timerunActive) {
    canvas.drawIcon(nameX, y + 2, 12, cgs.media.stopwatchIcon);
    nameX     += 12 + 2;
    nameLimit -= 2;
  }

  if (row.idle) {
    canvas.drawIcon(nameX, y + 2, 11, cgs.media.idleIcon);
    nameX     += 11 + 2;
    nameLimit -= 2;
  }

  canvas.drawText(nameX, textY, font, colorWhite, row.name, ScoreboardCanvas::Align::Left, nameLimit);
  x += NAME_WIDTH;

  switch (row.status) {
    case ScoreboardRow::Status::Playing:
      drawCell(canvas, x, textY, FPS_WIDTH, std::to_string(row.maxFPS));
      drawCell(canvas, x + FPS_WIDTH, textY, PMOVE_WIDTH, row.pmoveFixed ? "1" : "0");
      drawCell(canvas, x + FPS_WIDTH + PMOVE_WIDTH, textY, CGAZ_WIDTH, row.cgaz ? "Yes" : "No");
      break;
    case ScoreboardRow::Status::Spectating:
      canvas.drawText(x + 13, textY, font, colorWhite, "^3SPECTATOR");
      break;
    case ScoreboardRow::Status::Following:
      canvas.drawText(x - 12, textY, font, colorWhite, "^3> ^7" + row.followedName, ScoreboardCanvas::Align::Left, 14);
      break;
    case ScoreboardRow::Status::Connecting:
      canvas.drawText(x + 13, textY, font, colorWhite, "^3CONNECTING");
      break;
  }

  drawCell(canvas, x + FPS_WIDTH + PMOVE_WIDTH + CGAZ_WIDTH, textY, PING_WIDTH, std::to_string(row.ping));
}

static void drawTeamTitle(const ScoreboardCanvas &canvas, const int32_t x, const int32_t y, const team_t team,
                          const int32_t playerCount) {
  const ScoreboardFont font = {&cgs.media.limboFont1, 0.22f, 0.22f, ITEM_TEXTSTYLE_NORMAL};
  const std::string title   = StringUtils::format("%s (%d %s)", team == TEAM_AXIS ? "AXIS" : "ALLIES", playerCount,
                                                  playerCount == 1 ? "PLAYER" : "PLAYERS");
  const int32_t halfWidth   = ScoreboardCanvas::textWidth(font, title) / 2;

  canvas.fillRect(x, y, TEAM_WIDTH, TEAM_TITLE_HEIGHT, BACK_COLOR);
  canvas.drawBox(x, y, TEAM_WIDTH, TEAM_TITLE_HEIGHT, BAR_COLOR, BORDER_COLOR);
  canvas.drawText(x + TEAM_WIDTH / 2 - halfWidth, y + 14, font, TEAM_TITLE_COLOR, title);
}

static void drawColumnTitles(const ScoreboardCanvas &canvas, int32_t x, const int32_t y) {
  const auto font     = rowFont();
  const int32_t textY = y + 12;

  canvas.fillRect(x, y, TEAM_WIDTH, ROW_HEIGHT, BACK_COLOR);
  canvas.fillRect(x, y + ROW_HEIGHT - 1, TEAM_WIDTH, 1, BORDER_COLOR);

  canvas.drawText(x + 5, textY, font, colorWhite, "Name");
  x += NAME_WIDTH;
  canvas.drawText(x, textY, font, colorWhite, "FPS");
  x += FPS_WIDTH;
  canvas.drawText(x, textY, font, colorWhite, "Pmove");
  x += PMOVE_WIDTH;
  canvas.drawText(x, textY, font, colorWhite, "CGaz");
  x += CGAZ_WIDTH;
  canvas.drawText(x, textY, font, colorWhite, "Ping");
}

static int32_t getPlayerCount(const ScoreboardData &data, const team_t team) {
  const auto count = std::count_if(data.players.cbegin(), data.players.cend(), [team](const ScoreboardRow &row) {
    return row.team == team;
  });

  return static_cast<int32_t>(count);
}

// spectators are split between both teams
static bool isListedUnder(const ScoreboardRow &spectator, const team_t team) {
  return spectator.scoreIndex % 2 == (team == TEAM_AXIS ? 0 : 1);
}

static int32_t getRowCount(const ScoreboardData &data) {
  int32_t rowCount = MIN_ROWS;

  for (const auto team : {TEAM_AXIS, TEAM_ALLIES}) {
    const auto spectatorCount =
      std::count_if(data.spectators.cbegin(), data.spectators.cend(), [team](const ScoreboardRow &row) {
        return isListedUnder(row, team);
      });
    const int32_t separator = spectatorCount > 0 ? 1 : 0;
    rowCount = std::max(rowCount, getPlayerCount(data, team) + separator + static_cast<int32_t>(spectatorCount));
  }

  return rowCount;
}

static void drawTeam(const ScoreboardCanvas &canvas, const int32_t x, int32_t y, const team_t team,
                     const ScoreboardData &data) {
  drawTeamTitle(canvas, x, y, team, getPlayerCount(data, team));
  y += TEAM_TITLE_HEIGHT;

  drawColumnTitles(canvas, x, y);
  y += ROW_HEIGHT;

  const int32_t rowCount = getRowCount(data);

  for (int32_t i = 0; i < rowCount; i++) {
    const int32_t rowY = y + i * ROW_HEIGHT;
    canvas.fillRect(x, rowY, TEAM_WIDTH, ROW_HEIGHT, i % 2 == 0 ? EVEN_ROW_COLOR : ODD_ROW_COLOR);
    canvas.fillRect(x, rowY + ROW_HEIGHT, TEAM_WIDTH, 1, ROW_BORDER_COLOR);
  }

  for (const auto &row : data.players) {
    if (row.team == team) {
      drawRow(canvas, x, y, row);
      y += ROW_HEIGHT;
    }
  }

  for (const auto &row : data.spectators) {
    if (isListedUnder(row, team)) {
      y += ROW_HEIGHT;
      drawRow(canvas, x, y, row);
    }
  }
}

static int32_t getBoardX() {
  return static_cast<int32_t>(SCREEN_OFFSET_X + 20);
}

ScoreboardLayout::Rect DefaultScoreboard::getBounds(const ScoreboardData &data) const {
  const int32_t height =
    HEADER_HEIGHT + HEADER_GAP + TEAM_TITLE_HEIGHT + ROW_HEIGHT + getRowCount(data) * ROW_HEIGHT + 1;
  return {static_cast<float>(getBoardX()), BOARD_Y, BOARD_WIDTH, static_cast<float>(height)};
}

void DefaultScoreboard::draw(const ScoreboardCanvas &canvas, const ScoreboardData &data) const {
  const int32_t x = getBoardX();

  drawHeader(canvas, x, BOARD_Y, data);

  const int32_t teamY = BOARD_Y + HEADER_HEIGHT + HEADER_GAP;
  drawTeam(canvas, x, teamY, TEAM_AXIS, data);
  drawTeam(canvas, x + BOARD_WIDTH - TEAM_WIDTH, teamY, TEAM_ALLIES, data);
}
} // namespace ETJump
