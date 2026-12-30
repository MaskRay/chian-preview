//===- Globals.h - Symbols while a file is lowered --------------*- C++ -*-===//
#pragma once

#include "IR/IR.h"

namespace lamvil::hir {
enum class Binding : uint8_t { Local, Global, Weak };

enum class GlobalKind : uint8_t {
  // A constant that is no object.
  None,
  Declaration,
  Function,
  Variable,
  // A variable that the linker merges with others of its name.
  Common,
  Alias,
};

// What becomes a Definition and the linkage of a SymbolInfo at the end of the file.
struct Global {
  GlobalKind kind = GlobalKind::None;
  Binding binding = Binding::Local;
  Visibility visibility = Visibility::Default;
  // The name is not for the object file.
  bool is_private = false;
  bool is_function = false, is_tls = false;
  bool is_retained = false, is_ifunc = false;
  // Of variables. can_merge: the address does not matter.
  bool is_constant = false, is_zero = false, can_merge = false;
  // The width of its characters if it is a string that ends with its only 0.
  uint8_t char_size = 0;
  // Log2. Functions: the least that is allowed.
  uint8_t align = 0;
  std::string_view name{}, section{};
  // Number + 1.
  uint32_t comdat = 0;
  uint64_t size = 0;
  // Null if it is zero.
  const uint8_t *bytes = nullptr;
  // Slice of ModuleInfo::data_relocs. Alias: the only one is the target.
  uint32_t first_reloc = 0, num_relocs = 0;
};

// How a function type passes an argument or result.
struct Param {
  TypeId type;
  Extension ext;
  bool is_sret;
  // Size and log2 of the alignment of a copy on the stack; 0: not by value.
  uint32_t by_val_size;
  uint8_t by_val_align;
  // AArch64: this and the next ones are all in registers or all on the stack; 0: it is alone, or not the first.
  uint8_t num_grouped = 0;

  bool operator==(const Param &) const = default;
};
} // namespace lamvil::hir
