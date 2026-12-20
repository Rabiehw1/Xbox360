/**
 ******************************************************************************
 * Waternoose : Xbox 360 emulator, based on Xenia                             *
 ******************************************************************************
 * Copyright 2026 Waternoose contributors. All rights reserved.               *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/app/game_menu.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <map>
#include <string_view>
#include <utility>

#include "third_party/fmt/include/fmt/format.h"
#include "third_party/imgui/imgui.h"
#include "third_party/imgui/imgui_internal.h"
#include "xenia/app/arcadia_tv.h"
#include "xenia/app/game_menu_settings.h"
#include "xenia/base/logging.h"
#include "xenia/hid/input_system.h"
#include "xenia/ui/imgui_drawer.h"

// Generated from assets/game_menu by xe_embed_binary_assets.
#include "embedded_game_menu.h"

namespace xe {
namespace app {
namespace {

namespace settings = game_menu_settings;

// Font Awesome 6 code points (U+F144 and so on), as UTF-8.
constexpr const char* kIconCirclePlay = "\xef\x85\x84";
constexpr const char* kIconDownload = "\xef\x80\x99";
constexpr const char* kIconClockRotateLeft = "\xef\x87\x9a";

constexpr const char* kIconGears = "\xef\x82\x85";
constexpr const char* kIconCompactDisc = "\xef\x94\x9f";
constexpr const char* kIconCamera = "\xef\x80\xb0";
constexpr const char* kIconArrowsRotate = "\xef\x80\xa1";
constexpr const char* kIconFloppyDisk = "\xef\x83\x87";
constexpr const char* kIconArrowLeft = "\xef\x81\xa0";

// Waternoose colours on the shared Arcadia rail and settings panel.
constexpr ImU32 kSelected = IM_COL32(26, 91, 67, 255);
constexpr ImU32 kMint = IM_COL32(132, 249, 174, 255);
constexpr ImU32 kPanel = IM_COL32(12, 23, 28, 253);
constexpr ImU32 kText = IM_COL32(239, 248, 246, 255);
constexpr ImU32 kBorder = IM_COL32(52, 79, 79, 255);
constexpr ImU32 kHover = IM_COL32(26, 51, 52, 255);
constexpr ImU32 kDisabledText = IM_COL32(132, 152, 154, 255);
constexpr ImU32 kDim = IM_COL32(3, 9, 15, 172);
constexpr ImVec4 kMuted(.68f, .79f, .79f, 1.f);

constexpr float kTitleSize = 26.0f;
constexpr float kTileSize = 34.0f;
constexpr float kCaptionSize = 16.0f;
constexpr float kRowSize = 21.0f;
constexpr float kHintSize = 16.0f;

// Frames a key that ended typing stays out of page navigation.
constexpr int kCancelGuardFrames = 2;

std::string Upper(std::string text) {
  std::transform(text.begin(), text.end(), text.begin(), [](unsigned char ch) {
    return static_cast<char>(std::toupper(ch));
  });
  return text;
}

std::string TileLabel(const char* icon, std::string_view text) {
  return fmt::format("{}  {}", icon, text);
}

bool Pressed(ImGuiKey key, ImGuiKey gamepad, bool repeat = true) {
  return ImGui::IsKeyPressed(key, repeat) ||
         ImGui::IsKeyPressed(gamepad, repeat);
}

bool IsTyped(settings::Kind kind) {
  return kind == settings::Kind::kInteger || kind == settings::Kind::kNumber ||
         kind == settings::Kind::kString;
}

const ui::embedded_game_menu::Asset* FindAsset(std::string_view name) {
  for (size_t i = 0; i < ui::embedded_game_menu::kAllCount; ++i) {
    if (name == ui::embedded_game_menu::kAll[i].name) {
      return &ui::embedded_game_menu::kAll[i];
    }
  }
  return nullptr;
}

ImFont* AddEmbeddedFont(ImFontAtlas* atlas, std::string_view name,
                        bool merge = false) {
  const auto* asset = FindAsset(name);
  if (!asset) {
    return nullptr;
  }
  ImFontConfig config;
  // The embedded bytes outlive the atlas.
  config.FontDataOwnedByAtlas = false;
  config.MergeMode = merge;
  return atlas->AddFontFromMemoryTTF(const_cast<unsigned char*>(asset->data),
                                     static_cast<int>(asset->size), 0.0f,
                                     &config);
}

}  // namespace

GameMenu::GameMenu(ui::ImGuiDrawer* drawer, hid::InputSystem* input_system,
                   GameMenuContext context, ActionHandler on_action,
                   SettingHandler on_setting, SaveLister list_saves)
    : ui::ImGuiDialog(drawer),
      input_system_(input_system),
      context_(std::move(context)),
      on_action_(std::move(on_action)),
      on_setting_(std::move(on_setting)),
      list_saves_(std::move(list_saves)) {
  if (input_system_) {
    input_system_->AddUIInputBlocker();
  }
  LoadFonts();
  // The key that opened the menu is still down.
  ignore_cancel_frames_ = kCancelGuardFrames;
}

GameMenu::~GameMenu() {
  if (input_system_) {
    input_system_->RemoveUIInputBlocker();
  }
}

void GameMenu::LoadFonts() {
  // Added once per atlas, outside a frame, and kept for later menus.
  static std::map<ImFontAtlas*, std::pair<ImFont*, ImFont*>> loaded;
  ImFontAtlas* atlas = GetIO().Fonts;
  auto it = loaded.find(atlas);
  if (it == loaded.end()) {
    ImFont* text = AddEmbeddedFont(atlas, "RobotoCondensed-Regular.ttf");
    if (text) {
      AddEmbeddedFont(atlas, "font_awesome_6_1_1_solid.min.otf", true);
    }
    ImFont* caption = AddEmbeddedFont(atlas, "Roboto-Medium.ttf");
    it = loaded.emplace(atlas, std::make_pair(text, caption)).first;
  }
  text_font_ = it->second.first;
  caption_font_ = it->second.second ? it->second.second : text_font_;
}

void GameMenu::OnClose() {
  if (on_close_) {
    on_close_();
  }
  // After the game resumes and the dialog is gone, as a tile asks.
  if (pending_action_) {
    imgui_drawer()->PostDeferredCallback(std::move(pending_action_));
  }
}

void GameMenu::Choose(GameMenuAction action) {
  if (action != GameMenuAction::kResume && on_action_) {
    pending_action_ = [handler = on_action_, action]() { handler(action); };
  }
  Close();
}

void GameMenu::ShowPage(Page page) {
  page_ = page;
  refocus_ = true;
  confirm_save_ = -1;
  editing_ = -1;
  notice_.clear();
  if (page == Page::kSaves) {
    saves_ = list_saves_ ? list_saves_() : std::vector<GameMenuSave>{};
  }
}

bool GameMenu::GuidePressed() {
  if (!input_system_) {
    return false;
  }
  bool down = false;
  for (uint32_t user_index = 0; user_index < XUserMaxUserCount; ++user_index) {
    hid::X_INPUT_STATE state;
    if (input_system_->GetStateForUI(user_index, 1, &state) ==
            X_ERROR_SUCCESS &&
        (state.gamepad.buttons & hid::X_INPUT_GAMEPAD_GUIDE)) {
      down = true;
      break;
    }
  }
  const bool pressed = down && !guide_down_;
  guide_down_ = down;
  return pressed;
}

bool GameMenu::CancelPressed() const {
  if (ignore_cancel_frames_ > 0 || editing_ >= 0) {
    return false;
  }
  return ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
         ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);
}

void GameMenu::OnDraw(ImGuiIO& io) {
  // A later disconnect cannot back out of Settings or resume the game.
  if (arcadia_tv::take_pause()) {
    XELOGI("Helios: kept the game menu open after another disconnect");
  }
  // A key held from before opening, or from typing, counts once it is up.
  if (ignore_cancel_frames_ > 0 && !ImGui::IsKeyDown(ImGuiKey_Escape) &&
      !ImGui::IsKeyDown(ImGuiKey_GamepadFaceRight)) {
    --ignore_cancel_frames_;
  }

  // Guide backs out one level, including when a setting is being edited.
  if (GuidePressed()) {
    if (page_ == Page::kMain) Choose(GameMenuAction::kResume);
    else ShowPage(page_ == Page::kSaves ? Page::kSettings : Page::kMain);
    return;
  }

  // The drawer scales text with the window size; the card follows the
  // display's DPI only, which the logical display size already carries.
  ImGuiStyle& style = ImGui::GetStyle();
  const float font_scale = style.FontScaleMain;
  style.FontScaleMain = 1.0f;

  ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), io.DisplaySize,
                                                kDim);

  const bool details = page_ != Page::kMain;
  const float h = std::max(1.f, std::min(860.f, io.DisplaySize.y * .84f));
  const float rail = std::min(io.DisplaySize.x - 24.f, h * .56f);
  const bool split = details && io.DisplaySize.x - rail >= 550.f;
  const float panel = std::min(820.f, io.DisplaySize.x - (split ? rail + 48.f : 24.f));
  const float gap = 20.f;
  const float x = (io.DisplaySize.x - (details ? panel + (split ? gap + rail : 0.f) : rail)) * .5f;
  const float y = (io.DisplaySize.y - h) * .5f;
  ImGui::PushStyleColor(ImGuiCol_WindowBg, kPanel);
  ImGui::PushStyleColor(ImGuiCol_Text, kText);
  ImGui::PushStyleColor(ImGuiCol_Separator, kBorder);
  ImGui::PushStyleColor(ImGuiCol_Border, kBorder);
  ImGui::PushStyleColor(ImGuiCol_NavCursor, kMint);
  ImGui::PushStyleColor(ImGuiCol_FrameBg, kHover);
  ImGui::PushStyleColor(ImGuiCol_TextSelectedBg, kSelected);
  ImGui::PushStyleColor(ImGuiCol_Button, kHover);
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kSelected);
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, kSelected);
  ImGui::PushStyleColor(ImGuiCol_Header, kSelected);
  ImGui::PushStyleColor(ImGuiCol_HeaderHovered, kHover);
  ImGui::PushStyleColor(ImGuiCol_HeaderActive, kSelected);
  ImGui::PushStyleColor(ImGuiCol_PopupBg, kPanel);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 18.f);
  ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 8.f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12, 12));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8, 6));
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8, 4));
  ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(.06f, .5f));
  ImGui::PushFont(text_font_, std::clamp(h * .031f, 15.f, kRowSize));
  constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar |
      ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
      ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;
  if (!details || split) {
    ImGui::SetNextWindowPos(ImVec2(x, y));
    ImGui::SetNextWindowSize(ImVec2(rail, h));
    if (!details && refocus_) ImGui::SetNextWindowFocus();
    if (ImGui::Begin("##waternoose-game-menu", nullptr, flags |
        (details ? ImGuiWindowFlags_NoInputs : 0))) {
      DrawMain();
    }
    ImGui::End();
  }
  if (details) {
    ImGui::SetNextWindowPos(ImVec2(x + (split ? gap + rail : 0.f), y));
    ImGui::SetNextWindowSize(ImVec2(panel, h));
    if (refocus_) ImGui::SetNextWindowFocus();
    if (ImGui::Begin("##waternoose-options", nullptr, flags)) {
      if (page_ == Page::kSettings) DrawSettings();
      else DrawSaves();
    }
    ImGui::End();
  }
  ImGui::PopFont();
  ImGui::PopStyleVar(6);
  ImGui::PopStyleColor(14);
  style.FontScaleMain = font_scale;
}

void GameMenu::DrawHeader(const char* title) {
  ImGui::PushFont(text_font_, kTitleSize);
  ImGui::TextUnformatted(title);
  ImGui::PopFont();
  ImGui::SameLine();
  const float close_width =
      ImGui::CalcTextSize("x").x + 2.0f * ImGui::GetStyle().FramePadding.x;
  ImGui::SetCursorPosX(
      ImGui::GetCursorPosX() +
      std::max(0.0f, ImGui::GetContentRegionAvail().x - close_width));
  // Mouse only: controllers close with B or Guide.
  ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
  ImGui::PushStyleColor(ImGuiCol_Button, kPanel);
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kHover);
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, kHover);
  if (ImGui::Button("x##close-game-menu")) {
    Choose(GameMenuAction::kResume);
  }
  ImGui::PopStyleColor(3);
  ImGui::PopItemFlag();

  const std::string name = Upper(context_.emulator);
  const std::string caption =
      context_.launched_by_arcadia ? "ARCADIA / " + name : name;
  ImGui::PushFont(caption_font_, kCaptionSize);
  ImGui::TextColored(kMuted, "%s", caption.c_str());
  ImGui::PopFont();
}

bool GameMenu::Tile(const char* label, float width, float height, bool footer) {
  const bool focused = ImGui::GetCurrentContext()->NavId == ImGui::GetID(label) ||
      (page_ != Page::kMain && std::strstr(label, kIconGears) != nullptr);
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, footer ? 0.0f : 1.0f);
  ImGui::PushStyleColor(ImGuiCol_Border, kBorder);
  ImGui::PushStyleColor(ImGuiCol_Button, focused ? kSelected : kPanel);
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, focused ? kSelected : kHover);
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, kSelected);
  ImGui::PushStyleColor(ImGuiCol_Text,
                        focused ? IM_COL32_WHITE : (footer ? kMint : kText));
  ImGui::PushStyleColor(ImGuiCol_TextDisabled, kDisabledText);
  const bool pressed = ImGui::Button(label, ImVec2(width, height));
  ImGui::PopStyleColor(6);
  ImGui::PopStyleVar();
  return pressed;
}

void GameMenu::DrawMain() {
  const bool main = page_ == Page::kMain;
  const float width = ImGui::GetContentRegionAvail().x;
  const float height = std::max(27.f, ImGui::GetWindowHeight() * .088f);
  const float top = std::max(0.f, ImGui::GetContentRegionAvail().y - height * 5 - 42.f);
  const float art_h = std::min(top, width / 1.18f);
  const float art_w = std::min(width, art_h * 16.f / 9.f);
  const auto* image = FindAsset("waternoose.jpg");
  auto* art = image ? imgui_drawer()->GetGameMenuArt(
                          std::span<const uint8_t>(image->data, image->size))
                    : nullptr;
  if (art && art_h > 0) {
    auto at = ImGui::GetCursorScreenPos();
    at.x += (width - art_w) * .5f;
    at.y += (top - art_h) * .5f;
    const float crop = (1.f - art_w / (art_h * 16.f / 9.f)) * .5f;
    ImGui::GetWindowDrawList()->AddImageRounded(
        reinterpret_cast<ImTextureID>(art), at, ImVec2(at.x + art_w, at.y + art_h),
        ImVec2(crop, 0), ImVec2(1.f - crop, 1), IM_COL32_WHITE, 12.f);
  } else if (top >= 26.f) {
    ImGui::GetWindowDrawList()->AddText(ImGui::GetCursorScreenPos(), kMint, "WATERNOOSE");
  }
  ImGui::Dummy(ImVec2(width, top));
  ImGui::PushFont(text_font_, std::clamp(height * .36f, 14.f, kTileSize));
  if (main && refocus_ && !focus_settings_) {
    ImGui::SetKeyboardFocusHere();
    ImGui::SetNavCursorVisibleAfterMove();
    refocus_ = false;
  }
  if (Tile(TileLabel(kIconCirclePlay, "Resume game").c_str(), width, height) && main)
    Choose(GameMenuAction::kResume);
  ImGui::BeginDisabled(!context_.can_save_state);
  if (Tile(TileLabel(kIconDownload, "Save state").c_str(), width, height) && main)
    Choose(GameMenuAction::kSaveState);
  ImGui::EndDisabled();
  ImGui::BeginDisabled(!context_.can_load_state);
  if (Tile(TileLabel(kIconClockRotateLeft, "Load state").c_str(), width, height) && main)
    Choose(GameMenuAction::kLoadState);
  ImGui::EndDisabled();
  if (main && refocus_) {
    ImGui::SetKeyboardFocusHere();
    ImGui::SetNavCursorVisibleAfterMove();
    refocus_ = false;
  }
  if (Tile(TileLabel(kIconGears, "Settings").c_str(), width, height) && main) {
    focus_settings_ = true;
    ShowPage(Page::kSettings);
  }
  ImGui::Separator();
  const auto quit = context_.launched_by_arcadia ? "Return to library" : "Quit Waternoose";
  if (Tile(TileLabel(kIconArrowLeft, quit).c_str(), width, height, true) && main)
    Choose(GameMenuAction::kReturnToLibrary);
  ImGui::PopFont();
  if (main && CancelPressed()) Choose(GameMenuAction::kResume);
}

bool GameMenu::Row(const char* id, const std::string& title,
                   const std::string& value, float width, float height,
                   bool enabled, bool adjustable) {
  const ImVec2 start = ImGui::GetCursorScreenPos();
  const bool focused = ImGui::GetCurrentContext()->NavId == ImGui::GetID(id);
  ImGui::PushStyleColor(ImGuiCol_Header, kSelected);
  ImGui::PushStyleColor(ImGuiCol_HeaderHovered, focused ? kSelected : kHover);
  ImGui::PushStyleColor(ImGuiCol_HeaderActive, kSelected);
  ImGui::BeginDisabled(!enabled);
  const bool pressed = ImGui::Selectable(id, focused, ImGuiSelectableFlags_None,
                                         ImVec2(width, height));
  ImGui::EndDisabled();
  ImGui::PopStyleColor(3);

  const ImU32 text = !enabled ? kDisabledText : focused ? IM_COL32_WHITE : kText;
  const ImU32 accent = !enabled  ? kDisabledText
                       : focused ? IM_COL32_WHITE
                                 : kMint;
  const float pad = ImGui::GetStyle().FramePadding.x;
  const float y = start.y + (height - ImGui::GetTextLineHeight()) * 0.5f;
  ImDrawList* draw = ImGui::GetWindowDrawList();
  if (!value.empty()) {
    // Arrows show that left and right change the focused value.
    const std::string shown = focused && adjustable
                                  ? "\xe2\x80\xb9  " + value + "  \xe2\x80\xba"
                                  : value;
    const float value_width = ImGui::CalcTextSize(shown.c_str()).x;
    const float value_x =
        std::max(start.x + width * 0.45f, start.x + width - pad - value_width);
    draw->PushClipRect(ImVec2(value_x, start.y),
                       ImVec2(start.x + width - pad, start.y + height), true);
    draw->AddText(ImVec2(value_x, y), accent, shown.c_str());
    draw->PopClipRect();
    draw->PushClipRect(start, ImVec2(value_x - pad, start.y + height), true);
    draw->AddText(ImVec2(start.x + pad, y), text, title.c_str());
    draw->PopClipRect();
  } else {
    draw->AddText(ImVec2(start.x + pad, y), text, title.c_str());
  }
  return pressed;
}

bool GameMenu::DrawEditRow(const settings::Setting& setting, float width,
                           float height) {
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(setting.title.c_str());
  ImGui::SameLine(width * 0.45f);
  ImGui::SetNextItemWidth(width - width * 0.45f);
  if (!edit_started_) {
    ImGui::SetKeyboardFocusHere();
    edit_started_ = true;
  }
  char buffer[1024];
  std::snprintf(buffer, sizeof(buffer), "%s", edit_text_.c_str());
  ImGuiInputTextFlags flags =
      ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll;
  if (setting.kind == settings::Kind::kInteger) {
    flags |= ImGuiInputTextFlags_CharsDecimal;
  } else if (setting.kind == settings::Kind::kNumber) {
    flags |= ImGuiInputTextFlags_CharsScientific;
  }
  const bool entered =
      ImGui::InputText("##edit-setting", buffer, sizeof(buffer), flags);
  edit_text_ = buffer;
  if (entered) {
    if (settings::SetValue(setting, edit_text_)) {
      notice_.clear();
      if (on_setting_) {
        on_setting_(setting);
      }
    } else {
      notice_ = fmt::format("\"{}\" isn't a value {} accepts.", edit_text_,
                            setting.title);
    }
    return false;
  }
  // Escape or a click elsewhere leaves without changing anything.
  return !ImGui::IsItemDeactivated();
}

void GameMenu::DrawSettings() {
  const auto& all = settings::GetSettings();
  const auto& pages = settings::GetPages();
  if (pages.empty()) {
    ShowPage(Page::kMain);
    return;
  }

  if (editing_ < 0) {
    bool previous = Pressed(ImGuiKey_PageUp, ImGuiKey_GamepadL1, false);
    if (previous || Pressed(ImGuiKey_PageDown, ImGuiKey_GamepadR1, false)) {
      const int count = int(pages.size()) + 1;
      settings_page_ = (settings_page_ + 1 + (previous ? -1 : 1) + count) % count - 1;
      settings_row_ = 0;
      refocus_ = true;
      notice_.clear();
    }
  }
  settings_page_ = std::clamp(settings_page_, -1, int(pages.size()) - 1);
  DrawHeader("Settings");
  ImGui::BeginDisabled(editing_ >= 0);
  auto select = [&](int idx) {
    settings_page_ = idx;
    settings_row_ = 0;
    notice_.clear();
    refocus_ = true;
  };
  ImGui::PushFont(caption_font_, kHintSize);
  float room = ImGui::GetContentRegionAvail().x;
  const float tab = std::floor((room - 24) / 4);
  const char* tabs[] = {"General", "Video", "Audio", "Controllers"};
  for (int t = 0; t < 4; ++t) {
    int index = -1;
    if (t) {
      auto found = std::find(pages.begin(), pages.end(), tabs[t]);
      if (found == pages.end()) continue;
      index = int(found - pages.begin());
      ImGui::SameLine();
    }
    ImGui::PushStyleColor(ImGuiCol_Button, settings_page_ == index ? kSelected : kHover);
    if (ImGui::Button(tabs[t], ImVec2(tab, 34))) select(index);
    ImGui::PopStyleColor();
  }
  const char* current = settings_page_ < 0 ? "Game session" : pages[settings_page_].c_str();
  ImGui::SetNextItemWidth(-1);
  if (ImGui::BeginCombo("##pages", current, ImGuiComboFlags_HeightLarge)) {
    for (int idx = -1; idx < int(pages.size()); ++idx) {
      const char* name = idx < 0 ? "Game session" : pages[idx].c_str();
      if (ImGui::Selectable(name, settings_page_ == idx)) select(idx);
      if (settings_page_ == idx) ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
  }
  ImGui::EndDisabled();
  ImGui::TextColored(kMuted, "LB / RB   Page     Left / right   Change     A   Select     B   Back");
  ImGui::PopFont();
  ImGui::Separator();
  if (settings_page_ == -1) {
    float w = ImGui::GetContentRegionAvail().x;
    float h = std::clamp(ImGui::GetWindowHeight() * .08f, 32.f, 56.f);
    if (refocus_) {
      ImGui::SetKeyboardFocusHere();
      ImGui::SetNavCursorVisibleAfterMove();
      refocus_ = false;
    }
    if (Tile(TileLabel(kIconCamera, "Screenshot").c_str(), w, h))
      Choose(GameMenuAction::kScreenshot);
    if (Tile(TileLabel(kIconFloppyDisk, "Manage saves").c_str(), w, h))
      ShowPage(Page::kSaves);
    ImGui::BeginDisabled(!context_.can_change_disc);
    if (Tile(TileLabel(kIconCompactDisc, "Change disc").c_str(), w, h))
      Choose(GameMenuAction::kChangeDisc);
    ImGui::EndDisabled();
    if (Tile(TileLabel(kIconArrowsRotate, "Restart game").c_str(), w, h))
      Choose(GameMenuAction::kRestart);
    ImGui::Spacing();
    ImGui::PushFont(caption_font_, kHintSize);
    ImGui::TextColored(kMuted, "Manage saves lists in-game saves. Save state replaces this profile's checkpoint.");
    ImGui::PopFont();
    if (CancelPressed()) ShowPage(Page::kMain);
    return;
  }
  const std::string& page = pages[settings_page_];
  const float width = ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ScrollbarSize;
  const float row_height = ImGui::GetTextLineHeight() * 1.6f;
  const float list_height =
      std::max(85.f, ImGui::GetContentRegionAvail().y - 80.f);
  const settings::Setting* focused = nullptr;

  ImGui::BeginChild("##settings-rows", ImVec2(0.0f, list_height),
                    ImGuiChildFlags_NavFlattened);
  int row = 0;
  for (size_t index = 0; index < all.size(); ++index) {
    const settings::Setting& setting = all[index];
    if (setting.page != page) {
      continue;
    }
    if (editing_ == static_cast<int>(index)) {
      focused = &setting;
      if (!DrawEditRow(setting, width, row_height)) {
        editing_ = -1;
        refocus_ = true;
        ignore_cancel_frames_ = kCancelGuardFrames;
      }
      ++row;
      continue;
    }
    if (refocus_ && editing_ < 0 && row == settings_row_) {
      ImGui::SetKeyboardFocusHere();
      ImGui::SetNavCursorVisibleAfterMove();
      refocus_ = false;
    }
    const std::string value = settings::GetValue(setting);
    const std::string id = fmt::format("##setting-{}", index);
    const bool pressed =
        Row(id.c_str(), setting.title, settings::ValueLabel(setting, value),
            width, row_height, editing_ < 0, !IsTyped(setting.kind));
    if (ImGui::IsItemFocused() && editing_ < 0) {
      settings_row_ = row;
      focused = &setting;
      int direction = 0;
      const bool steps = setting.kind != settings::Kind::kString;
      if (steps && Pressed(ImGuiKey_LeftArrow, ImGuiKey_GamepadDpadLeft)) {
        direction = -1;
      } else if (steps &&
                 Pressed(ImGuiKey_RightArrow, ImGuiKey_GamepadDpadRight)) {
        direction = 1;
      }
      if (pressed && IsTyped(setting.kind)) {
        editing_ = static_cast<int>(index);
        edit_text_ = value;
        edit_started_ = false;
      } else if (pressed) {
        direction = 1;
      }
      if (direction != 0) {
        const std::string next = settings::StepValue(setting, value, direction);
        if (next != value && settings::SetValue(setting, next) && on_setting_) {
          on_setting_(setting);
        }
      }
    }
    ++row;
  }
  // A mouse click after a page change can leave nothing to focus.
  refocus_ = false;
  ImGui::EndChild();

  ImGui::Separator();
  ImGui::PushFont(text_font_, kHintSize);
  std::string note = notice_;
  if (note.empty() && focused) {
    const char* when =
        focused->live ? "Applies now." : "Applies from the next game.";
    note = focused->hint.empty() ? when : focused->hint + " " + when;
  }
  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextColored(kMuted, "%s", note.empty() ? " " : note.c_str());
  ImGui::PopTextWrapPos();
  ImGui::PopFont();

  if (CancelPressed()) {
    ShowPage(Page::kMain);
  }
}

void GameMenu::DrawSaves() {
  DrawHeader("Manage saves");
  ImGui::Separator();

  const float width = ImGui::GetContentRegionAvail().x;
  const float row_height = ImGui::GetTextLineHeight() * 1.6f;
  const float list_height =
      std::max(85.f, ImGui::GetContentRegionAvail().y - 80.f);
  if (!saves_.empty()) {
    ImGui::BeginChild("##save-rows", ImVec2(0.0f, list_height),
                      ImGuiChildFlags_NavFlattened);
    for (size_t index = 0; index < saves_.size(); ++index) {
      const GameMenuSave& save = saves_[index];
      if (refocus_) {
        ImGui::SetKeyboardFocusHere();
        ImGui::SetNavCursorVisibleAfterMove();
        refocus_ = false;
      }
      std::string value = save.detail;
      if (confirm_save_ == static_cast<int>(index)) {
        value = "Press A again to delete";
      }
      const std::string id = fmt::format("##save-{}", index);
      if (Row(id.c_str(), save.title, value, width, row_height, true, false)) {
        if (confirm_save_ != static_cast<int>(index)) {
          confirm_save_ = static_cast<int>(index);
        } else {
          const std::string name = save.title;
          if (save.erase && save.erase()) {
            notice_ = fmt::format("Deleted \"{}\".", name);
            saves_.erase(saves_.begin() + index);
          } else {
            notice_ = fmt::format(
                "\"{}\" couldn't be deleted. The game may have it open.", name);
          }
          confirm_save_ = -1;
          refocus_ = true;
          break;
        }
      }
    }
    ImGui::EndChild();
  }
  refocus_ = false;

  ImGui::PushFont(text_font_, kHintSize);
  ImGui::PushTextWrapPos(0.0f);
  if (saves_.empty()) {
    ImGui::TextColored(kMuted, "%s", "This game has no saves.");
  }
  ImGui::TextColored(kMuted, "%s",
                     notice_.empty()
                         ? "The game's saved games, for every profile. A save "
                           "the game has open can't be deleted; it stays "
                           "listed."
                         : notice_.c_str());
  ImGui::PopTextWrapPos();
  ImGui::PopFont();

  if (CancelPressed()) {
    ShowPage(Page::kSettings);
  }
}

}  // namespace app
}  // namespace xe
