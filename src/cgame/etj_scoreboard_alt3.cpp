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

#include <array>

#include "cg_local.h"
#include "etj_scoreboard_boards.h"
#include "etj_scoreboard_canvas.h"

#include "../game/etj_string_utilities.h"

namespace ETJump {
using Align = ScoreboardCanvas::Align;

static constexpr float HEADER_WIDTH  = 320.0f;
static constexpr float HEADER_HEIGHT = 32.0f;

static constexpr float LIST_WIDTH  = 350.0f;
static constexpr float LIST_GAP    = 20.0f; // has the title of the list
static constexpr float ROW_HEIGHT  = 14.0f;
static constexpr float TEXT_OFFSET = 5.0f;

static constexpr float NAME_WIDTH = 242.0f;
static constexpr float FPS_WIDTH  = 23.0f;
static constexpr float INFO_WIDTH = 52.0f;
static constexpr float PING_WIDTH = 23.0f;

// relative to the left edge of the list
static constexpr float FPS_X  = TEXT_OFFSET + NAME_WIDTH;
static constexpr float INFO_X = FPS_X + FPS_WIDTH;
static constexpr float PING_X = INFO_X + INFO_WIDTH;

static constexpr vec4_t BACK_COLOR       = {0.0f, 0.0f, 0.0f, 0.5f};
static constexpr vec4_t LIGHT_BACK_COLOR = {0.0f, 0.0f, 0.0f, 0.25f};
static constexpr vec4_t HIGHLIGHT_COLOR  = {0.5f, 0.5f, 0.2f, 0.33f};
static constexpr vec4_t BORDER_COLOR     = {0.75f, 0.75f, 0.75f, 0.75f};
static constexpr vec4_t SPEC_LOCK_COLOR  = {0.9f, 0.45f, 0.9f, 1.0f};

static ScoreboardFont titleFont() {
  return {&cgs.media.limboFont1, 0.2f, 0.2f, ITEM_TEXTSTYLE_SHADOWED};
}

static ScoreboardFont rowFont() {
  return {&cgs.media.limboFont1, 0.15f, 0.15f, ITEM_TEXTSTYLE_SHADOWED};
}

static void drawHeader(const ScoreboardCanvas &canvas, const float x, const float y, const ScoreboardData &data) {
  static constexpr int32_t MAX_TOP_ROW_CHARS = 46;

  const auto hostNameLength = static_cast<int32_t>(data.hostName.size());
  const auto mapNameLength  = static_cast<int32_t>(data.mapNameWithCheats.size());
  int32_t hostNameLimit     = 0;

  // the map name is always drawn in full
  if (hostNameLength + mapNameLength >= MAX_TOP_ROW_CHARS) {
    hostNameLimit = MAX_TOP_ROW_CHARS - mapNameLength;
  }

  const float leftX   = x + TEXT_OFFSET;
  const float rightX  = x + HEADER_WIDTH - TEXT_OFFSET;
  const float topY    = y + static_cast<float>(ScoreboardCanvas::textHeight(titleFont(), data.hostName)) + TEXT_OFFSET;
  const float bottomY = y + HEADER_HEIGHT - TEXT_OFFSET;

  canvas.drawBox(x, y, HEADER_WIDTH, HEADER_HEIGHT, BACK_COLOR, BORDER_COLOR);

  canvas.drawText(leftX, topY, titleFont(), colorWhite, data.hostName, Align::Left, hostNameLimit);
  canvas.drawText(rightX, topY, titleFont(), colorWhite, data.mapNameWithCheats, Align::Right);

  canvas.drawText(leftX, bottomY, rowFont(), colorWhite, data.ipAddress);
  canvas.drawText(rightX, bottomY, rowFont(), colorWhite, std::string("^7") + GAME_TAG, Align::Right);
}

static void drawListTitle(const ScoreboardCanvas &canvas, const float y, const std::string &title) {
  const auto textHeight = static_cast<float>(ScoreboardCanvas::textHeight(titleFont(), title));
  canvas.drawText(SCREEN_CENTER_X, y + (LIST_GAP + textHeight) / 2, titleFont(), colorWhite, title, Align::Center);
}

static void drawInfoFlags(const ScoreboardCanvas &canvas, float x, const float y, const ScoreboardRow &row) {
  std::string specLock;

  if (row.specLock == ScoreboardRow::SpecLock::Own) {
    specLock = "^9S";
  } else if (row.specLock == ScoreboardRow::SpecLock::Blocked) {
    specLock = "S";
  }

  const std::array<std::string, 7> flags = {
    row.pmoveFixed ? "^2P" : "",
    row.cgaz ? "^8C" : "",
    row.snaphud ? "^5V" : "",
    row.hideMe ? "^bH" : "",
    specLock,
    row.timerunActive ? "^3T" : "",
    row.team == TEAM_ALLIES ? "^4B" : "^1R",
  };

  x += 5;

  for (const auto &flag : flags) {
    // the color only shows on the uncolored speclock flag
    canvas.drawText(x, y, rowFont(), SPEC_LOCK_COLOR, flag, Align::Center);
    x += 7;
  }
}

static float drawIdleIcon(const ScoreboardCanvas &canvas, const float x, const float y, const ScoreboardRow &row) {
  if (!row.idle) {
    return x;
  }

  canvas.drawIcon(x, y - 6, 8, cgs.media.idleIcon);
  return x + 10;
}

static void drawPlayer(const ScoreboardCanvas &canvas, const float x, const float y, const ScoreboardRow &row) {
  const float nameX = drawIdleIcon(canvas, x + TEXT_OFFSET, y, row);

  canvas.drawText(nameX, y, rowFont(), colorWhite, row.name);
  canvas.drawText(x + FPS_X + FPS_WIDTH / 2, y, rowFont(), colorWhite, std::to_string(row.maxFPS), Align::Center);
  drawInfoFlags(canvas, x + INFO_X, y, row);
  canvas.drawText(x + PING_X + PING_WIDTH / 2, y, rowFont(), colorWhite, std::to_string(row.ping), Align::Center);
}

static void drawSpectator(const ScoreboardCanvas &canvas, const float x, const float y, const ScoreboardRow &row) {
  const float nameX     = drawIdleIcon(canvas, x + TEXT_OFFSET, y, row);
  const float statusX   = x + PING_X - TEXT_OFFSET;
  int32_t nameLimit     = 0;
  int32_t followedLimit = 0;

  if (row.status == ScoreboardRow::Status::Following) {
    const float halfArrow = static_cast<float>(ScoreboardCanvas::textWidth(rowFont(), "^3>")) * 0.5f;
    // the limit includes the character that crosses the width, so leave more space than needed
    const float nameWidth     = LIST_WIDTH / 2 - (nameX - x) - TEXT_OFFSET * 2 - halfArrow;
    const float followedWidth = LIST_WIDTH / 2 - TEXT_OFFSET * 3 - PING_WIDTH - halfArrow;

    nameLimit     = MaxCharsForWidth(row.name.c_str(), rowFont().scaleX, nameWidth, rowFont().font);
    followedLimit = MaxCharsForWidth(row.followedName.c_str(), rowFont().scaleX, followedWidth, rowFont().font);
  }

  canvas.drawText(nameX, y, rowFont(), colorWhite, row.name, Align::Left, nameLimit);

  switch (row.status) {
    case ScoreboardRow::Status::Connecting:
      canvas.drawText(statusX, y, rowFont(), colorWhite, "^3CONNECTING", Align::Right);
      break;
    case ScoreboardRow::Status::Following:
      canvas.drawText(SCREEN_CENTER_X, y, rowFont(), colorWhite, "^3>", Align::Center);
      canvas.drawText(statusX, y, rowFont(), colorWhite, row.followedName, Align::Right, followedLimit);
      break;
    default:
      canvas.drawText(statusX, y, rowFont(), colorWhite, "^3SPECTATOR", Align::Right);
      break;
  }

  canvas.drawText(x + PING_X + PING_WIDTH / 2, y, rowFont(), colorWhite, std::to_string(row.ping), Align::Center);
}

static float getListHeight(const std::vector<ScoreboardRow> &rows) {
  return ROW_HEIGHT * static_cast<float>(rows.size() + 1);
}

static void drawList(const ScoreboardCanvas &canvas, const float x, float y, const std::vector<ScoreboardRow> &rows,
                     const bool spectators) {
  const float listY = y;
  float textY       = y + (ROW_HEIGHT + static_cast<float>(ScoreboardCanvas::textHeight(rowFont(), "^7Player"))) / 2;

  canvas.drawBox(x, y, LIST_WIDTH, ROW_HEIGHT, BACK_COLOR, BORDER_COLOR);
  canvas.drawText(x + TEXT_OFFSET, textY, rowFont(), colorWhite, "^7Player");

  if (!spectators) {
    canvas.drawText(x + FPS_X + FPS_WIDTH / 2, textY, rowFont(), colorWhite, "^7FPS", Align::Center);
    canvas.drawText(x + INFO_X + INFO_WIDTH / 2, textY, rowFont(), colorWhite, "^7Info", Align::Center);
  }

  canvas.drawText(x + PING_X + PING_WIDTH / 2, textY, rowFont(), colorWhite, "^7Ping", Align::Center);

  bool light = true;

  for (const auto &row : rows) {
    y     += ROW_HEIGHT;
    textY += ROW_HEIGHT;

    const auto *const color = light ? LIGHT_BACK_COLOR : BACK_COLOR;
    canvas.fillRect(x, y, LIST_WIDTH, ROW_HEIGHT, row.highlighted ? HIGHLIGHT_COLOR : color);
    light = !light;

    if (spectators) {
      drawSpectator(canvas, x, textY, row);
    } else {
      drawPlayer(canvas, x, textY, row);
    }
  }

  canvas.drawBorder(x, listY, LIST_WIDTH, getListHeight(rows), BORDER_COLOR);
}

ScoreboardLayout::Rect AltScoreboard3::getBounds(const ScoreboardData &data) const {
  const float height = HEADER_HEIGHT + LIST_GAP * 2 + getListHeight(data.players) + getListHeight(data.spectators);
  return {SCREEN_CENTER_X - LIST_WIDTH / 2, SCREEN_CENTER_Y - height / 2, LIST_WIDTH, height};
}

void AltScoreboard3::draw(const ScoreboardCanvas &canvas, const ScoreboardData &data) const {
  const auto bounds = getBounds(data);
  float y           = bounds.y;

  drawHeader(canvas, SCREEN_CENTER_X - HEADER_WIDTH / 2, y, data);
  y += HEADER_HEIGHT;

  drawListTitle(canvas, y, StringUtils::format("^7Players (%d)", static_cast<int32_t>(data.players.size())));
  y += LIST_GAP;
  drawList(canvas, bounds.x, y, data.players, false);
  y += getListHeight(data.players);

  drawListTitle(canvas, y, StringUtils::format("^7Spectators (%d)", static_cast<int32_t>(data.spectators.size())));
  y += LIST_GAP;
  drawList(canvas, bounds.x, y, data.spectators, true);
}
} // namespace ETJump
