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

#include "etj_scoreboard_fixed_width_row.h"

#include "cg_local.h"
#include "etj_scoreboard_boards.h"
#include "etj_scoreboard_canvas.h"

#include "../game/etj_string_utilities.h"

namespace ETJump {
void FixedWidthRow::draw(const ScoreboardCanvas &canvas, float x, const float y, const ScoreboardRow &row) const {
  float nameX   = x;
  int32_t limit = nameLimit;

  if (row.timerunActive) {
    canvas.drawIcon(nameX, y + 2, 8, cgs.media.stopwatchIcon);
    nameX += 8 + 2;
    limit -= iconNameLimit;
  }

  if (row.idle) {
    canvas.drawIcon(nameX, y + 2, 8, cgs.media.idleIcon);
    nameX += 8 + 2;
    limit -= iconNameLimit;
  }

  canvas.drawFixedWidthText(nameX, y, MINICHAR_HEIGHT, row.name, limit);
  x += nameWidth;

  switch (row.status) {
    case ScoreboardRow::Status::Playing:
      canvas.drawFixedWidthText(x, y, MINICHAR_HEIGHT, std::to_string(row.maxFPS));
      x += FPS_WIDTH;
      canvas.drawFixedWidthText(x, y, MINICHAR_HEIGHT, StringUtils::format("%4i", row.ping));
      x += PING_WIDTH;
      canvas.drawFixedWidthText(x, y, MINICHAR_HEIGHT,
                                StringUtils::format("%1s%1s %1s", row.pmoveFixed ? "^2P" : "", row.cgaz ? "^8C" : "",
                                                    row.team == TEAM_ALLIES ? "^4B" : "^1R"));
      break;
    case ScoreboardRow::Status::Spectating:
      canvas.drawFixedWidthText(x, y, MINICHAR_HEIGHT, "^3SPECTATOR");
      break;
    case ScoreboardRow::Status::Following:
      canvas.drawFixedWidthText(x, y, MINICHAR_HEIGHT, "^3>");
      canvas.drawFixedWidthText(x + followedOffset, y, MINICHAR_HEIGHT, row.followedName, 12);
      break;
    case ScoreboardRow::Status::Connecting:
      canvas.drawFixedWidthText(x, y, MINICHAR_HEIGHT, "^3CONNECTING");
      break;
  }
}

void FixedWidthRow::drawRows(const ScoreboardCanvas &canvas, const float x, float y,
                             const std::vector<ScoreboardRow> &rows) const {
  for (const auto &row : rows) {
    draw(canvas, x, y, row);
    y += HEIGHT;
  }
}

void FixedWidthRow::drawTitles(const ScoreboardCanvas &canvas, float x, const float y, const float nameWidth) {
  canvas.drawFixedWidthText(x, y, MINICHAR_HEIGHT, "Player");
  x += nameWidth;
  canvas.drawFixedWidthText(x, y, MINICHAR_HEIGHT, "FPS");
  x += FPS_WIDTH;
  canvas.drawFixedWidthText(x, y, MINICHAR_HEIGHT, "Ping");
  x += PING_WIDTH;
  canvas.drawFixedWidthText(x, y, MINICHAR_HEIGHT, "Info");
}
} // namespace ETJump
