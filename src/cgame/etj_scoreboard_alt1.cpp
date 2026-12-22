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
static constexpr float BOARD_Y     = 10.0f;
static constexpr float BOARD_WIDTH = 600.0f;
static constexpr float MIN_HEIGHT  = 460.0f;
static constexpr float PADDING     = 3.0f; // below the last row

static constexpr float SPECTATORS_X = 320.0f;

// relative to the top edge of the board
static constexpr float HEADER_Y        = 10.0f;
static constexpr float TITLES_Y        = HEADER_Y + 3 * FixedWidthRow::HEIGHT;
static constexpr float COLUMN_TITLES_Y = TITLES_Y + FixedWidthRow::HEIGHT + 5;
static constexpr float ROWS_Y          = COLUMN_TITLES_Y + FixedWidthRow::HEIGHT;

static constexpr FixedWidthRow ROW_STYLE = {105.0f, 12, 1, 19.0f};

static constexpr vec4_t BACK_COLOR   = {0.0f, 0.0f, 0.0f, 0.6f};
static constexpr vec4_t BORDER_COLOR = {0.0f, 0.0f, 0.0f, 1.0f};
static constexpr vec4_t TEXT_COLOR   = {0.6f, 0.6f, 0.6f, 1.0f};

static void drawHeader(const ScoreboardCanvas &canvas, float y, const ScoreboardData &data) {
  const ScoreboardFont font = {&cgs.media.limboFont1, 0.25f, 0.25f, ITEM_TEXTSTYLE_NORMAL};

  for (const auto &text : {data.hostName, data.mapNameWithCheats}) {
    const int32_t halfWidth  = ScoreboardCanvas::textWidth(font, text) / 2;
    y                       += FixedWidthRow::HEIGHT;
    canvas.drawText(SCREEN_CENTER_X - static_cast<float>(halfWidth), y, font, TEXT_COLOR, text);
  }
}

ScoreboardLayout::Rect AltScoreboard1::getBounds(const ScoreboardData &data) const {
  const auto rowCount = static_cast<float>(std::max(data.players.size(), data.spectators.size()));
  const float height  = ROWS_Y + rowCount * FixedWidthRow::HEIGHT + PADDING;
  return {SCREEN_OFFSET_X + 20, BOARD_Y, BOARD_WIDTH, std::max(height, MIN_HEIGHT)};
}

void AltScoreboard1::draw(const ScoreboardCanvas &canvas, const ScoreboardData &data) const {
  const auto bounds = getBounds(data);
  const float x     = bounds.x + 20;
  const float y     = bounds.y;

  canvas.drawBox(bounds.x, bounds.y, bounds.w, bounds.h, BACK_COLOR, BORDER_COLOR);
  drawHeader(canvas, y + HEADER_Y, data);

  canvas.drawFixedWidthText(x, y + TITLES_Y, SMALLCHAR_HEIGHT, "PLAYING");
  canvas.drawFixedWidthText(x + SPECTATORS_X, y + TITLES_Y, SMALLCHAR_HEIGHT, "SPECTATING");

  FixedWidthRow::drawTitles(canvas, x, y + COLUMN_TITLES_Y, ROW_STYLE.nameWidth);
  canvas.drawFixedWidthText(x + SPECTATORS_X, y + COLUMN_TITLES_Y, MINICHAR_HEIGHT, "Player");
  ROW_STYLE.drawRows(canvas, x, y + ROWS_Y, data.players);
  ROW_STYLE.drawRows(canvas, x + SPECTATORS_X, y + ROWS_Y, data.spectators);
}
} // namespace ETJump
