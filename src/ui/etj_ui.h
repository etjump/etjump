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

#include <cstdint>
#include <memory>

#include "../game/q_shared.h"

namespace ETJump {
// These keeps track of how 'JoinServer' and 'ServerStatus' UI scripts work.
// This let's us use a single script and .menu file for serverinfo panel,
// without having to duplicate the functionality in 'main.menu',
// 'playonline.menu' and 'ingame_main.menu'.
// We use integers here instead of enums to easily use the constants
// in the actual .menu files as well.
struct ServerAction {
  int8_t statusType = -1;
  int8_t joinType   = -1;
};

class SyscallExt;
class ColorPicker;
class DemoQueue;
class QuickConnect;
class ColorParser;
class VidRestartTracker;

struct UIContext {
  std::unique_ptr<SyscallExt> syscallExt;
  std::unique_ptr<ColorPicker> colorPicker;
  std::unique_ptr<DemoQueue> demoQueue;
  std::unique_ptr<QuickConnect> quickConnect;
  std::unique_ptr<ColorParser> colorParser;
  std::unique_ptr<VidRestartTracker> vidRestartTracker;

  ServerAction serverAction;

  // used in menu preview rendering
  vec4_t crosshairColor;
  vec4_t crosshairColorAlt;
};
} // namespace ETJump
