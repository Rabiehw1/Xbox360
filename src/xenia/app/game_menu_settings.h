/**
 ******************************************************************************
 * Waternoose : Xbox 360 emulator, based on Xenia                             *
 ******************************************************************************
 * Copyright 2026 Waternoose contributors. All rights reserved.               *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#ifndef XENIA_APP_GAME_MENU_SETTINGS_H_
#define XENIA_APP_GAME_MENU_SETTINGS_H_

#include <string>
#include <vector>

namespace cvar {
class IConfigVar;
}  // namespace cvar

namespace xe {
namespace app {
namespace game_menu_settings {

// Every setting the game menu's Settings pages show and --list-settings prints
// for Arcadia: each saved cvar, the player-facing ones with a proper title and
// page, the rest on a page per cvar category. Built from the cvar registry, so
// a new cvar appears without changes here.
enum class Kind { kBool, kInteger, kNumber, kString, kChoice };

struct Choice {
  std::string value;  // as the config file stores it
  std::string label;  // as the player reads it
};

struct Setting {
  std::string section;  // TOML table, the cvar's category ("GPU.Debug")
  std::string key;      // the cvar's name
  std::string title;
  std::string hint;
  std::string page;
  Kind kind = Kind::kString;
  // kChoice; for an integer cvar the values are its numbers.
  std::vector<Choice> choices;
  bool integer_choices = false;
  double min = 0.0;
  double max = 0.0;  // min == max: no bounds
  double step = 1.0;
  bool live = false;  // applies at once rather than from the next game
  std::string fallback;
  cvar::IConfigVar* var = nullptr;
};

// The settings in page order; the curated pages first. Call after the cvars
// are registered, from any thread once built.
const std::vector<Setting>& GetSettings();
// The pages in the order GetSettings lists them.
const std::vector<std::string>& GetPages();

// The setting's value as the config file stores it, without quotes.
std::string GetValue(const Setting& setting);
// What the menu shows for |value|.
std::string ValueLabel(const Setting& setting, const std::string& value);
// The value one step from |value| in |direction| (-1 or 1): a switch flips, a
// choice moves to the next, a number moves by its step within its bounds.
std::string StepValue(const Setting& setting, const std::string& value,
                      int direction);
// Applies |value| now and writes the config file. Returns false and changes
// nothing when |value| doesn't fit the setting.
bool SetValue(const Setting& setting, const std::string& value);

// The catalogue Arcadia reads (assets/xbox360-settings.json): a JSON array.
std::string CatalogueJson();

}  // namespace game_menu_settings
}  // namespace app
}  // namespace xe

#endif  // XENIA_APP_GAME_MENU_SETTINGS_H_
