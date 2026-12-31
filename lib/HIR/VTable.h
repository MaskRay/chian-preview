//===- VTable.h - Virtual tables --------------------------------*- C++ -*-===//
#pragma once

#include "HIR/Mangle.h"

namespace lamvil::hir {
// A base or the whole of an object, by its offset.
struct Subobject {
  const Record *record;
  uint64_t offset;
  bool operator==(const Subobject &) const = default;
};

struct VTableSlot {
  enum Kind : uint8_t { Offset, TypeInfo, Function } kind = Offset;
  // Function: of a destructor.
  Variant variant = Variant::Complete;
  int64_t value = 0;
  // Null: nothing calls it.
  const hir::Function *function = nullptr;
  Adjustment object = {}, result = {};
};

// The tables of a class and of its bases, one after the other.
struct VTableGroup {
  std::vector<VTableSlot> slots;
  // Of functions of the class: thunks for tables where a virtual base is at another place than here.
  std::vector<VTableSlot> derived_thunks;
  struct AddressPoint {
    Subobject base;
    uint32_t slot;
  };
  std::vector<AddressPoint> address_points;
  uint32_t addressPoint(Subobject base) const;
};

// An entry of the table of tables (VTT) that constructors of bases use.
struct VTTEntry {
  // Of which class at which offset the group is; the complete object has the first.
  Subobject group;
  bool is_group_virtual;
  Subobject base;
};
struct VTTLayout {
  std::vector<VTTEntry> entries;
  // Where the part for a base begins, and the entry for each base.
  std::vector<std::pair<Subobject, uint32_t>> parts, pointers;
  uint32_t partOf(Subobject base) const;
  uint32_t pointerOf(Subobject base) const;
};

// A place for a pointer to a virtual table in an object of a class.
struct VTablePointer {
  Subobject base;
  // Null if no virtual base is on the way to it.
  const Record *nearest_virtual;
  uint64_t offset_from_virtual;
};

// Whether both have the same name and parameters, so that a virtual one overrides the other.
bool isSameSignature(const Function &a, const Function &b);
bool isDerivedFrom(const Record &r, const Record &base);
const VirtualBase *findVirtualBase(const Record &r, const Record *base);
// Collects the functions of the table of `r`, whose bases are complete: sets virtual_functions, the indices of its
// own functions and the offsets of the virtual bases. False if one returns a pointer to a class that is not complete
// yet, such as the one around `r`: to be repeated when that is.
bool numberVirtualFunctions(Record &r, std::span<Function *const> own, Arena &arena);
// The function that a call for `f` on the base `base` of an object of the class `r` runs, and its object.
struct Overrider {
  const Function *function = nullptr;
  uint64_t offset = 0;
  // Another function overrides it, too, and neither the other.
  bool is_ambiguous = false;
};
Overrider finalOverrider(const Record &r, const Function &f, Subobject base);

VTableGroup vtableGroup(const Record &r);
// The tables while the constructor of the base `base` runs in an object of the class `complete`.
VTableGroup constructionGroup(const Record &complete, Subobject base, bool is_virtual);
VTTLayout vttLayout(const Record &r);
std::vector<VTablePointer> vtablePointers(const Record &r);
} // namespace lamvil::hir
