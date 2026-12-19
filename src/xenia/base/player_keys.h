/**
 ******************************************************************************
 * Waternoose : Xbox 360 emulator, based on Xenia                             *
 ******************************************************************************
 * Copyright 2026 Waternoose contributors. All rights reserved.               *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#ifndef XENIA_BASE_PLAYER_KEYS_H_
#define XENIA_BASE_PLAYER_KEYS_H_

#include <cstdint>
#include <filesystem>

// Microsoft's secret keys are not part of Waternoose. A player who has their
// own copies puts them in keys.txt in the storage root, one per line:
//
//   xex2_retail_key = 00112233445566778899AABBCCDDEEFF
//
// Games whose executables are already decrypted need no keys at all.
namespace xe {
namespace player_keys {

enum class Key {
  kXex1Retail,
  kXex1Devkit,
  kXex2Retail,
  // XeKeys key 0x19, which protects profiles and some titles' saves.
  kRoamableObfuscation,
  kRoamableObfuscationDevkit,
  kCount,
};

// Reads |file| if it exists. Lines are "name = 32 hex digits"; text after #
// is a comment. Unknown names and malformed lines are logged and skipped.
// Call once at start-up, before any game loads.
void Load(const std::filesystem::path& file);

// Whether the player supplied |key|.
bool Has(Key key);

// The 16 bytes of |key|, all zeros when the player didn't supply it.
const uint8_t* Get(Key key);

}  // namespace player_keys
}  // namespace xe

#endif  // XENIA_BASE_PLAYER_KEYS_H_
