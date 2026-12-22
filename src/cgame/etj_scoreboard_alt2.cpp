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
#include "etj_scoreboard_fixed_width_row.h"

namespace ETJump {
static constexpr float BOARD_Y      = 10.0f;
static constexpr float BOARD_WIDTH  = 600.0f;
static constexpr float COLUMN_WIDTH = 298.0f;
static constexpr float DIVIDER      = 4.0f;

static constexpr float HEADER_HEIGHT        = 50.0f;
static constexpr float TITLE_HEIGHT         = 30.0f;
static constexpr float COLUMN_TITLES_HEIGHT = 20.0f;
static constexpr float MIN_LIST_HEIGHT      = 370.0f;

static constexpr float SPECTATORS_X = COLUMN_WIDTH + DIVIDER;

static constexpr float PLAYER_NAME_WIDTH = 180.0f;

static constexpr FixedWidthRow ROW_STYLE = {PLAYER_NAME_WIDTH - 2, 22, 2, 14.0f};

static constexpr vec4_t BACK_COLOR       = {0.0f, 0.0f, 0.0f, 0.6f};
static constexpr vec4_t LIGHT_BACK_COLOR = {0.0f, 0.0f, 0.0f, 0.3f};
static constexpr vec4_t BORDER_COLOR     = {0.0f, 0.0f, 0.0f, 1.0f};
static constexpr vec4_t TEXT_COLOR       = {0.6f, 0.6f, 0.6f, 1.0f};

static void drawHeader(const ScoreboardCanvas &canvas, const float x, const float y, const ScoreboardData &data) {
  const ScoreboardFont font      = {&cgs.media.limboFont2, 0.25f, 0.25f, ITEM_TEXTSTYLE_NORMAL};
  const ScoreboardFont smallFont = {&cgs.media.limboFont2, 0.15f, 0.15f, ITEM_TEXTSTYLE_NORMAL};
  const float textY              = y + HEADER_HEIGHT / 2 + 4;
  const float rightX             = x + BOARD_WIDTH - 20;

  canvas.drawBox(x, y, BOARD_WIDTH, HEADER_HEIGHT, BACK_COLOR, BORDER_COLOR);

  canvas.drawText(x + 20, textY, font, TEXT_COLOR, data.hostName);
  canvas.drawText(x + 21, textY + 10, smallFont, TEXT_COLOR, data.ipAddress);
  canvas.drawText(rightX, textY, font, TEXT_COLOR, data.mapName, ScoreboardCanvas::Align::Right);

  if (data.cheats) {
    canvas.drawText(rightX, textY + 10, smallFont, TEXT_COLOR, "^9(cheats)", ScoreboardCanvas::Align::Right);
  }
}

static void drawTitles(const ScoreboardCanvas &canvas, const float x, const float y) {
  const ScoreboardFont font = {&cgs.media.limboFont2, 0.25f, 0.25f, ITEM_TEXTSTYLE_NORMAL};
  const std::string jumping = "^7Jumping";
  const int32_t halfWidth   = ScoreboardCanvas::textWidth(font, jumping) / 2;
  const float textX         = x + BOARD_WIDTH / 4 - static_cast<float>(halfWidth);
  const float textY         = y + TITLE_HEIGHT / 2 + 4;

  canvas.drawBox(x, y, COLUMN_WIDTH, TITLE_HEIGHT, BACK_COLOR, BORDER_COLOR);
  canvas.drawBox(x + SPECTATORS_X, y, COLUMN_WIDTH, TITLE_HEIGHT, BACK_COLOR, BORDER_COLOR);

  canvas.drawText(textX, textY, font, TEXT_COLOR, jumping);
  canvas.drawText(textX + BOARD_WIDTH / 2, textY, font, TEXT_COLOR, "^7Spectating");
}

static void drawListFrame(const ScoreboardCanvas &canvas, const float x, const float y, const float height) {
  const float innerWidth  = COLUMN_WIDTH - DIVIDER * 2;
  const float innerHeight = height - COLUMN_TITLES_HEIGHT - DIVIDER;

  // the frame is drawn in four parts to not overlap the lighter inner box
  canvas.fillRect(x, y, DIVIDER, height, BACK_COLOR);
  canvas.fillRect(x + DIVIDER, y, innerWidth, COLUMN_TITLES_HEIGHT, BACK_COLOR);
  canvas.fillRect(x + COLUMN_WIDTH - DIVIDER, y, DIVIDER, height, BACK_COLOR);
  canvas.fillRect(x + DIVIDER, y + height - DIVIDER, innerWidth, DIVIDER, BACK_COLOR);
  canvas.drawBorder(x, y, COLUMN_WIDTH, height, BORDER_COLOR);

  canvas.drawBox(x + DIVIDER, y + COLUMN_TITLES_HEIGHT, innerWidth, innerHeight, LIGHT_BACK_COLOR, BORDER_COLOR);
}

static float getListHeight(const ScoreboardData &data) {
  const auto rowCount = static_cast<float>(std::max(data.players.size(), data.spectators.size()));
  return std::max(COLUMN_TITLES_HEIGHT + rowCount * FixedWidthRow::HEIGHT + DIVIDER * 3, MIN_LIST_HEIGHT);
}

ScoreboardLayout::Rect AltScoreboard2::getBounds(const ScoreboardData &data) const {
  const float height = HEADER_HEIGHT + DIVIDER + TITLE_HEIGHT + DIVIDER + getListHeight(data);
  return {SCREEN_OFFSET_X + 20, BOARD_Y, BOARD_WIDTH, height};
}

void AltScoreboard2::draw(const ScoreboardCanvas &canvas, const ScoreboardData &data) const {
  const float x          = SCREEN_OFFSET_X + 20;
  const float listHeight = getListHeight(data);
  float y                = BOARD_Y;

  drawHeader(canvas, x, y, data);
  y += HEADER_HEIGHT + DIVIDER;

  drawTitles(canvas, x, y);
  y += TITLE_HEIGHT + DIVIDER;

  drawListFrame(canvas, x, y, listHeight);
  drawListFrame(canvas, x + SPECTATORS_X, y, listHeight);
  FixedWidthRow::drawTitles(canvas, x + DIVIDER, y + DIVIDER, PLAYER_NAME_WIDTH);
  canvas.drawFixedWidthText(x + BOARD_WIDTH / 2 + DIVIDER + 2, y + DIVIDER, MINICHAR_HEIGHT, "Player");
  y += COLUMN_TITLES_HEIGHT + DIVIDER;

  ROW_STYLE.drawRows(canvas, x + DIVIDER + 2, y, data.players);
  ROW_STYLE.drawRows(canvas, x + BOARD_WIDTH / 2 + DIVIDER + 4, y, data.spectators);
}
} // namespace ETJump
