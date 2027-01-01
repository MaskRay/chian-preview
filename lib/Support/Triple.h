//===- Triple.h - The target of a compilation -------------------*- C++ -*-===//
#pragma once

#include <cstdint>

namespace lamvil {
enum class Arch : uint8_t { X86_64, AArch64 };
enum class OS : uint8_t { Linux, MacOS };

// The defaults are what files of the bridge have.
struct Triple {
  Arch arch = Arch::X86_64;
  OS os = OS::Linux;
  // The oldest macOS that the program runs on: 256 * major + minor.
  uint16_t macos_version = 15 << 8;
  // -fno-pic: the linker knows the addresses of symbols, which fit into 32 bits with a sign.
  bool has_fixed_addresses = false;
  // -mcmodel=kernel: these addresses are negative.
  bool has_high_addresses = false;
  // Whether the addresses of symbols are below 2^31.
  bool hasLowAddresses() const { return has_fixed_addresses && !has_high_addresses; }
  bool isAArch64() const { return arch == Arch::AArch64; }
  bool isMacOS() const { return os == OS::MacOS; }
};
} // namespace lamvil
