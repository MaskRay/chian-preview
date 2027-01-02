//===- Type.cpp - Equal, compatible and printed types ---------------------===//
#include "HIR/Decl.h"

namespace lamvil::hir {
namespace {
// Bytes; both the size and the alignment.
constexpr uint8_t builtin_sizes[] = {
    1,                      // Void
    1, 1, 2, 4, 4,          // Bool, Char8, Char16, Char32, WChar
    1, 1, 1,                // Char, SChar, UChar
    2, 2, 4, 4,             // Short, Int
    8, 8, 8, 8, 16, 16,     // Long, LongLong, Int128
    0,                      // BitInt, which is no type without its width
    2, 2, 4, 8, 8,  16, 16, // Float16 to Float128
    2, 1,                   // BFloat16, MFloat8
    8, 1, 1, 1, 1,  1,      // NullPtr, and those without values
};
static_assert(std::size(builtin_sizes) == unsigned(TypeKind::Dependent) + 1);
} // namespace

TypeTable::TypeTable(Arena &arena, const Triple &target, bool is_char_unsigned)
    : arena(arena), max_vector_align(target.isAArch64() ? 16 : UINT32_MAX),
      max_bit_int_align(target.isAArch64() ? 16 : 8) {
  table.assign(1024, nullptr);
  for (unsigned i = 0; i != std::size(builtins); ++i) {
    builtins[i].kind = TypeKind(i);
    builtins[i].canonical = &builtins[i];
  }
  builtins[unsigned(TypeKind::Dependent)].is_dependent = true;
  builtins[unsigned(TypeKind::Char)].is_unsigned = is_char_unsigned;
  if (target.isMacOS())
    builtins[unsigned(TypeKind::LongDouble)].kind = TypeKind::LongDouble64;
}

bool TemplateArg::isDependent() const {
  switch (kind) {
  case Type:
    return type->is_dependent;
  case Template:
    // A parameter is a template without parameters of its own.
    return is_expansion || value;
  case Pack:
    return std::any_of(pack, pack + count, [](const TemplateArg &a) { return a.isDependent(); });
  default:
    return kind == Tokens;
  }
}

bool TemplateArg::operator==(const TemplateArg &other) const {
  if (kind != other.kind || is_expansion != other.is_expansion || count != other.count)
    return false;
  switch (kind) {
  case None:
  case Invalid:
    return true;
  case Type:
    return type == other.type || (type->canonical == other.type->canonical && type.quals() == other.type.quals());
  case Pack:
    return std::equal(pack, pack + count, other.pack);
  case Tokens:
    // The text of the name of a parameter is its level and position, which "int N" and "size_t N" share.
    return text == other.text && (!type || !other.type || type->canonical == other.type->canonical);
  case Template:
    return decl == other.decl && value == other.value;
  default:
    return type->canonical == other.type->canonical && decl == other.decl && value == other.value;
  }
}

constexpr uint64_t factor = 0x9e3779b97f4a7c15;

uint64_t hashOf(std::span<const TemplateArg> args) {
  uint64_t h = args.size();
  auto mix = [&](uint64_t v) { h = std::rotl((h ^ v) * factor, 29); };
  for (const TemplateArg &a : args) {
    mix(a.kind);
    if (a.kind == TemplateArg::Pack) {
      mix(hashOf(a.elements()));
    } else if (a.kind == TemplateArg::Tokens) {
      mix(reinterpret_cast<uintptr_t>(a.text));
    } else {
      if (a.type)
        mix(QualType(a.type.raw()->canonical, a.type.quals()).opaque());
      mix(reinterpret_cast<uintptr_t>(a.decl));
      mix(uint64_t(a.value));
    }
  }
  return h ^ h >> 32;
}

static uint32_t hashOfType(const Type &t) {
  uint64_t h = uint64_t(t.kind) | uint64_t(t.is_variadic) << 8 | uint64_t(t.has_prototype) << 9 |
               uint64_t(t.is_noreturn) << 10 | uint64_t(t.is_unbounded) << 11 | uint64_t(t.may_alias) << 12 |
               uint64_t(t.is_noexcept) << 13 | uint64_t(t.is_ext) << 14 | uint64_t(t.convention) << 28 |
               uint64_t(t.no_cf_check) << 31 | uint64_t(t.method_quals) << 16 | uint64_t(t.ref_qualifier) << 20 |
               uint64_t(t.neon) << 24 | uint64_t(t.align) << 32;
  auto mix = [&](uint64_t v) { h = std::rotl((h ^ v) * factor, 29); };
  mix(t.element.opaque());
  mix(t.count);
  mix(reinterpret_cast<uintptr_t>(t.decl));
  for (QualType p : t.params)
    mix(p.opaque());
  if (!t.args.empty())
    mix(hashOf(t.args));
  return h >> 32 ^ h;
}

static bool isSame(const Type &a, const Type &b) {
  return a.kind == b.kind && a.is_variadic == b.is_variadic && a.has_prototype == b.has_prototype &&
         a.is_noreturn == b.is_noreturn && a.convention == b.convention && a.no_cf_check == b.no_cf_check &&
         a.is_unbounded == b.is_unbounded && a.may_alias == b.may_alias && a.is_noexcept == b.is_noexcept &&
         a.is_ext == b.is_ext && a.is_unsigned == b.is_unsigned && a.neon == b.neon &&
         a.method_quals == b.method_quals && a.ref_qualifier == b.ref_qualifier && a.align == b.align &&
         a.element == b.element && a.count == b.count && a.decl == b.decl &&
         std::equal(a.args.begin(), a.args.end(), b.args.begin(), b.args.end()) &&
         std::equal(a.params.begin(), a.params.end(), b.params.begin(), b.params.end());
}

void TypeTable::grow() {
  OwnedVec<Type *> old = std::move(table);
  table = {};
  table.assign(old.size() * 2, nullptr);
  uint32_t mask = table.size() - 1;
  for (Type *t : old) {
    if (!t)
      continue;
    uint32_t i = t->hash & mask;
    while (table[i])
      i = (i + 1) & mask;
    table[i] = t;
  }
}

const Type *TypeTable::unique(const Type &t) {
  if (count * 2 > table.size())
    grow();
  uint32_t mask = table.size() - 1;
  const uint32_t hash = hashOfType(t);
  uint32_t i = hash & mask;
  for (; table[i]; i = (i + 1) & mask)
    if (table[i]->hash == hash && isSame(*table[i], t))
      return table[i];
  Type *result = table[i] = arena.create<Type>(t);
  result->hash = hash;
  result->pointer = nullptr;
  ++count;
  result->params = arena.copy(t.params);
  result->args = arena.copy(t.args);
  result->is_dependent |= t.element && t.element->is_dependent;
  for (QualType p : t.params)
    result->is_dependent |= p->is_dependent;
  for (const TemplateArg &a : t.args)
    result->is_dependent |= a.isDependent();
  if (result->kind == TypeKind::Attributed) {
    result->canonical = t.element.raw()->canonical;
    return result;
  }
  // The canonical type has canonical parts.
  auto is_canonical = [](QualType q) { return q.raw()->canonical == q.raw(); };
  const bool has_name = t.kind == TypeKind::TemplateParam && t.name;
  const bool has_noexcept = !has_noexcept_types && t.kind == TypeKind::Function && (t.is_noexcept || !t.args.empty());
  result->canonical = result;
  if (!has_name && !has_noexcept && (!t.element || is_canonical(t.element)) &&
      std::ranges::all_of(t.params, is_canonical))
    return result;
  auto canonical = [](QualType q) { return QualType(q.raw()->canonical, q.quals()); };
  Type c = *result;
  if (c.element)
    c.element = canonical(c.element);
  std::vector<QualType> params(c.params.begin(), c.params.end());
  std::ranges::transform(params, params.begin(), canonical);
  c.params = params;
  if (has_name)
    c.name = nullptr;
  if (has_noexcept)
    c.is_noexcept = false, c.args = {};
  result->canonical = unique(c);
  return result;
}

QualType TypeTable::pointerTo(QualType t) {
  if (!t.quals() && t.raw()->pointer)
    return t.raw()->pointer;
  Type p;
  p.kind = TypeKind::Pointer;
  p.element = t;
  const Type *const pointer = unique(p);
  if (!t.quals())
    t.raw()->pointer = pointer;
  return pointer;
}

QualType TypeTable::referenceTo(QualType t, bool is_rvalue) {
  if (t->isReference()) {
    if (is_rvalue || t->isLValueReference())
      return t.unqualified();
    t = t.element();
  }
  Type p;
  p.kind = is_rvalue ? TypeKind::RValueReference : TypeKind::LValueReference;
  p.element = t;
  return unique(p);
}

QualType TypeTable::memberPointerTo(QualType member, QualType record) {
  Type p;
  p.kind = TypeKind::MemberPointer;
  p.element = member;
  p.params = {&record, 1};
  return unique(p);
}

QualType TypeTable::method(QualType f, unsigned quals, unsigned ref_qualifier, bool is_noexcept) {
  Type p = *f.raw();
  if (p.method_quals == quals && p.ref_qualifier == ref_qualifier && p.is_noexcept == is_noexcept)
    return f.raw();
  p.canonical = nullptr;
  p.method_quals = quals;
  p.ref_qualifier = ref_qualifier;
  p.is_noexcept = is_noexcept;
  return unique(p);
}

// Whether it throws depends on parameters.
QualType TypeTable::dependentNoexcept(QualType f, const TemplateArg &condition) {
  Type p = *f.raw();
  p.canonical = nullptr;
  p.args = {&condition, 1};
  return unique(p);
}

QualType TypeTable::templateParam(unsigned depth, unsigned index, bool is_pack, Identifier *name) {
  Type p;
  p.kind = TypeKind::TemplateParam;
  p.count = uint64_t(depth) << 32 | index;
  p.is_variadic = is_pack;
  p.is_dependent = true;
  p.name = name;
  return unique(p);
}

QualType TypeTable::constrainedAuto(TypeKind kind, const Decl *constraint, std::span<const TemplateArg> args) {
  Type p;
  p.kind = kind;
  p.decl = constraint;
  p.args = args;
  return unique(p);
}

QualType TypeTable::templateId(const Decl *t, std::span<const TemplateArg> args, QualType aliased) {
  Type p;
  p.element = aliased;
  p.kind = TypeKind::TemplateId;
  p.decl = t;
  p.args = args;
  p.is_dependent = true;
  return unique(p);
}

QualType TypeTable::dependentName(QualType scope, Identifier *name, std::span<const TemplateArg> args) {
  Type p;
  p.kind = TypeKind::DependentName;
  p.element = scope;
  p.name = name;
  p.args = args;
  p.is_dependent = true;
  // The name without the arguments, which is a substitution of its own in mangled names.
  const QualType plain = args.empty() ? QualType() : dependentName(scope, name, {});
  if (plain)
    p.params = {&plain, 1};
  return unique(p);
}

QualType TypeTable::dependentArrayOf(QualType element, const TemplateArg &bound) {
  Type p;
  p.kind = TypeKind::Array;
  p.element = element;
  p.args = {&bound, 1};
  return unique(p);
}

QualType TypeTable::dependentVectorOf(QualType element, const TemplateArg &size, bool is_ext) {
  Type p;
  p.kind = TypeKind::Vector;
  p.element = element.unqualified();
  p.args = {&size, 1};
  p.is_dependent = true;
  p.is_ext = is_ext;
  return unique(p);
}

QualType TypeTable::bitInt(uint64_t width, bool is_unsigned) {
  Type p;
  p.kind = TypeKind::BitInt;
  p.count = width, p.is_unsigned = is_unsigned;
  p.align = std::min<uint64_t>(std::bit_ceil((width + 7) / 8), max_bit_int_align);
  return unique(p);
}

QualType TypeTable::dependentBitInt(const TemplateArg &width, bool is_unsigned) {
  Type p;
  p.kind = TypeKind::BitInt;
  p.args = {&width, 1};
  p.is_unsigned = is_unsigned;
  p.is_dependent = true;
  return unique(p);
}

QualType TypeTable::dependentTokens(Identifier *text) {
  Type p;
  p.kind = TypeKind::DependentTokens;
  p.name = text;
  p.is_dependent = true;
  return unique(p);
}

QualType TypeTable::packExpansion(QualType pattern) {
  Type p;
  p.kind = TypeKind::PackExpansion;
  p.element = pattern;
  p.is_dependent = true;
  return unique(p);
}

QualType TypeTable::complexOf(QualType t) {
  Type p;
  p.kind = TypeKind::Complex;
  p.element = t.unqualified();
  return unique(p);
}

QualType TypeTable::atomicOf(QualType t) {
  Type p;
  p.kind = TypeKind::Atomic;
  p.element = t.unqualified();
  return unique(p);
}

QualType TypeTable::vectorOf(QualType element, uint64_t count, bool is_ext, NeonKind neon) {
  Type p;
  p.kind = TypeKind::Vector;
  p.element = element.unqualified();
  p.count = count;
  p.is_ext = is_ext, p.neon = neon;
  if (!element->is_dependent && count * sizeOf(element) / (element->isBool() ? 8 : 1) > max_vector_align)
    p.align = max_vector_align;
  return unique(p);
}

QualType TypeTable::maskOf(QualType vector) {
  if (vector.element()->isBool())
    return vector.unqualified();
  const uint64_t size = sizeOf(vector.element());
  return vectorOf(size == 1                      ? get(TypeKind::Char)
                  : size == 8 && !vector->is_ext ? get(TypeKind::LongLong)
                                                 : integer(size, true),
                  vector->count, vector->is_ext);
}

QualType TypeTable::arrayOf(QualType element, uint64_t count) {
  Type p;
  p.kind = TypeKind::Array;
  p.element = element;
  p.count = count;
  return unique(p);
}

QualType TypeTable::unboundedArrayOf(QualType element) {
  Type p;
  p.kind = TypeKind::Array;
  p.element = element;
  p.is_unbounded = true;
  return unique(p);
}

QualType TypeTable::variableArrayOf(QualType element, const Variable *count) {
  Type *p = arena.create<Type>();
  p->kind = TypeKind::Array;
  p->element = element;
  p->is_variable = true;
  p->is_dependent = element->is_dependent;
  p->size_variable = count;
  p->canonical = p;
  return p;
}

QualType TypeTable::function(QualType result, std::span<const QualType> params, bool has_prototype, bool is_variadic,
                             bool is_noreturn) {
  Type p;
  p.kind = TypeKind::Function;
  p.element = result;
  p.params = params;
  p.has_prototype = has_prototype;
  p.is_variadic = is_variadic;
  p.is_noreturn = is_noreturn;
  return unique(p);
}

QualType TypeTable::withElement(QualType t, QualType element) {
  QualType result;
  switch (t->kind) {
  case TypeKind::Pointer:
    result = pointerTo(element);
    break;
  case TypeKind::LValueReference:
  case TypeKind::RValueReference:
    return referenceTo(element, !t->isLValueReference());
  case TypeKind::MemberPointer:
    result = memberPointerTo(element, t->params[0]);
    break;
  case TypeKind::Atomic:
    result = atomicOf(element);
    break;
  case TypeKind::Array:
    result = t->is_variable    ? variableArrayOf(element, t->size_variable)
             : t->is_unbounded ? unboundedArrayOf(element)
                               : arrayOf(element, t->count);
    break;
  default:
    result = functionLike(t, element, t->params);
    break;
  }
  return result.with(t.quals());
}

QualType TypeTable::functionLike(QualType f, QualType result, std::span<const QualType> params) {
  Type p = *f.raw();
  p.canonical = nullptr;
  p.is_dependent = false;
  p.visibility_limits = 0;
  p.element = result;
  p.params = params;
  return unique(p);
}

std::string_view nameOf(CallConv convention) {
  return convention == CallConv::MS ? "ms_abi" : convention == CallConv::PreserveNone ? "preserve_none" : "cdecl";
}

QualType TypeTable::withConvention(QualType f, CallConv convention) {
  if (f->convention == convention)
    return f;
  Type p = *f.raw();
  p.canonical = nullptr;
  p.convention = convention;
  return unique(p);
}

QualType TypeTable::withNoReturn(QualType f) {
  if (f->is_noreturn)
    return f;
  Type p = *f.raw();
  p.canonical = nullptr;
  p.is_noreturn = true;
  return unique(p);
}

QualType TypeTable::withoutCFCheck(QualType f) {
  if (f->no_cf_check)
    return f;
  Type p = *f.raw();
  p.canonical = nullptr;
  p.no_cf_check = true;
  return unique(p);
}

QualType TypeTable::attributed(QualType t, uint32_t align, bool may_alias) {
  Type p;
  p.kind = TypeKind::Attributed;
  p.element = t.unqualified();
  p.align = align;
  p.may_alias = may_alias;
  return {unique(p), t.quals()};
}

QualType TypeTable::record(Record *r) {
  Type *p = arena.create<Type>();
  p->kind = TypeKind::Record;
  p->record = r;
  p->canonical = p;
  return p;
}

QualType TypeTable::enumeration(Enum *e) {
  Type *p = arena.create<Type>();
  p->kind = TypeKind::Enum;
  p->enumeration = e;
  p->canonical = p;
  return p;
}

QualType TypeTable::qualified(QualType t, unsigned quals) {
  // constexpr int &r => int &, not int &const.
  if (!quals || t->isReference())
    return t;
  if (!t->isArray())
    return t.with(quals);
  if (t.raw()->kind == TypeKind::Attributed)
    return attributed(qualified(t.raw()->element, quals), t.raw()->align, t.raw()->may_alias);
  QualType element = qualified(t.element(), quals);
  if (t->is_variable)
    return variableArrayOf(element, t->size_variable);
  if (!t->args.empty())
    return dependentArrayOf(element, t->args[0]);
  return t->is_unbounded ? unboundedArrayOf(element) : arrayOf(element, t->count);
}

QualType TypeTable::unqualified(QualType t) {
  if (!t->isArray())
    return t.unqualified();
  QualType element = unqualified(t.element());
  if (element == t.element())
    return t.unqualified();
  if (t->is_variable)
    return variableArrayOf(element, t->size_variable);
  if (!t->args.empty())
    return dependentArrayOf(element, t->args[0]);
  return t->is_unbounded ? unboundedArrayOf(element) : arrayOf(element, t->count);
}

QualType TypeTable::integer(uint64_t size, bool is_signed) const {
  TypeKind k = size == 1   ? TypeKind::SChar
               : size == 2 ? TypeKind::Short
               : size == 4 ? TypeKind::Int
               : size == 8 ? TypeKind::Long
                           : TypeKind::Int128;
  return get(is_signed ? k : TypeKind(unsigned(k) + 1));
}

QualType TypeTable::corresponding(QualType t, bool is_signed) {
  switch (t->kind) {
  case TypeKind::Char:
    return get(is_signed ? TypeKind::SChar : TypeKind::UChar);
  case TypeKind::Bool:
    return is_signed ? get(TypeKind::SChar) : t;
  case TypeKind::Char8:
  case TypeKind::Char16:
  case TypeKind::Char32:
  case TypeKind::WChar:
    return integer(sizeOf(t), is_signed);
  case TypeKind::Enum:
    return corresponding(underlying(t), is_signed);
  case TypeKind::BitInt:
    return bitInt(t->count, !is_signed);
  default:
    break;
  }
  unsigned k = unsigned(t->kind) - unsigned(TypeKind::SChar);
  return get(TypeKind(unsigned(TypeKind::SChar) + ((k & ~1u) | !is_signed)));
}

// Whether the default argument promotions change the type.
static bool isPromotedArgument(QualType t) {
  return t->kind == TypeKind::Float || (t->isBuiltinInteger() && !t->isBitInt() && widthOf(t) < 32);
}

QualType TypeTable::composite(QualType a, QualType b) {
  if (a.quals() != b.quals())
    return {};
  if (a->canonical == b->canonical)
    return a.raw()->kind == TypeKind::Attributed ? b : a;
  if (a->isEnum() != b->isEnum()) {
    QualType other = a->isEnum() ? b : a;
    return underlying(a->isEnum() ? a : b)->canonical == other->canonical ? a : QualType();
  }
  if (a->kind != b->kind)
    return {};
  if (is_same_tag && (a->isRecord() || a->isEnum()))
    return !is_same_tag(a, b) ? QualType() : isComplete(a) ? a : b;
  unsigned quals = a.quals();
  switch (a->kind) {
  case TypeKind::Pointer: {
    QualType element = composite(a.element(), b.element());
    return element ? pointerTo(element).with(quals) : QualType();
  }
  case TypeKind::Atomic: {
    QualType element = composite(a.element(), b.element());
    return element ? atomicOf(element).with(quals) : QualType();
  }
  case TypeKind::Array: {
    QualType element = composite(a.element(), b.element());
    if (!element)
      return {};
    if (a->is_variable || b->is_variable)
      return a->is_variable ? b->is_unbounded || b->is_variable ? a : b : a->is_unbounded ? b : a;
    if (!a->is_unbounded && !b->is_unbounded && a->count != b->count)
      return {};
    if (a->is_unbounded && b->is_unbounded)
      return unboundedArrayOf(element);
    return arrayOf(element, a->is_unbounded ? b->count : a->count);
  }
  case TypeKind::Function: {
    if (a->convention != b->convention || a->no_cf_check != b->no_cf_check)
      return {};
    QualType result = composite(a.element().unqualified(), b.element().unqualified());
    if (!result)
      return {};
    auto make = [&](std::span<const QualType> params, bool has_prototype, bool is_variadic) {
      QualType f = function(result, params, has_prototype, is_variadic, a->is_noreturn && b->is_noreturn);
      f = withConvention(f, a->convention);
      return a->no_cf_check ? withoutCFCheck(f) : f;
    };
    if (!a->has_prototype || !b->has_prototype) {
      const Type *with = a->has_prototype ? a.operator->() : b.operator->();
      if (!with->has_prototype)
        return make({}, false, false);
      // The arguments of a function without a prototype are promoted.
      if (with->is_variadic || std::ranges::any_of(with->params, isPromotedArgument))
        return {};
      return make(with->params, true, with->is_variadic);
    }
    if (a->params.size() != b->params.size() || a->is_variadic != b->is_variadic)
      return {};
    std::vector<QualType> params;
    for (size_t i = 0; i != a->params.size(); ++i) {
      QualType pa = a->params[i].unqualified(), pb = b->params[i].unqualified(), p = composite(pa, pb);
      // GNU: a transparent union and the type of one of its members agree.
      if (!p && pa->isRecord() != pb->isRecord()) {
        p = pa->isRecord() ? pa : pb;
        QualType other = pa->isRecord() ? pb : pa;
        if (!p->record->is_transparent_union ||
            std::none_of(p->record->fields.begin(), p->record->fields.end(),
                         [&](const Field *f) { return areCompatible(f->type, other); }))
          return {};
      }
      if (!p)
        return {};
      params.push_back(p);
    }
    return make(params, true, a->is_variadic);
  }
  default:
    return {};
  }
}

bool isComplete(QualType t) {
  switch (t->kind) {
  case TypeKind::Void:
    return false;
  case TypeKind::Record:
    return t->record->is_complete;
  case TypeKind::Enum:
    return t->enumeration->is_complete;
  case TypeKind::Array:
    return !t->is_unbounded && isComplete(t.element());
  default:
    return true;
  }
}

bool isVariable(QualType t) {
  for (; t->isArray(); t = t.element())
    if (t->is_variable)
      return true;
  return false;
}

bool isVariablyModified(QualType t) {
  for (; t->isArray() || t->isPointer() || t->isFunction(); t = t.element())
    if (t->is_variable)
      return true;
  return false;
}

uint64_t sizeOf(QualType t) {
  switch (t->kind) {
  case TypeKind::Complex:
    return 2 * sizeOf(t.element());
  case TypeKind::Vector:
    // Those of bool have a bit for each element.
    return t.element()->isBool() ? std::bit_ceil((t->count + 7) / 8) : std::bit_ceil(t->count * sizeOf(t.element()));
  case TypeKind::Pointer:
  case TypeKind::LValueReference:
  case TypeKind::RValueReference:
    return 8;
  case TypeKind::MemberPointer:
    return t.element()->isFunction() ? 16 : 8;
  case TypeKind::BitInt:
    return ((t->count + 7) / 8 + t->align - 1) / t->align * t->align;
  case TypeKind::Array:
    return t->count * sizeOf(t.element());
  case TypeKind::Function:
    return 1;
  case TypeKind::Record:
    assert(t->record->is_complete && "size of an incomplete class");
    return t->record->size;
  case TypeKind::Enum:
    return sizeOf(t->enumeration->underlying);
  case TypeKind::Atomic: {
    uint64_t size = sizeOf(t.element());
    return size && size <= 16 ? std::bit_ceil(size) : size;
  }
  default:
    return builtin_sizes[unsigned(t->kind)];
  }
}

uint32_t alignOf(QualType t) {
  if (const Type *raw = t.raw(); raw->kind == TypeKind::Attributed)
    return raw->align ? raw->align : alignOf(raw->element);
  switch (t->kind) {
  case TypeKind::Complex:
  case TypeKind::Array:
    return alignOf(t.element());
  case TypeKind::Vector:
    return t->align ? t->align : sizeOf(t);
  case TypeKind::BitInt:
    return t->align;
  case TypeKind::Pointer:
  case TypeKind::LValueReference:
  case TypeKind::RValueReference:
  case TypeKind::MemberPointer:
    return 8;
  case TypeKind::Function:
    return 1;
  case TypeKind::Record:
    assert(t->record->is_complete && "alignment of an incomplete class");
    return t->record->align;
  case TypeKind::Enum:
    return t->enumeration->align ? t->enumeration->align : alignOf(t->enumeration->underlying);
  case TypeKind::Atomic: {
    uint64_t size = sizeOf(t.element());
    return std::max<uint32_t>(alignOf(t.element()), size && size <= 16 ? uint32_t(std::bit_ceil(size)) : 1);
  }
  default:
    return builtin_sizes[unsigned(t->kind)];
  }
}

unsigned widthOf(QualType t) {
  return t->isBool() ? 1 : t->isBitInt() ? t->count : t->isEnum() ? widthOf(underlying(t)) : 8 * sizeOf(t);
}

bool isSigned(QualType t) {
  switch (t->kind) {
  case TypeKind::Char:
  case TypeKind::BitInt:
    return !t->is_unsigned;
  case TypeKind::SChar:
  case TypeKind::Short:
  case TypeKind::Int:
  case TypeKind::Long:
  case TypeKind::LongLong:
  case TypeKind::Int128:
  case TypeKind::WChar:
    return true;
  case TypeKind::Enum:
    return isSigned(underlying(t));
  default:
    return false;
  }
}

QualType underlying(QualType t) { return t->isEnum() ? t->enumeration->underlying : t; }

unsigned __int128 wrap(unsigned __int128 v, QualType t) {
  t = underlying(t);
  if (t->isBool())
    return v != 0;
  const unsigned width = t->isBitInt() ? t->count : t->isInteger() ? 8 * builtin_sizes[unsigned(t->kind)] : 64;
  if (width == 128)
    return v;
  if (width > 64) {
    v <<= 128 - width;
    return isSigned(t) ? (unsigned __int128)(__int128(v) >> (128 - width)) : v >> (128 - width);
  }
  const unsigned shift = 64 - width;
  const uint64_t high = uint64_t(v) << shift;
  return isSigned(t) ? (unsigned __int128)(int64_t(high) >> shift) : high >> shift;
}

//===----------------------------------------------------------------------===//
// Text
//===----------------------------------------------------------------------===//

static std::string qualifiers(unsigned quals) {
  std::string s;
  if (quals & QualType::Const)
    s += "const ";
  if (quals & QualType::Volatile)
    s += "volatile ";
  if (quals & QualType::Restrict)
    s += "restrict ";
  return s;
}

// `inner` is what stands in place of the name.
static std::string print(QualType t, std::string inner, bool is_cxx, bool has_types) {
  static constexpr const char *names[] = {"void",
                                          "_Bool",
                                          "char8_t",
                                          "char16_t",
                                          "char32_t",
                                          "wchar_t",
                                          "char",
                                          "signed char",
                                          "unsigned char",
                                          "short",
                                          "unsigned short",
                                          "int",
                                          "unsigned int",
                                          "long",
                                          "unsigned long",
                                          "long long",
                                          "unsigned long long",
                                          "__int128",
                                          "unsigned __int128",
                                          "_BitInt",
                                          "_Float16",
                                          "__fp16",
                                          "float",
                                          "double",
                                          "long double",
                                          "long double",
                                          "__float128",
                                          "__bf16",
                                          "__mfp8",
                                          "std::nullptr_t",
                                          "auto",
                                          "decltype(auto)",
                                          "<overloaded function type>",
                                          "<braced list>",
                                          unknown_type};
  auto with_name = [&](std::string base) {
    base = qualifiers(t.quals()) + base;
    return inner.empty() ? base : base + (inner[0] == '[' ? "" : " ") + inner;
  };
  switch (t->kind) {
  case TypeKind::Pointer:
  case TypeKind::LValueReference:
  case TypeKind::RValueReference:
  case TypeKind::MemberPointer: {
    QualType to = t.element();
    std::string quals = qualifiers(t.quals());
    if (!quals.empty() && inner.empty())
      quals.pop_back();
    inner = (t->isPointer()           ? "*"
             : t->isMemberPointer()   ? print(t->params[0], "", is_cxx, has_types) + "::*"
             : t->isLValueReference() ? "&"
                                      : "&&") +
            quals + inner;
    if (to->isArray() || to->isFunction())
      inner = "(" + inner + ")";
    return print(to, inner, is_cxx, has_types);
  }
  case TypeKind::Array:
    return print(t.element(),
                 inner + "[" +
                     (t->is_unbounded  ? ""
                      : t->is_variable ? "*"
                                       : std::to_string(t->count)) +
                     "]",
                 is_cxx, has_types);
  case TypeKind::Function: {
    inner += "(";
    for (size_t i = 0; i != t->params.size(); ++i)
      inner += (i ? ", " : "") + print(t->params[i], "", is_cxx, has_types);
    if (t->is_variadic)
      inner += t->params.empty() ? "..." : ", ...";
    else if (t->has_prototype && t->params.empty() && !is_cxx)
      inner += "void";
    inner += ")";
    if (t->method_quals)
      inner += " " + qualifiers(t->method_quals), inner.pop_back();
    if (t->ref_qualifier)
      inner += t->ref_qualifier == 1 ? " &" : " &&";
    if (t.isNoexcept())
      inner += " noexcept";
    if (t->is_noreturn && !is_cxx)
      inner += " __attribute__((noreturn))";
    if (t->convention != CallConv::Default)
      inner += " __attribute__((" + std::string(nameOf(t->convention)) + "))";
    if (t->no_cf_check)
      inner += " __attribute__((nocf_check))";
    return print(t.element(), inner, is_cxx, has_types);
  }
  case TypeKind::Record:
  case TypeKind::Enum: {
    const Decl *d = t->isEnum() ? static_cast<const Decl *>(t->enumeration) : t->record;
    if (d->scope && is_cxx)
      return with_name(qualifiedName(*d, has_types));
    if (!t->isEnum() && t->record->is_lambda)
      return with_name("(lambda)");
    std::string name = t->isEnum() ? "enum " : t->record->is_union ? "union " : "struct ";
    return with_name(name + (d->name ? std::string(d->name->name) : "(unnamed)"));
  }
  case TypeKind::Atomic:
    return with_name("_Atomic(" + print(t.element(), "", is_cxx, has_types) + ")");
  case TypeKind::Complex:
    return with_name("_Complex " + print(t.element(), "", is_cxx, has_types));
  case TypeKind::Vector:
    if (t->is_ext)
      return with_name("__attribute__((ext_vector_type(" + (t->args.empty() ? std::to_string(t->count) : "?") + "))) " +
                       print(t.element(), "", is_cxx, has_types));
    if (t->neon != NeonKind::None)
      return with_name(std::string("__attribute__((neon_") + (t->neon == NeonKind::Poly ? "poly" : "") +
                       "vector_type(" + std::to_string(t->count) + "))) " + print(t.element(), "", is_cxx, has_types));
    return with_name("__attribute__((vector_size(" + (t->args.empty() ? std::to_string(sizeOf(t)) : "?") + "))) " +
                     print(t.element(), "", is_cxx, has_types));
  case TypeKind::BitInt:
    return with_name((t->is_unsigned ? "unsigned _BitInt(" : "_BitInt(") +
                     (t->args.empty() ? std::to_string(t->count) : "?") + ")");
  case TypeKind::Attributed:
    return "?";
  case TypeKind::TemplateParam:
    // The canonical type has no name.
    return with_name(t.raw()->name ? std::string(t.raw()->name->name) : "auto");
  case TypeKind::TemplateId:
    return with_name(std::string(t->decl->name->name) + print(t->args));
  case TypeKind::DependentName:
    return with_name("typename " + print(t.element(), "", is_cxx, has_types) + "::" + std::string(t->name->name));
  case TypeKind::DependentTokens:
    // lib/Front encodes the type, with its strings in quotes.
    return with_name(t->name->name.find('"') == std::string_view::npos ? std::string(t->name->name) : unknown_type);
  case TypeKind::PackExpansion:
    return print(t.element(), inner, is_cxx, has_types) + "...";
  case TypeKind::Auto:
  case TypeKind::DecltypeAuto: {
    const std::string args = t->args.empty() ? "" : print(t->args);
    return with_name((t->decl ? std::string(t->decl->name->name) + args + " " : "") + names[unsigned(t->kind)]);
  }
  default:
    return with_name(is_cxx && t->kind == TypeKind::Bool ? "bool" : names[unsigned(t->kind)]);
  }
}

std::string print(QualType t, bool is_cxx, bool has_types) { return print(t, "", is_cxx, has_types); }
std::string printDeclaration(QualType t, std::string name, bool is_cxx) {
  return print(t, std::move(name), is_cxx, false);
}

// With its type, as demanglers write it.
static std::string typedInteger(const TemplateArg &a) {
  std::string value = std::to_string((long long)a.value);
  switch (a.type->kind) {
  case TypeKind::Int:
    return value;
  case TypeKind::UInt:
    return value + "u";
  case TypeKind::Long:
    return value + "l";
  case TypeKind::ULong:
    return std::to_string((unsigned long long)a.value) + "ul";
  case TypeKind::LongLong:
    return value + "ll";
  case TypeKind::ULongLong:
    return std::to_string((unsigned long long)a.value) + "ull";
  default:
    return "(" + print(a.type, /*is_cxx=*/true, /*has_types=*/true) + ")" + value;
  }
}

std::string print(std::span<const TemplateArg> args, bool has_types) {
  std::string s;
  // For messages. That of P<P<T, T>, P<T, T>> can be exponentially longer than the time that it takes to make the type.
  constexpr size_t limit = 4000;
  auto add = [&](auto &self, const TemplateArg &a) -> void {
    if (s.size() > limit)
      return;
    if (a.kind == TemplateArg::Pack) {
      for (const TemplateArg &e : a.elements())
        self(self, e);
      return;
    }
    if (!s.empty())
      s += ", ";
    if (a.kind == TemplateArg::Type) {
      s += print(a.type, /*is_cxx=*/true, has_types);
    } else if (a.kind == TemplateArg::Integer) {
      if (a.type->isBool())
        s += a.value ? "true" : "false";
      else
        s += has_types ? typedInteger(a) : std::to_string((long long)a.value);
    } else if (a.kind == TemplateArg::Tokens) {
      // An encoded expression.
      s += a.text->name.starts_with('=') ? "..." : a.text->name;
    } else if (a.decl && a.decl->name) {
      s += a.decl->name->name;
    } else {
      s += "...";
    }
  };
  for (const TemplateArg &a : args)
    add(add, a);
  return "<" + s + (s.size() > limit ? "...>" : ">");
}

std::string qualifiedName(const Decl &d, bool has_types) {
  std::string s;
  if (d.scope && d.scope->owner)
    s = qualifiedName(*d.scope->owner, has_types) + "::";
  if (const Function *f = d.kind == DeclKind::Function ? &as<Function>(d) : nullptr) {
    if (f->function_kind == FunctionKind::Conversion)
      return s + "operator " + print(f->type.element(), /*is_cxx=*/true, has_types);
    if (f->parent && f->parent->name &&
        (f->function_kind == FunctionKind::Constructor || f->function_kind == FunctionKind::Destructor))
      return s + (f->function_kind == FunctionKind::Destructor ? "~" : "") + std::string(f->parent->name->name);
  }
  const bool is_lambda = d.kind == DeclKind::Record && as<Record>(d).is_lambda;
  s += d.name                          ? d.name->name
       : d.kind == DeclKind::Namespace ? "(anonymous namespace)"
       : is_lambda                     ? "(lambda)"
                                       : "(unnamed)";
  if (d.kind == DeclKind::Record && as<Record>(d).instance)
    s += print(as<Record>(d).instance->args, has_types);
  return s;
}
} // namespace lamvil::hir
