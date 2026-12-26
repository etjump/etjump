/*
 * MIT License
 *
 * Copyright (c) 2025 ETJump team <zero@etjump.com>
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

#include "etj_custom_command_menu.h"

#include "cg_local.h"
#include "etj_client_commands_handler.h"
#include "etj_consolecommands.h"
#include "etj_cvar_update_handler.h"

#include "../game/etj_filesystem.h"
#include "../game/etj_toml_utilities.h"

namespace ETJump {
inline constexpr char DEFAULT_CUSTOM_COMMAND_FILE[] = "custom_commands.dat";

// values that do not fit become 0, which is never a valid page or slot,
// instead of wrapping around to one
static uint8_t toPageOrSlot(const int32_t value) {
  return value < 0 || value > UINT8_MAX ? 0 : static_cast<uint8_t>(value);
}

CustomCommandMenu::CustomCommandMenu(const std::shared_ptr<CvarUpdateHandler> &cvarUpdate,
                                     const std::shared_ptr<ClientCommandsHandler> &consoleCommands)
  : cvarUpdate(cvarUpdate), consoleCommands(consoleCommands) {
  startListeners();
  setFilename(&etj_ccMenu_filename);

  parseCommands();
}

CustomCommandMenu::~CustomCommandMenu() {
  cvarUpdate->unsubscribe(&etj_ccMenu_filename);

  consoleCommands->unsubscribe("addCustomCommand");
  consoleCommands->unsubscribe("deleteCustomCommand");
  consoleCommands->unsubscribe("editCustomCommand");
  consoleCommands->unsubscribe("moveCustomCommand");
  consoleCommands->unsubscribe("listCustomCommands");
  consoleCommands->unsubscribe("readCustomCommands");
  consoleCommands->unsubscribe("generateCustomCommandsFile");
}

void CustomCommandMenu::startListeners() {
  cvarUpdate->subscribe(&etj_ccMenu_filename, [this](const vmCvar_t *cvar) {
    setFilename(cvar);
  });

  consoleCommands->subscribe("addCustomCommand", [this](const std::vector<std::string> &args) {
    addCommand(args);
  });

  consoleCommands->subscribe("deleteCustomCommand", [this](const std::vector<std::string> &args) {
    deleteCommand(args);
  });

  consoleCommands->subscribe("editCustomCommand", [this](const std::vector<std::string> &args) {
    editCommand(args);
  });

  consoleCommands->subscribe("moveCustomCommand", [this](const std::vector<std::string> &args) {
    moveCommand(args);
  });

  consoleCommands->subscribe("listCustomCommands", [this](const std::vector<std::string> &args) {
    listCommands(args);
  });

  consoleCommands->subscribe("readCustomCommands", [this](const std::vector<std::string> &) {
    parseCommands();
  });

  consoleCommands->subscribe("generateCustomCommandsFile", [this](const std::vector<std::string> &args) {
    generateExampleFile(args);
  });
}

void CustomCommandMenu::setFilename(const vmCvar_t *cvar) {
  if (cvar->string[0] != '\0') {
    customCommandMenuFile  = cvar->string;
    customCommandMenuFile += ".dat";
  } else {
    customCommandMenuFile = DEFAULT_CUSTOM_COMMAND_FILE;
  }

  parseCommands();
}

void CustomCommandMenu::parseCommands() {
  // always clear the commands, so if the user deletes the file and
  // executes 'readCustomCommands' to refresh, the commands are gone
  commands.clear();

  if (!FileSystem::exists(customCommandMenuFile)) {
    return;
  }

  toml::ordered_value table;

  if (!readFile(table)) {
    return;
  }

  for (uint8_t i = 1; i <= CUSTOM_COMMAND_MENU_MAX_PAGES; i++) {
    try {
      if (!table.contains("page-" + std::to_string(i))) {
        continue;
      }

      const auto &page = table.at("page-" + std::to_string(i));

      for (uint8_t j = 1; j <= CUSTOM_COMMAND_MENU_PAGE_SIZE; j++) {
        std::optional<std::string> name;
        std::optional<std::string> cmd;

        name = toml::find<std::optional<std::string>>(page, "name-" + std::to_string(j));
        cmd  = toml::find<std::optional<std::string>>(page, "command-" + std::to_string(j));

        if (!name.has_value() || !cmd.has_value()) {
          continue;
        }

        CustomCommand command{};
        command.name    = name.value();
        command.command = cmd.value();

        // we are looping 1-indexed to match the field names
        commands[i][j - 1] = std::move(command);
      }
    } catch (const toml::type_error &e) {
      CG_Printf("Skipping custom command parsing for page ^3%i^7: %s\n", i, TOMLUtils::getError(e.what()).c_str());
      continue;
    }
  }
}

void CustomCommandMenu::addCommand(const std::vector<std::string> &args) {
  if (commandsFull()) {
    CG_Printf("You may not add more than ^3%i ^7custom commands.\n", MAX_CUSTOM_COMMANDS);
    return;
  }

  constexpr char desc[] = R"(Adds a new custom command
    /addCustomCommand --name <name> --command <command> --page <page> --slot <slot>

    Has a shorthand format of:
    /addCustomCommand <command>
    /addCustomCommand <name> <command>
    /addCustomCommand <name> <command> <page>
    /addCustomCommand <name> <command> <page> <slot>)";

  const auto optCommand =
    ConsoleCommands::getOptCommand("addCustomCommand",
                                   CommandParser::CommandDefinition::create("addCustomCommand", desc)
                                     .addOption("name", "n",
                                                "Name of the command, displayed in the custom command menu. If "
                                                "not provided, the command will be displayed as the name.",
                                                CommandParser::OptionDefinition::Type::MultiToken, false)
                                     .addOption("command", "c",
                                                "The command to execute. If chaining multiple commands with "
                                                "semicolon, ensure the entire command is inside quotes.",
                                                CommandParser::OptionDefinition::Type::MultiToken, false)
                                     .addOption("page", "p",
                                                "The page to add the command to. Default is the first "
                                                "page with a free slot.",
                                                CommandParser::OptionDefinition::Type::Integer, false)
                                     .addOption("slot", "s",
                                                "The slot on the page to add the command to. Default is "
                                                "the first free slot on a page. You must also specify "
                                                "'page' option for this to work.",
                                                CommandParser::OptionDefinition::Type::Integer, false),
                                   args);

  if (!optCommand.has_value()) {
    return;
  }

  std::string name;
  std::string cmd;
  std::optional<uint8_t> page;
  std::optional<uint8_t> slot;

  if (!validateAddCommand(optCommand.value(), name, cmd, page, slot)) {
    return;
  }

  toml::ordered_value table;

  // try to append to existing file if present
  if (FileSystem::exists(customCommandMenuFile) && !readFile(table)) {
    return;
  }

  const std::string pageStr  = "page-" + std::to_string(page.value());
  const std::string slotName = "name-" + std::to_string(slot.value());
  const std::string slotCmd  = "command-" + std::to_string(slot.value());

  try {
    table[pageStr][slotName] = std::move(name);
    table[pageStr][slotCmd]  = std::move(cmd);

    // we might not be inserting to last slot, so sort the table again
    sortTable(table, pageStr);
  } catch (const toml::type_error &e) {
    CG_Printf("Failed to add command: %s", TOMLUtils::getError(e.what()).c_str());
    return;
  } catch (const std::out_of_range &e) {
    CG_Printf("Failed to add command: %s", TOMLUtils::getError(e.what()).c_str());
    return;
  }

  if (writeFile(table)) {
    CG_Printf("Added new custom command to page ^3%i^7, slot ^3%i^7.\n", page.value(), slot.value());
    parseCommands();
  }
}

bool CustomCommandMenu::validateAddCommand(const CommandParser::Command &optCommand, std::string &name,
                                           std::string &cmd, std::optional<uint8_t> &page,
                                           std::optional<uint8_t> &slot) const {
  const auto optName = optCommand.getOptional("name");
  const auto optCmd  = optCommand.getOptional("command");
  const auto optPage = optCommand.getOptional("page");
  const auto optSlot = optCommand.getOptional("slot");

  const auto opFailedChatMsg = []() {
    CG_AddToTeamChat("^3addCustomCommand: ^7operation failed. Check console "
                     "for more information.",
                     TEAM_SPECTATOR);
  };

  if (!optCommand.extraArgs.empty()) {
    switch (optCommand.extraArgs.size()) {
      case 1:
        cmd = optCommand.extraArgs[0];
        break;
      case 2:
        name = optCommand.extraArgs[0];
        cmd  = optCommand.extraArgs[1];
        break;
      case 3:
        name = optCommand.extraArgs[0];
        cmd  = optCommand.extraArgs[1];
        page = toPageOrSlot(Q_atoi(optCommand.extraArgs[2]));
        break;
      default: // >= 4
        name = optCommand.extraArgs[0];
        cmd  = optCommand.extraArgs[1];
        page = toPageOrSlot(Q_atoi(optCommand.extraArgs[2]));
        slot = toPageOrSlot(Q_atoi(optCommand.extraArgs[3]));
        break;
    }
  }

  if (cmd.empty()) {
    if (!optCmd.has_value()) {
      opFailedChatMsg();
      CG_Printf("Required option `command` was not specified.\n");
      return false;
    }

    cmd = optCmd.value().text;
  }

  if (name.empty()) {
    name = optName.has_value() ? optName.value().text : "";
  }

  // if the user gave slot but no page, the command is invalid
  if (optSlot.has_value() && !optPage.has_value()) {
    opFailedChatMsg();
    CG_Printf("Parameter `slot` requires parameter `page` to be explicitly set.\n");
    return false;
  }

  if (!page.has_value()) {
    if (!optPage.has_value()) {
      // we've already checked for commands being full,
      // this will always return a valid page
      page = findFreePage();
    } else {
      page = toPageOrSlot(optPage.value().integer);
    }
  }

  if (page.value() == 0 || page.value() > CUSTOM_COMMAND_MENU_MAX_PAGES) {
    opFailedChatMsg();
    CG_Printf("Parameter `page` out of range (1-5).\n");
    return false;
  }

  if (commands.find(page.value()) != commands.cend() && pageIsFull(page.value())) {
    opFailedChatMsg();
    CG_Printf("Requested page ^3%i ^7is full.\n", page.value());
    return false;
  }

  if (!slot.has_value()) {
    if (!optSlot.has_value()) {
      slot = findFreeSlot(page.value());
    } else {
      slot = toPageOrSlot(optSlot.value().integer);
    }
  }

  if (slot.value() == 0 || slot.value() > CUSTOM_COMMAND_MENU_PAGE_SIZE) {
    opFailedChatMsg();
    CG_Printf("Parameter `slot` out of range (1-8).\n");
    return false;
  }

  if (commands.find(page.value()) != commands.cend() && !commands.at(page.value())[slot.value() - 1].command.empty()) {
    opFailedChatMsg();
    CG_Printf("Slot ^3%i ^7on page ^3%i ^7already contains a command.\n", slot.value(), page.value());
    return false;
  }

  return true;
}

void CustomCommandMenu::deleteCommand(const std::vector<std::string> &args) {
  constexpr char desc[] = R"(Deletes a command from the custom command file.
    /deleteCustomCommand --page <page> --slot <slot>

    Has a shorthand format of:
    /deleteCustomCommand <page>
    /deleteCustomCommand <page> <slot>)";

  const auto optCommand =
    ConsoleCommands::getOptCommand("deleteCustomCommand",
                                   CommandParser::CommandDefinition::create("deleteCustomCommand", desc)
                                     .addOption("page", "p", "Page to delete the command from.",
                                                CommandParser::OptionDefinition::Type::Integer, true, 0)
                                     .addOption("slot", "s",
                                                "Slot to delete the command from. Defaults to last, "
                                                "non-empty slot.",
                                                CommandParser::OptionDefinition::Type::Integer, false, 1),
                                   args);

  if (!optCommand.has_value()) {
    return;
  }

  std::optional<uint8_t> page;
  std::optional<uint8_t> slot;

  if (!validateDeleteCommand(optCommand.value(), page, slot)) {
    return;
  }

  if (!FileSystem::exists(customCommandMenuFile)) {
    CG_Printf("Unable to find ^3'%s' ^7file.\n", customCommandMenuFile.c_str());
    return;
  }

  toml::ordered_value table;

  if (!readFile(table)) {
    return;
  }

  try {
    const std::string pageStr = "page-" + std::to_string(page.value());
    const std::string nameStr = "name-" + std::to_string(slot.value());
    const std::string cmdStr  = "command-" + std::to_string(slot.value());

    table.at(pageStr).as_table().erase(nameStr);
    table.at(pageStr).as_table().erase(cmdStr);

    // delete the table if it's empty
    if (table.at(pageStr).as_table().empty()) {
      table.as_table().erase(pageStr);
    }
  } catch (const toml::type_error &e) {
    CG_Printf("Failed to delete command: %s", TOMLUtils::getError(e.what()).c_str());
    return;
  } catch (const std::out_of_range &e) {
    CG_Printf("Failed to delete command: %s", TOMLUtils::getError(e.what()).c_str());
    return;
  }

  if (writeFile(table)) {
    CG_Printf("Deleted custom command from page ^3%i^7, slot ^3%i^7.\n", page.value(), slot.value());
    parseCommands();
  }
}

bool CustomCommandMenu::validateDeleteCommand(const CommandParser::Command &optCommand, std::optional<uint8_t> &page,
                                              std::optional<uint8_t> &slot) const {
  const auto optPage = optCommand.getOptional("page");
  const auto optSlot = optCommand.getOptional("slot");

  const auto opFailedChatMsg = []() {
    CG_AddToTeamChat("^3deleteCustomCommand: ^7operation failed. Check "
                     "console for more information.",
                     TEAM_SPECTATOR);
  };

  page = toPageOrSlot(optPage.value().integer);

  if (page.value() == 0 || page.value() > CUSTOM_COMMAND_MENU_MAX_PAGES) {
    opFailedChatMsg();
    CG_Printf("Parameter `page` is out of range (1-5).\n");
    return false;
  }

  if (commands.find(page.value()) == commands.cend()) {
    opFailedChatMsg();
    // technically the page "exists" from users perspective, so it's more
    // clear to tell the user that there's nothing on that page
    CG_Printf("No commands found on page ^3%i^7.\n", page.value());
    return false;
  }

  const auto isValidSlot = [this, &opFailedChatMsg, &page, &slot]() {
    if (slot.value() == 0 || slot.value() > CUSTOM_COMMAND_MENU_PAGE_SIZE) {
      opFailedChatMsg();
      CG_Printf("Parameter `slot` is out of range (1-8).\n");
      return false;
    }

    // make sure we actually have a command at this slot
    // we want to do this here, because the deletion fails silently otherwise
    if (commands.find(page.value()) != commands.cend() && commands.at(page.value())[slot.value() - 1].command.empty()) {
      opFailedChatMsg();
      CG_Printf("No command found on page ^3%i ^7in slot ^3%i^7.\n", page.value(), slot.value());
      return false;
    }

    return true;
  };

  slot = optSlot.has_value() ? toPageOrSlot(optSlot.value().integer) : findSlotForDeletion(page.value());

  if (!isValidSlot()) {
    return false;
  }

  return true;
}

void CustomCommandMenu::editCommand(const std::vector<std::string> &args) {
  if (!FileSystem::exists(customCommandMenuFile)) {
    CG_Printf("Unable to find ^3'%s' ^7file.\n", customCommandMenuFile.c_str());
    return;
  }

  constexpr char desc[] = R"(Edits a custom command.
    /editCustomCommand --page <page> --slot <slot> --name <name> --command <command>

    Has a shorthand format of:
    /editCustomCommand <page> <slot>)";

  const auto optCommand = ConsoleCommands::getOptCommand(
    "editCustomCommand",
    CommandParser::CommandDefinition::create("editCustomCommand", desc)
      .addOption("page", "p", "Page to edit a command from.", CommandParser::OptionDefinition::Type::Integer, true, 0)
      .addOption("slot", "s", "Slot to edit a command from.", CommandParser::OptionDefinition::Type::Integer, true, 1)
      .addOption("name", "n", "Name to set for the command in the targeted slot.",
                 CommandParser::OptionDefinition::Type::MultiToken, false)
      .addOption("command", "c", "Command to set to the targeted slot.",
                 CommandParser::OptionDefinition::Type::MultiToken, false),
    args);

  if (!optCommand.has_value()) {
    return;
  }

  const uint8_t page = toPageOrSlot(optCommand.value().getOptional("page").value().integer);
  const uint8_t slot = toPageOrSlot(optCommand.value().getOptional("slot").value().integer);

  if (!validateEditCommand(optCommand.value(), page, slot)) {
    return;
  }

  const auto optName = optCommand.value().getOptional("name");
  const auto optCmd  = optCommand.value().getOptional("command");

  toml::ordered_value table;

  if (!readFile(table)) {
    return;
  }

  const std::string pageStr = "page-" + std::to_string(page);
  const std::string nameStr = "name-" + std::to_string(slot);
  const std::string cmdStr  = "command-" + std::to_string(slot);

  try {
    if (optName.has_value()) {
      table.at(pageStr).at(nameStr) = optName.value().text;
    }

    if (optCmd.has_value()) {
      table.at(pageStr).at(cmdStr) = optCmd.value().text;
    }
  } catch (const toml::type_error &e) {
    CG_Printf("Failed to edit command: %s", TOMLUtils::getError(e.what()).c_str());
    return;
  } catch (const std::out_of_range &e) {
    CG_Printf("Failed to edit command: %s", TOMLUtils::getError(e.what()).c_str());
    return;
  }

  if (writeFile(table)) {
    CG_Printf("Edited custom command on page ^3%i^7, slot ^3%i^7.\n", page, slot);
    parseCommands();
  }
}

bool CustomCommandMenu::validateEditCommand(const CommandParser::Command &optCommand, const uint8_t page,
                                            const uint8_t slot) const {
  const auto opFailedChatMsg = []() {
    CG_AddToTeamChat("^3editCustomCommand: ^7operation failed. Check console "
                     "for more information.",
                     TEAM_SPECTATOR);
  };

  if (page == 0 || page > CUSTOM_COMMAND_MENU_MAX_PAGES) {
    opFailedChatMsg();
    CG_Printf("Parameter `page` is out of range (1-5).\n");
    return false;
  }

  if (commands.find(page) == commands.cend()) {
    opFailedChatMsg();
    CG_Printf("No commands found on page ^3%i^7.\n", page);
    return false;
  }

  if (slot == 0 || slot > CUSTOM_COMMAND_MENU_PAGE_SIZE) {
    opFailedChatMsg();
    CG_Printf("Parameter `slot` is out of range (1-8).\n");
    return false;
  }

  if (commands.at(page)[slot - 1].command.empty()) {
    opFailedChatMsg();
    CG_Printf("No command found on page ^3%i ^7in slot ^3%i^7.\n", page, slot);
    return false;
  }

  if (!optCommand.getOptional("name").has_value() && !optCommand.getOptional("command").has_value()) {
    opFailedChatMsg();
    CG_Printf("Neither of parameters `name` or `command` were provided.\n");
    return false;
  }

  return true;
}

void CustomCommandMenu::moveCommand(const std::vector<std::string> &args) {
  if (!FileSystem::exists(customCommandMenuFile)) {
    CG_Printf("Unable to find ^3'%s' ^7file.\n", customCommandMenuFile.c_str());
    return;
  }

  constexpr char desc[] = R"(Moves a custom command to new slot.
    If the target slot already contains a command, the commands will be swapped.
    If 'to-slot' isn't provided, first free slot on the page is selected.

    /moveCustomCommand --from-page <page> --from-slot <slot> --to-page <page> --to-slot <slot>

    Has a shorthand format of:
    /moveCustomCommand <from-page> <from-slot> <to-page>
    /moveCustomCommand <from-page> <from-slot> <to-page> <to-slot>)";

  const auto optCommand =
    ConsoleCommands::getOptCommand("moveCustomCommand",
                                   CommandParser::CommandDefinition::create("moveCustomCommand", desc)
                                     .addOption("from-page", "fp", "Page to move a command from.",
                                                CommandParser::OptionDefinition::Type::Integer, true, 0)
                                     .addOption("from-slot", "fs", "Slot at 'from-page' to move a command from.",
                                                CommandParser::OptionDefinition::Type::Integer, true, 1)
                                     .addOption("to-page", "tp", "Page to move the targeted command to.",
                                                CommandParser::OptionDefinition::Type::Integer, true, 2)
                                     .addOption("to-slot", "ts", "Slot at 'to-page' to move the targeted command to.",
                                                CommandParser::OptionDefinition::Type::Integer, false, 3),
                                   args);

  if (!optCommand.has_value()) {
    return;
  }

  const auto fromPage = toPageOrSlot(optCommand.value().getOptional("from-page").value().integer);
  const auto fromSlot = toPageOrSlot(optCommand.value().getOptional("from-slot").value().integer);
  const auto toPage   = toPageOrSlot(optCommand.value().getOptional("to-page").value().integer);
  std::optional<uint8_t> toSlot;

  if (!validateMoveCommand(optCommand.value(), fromPage, fromSlot, toPage, toSlot)) {
    return;
  }

  toml::ordered_value table;

  if (!readFile(table)) {
    return;
  }

  const bool targetPageEmpty = commands.find(toPage) == commands.cend();
  const bool swap            = !targetPageEmpty && !commands.at(toPage)[toSlot.value() - 1].command.empty();

  try {
    const std::string fromPageStr = "page-" + std::to_string(fromPage);
    const std::string fromNameStr = "name-" + std::to_string(fromSlot);
    const std::string fromCmdStr  = "command-" + std::to_string(fromSlot);

    const std::string toPageStr = "page-" + std::to_string(toPage);
    const std::string toNameStr = "name-" + std::to_string(toSlot.value());
    const std::string toCmdStr  = "command-" + std::to_string(toSlot.value());

    if (swap) {
      const std::string oldName = table.at(toPageStr).at(toNameStr).as_string();
      const std::string oldCmd  = table.at(toPageStr).at(toCmdStr).as_string();

      table[toPageStr][toNameStr] = commands.at(fromPage)[fromSlot - 1].name;
      table[toPageStr][toCmdStr]  = commands.at(fromPage)[fromSlot - 1].command;

      table[fromPageStr][fromNameStr] = oldName;
      table[fromPageStr][fromCmdStr]  = oldCmd;

      sortTable(table, toPageStr);
      sortTable(table, fromPageStr);
    } else { // move
      table[toPageStr][toNameStr] = commands.at(fromPage)[fromSlot - 1].name;
      table[toPageStr][toCmdStr]  = commands.at(fromPage)[fromSlot - 1].command;

      table.at(fromPageStr).as_table().erase(fromNameStr);
      table.at(fromPageStr).as_table().erase(fromCmdStr);

      // delete the table we moved from if it's empty
      if (table.at(fromPageStr).as_table().empty()) {
        table.as_table().erase(fromPageStr);
      }

      // sort only if the target page isn't empty
      if (!targetPageEmpty) {
        sortTable(table, toPageStr);
      }
    }
  } catch (const toml::type_error &e) {
    CG_Printf("Failed to move command: %s", TOMLUtils::getError(e.what()).c_str());
    return;
  } catch (const std::out_of_range &e) {
    CG_Printf("Failed to move command: %s", TOMLUtils::getError(e.what()).c_str());
    return;
  }

  if (writeFile(table)) {
    CG_Printf("Moved custom command from page ^3%i^7, slot ^3%i ^7to page "
              "^3%i, ^7slot ^3%i^7.\n",
              fromPage, fromSlot, toPage, toSlot.value());
    if (swap) {
      CG_Printf("The command previously on the targeted slot has been moved to "
                "page ^3%i^7, slot ^3%i^7.\n",
                fromPage, fromSlot);
    }

    parseCommands();
  }
}

bool CustomCommandMenu::validateMoveCommand(const CommandParser::Command &optCommand, const uint8_t fromPage,
                                            const uint8_t fromSlot, const uint8_t toPage,
                                            std::optional<uint8_t> &toSlot) const {
  const auto opFailedChatMsg = []() {
    CG_AddToTeamChat("^3moveCustomCommand: ^7operation failed. Check console "
                     "for more information.",
                     TEAM_SPECTATOR);
  };

  if (fromPage == 0 || fromPage > CUSTOM_COMMAND_MENU_MAX_PAGES) {
    opFailedChatMsg();
    CG_Printf("Parameter `from-page` is out of range (1-5).\n");
    return false;
  }

  if (commands.find(fromPage) == commands.cend()) {
    opFailedChatMsg();
    CG_Printf("No commands found on page ^3%i^7.\n", fromPage);
    return false;
  }

  if (fromSlot == 0 || fromSlot > CUSTOM_COMMAND_MENU_PAGE_SIZE) {
    opFailedChatMsg();
    CG_Printf("Parameter `from-slot` is out of range (1-8).\n");
    return false;
  }

  if (commands.at(fromPage)[fromSlot - 1].command.empty()) {
    opFailedChatMsg();
    CG_Printf("No command found on page ^3%i ^7in slot ^3%i^7.\n", fromPage, fromSlot);
    return false;
  }

  if (toPage == 0 || toPage > CUSTOM_COMMAND_MENU_MAX_PAGES) {
    opFailedChatMsg();
    CG_Printf("Parameter `to-page` is out of range (1-5).\n");
    return false;
  }

  const auto optToSlot = optCommand.getOptional("to-slot");

  if (optToSlot.has_value()) {
    toSlot = toPageOrSlot(optToSlot.value().integer);

    if (toSlot.value() == 0 || toSlot.value() > CUSTOM_COMMAND_MENU_PAGE_SIZE) {
      opFailedChatMsg();
      CG_Printf("Parameter `to-slot` is out of range (1-8).\n");
      return false;
    }
  } else {
    toSlot = findFreeSlot(toPage);

    if (toSlot.value() == 0) {
      opFailedChatMsg();
      CG_Printf("No free slots on page ^3%i^7.\n", toPage);
      return false;
    }
  }

  return true;
}

void CustomCommandMenu::listCommands(const std::vector<std::string> &args) const {
  if (commands.empty()) {
    CG_Printf("No commands saved.\n");
    return;
  }

  constexpr char desc[] = R"(Lists saved custom commands.
    /listCustomCommands --page <page>

    Has shorthand format of:
    /listcustomCommands <page>)";

  const auto optCommand = ConsoleCommands::getOptCommand(
    "listCustomCommands",
    CommandParser::CommandDefinition::create("listCustomCommands", desc)
      .addOption("page", "p", "Page to list commands from. If not specified, lists all pages.",
                 CommandParser::OptionDefinition::Type::Integer, false, 0),
    args);

  if (!optCommand.has_value()) {
    return;
  }

  const auto optPage = optCommand.value().getOptional("page");
  uint8_t page       = 0;

  if (optPage.has_value()) {
    page = toPageOrSlot(optPage.value().integer);

    if (page == 0 || page > CUSTOM_COMMAND_MENU_MAX_PAGES) {
      CG_AddToTeamChat("^3listCustomCommands: ^7operation failed. Check "
                       "console for more information.",
                       TEAM_SPECTATOR);
      CG_Printf("Parameter `page` is out of range (1-5).\n");
      return;
    }
  }

  const auto printCommands = [](const uint8_t page,
                                const std::array<CustomCommand, CUSTOM_COMMAND_MENU_PAGE_SIZE> &cmds) {
    CG_Printf("^7[ Page %i ]\n", page);

    for (size_t i = 0; i < cmds.size(); i++) {
      const auto &cmd = cmds[i];

      if (cmd.command.empty()) {
        continue;
      }

      CG_Printf("^7%i. %s\n   ^7%s\n", static_cast<int32_t>(i + 1),
                !cmd.name.empty() ? cmd.name.c_str() : "(empty name)", cmd.command.c_str());
    }

    CG_Printf("\n");
  };

  if (page == 0) {
    CG_Printf("Saved custom commands:\n\n");

    for (const auto &[savedPage, cmds] : commands) {
      printCommands(savedPage, cmds);
    }
  } else {
    if (commands.find(page) == commands.cend()) {
      CG_Printf("No commands on page ^3%i^7.\n", page);
      return;
    }

    CG_Printf("Saved custom commands on page ^3%i:\n\n", page);
    printCommands(page, commands.at(page));
  }
}

inline bool CustomCommandMenu::commandsFull() const {
  return commands.size() >= CUSTOM_COMMAND_MENU_MAX_PAGES &&
         std::all_of(commands.cbegin(), commands.cend(), [this](const auto &page) {
           return pageIsFull(page.first);
         });
}

inline bool CustomCommandMenu::pageIsFull(const uint8_t page) const {
  // this should not be called with an invalid page!
  assert(page > 0 && page <= CUSTOM_COMMAND_MENU_MAX_PAGES);

  for (uint8_t i = 0; i < CUSTOM_COMMAND_MENU_PAGE_SIZE; i++) {
    if (commands.at(page)[i].command.empty()) {
      return false;
    }
  }

  return true;
}

uint8_t CustomCommandMenu::findFreePage() const {
  for (uint8_t i = 1; i <= CUSTOM_COMMAND_MENU_MAX_PAGES; i++) {
    if (commands.find(i) == commands.cend() || findFreeSlot(i)) {
      return i;
    }
  }

  // no free pages
  return 0;
}

uint8_t CustomCommandMenu::findFreeSlot(const uint8_t page) const {
  // if the page does not exist, it's fully free
  if (commands.find(page) == commands.cend()) {
    return 1;
  }

  for (uint8_t i = 0; i < CUSTOM_COMMAND_MENU_PAGE_SIZE; i++) {
    const auto &cmd = commands.at(page)[i];

    if (cmd.command.empty()) {
      return i + 1;
    }
  }

  // no free slots
  return 0;
}

uint8_t CustomCommandMenu::findSlotForDeletion(const uint8_t page) const {
  // we might call this with an invalid page, so return invalid slot
  // if the page is also invalid
  if (page == 0 || page > CUSTOM_COMMAND_MENU_MAX_PAGES) {
    return 0;
  }

  for (uint8_t i = CUSTOM_COMMAND_MENU_PAGE_SIZE; i > 0; i--) {
    const auto &cmd = commands.at(page)[i - 1];

    if (!cmd.command.empty()) {
      return i;
    }
  }

  // no populated slots
  return 0;
}

void CustomCommandMenu::sortTable(toml::ordered_value &table, const std::string &key) {
  const auto &targetPage = table.at(key).as_table();
  toml::ordered_value::table_type sortedPage;

  for (uint8_t i = 1; i <= CUSTOM_COMMAND_MENU_PAGE_SIZE; i++) {
    const std::string nameKey = "name-" + std::to_string(i);
    const std::string cmdKey  = "command-" + std::to_string(i);

    if (targetPage.contains(nameKey)) {
      sortedPage[nameKey] = targetPage.at(nameKey);
    }

    if (targetPage.contains(cmdKey)) {
      sortedPage[cmdKey] = targetPage.at(cmdKey);
    }
  }

  table[key] = toml::ordered_value(std::move(sortedPage));
}

const std::map<uint8_t, std::array<CustomCommandMenu::CustomCommand, CUSTOM_COMMAND_MENU_PAGE_SIZE>> &
CustomCommandMenu::getCustomCommands() const {
  return commands;
}

void CustomCommandMenu::generateExampleFile(const std::vector<std::string> &args) {
  if (args.empty() || (!StringUtils::iEqual(args[0], "-f") && !StringUtils::iEqual(args[0], "--force"))) {
    // we don't really care for a potential custom file here, just make sure
    // we don't overwrite the default one, that most players likely use.
    if (FileSystem::exists(DEFAULT_CUSTOM_COMMAND_FILE)) {
      CG_Printf("Existing custom command file ^3'%s' ^7was found.\nRun this command "
                "again with ^3'-f' ^7or ^3'--force' ^7argument to overwrite it.\n",
                DEFAULT_CUSTOM_COMMAND_FILE);
      return;
    }
  }

  toml::ordered_value root;
  toml::ordered_value page1(toml::table{});
  toml::ordered_value page2(toml::table{});
  toml::ordered_value page4(toml::table{});

  // clang-format off
  root.comments().push_back("# Example custom command file");
  root.comments().push_back("# This file may contain up to 5 pages, each with 8 slots worth of commands.");
  root.comments().push_back("# Anything that you can type into console or bind to a key, can be a command.");
  root.comments().push_back("# You may edit this file by hand, or use the following in-game commands:");
  root.comments().push_back("#");
  root.comments().push_back("# - addCustomCommand");
  root.comments().push_back("# - editCustomCommand");
  root.comments().push_back("# - moveCustomCommand");
  root.comments().push_back("# - deleteCustomCommand");
  root.comments().push_back("#");
  root.comments().push_back("# This is a TOML file, meaning it needs to follow the TOML language syntax.");
  root.comments().push_back("# Each page must be defined with a header, followed by key-value pairs, where the value is in quotes.");
  root.comments().push_back("# Below is a generated example file which contains pages 1, 2 and 4.");
  root.comments().push_back("# Note that the command ordering does not matter, only the key names matter, along with under which header they are.");
  root.comments().push_back("# The in-game commands will try to keep the commands in order as you add/edit/move/delete them however.");
  root.comments().push_back("# The pages do not need to appear in order from 1 to 5, nor do all of them have to be present.");
  root.comments().push_back("# You may add your own comments to this file as well by starting a line with #");

  page1["name-1"]    = toml::ordered_value("Example command 1");
  page1["command-1"] = toml::ordered_value("echo This is an example command 1");
  page1["name-2"]    = toml::ordered_value("Example command 2");
  page1["command-2"] = toml::ordered_value("echo This is an example command 2");
  page1["name-5"]    = toml::ordered_value("Example command 5");
  page1["command-5"] = toml::ordered_value("echo This is an example command 5; echo Note that the commands don't need to be defined sequentially!");

  page2["name-2"]    = toml::ordered_value("Example command 2");
  page2["command-2"] = toml::ordered_value("echo This is an example command 2 on page 2; echo Note that it appears on slot 2 even though it's defined first inside the file!");
  page2["name-1"]    = toml::ordered_value("Example command 1");
  page2["command-1"] = toml::ordered_value("echo This is an example command 1 on page 2");

  page4["name-1"]    = toml::ordered_value("Example command 1");
  page4["command-1"] = toml::ordered_value("echo This is an example command 1 on page 4; echo You can have blank pages too, and can choose which pages to use!");
  // clang-format on

  root["page-1"] = std::move(page1);
  root["page-2"] = std::move(page2);
  root["page-4"] = std::move(page4);

  std::string err;

  // call the API directly here because we want to use the default filename
  if (!TOMLUtils::writeFile(DEFAULT_CUSTOM_COMMAND_FILE, root, &err)) {
    CG_Printf("%s\n", err.c_str());
    return;
  }

  CG_Printf("Wrote example custom command file ^3'%s'\n", DEFAULT_CUSTOM_COMMAND_FILE);

  // the file will not exist immediately after we call 'write', so calling
  // 'parseCommands' here directly will fail to parse the generated file
  // instead send a console command to queue the parsing to next frame
  trap_SendConsoleCommand("readCustomCommands\n");
}

bool CustomCommandMenu::readFile(toml::ordered_value &table) const {
  std::string err;

  if (!TOMLUtils::readFile(customCommandMenuFile, table, &err)) {
    CG_Printf("%s\n", err.c_str());
    return false;
  }

  return true;
}

bool CustomCommandMenu::writeFile(const toml::ordered_value &table) const {
  std::string err;

  if (!TOMLUtils::writeFile(customCommandMenuFile, table, &err)) {
    CG_Printf("%s\n", err.c_str());
    return false;
  }

  return true;
}
} // namespace ETJump
