/**
 ******************************************************************************
 * Waternoose : Xbox 360 emulator, based on Xenia                             *
 ******************************************************************************
 * Copyright 2026 Waternoose contributors. All rights reserved.               *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#ifndef XENIA_APP_GAME_MENU_H_
#define XENIA_APP_GAME_MENU_H_

#include <functional>
#include <memory>
#include "xenia/ui/immediate_drawer.h"
#include <string>
#include <vector>

#include "xenia/ui/imgui_dialog.h"

struct ImFont;

namespace xe {
namespace hid {
class InputSystem;
}  // namespace hid
}  // namespace xe

namespace xe {
namespace app {

namespace game_menu_settings {
struct Setting;
}  // namespace game_menu_settings

// What a tile asks the host to do once the menu has closed.
enum class GameMenuAction {
  kResume,
  kSaveState,
  kLoadState,
  kScreenshot,
  kRestart,
  kChangeDisc,
  kReturnToLibrary,
};

// What the tiles show; given by the host when it opens the menu.
struct GameMenuContext {
  std::string emulator;              // "Waternoose"
  bool launched_by_arcadia = false;  // caption and footer label
  bool can_change_disc = false;
  bool can_save_state = false;
  bool can_load_state = false;
};

// One saved game, as Manage saves lists it.
struct GameMenuSave {
  std::string title;
  std::string detail;  // who it belongs to and when it was written
  // Deletes it; false when it can't, such as while the game has it open.
  std::function<bool()> erase;
};

// The Arcadia game menu (Arcadia, docs/game-menu-and-settings.md): the card,
// tiles, fonts and colours Arcadia's emulators share, with Waternoose's
// settings and saves pages. Each title and profile has its own state slot.
//
// Like every ImGuiDialog it deletes itself when it closes. The host pauses the
// game before opening it and resumes it in the close callback, which runs
// before the chosen action. It blocks controller input to the game while open.
// UI thread only.
class GameMenu : public ui::ImGuiDialog {
 public:
  using ActionHandler = std::function<void(GameMenuAction)>;
  // Called when the player changes a setting, after it is applied and saved.
  using SettingHandler =
      std::function<void(const game_menu_settings::Setting&)>;
  using SaveLister = std::function<std::vector<GameMenuSave>()>;

  GameMenu(ui::ImGuiDrawer* drawer, hid::InputSystem* input_system,
           GameMenuContext context, ActionHandler on_action,
           SettingHandler on_setting, SaveLister list_saves);
  ~GameMenu() override;

  void SetOnCloseCallback(std::function<void()> callback) {
    on_close_ = std::move(callback);
  }
  // Closes the menu and resumes the game, as Resume game does.
  void RequestClose() { Close(); }

 protected:
  void OnClose() override;
  void OnDraw(ImGuiIO& io) override;

 private:
  enum class Page { kMain, kSettings, kSaves };

  void LoadFonts();
  void ShowPage(Page page);
  void Choose(GameMenuAction action);
  bool CancelPressed() const;
  // Whether Guide went down on any controller since the last frame.
  bool GuidePressed();

  void DrawHeader(const char* title);
  void DrawMain();
  void DrawSettings();
  void DrawSaves();
  bool Tile(const char* label, float width, float height, bool footer = false);
  bool Row(const char* id, const std::string& title, const std::string& value,
           float width, float height, bool enabled, bool adjustable);
  // The row being typed into; returns true while it keeps the input.
  bool DrawEditRow(const game_menu_settings::Setting& setting, float width,
                   float height);

  hid::InputSystem* input_system_;
  GameMenuContext context_;
  ActionHandler on_action_;
  SettingHandler on_setting_;
  SaveLister list_saves_;
  std::function<void()> on_close_;
  std::function<void()> pending_action_;

  ImFont* text_font_ = nullptr;
  ImFont* caption_font_ = nullptr;

  Page page_ = Page::kMain;
  bool refocus_ = true;
  bool focus_settings_ = false;
  int settings_page_ = -1;
  int settings_row_ = 0;
  // Typing into a number or text setting: its index and the text so far.
  int editing_ = -1;
  std::string edit_text_;
  bool edit_started_ = false;
  // A key that ended typing mustn't also go back a page.
  int ignore_cancel_frames_ = 0;
  bool guide_down_ = true;  // the Guide hold that opened the menu
  std::vector<GameMenuSave> saves_;
  int confirm_save_ = -1;
  std::string notice_;
};

}  // namespace app
}  // namespace xe

#endif  // XENIA_APP_GAME_MENU_H_
