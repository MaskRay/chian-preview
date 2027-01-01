//===- Layout.h - Where the fields and bases of a record are ----*- C++ -*-===//
#pragma once

#include "HIR/Decl.h"
#include "Support/Containers.h"
#include <functional>
#include <memory>

namespace lamvil::hir {
// Sets the offsets, size and alignment as GCC does for x86-64. `align`: of the attribute, or 0. `pack`: of the
// pragma. Returns false if the record is too large.
bool layOut(Record &r, uint32_t align, bool is_packed, uint32_t pack, bool is_cxx, const Triple &target);

// A pointer to a member function has two words.
inline bool isMethodPointer(QualType t) { return t->isMemberPointer() && t.element()->isFunction(); }
// Whether 0 as a value of the type does not consist of bytes that are 0.
bool hasMemberPointer(QualType t);
// Calls `fn` with the offset of each pointer to a data member in an object at `at`.
void forEachMemberPointer(QualType t, uint64_t at, const std::function<void(uint64_t)> &fn, bool is_base = false);
// Sets the bits in `bits`, the first of each byte being the lowest, that an object of the type at `at` has values in.
void markValueBits(QualType t, uint64_t at, std::span<uint8_t> bits, bool is_base = false);
// Returns the field at `offset` that a pointer to a data member of the type `pointer` can point to, possibly in a base.
// In a union, returns the first such member. Returns null if there is none.
const Field *fieldAt(QualType pointer, int64_t offset);

// The member of the class around `r` that `r` is the type of, if that is an anonymous union or structure, or null.
const Field *anonymousMember(const Record &r);
// The class that a pointer to `f` is a member of, which is the one around the anonymous unions and structures that
// have `f`, and the offset of `f` in it. Their members are known once that class is complete.
std::pair<const Record *, uint64_t> memberClass(const Field &f);
// The indexes of the bases on the way in `path`. Returns how many ways there are, 2 for more.
unsigned findBasePath(const Record &from, const Record &to, SmallVector<uint32_t> &path);
// Values of the type are places of objects.
inline bool isInMemory(QualType t) { return t->isAggregate() || isMethodPointer(t); }
// The interpreter has vectors in objects, too.
inline bool isEvaluatedInMemory(QualType t) {
  if (t->kind == TypeKind::Atomic)
    t = t.element();
  return isInMemory(t) || t->isVector();
}
} // namespace lamvil::hir
