//===- Definitions.h - What a module puts into its object -------*- C++ -*-===//
#pragma once

#include "Support/Vec.h"
#include <string_view>

namespace lamvil {
enum class Linkage : uint8_t {
  // Another module defines it, this one may have a copy for the optimizer.
  Undefined,
  UndefinedWeak,
  External,
  Weak,
  Common,
  Internal,
  // Internal, and not in the symbol table if possible.
  Private,
};
// With the numbers of ELF.
enum class Visibility : uint8_t { Default = 0, Hidden = 2, Protected = 3 };

struct Definition {
  enum KindTy : uint8_t { Function, Variable, Alias, IFunc } kind;
  uint32_t symbol;
  // Index in ModuleInfo::functions.
  uint32_t function = ~0u;
  // Index in ModuleInfo::comdats.
  uint32_t comdat = ~0u;
  // That of a section attribute, or empty.
  std::string_view section{};
  // Log2.
  uint8_t align = 0;
  // Function: a larger alignment for code of at least this size.
  uint8_t preferred_align = 0;
  bool is_constant = false;
  // Its address does not matter.
  bool is_mergeable = false;
  // The linker must keep it.
  bool is_retained = false;
  // Bytes of a character if the content is a string with a zero at the end.
  uint8_t char_size = 0;
  uint64_t size = 0;
  // Null if all bytes are zero.
  const uint8_t *data = nullptr;
  // Slice of ModuleInfo::data_relocs. Alias, IFunc: the only one is the target.
  uint32_t first_reloc = 0, num_relocs = 0;
};

struct Comdat {
  // Its name identifies the group. It may have no definition.
  uint32_t symbol;
  // Keep all copies.
  bool is_group_only;
};

// A function that runs before or after main.
struct Structor {
  uint32_t symbol, priority;
  uint32_t comdat = ~0u;
  bool is_destructor;
};

struct SourceFile {
  std::string_view dir, name;
  uint8_t md5[16];
  bool has_md5;
};
// Attachment::loc is the index of one of these.
struct SourceLocation {
  uint32_t file, line, column;
  // The Function or Block in ModuleInfo::debug_entries, or 0.
  uint32_t scope = 0;
};
struct Subprogram {
  std::string_view name, linkage_name;
  uint32_t file, line;
  // The line of the opening brace.
  uint32_t scope_line;
  bool is_external;
  // Index in ModuleInfo::debug_entries, or 0.
  uint32_t entry = 0;
};
// Types, variables and their scopes, as debuggers see them: a tree in ModuleInfo::debug_entries. Number 0 is the unit,
// or void as a type.
struct DebugEntry {
  enum KindTy : uint8_t {
    Unit,
    // value: the size; extra: an EncodingTy.
    Base,
    Unspecified,
    Pointer,
    LValueReference,
    RValueReference,
    // extra: the class.
    MemberPointer,
    Const,
    Volatile,
    Restrict,
    Atomic,
    Typedef,
    // Their children are Ranges, the outermost first.
    Array,
    Vector,
    // value: with HasValue the number of elements; extra: otherwise the variable that has it, or 0.
    Range,
    // type: the result. The children are Parameters and an Ellipsis.
    FunctionType,
    Ellipsis,
    // value: the size.
    Struct,
    Class,
    Union,
    Enum,
    // value: the constant; extra: whether it has no sign.
    Enumerator,
    // value: the offset in bytes.
    Field,
    // value: the offset in bits; extra: their number.
    BitField,
    // value: the offset in bytes.
    BaseClass,
    // value: how many bytes in front of the address point the virtual table has its offset.
    VirtualBase,
    Namespace,
    // type: the namespace whose names its parent shows, too.
    UsingNamespace,
    // Of a template.
    TypeArgument,
    // value: the constant; extra: whether it has no sign.
    ValueArgument,
    // type: the result; value: the number of its Subprogram + 1, which has the name and place, or 0; extra: with
    // Virtual its number in the virtual table.
    Function,
    // A block with declarations of its own.
    Block,
    // value: the number of the symbol + 1, or 0 for a local one; extra: the size of a local one, or 0 if it is not
    // constant. With HasValue as for ValueArgument.
    Parameter,
    Variable,
  } kind;
  enum EncodingTy : uint8_t { Signed, Unsigned, SignedChar, UnsignedChar, Bool, Float, Complex, ComplexInt, Character };
  enum FlagTy : uint16_t {
    Artificial = 1,
    Declaration = 2,
    External = 4,
    HasPrototype = 8,
    HasValue = 16,
    Virtual = 32,
    // A namespace.
    IsInline = 64,
    // An enumeration.
    IsScoped = 128,
    // How functions get an object of the class.
    PassedAsBytes = 256,
    PassedByAddress = 512,
    // Of a Function or Variable whose declaration in a class is `type`.
    Definition = 1024,
  };
  uint16_t flags = 0;
  uint32_t parent = 0, type = 0, extra = 0;
  // Of variables and parameters; line 0: not known.
  uint32_t file = 0, line = 0;
  std::string_view name = {};
  uint64_t value = 0;
};
struct CompileUnit {
  std::string_view producer;
  uint32_t file = 0;
  uint16_t language = 0;
  // 4 or 5; 0: no debug info.
  uint8_t dwarf_version = 0;
};
} // namespace lamvil
