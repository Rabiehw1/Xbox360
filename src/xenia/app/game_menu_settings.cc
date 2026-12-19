/**
 ******************************************************************************
 * Waternoose : Xbox 360 emulator, based on Xenia                             *
 ******************************************************************************
 * Copyright 2026 Waternoose contributors. All rights reserved.               *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/app/game_menu_settings.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <mutex>

#include "third_party/fmt/include/fmt/format.h"
#include "xenia/base/cvar.h"
#include "xenia/base/filesystem.h"
#include "xenia/config.h"
#include "xenia/ui/config_helpers.h"

namespace xe {
namespace app {
namespace game_menu_settings {
namespace {

// The player-facing settings, in the order their pages show them. Anything
// not given here comes from the cvar: the hint from its description, the
// choices from the UI's known options.
struct Curated {
  const char* key;
  const char* page;
  const char* title;
  const char* hint = nullptr;
  bool live = false;
  double min = 0.0;
  double max = 0.0;
  double step = 1.0;
  std::vector<Choice> choices = {};
};

const std::vector<Curated>& CuratedSettings() {
  static const std::vector<Curated> curated = {
      {"fullscreen", "Video", "Full screen",
       "Play in full screen. F11 switches while playing.", true},
      {"draw_resolution_scale_x", "Video", "Resolution scale, width",
       "Renders wider than the console's 1280 pixels: 2 is 2560 for a 720p "
       "game.",
       false, 1, 7},
      {"draw_resolution_scale_y", "Video", "Resolution scale, height",
       "Renders taller than the console's 720 lines: 2 is 1440p for a 720p "
       "game.",
       false, 1, 7},
      {"vulkan_allow_present_mode_immediate", "Video",
       "Lower latency (VSync off)",
       "Shows each frame as soon as it's ready, which can tear. Off keeps "
       "frames in step with the display.",
       false},
      {"present_letterbox", "Video", "Keep aspect ratio",
       "Adds bars instead of stretching the picture to the window.", true},
      {"widescreen", "Video", "Widescreen (16:9)",
       "Tells games the TV is widescreen. Off asks for 4:3."},
      {"internal_display_resolution", "Video", "Console output resolution"},
      {"postprocess_antialiasing",
       "Video",
       "Anti-aliasing",
       "Smooths edges after the game draws them.",
       true,
       0,
       0,
       1,
       {{"", "Off"}, {"fxaa", "FXAA"}, {"fxaa_extreme", "FXAA, extreme"}}},
      {"postprocess_scaling_and_sharpening",
       "Video",
       "Upscaling",
       "How the picture is scaled to the window.",
       true,
       0,
       0,
       1,
       {{"", "Bilinear"},
        {"cas", "AMD FidelityFX CAS"},
        {"fsr", "AMD FidelityFX FSR"}}},
      {"fps_overlay", "Video", "Show frame rate",
       "Frame rate in the top left corner.", true},
      {"volume", "Audio", "Volume", "Master volume, from 0 to 100.", true, 0,
       100, 5},
      {"apu", "Audio", "Audio output"},
      {"apu_max_queued_frames", "Audio", "Audio buffer",
       "Fewer frames lower audio delay; too few can crackle.", false, 4, 64},
      {"hid", "Controllers", "Input"},
      {"vibration", "Controllers", "Vibration", nullptr, true},
      {"left_stick_deadzone_percentage", "Controllers", "Left stick dead zone",
       "How far the left stick moves before the game sees it.", true, 0.0, 1.0,
       0.05},
      {"right_stick_deadzone_percentage", "Controllers",
       "Right stick dead zone",
       "How far the right stick moves before the game sees it.", true, 0.0, 1.0,
       0.05},
      {"guide_button", "Controllers", "Hold Guide for the game menu",
       "Hold the Guide button for one second to open this menu. Escape always "
       "opens it.",
       true},
      {"user_language", "System", "Console language"},
      {"user_country", "System", "Console country"},
      {"video_standard", "System", "Video standard"},
      {"use_50Hz_mode", "System", "50 Hz (PAL)",
       "Runs at 50 Hz, as PAL consoles do."},
      {"license_mask",
       "System",
       "Full game licence",
       "Whether Arcade and downloadable games run as full games or trials.",
       false,
       0,
       0,
       1,
       {{"0", "Trial"}, {"1", "Full"}, {"-1", "Everything"}}},
      {"network_transport",
       "Network",
       "Network",
       "Off keeps Waternoose offline. Tunnel finds other Waternoose players on "
       "the network and, through public relays, the internet. XLink Kai "
       "reaches consoles in System Link games.",
       false,
       0,
       0,
       1,
       {{"off", "Off"}, {"tunnel", "Tunnel"}, {"kai", "XLink Kai"}}},
      {"network_upnp", "Network", "Open router ports (UPnP)",
       "Asks the router to forward the ports online play uses."},
      {"discord", "Network", "Discord Rich Presence",
       "Shows the game you're playing in Discord."},
      {"offer_title_updates", "Network", "Offer title updates",
       "Offers to download a game's latest title update when it starts."},
      {"show_achievement_notification", "Interface",
       "Achievement notifications", nullptr, true},
      {"shader_status_overlay", "Interface", "Shader compiling notice",
       "Shows when shaders compile, in the bottom left corner.", true},
      {"font_size", "Interface", "Interface text size", nullptr, false, 10, 40},
  };
  return curated;
}

// Not settings: which profile each slot signs in, kept in the same file.
bool IsExcluded(const std::string& name) {
  return name.starts_with("logged_profile_slot_");
}

// A string default as the config file writes it: a literal string in single
// quotes, or a basic string in double quotes with backslash escapes.
std::string StripQuotes(std::string text) {
  if (text.size() < 2 || text.front() != text.back() ||
      (text.front() != '\'' && text.front() != '"')) {
    return text;
  }
  if (text.front() == '\'') {
    return text.substr(1, text.size() - 2);
  }
  std::string plain;
  for (size_t i = 1; i + 1 < text.size(); ++i) {
    if (text[i] == '\\' && i + 2 < text.size()) {
      ++i;
    }
    plain.push_back(text[i]);
  }
  return plain;
}

// "draw_resolution_scale_x" -> "Draw resolution scale x".
std::string TitleFromName(const std::string& name) {
  std::string title = name;
  std::replace(title.begin(), title.end(), '_', ' ');
  if (!title.empty()) {
    title[0] =
        static_cast<char>(std::toupper(static_cast<unsigned char>(title[0])));
  }
  return title;
}

// Descriptions are wrapped for the config file's comments.
std::string FlattenDescription(const std::string& description) {
  std::string text;
  text.reserve(description.size());
  for (char ch : description) {
    if (ch == '\n') {
      if (!text.empty() && text.back() != ' ') {
        text.push_back(' ');
      }
    } else {
      text.push_back(ch);
    }
  }
  while (!text.empty() && text.back() == ' ') {
    text.pop_back();
  }
  return text;
}

template <typename T>
cvar::ConfigVar<T>* As(cvar::IConfigVar* var) {
  return dynamic_cast<cvar::ConfigVar<T>*>(var);
}

bool IsIntegerVar(cvar::IConfigVar* var) {
  return As<int32_t>(var) || As<uint32_t>(var) || As<int64_t>(var) ||
         As<uint64_t>(var);
}

bool IsUnsignedVar(cvar::IConfigVar* var) {
  return As<uint32_t>(var) || As<uint64_t>(var);
}

Kind KindOf(cvar::IConfigVar* var) {
  if (As<bool>(var)) {
    return Kind::kBool;
  }
  if (IsIntegerVar(var)) {
    return Kind::kInteger;
  }
  if (As<double>(var)) {
    return Kind::kNumber;
  }
  return Kind::kString;
}

// The choices the UI already knows for a cvar: names for strings, name and
// number pairs for integers stored as numbers.
std::vector<Choice> KnownChoices(const std::string& name, bool& integer) {
  std::vector<Choice> choices;
  integer = false;
  if (const auto* options = ui::FindIntCvarEnumOptions(name)) {
    integer = true;
    for (const auto& option : *options) {
      choices.push_back({std::to_string(option.value), option.name});
    }
    return choices;
  }
  const auto& known = ui::GetKnownEnumOptions();
  if (auto it = known.find(name); it != known.end()) {
    for (const auto& option : it->second) {
      choices.push_back({option, option});
    }
  }
  return choices;
}

Setting MakeSetting(cvar::IConfigVar* var, const Curated* curated) {
  Setting setting;
  setting.var = var;
  setting.section = var->category();
  setting.key = var->name();
  setting.kind = KindOf(var);
  setting.fallback = StripQuotes(var->default_value());
  setting.title = curated ? curated->title : TitleFromName(var->name());
  setting.page = curated ? curated->page : var->category();
  setting.hint = curated && curated->hint
                     ? std::string(curated->hint)
                     : FlattenDescription(var->description());
  setting.live = curated && curated->live;
  if (curated) {
    setting.min = curated->min;
    setting.max = curated->max;
    setting.step = curated->step;
  }
  if (setting.kind == Kind::kNumber && !curated) {
    setting.step = 0.1;
  }
  if (setting.kind == Kind::kInteger && IsUnsignedVar(var) &&
      setting.min == setting.max) {
    // Unbounded above, but never below zero.
    setting.min = 0.0;
    setting.max = 0.0;
  }

  bool integer_choices = false;
  std::vector<Choice> choices =
      curated && !curated->choices.empty()
          ? curated->choices
          : KnownChoices(var->name(), integer_choices);
  if (curated && !curated->choices.empty()) {
    integer_choices = setting.kind == Kind::kInteger;
  }
  // A list that leaves out the default, such as the network interfaces this
  // machine has, isn't the setting's full set of values.
  const bool has_default = std::any_of(
      choices.begin(), choices.end(), [&setting](const Choice& choice) {
        return choice.value == setting.fallback;
      });
  if (!choices.empty() && has_default &&
      (setting.kind == Kind::kString || setting.kind == Kind::kInteger)) {
    setting.choices = std::move(choices);
    setting.integer_choices = integer_choices;
    setting.kind = Kind::kChoice;
  }
  return setting;
}

struct Registry {
  std::vector<Setting> settings;
  std::vector<std::string> pages;
};

Registry BuildRegistry() {
  Registry registry;
  if (!cvar::ConfigVars) {
    return registry;
  }
  std::map<std::string, cvar::IConfigVar*> by_name;
  for (const auto& [name, var] : *cvar::ConfigVars) {
    auto* config_var = static_cast<cvar::IConfigVar*>(var);
    if (config_var->is_transient() || IsExcluded(name)) {
      continue;
    }
    by_name.emplace(name, config_var);
  }

  // Curated pages first, in the order the table names them.
  for (const Curated& curated : CuratedSettings()) {
    auto it = by_name.find(curated.key);
    if (it == by_name.end()) {
      continue;
    }
    registry.settings.push_back(MakeSetting(it->second, &curated));
    by_name.erase(it);
  }
  // Then every other cvar, a page per category, categories and names sorted.
  std::vector<cvar::IConfigVar*> rest;
  rest.reserve(by_name.size());
  for (const auto& [name, var] : by_name) {
    rest.push_back(var);
  }
  std::stable_sort(rest.begin(), rest.end(),
                   [](cvar::IConfigVar* a, cvar::IConfigVar* b) {
                     return a->category() < b->category();
                   });
  for (cvar::IConfigVar* var : rest) {
    registry.settings.push_back(MakeSetting(var, nullptr));
  }

  for (const Setting& setting : registry.settings) {
    if (std::find(registry.pages.begin(), registry.pages.end(), setting.page) ==
        registry.pages.end()) {
      registry.pages.push_back(setting.page);
    }
  }
  return registry;
}

const Registry& GetRegistry() {
  static std::once_flag once;
  static Registry registry;
  std::call_once(once, [] { registry = BuildRegistry(); });
  return registry;
}

std::string FormatNumber(double value) {
  // Whole numbers without a decimal point, others without trailing zeros.
  if (std::floor(value) == value && std::fabs(value) < 1e15) {
    return fmt::format("{}", static_cast<int64_t>(value));
  }
  std::string text = fmt::format("{:.4f}", value);
  while (text.back() == '0') {
    text.pop_back();
  }
  if (text.back() == '.') {
    text.pop_back();
  }
  return text;
}

bool ParseInteger(const std::string& text, int64_t& out) {
  if (text.empty()) {
    return false;
  }
  errno = 0;
  char* end = nullptr;
  const long long value = std::strtoll(text.c_str(), &end, 0);
  if (errno || *end) {
    return false;
  }
  out = value;
  return true;
}

bool ParseNumber(const std::string& text, double& out) {
  if (text.empty()) {
    return false;
  }
  errno = 0;
  char* end = nullptr;
  const double value = std::strtod(text.c_str(), &end);
  if (errno || *end || !std::isfinite(value)) {
    return false;
  }
  out = value;
  return true;
}

void AppendJsonString(std::string& out, const std::string& text) {
  out.push_back('"');
  for (unsigned char ch : text) {
    switch (ch) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        if (ch < 0x20) {
          out += fmt::format("\\u{:04x}", ch);
        } else {
          out.push_back(static_cast<char>(ch));
        }
    }
  }
  out.push_back('"');
}

}  // namespace

const std::vector<Setting>& GetSettings() { return GetRegistry().settings; }

const std::vector<std::string>& GetPages() { return GetRegistry().pages; }

std::string GetValue(const Setting& setting) {
  cvar::IConfigVar* var = setting.var;
  if (auto* typed = As<std::string>(var)) {
    return typed->GetTypedConfigValue();
  }
  if (auto* typed = As<std::filesystem::path>(var)) {
    return xe::path_to_utf8(typed->GetTypedConfigValue());
  }
  if (auto* typed = As<double>(var)) {
    return FormatNumber(typed->GetTypedConfigValue());
  }
  return var->config_value();
}

std::string ValueLabel(const Setting& setting, const std::string& value) {
  switch (setting.kind) {
    case Kind::kBool:
      return value == "true" ? "On" : "Off";
    case Kind::kChoice:
      for (const Choice& choice : setting.choices) {
        if (choice.value == value) {
          return choice.label;
        }
      }
      return value;
    case Kind::kString:
      return value.empty() ? "(none)" : value;
    default:
      return value;
  }
}

std::string StepValue(const Setting& setting, const std::string& value,
                      int direction) {
  switch (setting.kind) {
    case Kind::kBool:
      return value == "true" ? "false" : "true";
    case Kind::kChoice: {
      if (setting.choices.empty()) {
        return value;
      }
      const int count = static_cast<int>(setting.choices.size());
      int index = 0;
      for (int i = 0; i < count; ++i) {
        if (setting.choices[i].value == value) {
          index = i;
          break;
        }
      }
      index = ((index + direction) % count + count) % count;
      return setting.choices[index].value;
    }
    case Kind::kInteger:
    case Kind::kNumber: {
      double current = 0.0;
      if (!ParseNumber(value, current)) {
        return value;
      }
      double next = current + setting.step * direction;
      if (setting.min != setting.max) {
        next = std::clamp(next, setting.min, setting.max);
      } else if (setting.kind == Kind::kInteger && IsUnsignedVar(setting.var)) {
        next = std::max(next, 0.0);
      }
      if (setting.kind == Kind::kNumber) {
        // Keep steps of 0.05 from drifting into 0.15000000000000002.
        next = std::round(next * 10000.0) / 10000.0;
      }
      return FormatNumber(next);
    }
    case Kind::kString:
      return value;
  }
  return value;
}

bool SetValue(const Setting& setting, const std::string& value) {
  cvar::IConfigVar* var = setting.var;
  if (setting.kind == Kind::kChoice && !setting.choices.empty()) {
    const bool known = std::any_of(
        setting.choices.begin(), setting.choices.end(),
        [&value](const Choice& choice) { return choice.value == value; });
    if (!known) {
      return false;
    }
  }

  if (auto* typed = As<bool>(var)) {
    if (value != "true" && value != "false") {
      return false;
    }
    typed->OverrideConfigValue(value == "true");
  } else if (auto* typed = As<std::string>(var)) {
    typed->OverrideConfigValue(value);
  } else if (auto* typed = As<std::filesystem::path>(var)) {
    typed->OverrideConfigValue(xe::to_path(value));
  } else if (auto* typed = As<double>(var)) {
    double number = 0.0;
    if (!ParseNumber(value, number)) {
      return false;
    }
    typed->OverrideConfigValue(number);
  } else {
    int64_t number = 0;
    if (!ParseInteger(value, number)) {
      return false;
    }
    if (setting.min != setting.max &&
        (number < setting.min || number > setting.max)) {
      return false;
    }
    if (auto* i32 = As<int32_t>(var)) {
      if (number < INT32_MIN || number > INT32_MAX) {
        return false;
      }
      i32->OverrideConfigValue(static_cast<int32_t>(number));
    } else if (auto* u32 = As<uint32_t>(var)) {
      if (number < 0 || number > UINT32_MAX) {
        return false;
      }
      u32->OverrideConfigValue(static_cast<uint32_t>(number));
    } else if (auto* i64 = As<int64_t>(var)) {
      i64->OverrideConfigValue(number);
    } else if (auto* u64 = As<uint64_t>(var)) {
      if (number < 0) {
        return false;
      }
      u64->OverrideConfigValue(static_cast<uint64_t>(number));
    } else {
      return false;
    }
  }
  config::SaveConfig();
  return true;
}

std::string CatalogueJson() {
  std::string out = "[\n";
  bool first = true;
  for (const Setting& setting : GetSettings()) {
    if (!first) {
      out += ",\n";
    }
    first = false;
    // Arcadia writes an enum as a TOML string, so number choices go out as
    // an integer with the names in the hint.
    std::string kind;
    std::string hint = setting.hint;
    bool enum_choices = false;
    switch (setting.kind) {
      case Kind::kBool:
        kind = "bool";
        break;
      case Kind::kInteger:
        kind = "integer";
        break;
      case Kind::kNumber:
        kind = "number";
        break;
      case Kind::kString:
        kind = "string";
        break;
      case Kind::kChoice:
        if (setting.integer_choices || KindOf(setting.var) != Kind::kString) {
          kind = "integer";
          std::string names;
          for (const Choice& choice : setting.choices) {
            names += fmt::format("{}{} = {}", names.empty() ? "" : ", ",
                                 choice.value, choice.label);
          }
          hint = hint.empty() ? names : hint + " (" + names + ")";
        } else {
          kind = "enum";
          enum_choices = true;
        }
        break;
    }

    out += "  {\"section\": ";
    AppendJsonString(out, setting.section);
    out += ", \"key\": ";
    AppendJsonString(out, setting.key);
    out += ", \"kind\": ";
    AppendJsonString(out, kind);
    out += ", \"default\": ";
    if (kind == "bool" || kind == "integer" || kind == "number") {
      double number = 0.0;
      out += kind == "bool"                          ? setting.fallback
             : ParseNumber(setting.fallback, number) ? FormatNumber(number)
                                                     : "0";
    } else {
      AppendJsonString(out, setting.fallback);
    }
    out += ", \"choices\": [";
    if (enum_choices) {
      for (size_t i = 0; i < setting.choices.size(); ++i) {
        if (i) {
          out += ", ";
        }
        AppendJsonString(out, setting.choices[i].value);
      }
    }
    out += "], \"title\": ";
    AppendJsonString(out, setting.title);
    out += ", \"page\": ";
    AppendJsonString(out, setting.page);
    out += ", \"group\": \"\", \"hint\": ";
    AppendJsonString(out, hint);
    out += "}";
  }
  out += "\n]\n";
  return out;
}

}  // namespace game_menu_settings
}  // namespace app
}  // namespace xe
