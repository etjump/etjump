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

#include <memory>
#include <queue>
#include <string>

#include "etj_demo_recorder.h"

namespace ETJump {
class PlayerEventsHandler;
class ClientCommandsHandler;

class AutoDemoRecorder {
  class TempNameGenerator {
    std::queue<std::string> names;
    int nameCounter{0};

  public:
    std::string pop();
    std::string next();
    std::string current();
    [[nodiscard]] size_t size() const;
  };

  int delayedTimerId{};
  DemoRecorder demo;
  TempNameGenerator demoNames;

  std::shared_ptr<PlayerEventsHandler> playerEvents;
  std::shared_ptr<ClientCommandsHandler> consoleCommands;

  void startListeners();

  void onRespawn(const std::vector<std::string> &args);
  void onTimerunEnd(const std::vector<std::string> &args, bool record);
  void onManualSave(const std::vector<std::string> &args);

  void tryRestart();
  void restart();
  void trySaveTimerunDemo(const std::string &runName, const std::string &runTime);
  void saveTimerunDemo(const std::string &src, const std::string &dst);
  void saveDemo(const std::string &src, const std::string &dst);
  void saveDemoWithRestart(const std::string &src, const std::string &dst);

  static std::string createDemoPath(const std::string &name = "");
  static std::string createTimerunDemoPath(const std::string &runName, const std::string &runTime);
  static std::string createDemoTempPath(const std::string &name);
  static bool isBeingRecorded(const std::string &demo);
  static std::string createTimeString();
  static std::string formatRunTime(int millis);
  void maybeCancelDelayedSave();

public:
  AutoDemoRecorder(const std::shared_ptr<PlayerEventsHandler> &playerEvents,
                   const std::shared_ptr<ClientCommandsHandler> &consoleCommands);
  ~AutoDemoRecorder();

  // must be called before the pending tasks of the event loop are run at shutdown
  void shutdown();
};
} // namespace ETJump
