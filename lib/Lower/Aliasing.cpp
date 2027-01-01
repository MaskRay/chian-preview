//===- Aliasing.cpp - Which accesses to memory may alias, by their types --===//
// The rules are those of clang's CodeGenTBAA.
#include "Lower/Lower.h"
#include <algorithm>

namespace lamvil::hir {
using HK = hir::TypeKind;

// Numbers in ModuleInfo::tbaa_types.
constexpr uint32_t alias_root = 0, alias_char = 1;

bool hasMayAlias(QualType t) {
  while (true) {
    const Type *raw = t.raw();
    for (; raw->kind == HK::Attributed; raw = raw->element.raw())
      if (raw->may_alias)
        return true;
    if (raw->kind != HK::Array)
      return raw->canonical->isRecord() && raw->canonical->record->may_alias;
    t = raw->element;
  }
}

uint32_t Lowering::newAliasType(uint32_t parent) {
  const uint32_t field = m.tbaa_fields.push({parent, 0});
  return m.tbaa_types.push({field, 1, alias_root});
}

void Lowering::initAliasTypes() {
  if (!options.opt_level || !options.strict_aliasing)
    return;
  m.tbaa_types.push({0, 0, alias_root});
  newAliasType(alias_root);
  vtable_tag = plainTag(newAliasType(alias_root));
  m.errno_tag = plainTag(builtinAliasType(HK::Int));
}

uint32_t Lowering::plainTag(uint32_t type) {
  if (type == alias_char)
    return 0;
  auto [it, is_new] = plain_tags.try_emplace(type);
  if (is_new)
    it->second = m.tbaa_tags.push({type, type, 0});
  return it->second;
}

// An unsigned type may alias the signed one, and characters everything.
uint32_t Lowering::builtinAliasType(HK kind) {
  switch (kind) {
  case HK::Char:
  case HK::SChar:
  case HK::UChar:
  case HK::NullPtr:
  case HK::BitInt:
    return alias_char;
  case HK::UShort:
    kind = HK::Short;
    break;
  case HK::UInt:
    kind = HK::Int;
    break;
  case HK::ULong:
    kind = HK::Long;
    break;
  case HK::ULongLong:
    kind = HK::LongLong;
    break;
  case HK::UInt128:
    kind = HK::Int128;
    break;
  default:
    break;
  }
  uint32_t &type = builtin_alias_types[unsigned(kind)];
  if (!type)
    type = newAliasType(alias_char);
  return type;
}

// Pointers differ by their depth and by what is at the end; void stands for anything there.
uint32_t Lowering::pointerAliasType(QualType t) {
  unsigned depth = 0;
  do {
    ++depth;
    t = t.element();
    while (t->isArray())
      t = t.element();
  } while (t->isPointer());
  while (any_pointers.size() < depth)
    any_pointers.push_back(newAliasType(any_pointers.empty() ? alias_char : any_pointers.back()));
  const uint32_t any = any_pointers[depth - 1];
  uint64_t key;
  if (t->isBuiltinInteger() || t->isFloat())
    key = builtinAliasType(t->kind);
  else if (t->isRecord() && t->record->name)
    // Structs of C with one name can be compatible.
    key = options.is_cxx ? uintptr_t(t->record) : uintptr_t(t->record->name);
  else
    return any;
  uint32_t &type = pointer_alias_types[{key, depth}];
  if (!type)
    type = newAliasType(any);
  return type;
}

// Of an access as a whole; alias_char if it may alias everything.
uint32_t Lowering::aliasType(QualType t) {
  if (hasMayAlias(t))
    return alias_char;
  if (t->isBuiltinInteger() || t->isFloat())
    return builtinAliasType(t->kind);
  if (t->isPointer() || t->isReference())
    return pointerAliasType(t);
  if (t->isComplex())
    return aliasType(t.element());
  if (t->isEnum()) {
    const Enum &e = *t->enumeration;
    if (!options.is_cxx)
      return aliasType(e.underlying);
    if (isStdByte(e) || !hasExternalName(e))
      return alias_char;
    uint32_t &type = enum_alias_types[&e];
    if (!type)
      type = newAliasType(alias_char);
    return type;
  }
  return alias_char;
}

// Unions, and what has parts that an access may not name, are alias_char.
static bool hasAliasParts(const Record &r) {
  return r.is_complete && !r.is_union && !r.may_alias && !r.has_flexible_array;
}

uint32_t Lowering::recordAliasType(const Record &r) {
  if (r.tbaa)
    return r.tbaa - 1;
  std::vector<std::pair<uint64_t, uint32_t>> parts;
  auto add = [&](QualType t, uint64_t offset) {
    const bool is_whole = t->isRecord() && !hasMayAlias(t) && hasAliasParts(*t->record);
    parts.emplace_back(offset, is_whole ? recordAliasType(*t->record) : aliasType(t));
  };
  for (const BaseClass &b : r.bases)
    if (!b.is_virtual && !b.record->is_empty)
      add(b.record->type, b.offset);
  std::sort(parts.begin(), parts.end());
  for (const Field *f : r.fields)
    if (!(f->is_bit_field && !f->name) &&
        !(f->is_no_unique_address && f->type->isRecord() && f->type->record->is_empty))
      add(f->type, f->is_bit_field ? f->bit_offset / 8 : f->offset);
  // C: structs with one name and the same parts are compatible.
  uint32_t *known = nullptr;
  if (!options.is_cxx) {
    known = &struct_alias_types[{r.name, parts}];
    if (*known)
      return *known;
  }
  const uint32_t first = m.tbaa_fields.extend(parts.size());
  for (size_t i = 0; i != parts.size(); ++i)
    m.tbaa_fields[first + i] = {parts[i].second, parts[i].first};
  const uint32_t type = m.tbaa_types.push({first, uint32_t(parts.size()), alias_root});
  if (known)
    *known = type;
  r.tbaa = type + 1;
  return type;
}

// Of an access to a part of an object of the class `outer`, which is null if it is not known.
uint32_t Lowering::aliasTag(QualType t, const Record *outer, uint64_t offset) {
  if (!vtable_tag)
    return 0;
  const uint32_t access = aliasType(t);
  if (access == alias_char)
    return 0;
  if (!outer || !hasAliasParts(*outer))
    return plainTag(access);
  auto [it, is_new] = part_tags.try_emplace({{outer, offset}, access});
  if (!is_new)
    return it->second;
  // The path must lead to this type. Unions on it make the access alias everything, and arrays end it.
  QualType part = outer->type;
  uint64_t at = offset;
  while (part->isRecord()) {
    if (hasMayAlias(part) || !hasAliasParts(*part->record))
      return it->second = 0;
    const Field *field = nullptr;
    for (const Field *f : part->record->fields)
      if (!f->is_bit_field && f->offset <= at)
        field = f;
    if (!field)
      return it->second = plainTag(access);
    at -= field->offset;
    part = field->type;
  }
  if (at || aliasType(part) != access)
    return it->second = plainTag(access);
  return it->second = m.tbaa_tags.push({recordAliasType(*outer), access, offset});
}
} // namespace lamvil::hir
