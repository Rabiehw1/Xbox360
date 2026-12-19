/**
 ******************************************************************************
 * Waternoose : Xbox 360 emulator, based on Xenia                             *
 ******************************************************************************
 * Copyright 2026 Waternoose contributors. All rights reserved.               *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#ifndef XENIA_BASE_PRODUCT_H_
#define XENIA_BASE_PRODUCT_H_

#include <string_view>

// The app's own name and links, in one place. Code, namespaces and file names
// keep Xenia's names.
namespace xe {
namespace product {

// What players see: window title, About, messages.
inline constexpr std::string_view kName = "Waternoose";
// Executable, log and settings file names.
inline constexpr std::string_view kFileName = "waternoose";
inline constexpr std::string_view kConfigFileName = "waternoose.config.toml";
inline constexpr std::string_view kRepositoryUrl =
    "https://github.com/Rabiehw1/xbox360";

}  // namespace product
}  // namespace xe

#endif  // XENIA_BASE_PRODUCT_H_
