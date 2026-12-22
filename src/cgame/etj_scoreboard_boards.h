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

#pragma once

#include <string>
#include <vector>

#include "etj_scoreboard_layout.h"

#include "../game/bg_public.h"

namespace ETJump {
class ScoreboardCanvas;

struct ScoreboardRow {
  enum class Status {
    Playing,
    Spectating,
    Following,
    Connecting,
  };

  enum class SpecLock {
    None,
    Own,     // our own row, we're using speclock
    Blocked, // we can't spectate this player
  };

  int32_t scoreIndex; // position in the list sent by the server
  team_t team;
  Status status;
  std::string name;
  std::string followedName;
  int32_t playerClass;
  int32_t maxFPS;
  int32_t ping;
  bool pmoveFixed;
  bool cgaz;
  bool snaphud;
  bool hideMe;
  SpecLock specLock;
  bool timerunActive;
  bool idle;
  bool highlighted; // ourselves or the player we're following
};

struct ScoreboardData {
  std::string hostName;
  std::string ipAddress;
  std::string mapName;
  std::string mapNameWithCheats; // has a suffix if cheats are enabled
  bool cheats;
  std::vector<ScoreboardRow> players;
  std::vector<ScoreboardRow> spectators;
};

class IScoreboard {
public:
  virtual ~IScoreboard() = default;
  // size of the unscaled board, can be taller than the screen
  [[nodiscard]] virtual ScoreboardLayout::Rect getBounds(const ScoreboardData &data) const = 0;
  virtual void draw(const ScoreboardCanvas &canvas, const ScoreboardData &data) const      = 0;
};

class DefaultScoreboard : public IScoreboard {
public:
  [[nodiscard]] ScoreboardLayout::Rect getBounds(const ScoreboardData &data) const override;
  void draw(const ScoreboardCanvas &canvas, const ScoreboardData &data) const override;
};

class AltScoreboard1 : public IScoreboard {
public:
  [[nodiscard]] ScoreboardLayout::Rect getBounds(const ScoreboardData &data) const override;
  void draw(const ScoreboardCanvas &canvas, const ScoreboardData &data) const override;
};

class AltScoreboard2 : public IScoreboard {
public:
  [[nodiscard]] ScoreboardLayout::Rect getBounds(const ScoreboardData &data) const override;
  void draw(const ScoreboardCanvas &canvas, const ScoreboardData &data) const override;
};

class AltScoreboard3 : public IScoreboard {
public:
  [[nodiscard]] ScoreboardLayout::Rect getBounds(const ScoreboardData &data) const override;
  void draw(const ScoreboardCanvas &canvas, const ScoreboardData &data) const override;
};
} // namespace ETJump
