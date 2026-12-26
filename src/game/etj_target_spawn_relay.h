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

#include "g_local.h"

namespace ETJump {
class TargetSpawnRelay {
public:
  struct SpawnRelayEntity {
    gentity_t *ent;
    team_t team;
  };

  static void spawn(gentity_t *ent);
  static void validateSpawnRelayEntities();
  // must be called before the entities of a map are spawned: an error during
  // map init skips the validation, the module might be loaded again into
  // the same image, which keeps the entities (see FatalErrorBoundary),
  // and some builds never unload it at all
  static void clearSpawnRelayEntities();
  // handles invalidating the pointers to the spawn relay entities,
  // if they are deleted by the game by some means
  static void invalidateSpawnRelayPointers(const gentity_t *ent);

private:
  static void use(gentity_t *self, gentity_t *activator);
  static void setTeams(gentity_t *self);
};
} // namespace ETJump
