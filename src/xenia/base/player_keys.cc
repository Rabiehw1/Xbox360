/**
 ******************************************************************************
 * Waternoose : Xbox 360 emulator, based on Xenia                             *
 ******************************************************************************
 * Copyright 2026 Waternoose contributors. All rights reserved.               *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/base/player_keys.h"

#include <array>
#include <fstream>
#include <string>
#include <string_view>

#include "xenia/base/logging.h"
#include "xenia/base/string.h"

namespace xe {
namespace player_keys {
namespace {

constexpr size_t kKeySize = 16;
constexpr size_t kKeyCount = static_cast<size_t>(Key::kCount);

// The names keys.txt uses, in Key order.
constexpr std::array<std::string_view, kKeyCount> kNames = {
    "xex1_retail_key",
    "xex1_devkit_key",
    "xex2_retail_key",
    "roamable_obfuscation_key",
    "roamable_obfuscation_devkit_key",
};

struct Store {
  std::array<std::array<uint8_t, kKeySize>, kKeyCount> keys{};
  std::array<bool, kKeyCount> present{};
};

Store& GetStore() {
  static Store store;
  return store;
}

std::string_view Trim(std::string_view text) {
  const auto first = text.find_first_not_of(" \t\r\n");
  if (first == std::string_view::npos) {
    return {};
  }
  const auto last = text.find_last_not_of(" \t\r\n");
  return text.substr(first, last - first + 1);
}

int HexDigit(char ch) {
  if (ch >= '0' && ch <= '9') {
    return ch - '0';
  }
  if (ch >= 'a' && ch <= 'f') {
    return ch - 'a' + 10;
  }
  if (ch >= 'A' && ch <= 'F') {
    return ch - 'A' + 10;
  }
  return -1;
}

bool ParseKey(std::string_view hex, std::array<uint8_t, kKeySize>& out) {
  if (hex.size() != kKeySize * 2) {
    return false;
  }
  for (size_t i = 0; i < kKeySize; ++i) {
    const int high = HexDigit(hex[i * 2]);
    const int low = HexDigit(hex[i * 2 + 1]);
    if (high < 0 || low < 0) {
      return false;
    }
    out[i] = static_cast<uint8_t>(high << 4 | low);
  }
  return true;
}

}  // namespace

void Load(const std::filesystem::path& file) {
  std::ifstream in(file);
  if (!in) {
    XELOGI("No keys.txt; only decrypted games will start");
    return;
  }
  Store& store = GetStore();
  std::string line;
  int line_number = 0;
  while (std::getline(in, line)) {
    ++line_number;
    std::string_view text = line;
    text = Trim(text.substr(0, text.find('#')));
    if (text.empty()) {
      continue;
    }
    const auto equals = text.find('=');
    const std::string_view name =
        equals == std::string_view::npos ? text : Trim(text.substr(0, equals));
    const std::string_view value = equals == std::string_view::npos
                                       ? std::string_view()
                                       : Trim(text.substr(equals + 1));
    size_t index = 0;
    while (index < kKeyCount && kNames[index] != name) {
      ++index;
    }
    std::array<uint8_t, kKeySize> key{};
    if (index == kKeyCount || !ParseKey(value, key)) {
      // The value is never logged: it is the player's secret.
      XELOGW("keys.txt line {}: not a known key name with 32 hex digits",
             line_number);
      continue;
    }
    store.keys[index] = key;
    store.present[index] = true;
    XELOGI("keys.txt: {} loaded", name);
  }
}

bool Has(Key key) {
  const auto index = static_cast<size_t>(key);
  return index < kKeyCount && GetStore().present[index];
}

const uint8_t* Get(Key key) {
  static constexpr std::array<uint8_t, kKeySize> kZero{};
  const auto index = static_cast<size_t>(key);
  return index < kKeyCount ? GetStore().keys[index].data() : kZero.data();
}

}  // namespace player_keys
}  // namespace xe
