//===- DebugInfo.cpp - What debuggers see of the source --------------------===//
#include "Lower/DebugInfo.h"

namespace lamvil::hir {
using Entry = DebugEntry;

static Entry::EncodingTy encodingOf(QualType t) {
  if (t->isBool())
    return Entry::Bool;
  if (t->isFloat() || t->kind == TypeKind::BFloat16)
    return Entry::Float;
  if (t->isComplex())
    return t.element()->isFloat() ? Entry::Complex : Entry::ComplexInt;
  const bool is_char = t->kind == TypeKind::Char || t->kind == TypeKind::SChar || t->kind == TypeKind::UChar;
  if (isSigned(t))
    return is_char ? Entry::SignedChar : Entry::Signed;
  return is_char ? Entry::UnsignedChar : Entry::Unsigned;
}

uint32_t DebugInfo::typeEntry(QualType t) {
  const QualType canonical(t.raw()->canonical, t.quals());
  if (!t.quals() && t->isVoid())
    return 0;
  if (auto it = types.find(canonical.opaque()); it != types.end())
    return it->second;
  return describe(canonical);
}

uint32_t DebugInfo::describe(QualType t) {
  Entry e{};
  if (t.quals()) {
    // One qualifier for each entry.
    const unsigned first = t.quals() & -t.quals();
    e.kind = first == QualType::Const ? Entry::Const : first == QualType::Volatile ? Entry::Volatile : Entry::Restrict;
    e.type = typeEntry({t.raw(), t.quals() & ~first});
    return types[t.opaque()] = add(e);
  }
  switch (t->kind) {
  case TypeKind::Pointer:
    e.kind = Entry::Pointer;
    break;
  case TypeKind::Atomic:
    e.kind = Entry::Atomic;
    break;
  case TypeKind::Array:
    e.kind = Entry::Array;
    break;
  case TypeKind::Vector:
    e.kind = Entry::Vector;
    break;
  case TypeKind::Function:
    e.kind = Entry::FunctionType;
    e.flags = t->has_prototype ? Entry::HasPrototype : 0;
    break;
  case TypeKind::Record:
    e.kind = t->record->is_union ? Entry::Union : Entry::Struct;
    e.flags = Entry::Declaration;
    e.name = nameOf(*t->record);
    break;
  case TypeKind::Enum:
    e.kind = Entry::Enum;
    e.flags = Entry::Declaration;
    e.name = nameOf(*t->enumeration);
    break;
  default:
    e.kind = Entry::Base;
    e.name = arena.save(print(t, false));
    e.value = sizeOf(t);
    e.extra = encodingOf(t);
    return types[t.opaque()] = add(e);
  }
  // The type may lead back to itself.
  const uint32_t entry = types[t.opaque()] = add(e);
  if (t->isRecord() || t->isEnum()) {
    incomplete.push_back({t.raw(), entry});
  } else if (t->isArray() || t->isVector()) {
    describeArray(t, entry);
  } else {
    const uint32_t type = typeEntry(t.element());
    m.debug_entries[entry].type = type;
  }
  if (t->isFunction()) {
    for (QualType p : t->params) {
      const uint32_t type = typeEntry(p);
      add({.kind = Entry::Parameter, .parent = entry, .type = type});
    }
    if (t->is_variadic)
      add({.kind = Entry::Ellipsis, .parent = entry});
  }
  return entry;
}

void DebugInfo::describeArray(QualType t, uint32_t entry) {
  const TypeKind kind = t->kind;
  for (; t->kind == kind; t = t.element()) {
    const bool has_count = !t->is_unbounded && !t->is_variable;
    const uint32_t range = add(
        {.kind = Entry::Range, .flags = uint8_t(has_count ? Entry::HasValue : 0), .parent = entry, .value = t->count});
    if (t->is_variable && t->size_variable)
      variable_ranges.push_back({range, t->size_variable});
    if (t->isVector()) {
      t = t.element();
      break;
    }
  }
  const uint32_t type = typeEntry(t);
  m.debug_entries[entry].type = type;
}

void DebugInfo::describeRecord(const Record &r, uint32_t entry) {
  m.debug_entries[entry].flags = 0;
  m.debug_entries[entry].value = r.size;
  for (const Field *f : r.fields) {
    if (f->is_bit_field && !f->name)
      continue;
    Entry e{.kind = Entry::Field, .parent = entry, .type = typeEntry(f->type), .name = nameOf(*f)};
    if (f->is_bit_field)
      e.kind = Entry::BitField, e.value = f->bit_offset, e.extra = f->bit_width;
    else
      e.value = f->bit_offset / 8;
    add(e);
  }
}

void DebugInfo::describeEnum(const Enum &e, uint32_t entry) {
  const uint32_t type = typeEntry(e.underlying);
  m.debug_entries[entry].flags = 0;
  m.debug_entries[entry].value = sizeOf(e.underlying);
  m.debug_entries[entry].type = type;
  for (const EnumConstant *c : e.constants)
    add({.kind = Entry::Enumerator,
         .parent = entry,
         .extra = !isSigned(e.underlying),
         .name = nameOf(*c),
         .value = uint64_t(c->value)});
}

uint32_t DebugInfo::addFunction(const Function &f, const Body &body) {
  Entry e{.kind = Entry::Function, .type = typeEntry(f.type.element())};
  e.flags = f.type->has_prototype ? Entry::HasPrototype : 0;
  function = &f;
  function_entry = add(e);
  const bool has_block = body.root != NodeId::None && body[body.root].is(NodeKind::Block);
  outermost_block = has_block ? uint32_t(body[body.root].a) : 0;
  for (uint32_t i = 1; i < body.scopes.size(); ++i)
    add({.kind = Entry::Block, .parent = scopeEntry(body.scopes[i].parent)});
  return function_entry;
}

uint32_t DebugInfo::addVariable(const Variable &v, uint32_t parent, uint32_t symbol, uint32_t file, uint32_t line) {
  Entry e{.kind = v.is_parameter ? Entry::Parameter : Entry::Variable, .parent = parent, .type = typeEntry(v.type)};
  e.file = file, e.line = line;
  e.name = nameOf(v);
  e.value = symbol + 1;
  if (symbol != ~0u && v.linkage == Linkage::External)
    e.flags |= Entry::External;
  const uint32_t entry = add(e);
  if (e.name.empty() && !v.is_parameter) {
    m.debug_entries[entry].flags |= Entry::Artificial;
    sizes.push_back({&v, entry});
  }
  return entry;
}

void DebugInfo::finishFunction() {
  for (const auto &[range, variable] : variable_ranges)
    for (const auto &[size, entry] : sizes)
      if (size == variable)
        m.debug_entries[range].extra = entry;
  variable_ranges.clear();
  sizes.clear();
}

void DebugInfo::finish() {
  // Members have types that may be incomplete, too.
  for (size_t i = 0; i != incomplete.size(); ++i) {
    const auto [type, entry] = incomplete[i];
    if (type->isEnum() && type->enumeration->is_complete)
      describeEnum(*type->enumeration, entry);
    else if (type->isRecord() && type->record->is_complete)
      describeRecord(*type->record, entry);
  }
}
} // namespace lamvil::hir
