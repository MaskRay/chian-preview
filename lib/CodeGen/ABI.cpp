//===- ABI.cpp - Values in registers and the calling convention -----------===//
#include "CodeGen/ABI.h"

namespace lamvil {
// Appends the scalars of `t`. Returns false if there are more than `max_parts`.
bool ABITable::flatten(TypeId t, uint64_t offset, ValueTy &ty) {
  const TypeInfo &type = m.types[t];
  auto add = [&](PartTy part, uint64_t at) {
    if (ty.num_parts == max_parts)
      return false;
    ty.parts[ty.num_parts] = part;
    ty.offsets[ty.num_parts++] = at;
    return true;
  };
  switch (type.kind) {
  case TypeKind::Int:
    return add({uint8_t((type.bits + 7) / 8), uint8_t(type.bits), false}, offset);
  case TypeKind::Ptr:
    return add(i64, offset);
  case TypeKind::Float:
    return add({uint8_t(type.size), uint8_t(type.bits), true}, offset);
  case TypeKind::Vector:
    return type.bits == 64 ? add(f64, offset) : type.bits == 128 && has_vectors && add(v128, offset);
  case TypeKind::WideInt: {
    unsigned high = type.num_fields - 64;
    return high <= 64 && add(i64, offset) && add({uint8_t((high + 7) / 8), uint8_t(high), false}, offset + 8);
  }
  case TypeKind::Struct:
    for (uint32_t i = 0; i != type.num_fields; ++i) {
      Field field = m.fields[type.first_field + i];
      if (!flatten(field.type, offset + field.offset, ty))
        return false;
    }
    return true;
  case TypeKind::Array:
    if (type.num_fields > max_parts)
      return false;
    for (uint32_t i = 0; i != type.num_fields; ++i)
      if (!flatten(type.element, offset + i * m.types[type.element].size, ty))
        return false;
    return true;
  default:
    return false;
  }
}

const ValueTy &ABITable::typeOf(TypeId t) {
  // All at once, as the callers keep references.
  if (value_types.empty())
    value_types.assign(m.types.size(), {});
  if (value_types[t].is_known)
    return value_types[t];
  const TypeInfo &type = m.types[t];
  ValueTy ty;
  if (type.kind != TypeKind::Void && (!flatten(t, 0, ty) || !ty.num_parts)) {
    ty = {};
    ty.in_memory = true;
    ty.is_x87 = type.kind == TypeKind::X87;
    if (type.kind == TypeKind::Vector && type.bits == 128)
      ty.num_parts = 1, ty.parts[0] = v128;
  }
  ty.size = type.kind == TypeKind::X87 ? 10 : type.kind == TypeKind::WideInt ? (type.num_fields + 7) / 8 : type.size;
  ty.is_known = true;
  return value_types[t] = ty;
}

std::string_view ABITable::mathFunction(std::string_view name, char suffix) {
  static constexpr std::string_view names[] = {
#define INTRINSIC(Name, LLVMName)
#define MATH(Name, LLVMName, Function) Function, Function "f", Function "l",
#include "IR/Intrinsics.def"
      "fmod", "fmodf", "fmodl", "copysignl", "fminl", "fmaxl"};
  std::string s(name);
  if (suffix)
    s += suffix;
  const std::string_view *it = std::find(std::begin(names), std::end(names), s);
  return it == std::end(names) ? std::string_view() : *it;
}

uint32_t ABITable::librarySymbol(std::string_view name) {
  for (uint32_t n : library_symbols)
    if (m.symbols[n].name == name)
      return n;
  // The module may define or call it.
  uint32_t n = 0;
  while (n != m.symbols.size() && m.symbols[n].name != name)
    ++n;
  if (n == m.symbols.size()) {
    SymbolInfo s{};
    s.is_non_null = true;
    s.name = name;
    m.symbols.push(s);
  }
  library_symbols.push(n);
  return n;
}

uint64_t splatBits(const ModuleInfo &m, const Func &f, OpId v) {
  uint64_t bits = f.constBits(v);
  for (unsigned n = m.types[m.types[f[v].type].element].bits; n < 64; n *= 2)
    bits |= bits << n;
  return bits;
}
} // namespace lamvil
