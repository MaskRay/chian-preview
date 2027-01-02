//===- Types.cpp - Types of the IR and how the ABI passes values ----------===//
#include "Lower/Lower.h"
#include "Support/X86Features.h"

using namespace lamvil;
using namespace lamvil::hir;
using HK = hir::TypeKind;
using IK = lamvil::TypeKind;

Lowering::Lowering(Arena &arena, ModuleInfo &m, std::vector<Func> &funcs, const LowerOptions &options,
                   const SourceManager &sources)
    : arena(arena), m(m), funcs(funcs), options(options), sources(sources) {
  void_type = m.types.push({IK::Void, 0, 0});
  i1 = m.types.push({IK::Int, 1, 1}), i8 = m.types.push({IK::Int, 8, 1}), i16 = m.types.push({IK::Int, 16, 2});
  i32 = m.types.push({IK::Int, 32, 4}), i64 = m.types.push({IK::Int, 64, 8});
  ptr = m.types.push({IK::Ptr, 64, 8});
  f16 = m.types.push({IK::Float, 16, 2}), f32 = m.types.push({IK::Float, 32, 4}),
  f64 = m.types.push({IK::Float, 64, 8});
  i128 = m.types.push({IK::WideInt, 0, 16, 0, 128});
  x87 = m.types.push({IK::X87, 0, 16});
  m.tbaa_tags.push({~0u, ~0u, 0});
  m.loop_facts.push({});
  m.loop_facts.push({.is_finite = true});
  initAliasTypes();
  if (options.opt_level) {
    CallInfo info;
    info.is_intrinsic = info.arg_mem_only = true;
    info.may_not_return = info.may_unwind = false;
    info.no_capture = 1;
    info.kind = Intrinsic::LifetimeStart;
    lifetime_start = callId(info);
    info.kind = Intrinsic::LifetimeEnd;
    lifetime_end = callId(info);
  }
}

TypeId Lowering::integerType(unsigned bits) {
  switch (bits) {
  case 1:
    return i1;
  case 8:
    return i8;
  case 16:
    return i16;
  case 32:
    return i32;
  case 64:
    return i64;
  case 128:
    return i128;
  default:
    // An argument or result of 3, 5, 6 or 7 bytes that is passed in a register.
    assert(bits < 64 && "wider integers are of TypeKind::WideInt");
    return m.getIntType(bits);
  }
}

TypeId Lowering::vectorType(TypeId element, uint64_t count) {
  auto [it, is_new] = vector_types.try_emplace(uint64_t(element) << 32 | count);
  if (is_new) {
    const TypeInfo e = m.types[element];
    if (e.bits != 8 * e.size || element == f16 || !std::has_single_bit(count))
      fail("type of a vector");
    it->second = m.types.push(
        {.kind = IK::Vector, .bits = uint32_t(8 * e.size * count), .size = e.size * count, .element = element});
  }
  return it->second;
}

bool Lowering::isPadding(QualType t, uint64_t begin, uint64_t end) const {
  if (begin >= end)
    return true;
  if (!t->isRecord() || t->record->is_union || t->record->is_dynamic || !t->record->virtual_bases.empty())
    return false;
  auto is_unused = [&](QualType part, uint64_t offset, uint64_t size) {
    return isPadding(part, std::max(begin, offset) - offset, std::min(end, offset + size) - offset);
  };
  for (const BaseClass &b : t->record->bases)
    if (b.offset < end && !is_unused(b.record->type, b.offset, b.record->nonvirtual_size))
      return false;
  for (const Field *f : t->record->fields) {
    if (f->is_bit_field ? f->bit_offset < 8 * end && f->bit_offset + f->bit_width > 8 * begin
                        : f->offset < end && !is_unused(f->type, f->offset, sizeOf(f->type)))
      return false;
  }
  return true;
}

TypeId Lowering::maskType(uint64_t count) {
  auto [it, is_new] = vector_types.try_emplace(uint64_t(i1) << 32 | count);
  if (is_new)
    it->second = m.getVectorType(i1, count);
  return it->second;
}

TypeId Lowering::pairType(TypeId a, TypeId b) {
  auto [it, is_new] = pair_types.try_emplace(uint64_t(a) << 32 | uint32_t(b));
  if (is_new) {
    const uint64_t size_a = m.types[a].size, size_b = m.types[b].size, align = std::max(size_a, size_b);
    const uint64_t offset = (size_a + size_b - 1) & -size_b;
    TypeInfo t{IK::Struct, 0, (offset + size_b + align - 1) & -align};
    t.first_field = m.fields.size(), t.num_fields = 2;
    m.fields.push({a, 0}), m.fields.push({b, uint32_t(offset)});
    it->second = m.types.push(t);
  }
  return it->second;
}

TypeId Lowering::typeOfParts(const PassInfo &pass) {
  if (pass.num_parts == 1)
    return pass.parts[0];
  if (pass.num_parts == 2)
    return pairType(pass.parts[0], pass.parts[1]);
  // Numbers of one type.
  auto [it, is_new] = float_struct_types.try_emplace(uint64_t(pass.parts[0]) << 32 | pass.num_parts);
  if (is_new) {
    TypeInfo t{IK::Struct, 0, uint64_t(pass.num_parts) * pass.stride};
    t.first_field = m.fields.size(), t.num_fields = pass.num_parts;
    for (unsigned i = 0; i != pass.num_parts; ++i)
      m.fields.push({pass.parts[i], uint32_t(pass.offsetOf(i))});
    it->second = m.types.push(t);
  }
  return it->second;
}

TypeId Lowering::valueType(QualType t) {
  switch (t->kind) {
  case HK::Void:
    return void_type;
  case HK::Float16:
  case HK::Half:
  case HK::BFloat16:
    fail("_Float16");
    return f16;
  case HK::MFloat8:
    fail("__mfp8");
    return i8;
  case HK::Float:
    return f32;
  case HK::Double:
  case HK::LongDouble64:
    return f64;
  case HK::LongDouble:
    return x87;
  case HK::Pointer:
  case HK::NullPtr:
  case HK::LValueReference:
  case HK::RValueReference:
    return ptr;
  case HK::MemberPointer:
    // The offset of the field, or -1.
    if (!t.element()->isFunction())
      return i64;
    break;
  case HK::Vector:
    // The address of a temporary that does not change any more.
    return ptr;
  case HK::Atomic:
    if (t.element()->isBitInt())
      fail("_Atomic _BitInt");
    return valueType(t.element());
  case HK::Float128:
    fail("type " + print(t, options.is_cxx));
    return f64;
  case HK::BitInt:
    return integerType(registerWidthOf(t));
  default:
    if (t->isInteger())
      return integerType(widthOf(t));
    break;
  }
  // Something else has failed before.
  fail("type of a value");
  return i32;
}

//===----------------------------------------------------------------------===//
// Classification
//===----------------------------------------------------------------------===//

namespace {
// Of an eightbyte. The order is that in which they win.
enum Class : uint8_t { None, SSEUp, SSE, X87Up, X87, Integer, InMemory };
} // namespace

static void merge(uint8_t &to, Class c) {
  if (to == c || c == None)
    return;
  const Class high = std::max(Class(to), c), low = std::min(Class(to), c);
  to = low != None && high != Integer && high >= X87Up ? InMemory : high;
}

// Adds the classes of `t` at `offset`. Returns false if it is in memory.
// classes[2]: bit n if there is a float at 4 * n, bit 4 + n if eightbyte n has another number in an SSE register.
bool Lowering::classifyRecord(QualType t, uint64_t offset, uint8_t classes[3]) const {
  const uint64_t size = sizeOf(t);
  if (offset + size > 16)
    return !size;
  if (t->isArray()) {
    const uint64_t element_size = sizeOf(t.element());
    for (uint64_t at = 0; at != size; at += element_size)
      if (!classifyRecord(t.element(), offset + at, classes))
        return false;
    return true;
  }
  if (t->isRecord()) {
    // A member that is in memory by itself puts the whole there.
    uint8_t own[3] = {};
    for (const BaseClass &b : t->record->bases)
      if (b.is_virtual || !classifyRecord(b.record->type, offset + b.offset, own))
        return false;
    for (const Field *f : t->record->fields) {
      if (!f->is_bit_field) {
        if (f->type->isArray() && f->type->is_unbounded)
          return false;
        // Fields of packed records can be anywhere. The alignment of a typedef does not count:
        //   typedef long L __attribute__((aligned(1))); struct __attribute__((packed)) { char c; L l; };
        if ((offset + f->offset) & (alignOf(f->type->canonical) - 1) ||
            !classifyRecord(f->type, offset + f->offset, own))
          return false;
      } else if (f->name) {
        for (uint64_t bit : {8 * offset + f->bit_offset, 8 * offset + f->bit_offset + f->bit_width - 1})
          merge(own[bit / 64], Integer);
      }
    }
    if (own[1] == X87Up && own[0] != X87)
      return false;
    merge(classes[0], Class(own[0])), merge(classes[1], Class(own[1]));
    classes[2] |= own[2];
    return classes[0] != InMemory && classes[1] != InMemory;
  }
  if (t->kind == HK::Atomic)
    return classifyRecord(t.element(), offset, classes);
  if (t->isComplex())
    return classifyRecord(t.element(), offset, classes) && classifyRecord(t.element(), offset + size / 2, classes);
  // GCC and clang pass a vector of one double in memory.
  if (t->isVector() && size == 8 && t.element()->kind == HK::Double)
    return false;
  const unsigned n = offset / 8;
  classes[2] |= t->kind == HK::Float ? 1 << offset / 4 : 16 << n;
  if (t->isVector() && size > 4) {
    merge(classes[n], SSE);
    if (size == 16)
      merge(classes[1], SSEUp);
  } else if (t->kind == HK::LongDouble) {
    merge(classes[0], X87), merge(classes[1], X87Up);
  } else if (t->isFloat()) {
    merge(classes[n], SSE);
    if (size == 16)
      merge(classes[1], SSEUp);
  } else {
    merge(classes[n], Integer);
    if (size == 16)
      merge(classes[1], Integer);
  }
  return classes[0] != InMemory && classes[1] != InMemory;
}

// Whether `t` has a pointer at `offset`, such as an iterator. Passes do not see what an integer points to. An empty
// base class or another member of a union can be at the same offset.
bool Lowering::hasPointerAt(QualType t, uint64_t offset) const {
  if (t->kind == HK::Atomic)
    t = t.element();
  if (t->isArray())
    return t->count && hasPointerAt(t.element(), offset % sizeOf(t.element()));
  if (!t->isRecord())
    return !offset && t->isPointerLike();
  for (const BaseClass &b : t->record->bases)
    if (!b.is_virtual && offset - b.offset < b.record->size && hasPointerAt(b.record->type, offset - b.offset))
      return true;
  for (const Field *f : t->record->fields)
    if (!f->is_bit_field && offset - f->offset < sizeOf(f->type) && hasPointerAt(f->type, offset - f->offset))
      return true;
  return false;
}

// Whether `t` is a vector of 32 bytes or has one as its first member, which AVX passes in a register.
static bool holdsWideVector(QualType t) {
  if (sizeOf(t) != 32)
    return false;
  if (t->isVector())
    return true;
  if (t->isArray())
    return holdsWideVector(t.element());
  if (!t->isRecord())
    return false;
  return std::ranges::any_of(t->record->bases, [](const BaseClass &b) { return holdsWideVector(b.record->type); }) ||
         std::ranges::any_of(t->record->fields, [](const hir::Field *f) { return holdsWideVector(f->type); });
}

// Of a record, a complex number, or a small vector.
PassInfo Lowering::classifyAggregate(QualType t, bool is_result) {
  PassInfo p;
  const uint64_t size = sizeOf(t);
  uint8_t classes[3] = {};
  if (!size)
    return p;
  if (size > 16 || !classifyRecord(t, 0, classes)) {
    p.kind = PassInfo::Memory;
    return p;
  }
  if (classes[1] == SSEUp && classes[0] != SSE)
    classes[1] = SSE;
  if (classes[0] == None) {
    if (classes[1] == None)
      return p;
    p.kind = PassInfo::Parts;
    p.num_parts = 1;
    p.is_high_only = true;
    p.parts[0] = classes[1] == SSE ? (size == 10 ? f16 : size == 12 ? f32 : f64) : i64;
    return p;
  }
  p.kind = PassInfo::Parts;
  p.num_parts = 1;
  if (classes[0] == X87) {
    p.parts[0] = x87;
    if (!is_result || classes[1] != X87Up)
      p.kind = PassInfo::Memory;
    return p;
  }
  if (classes[1] == SSEUp) {
    p.parts[0] = vectorType(f64, 2);
    return p;
  }
  for (unsigned i = 0; i != 2 && classes[i] != None; ++i) {
    const uint64_t rest = size - 8 * i;
    p.num_parts = i + 1;
    // Passes can take two floats apart.
    if (classes[i] == SSE && (classes[2] >> 2 * i & 3) == 3 && !(classes[2] >> (4 + i) & 1))
      p.parts[i] = vectorType(f32, 2);
    else if (classes[i] == SSE)
      p.parts[i] = rest == 2 ? f16 : rest == 4 ? f32 : f64;
    else
      p.parts[i] = rest < 8 ? integerType(8 * rest) : hasPointerAt(t, 8 * i) ? ptr : i64;
  }
  return p;
}

// Without a look at the registers that are left.
static PassInfo classify(Lowering &l, QualType t, bool is_result, auto aggregate) {
  PassInfo p;
  if (t->kind == HK::Atomic)
    t = t.element();
  if (t->isVoid())
    return p;
  const bool is_aapcs64 = l.m.target.isAArch64();
  p.kind = PassInfo::Direct, p.num_parts = 1;
  if (t->isRecord() && !t->record->is_complete)
    l.define_class(*t->record);
  if (!is_aapcs64 && (l.options.x86_features & x86_avx) == x86_avx && holdsWideVector(t))
    l.fail("vector of 32 bytes as an argument or result with -mavx");
  if (t->isRecord() && !t->record->is_passed_as_bytes) {
    p.kind = is_result ? PassInfo::Memory : PassInfo::Reference;
    p.num_parts = 0;
    return p;
  }
  if (isInMemory(t))
    return aggregate();
  if (is_aapcs64 && (t->isComplex() || (t->isVector() && sizeOf(t) != 8 && sizeOf(t) != 16)))
    return aggregate();
  if (t->isComplex()) {
    if (t.element()->kind == HK::Float) {
      p.parts[0] = l.vectorType(l.f32, 2);
      return p;
    }
    if (t.element()->kind != HK::LongDouble)
      return aggregate();
    p.kind = is_result ? PassInfo::Parts : PassInfo::Memory;
    p.num_parts = 2, p.stride = 16;
    p.parts[0] = p.parts[1] = l.x87;
    return p;
  }
  if (t->isVector()) {
    // clang passes the elements in registers of the x87.
    if (t.element()->kind == HK::LongDouble)
      l.fail("vector of long double as an argument or result");
    const uint64_t size = sizeOf(t);
    if (size > 16 || (size == 8 && t.element()->kind == HK::Double && !is_aapcs64)) {
      p.kind = PassInfo::Memory, p.num_parts = 0;
      return p;
    }
    if (size <= 4 || (t->count == 1 && !is_aapcs64))
      return aggregate();
    p.parts[0] = l.memoryType(t);
    return p;
  }
  // On the stack, its alignment is not that of __int128.
  if (t->isBitInt() && sizeOf(t) > 8 && !is_aapcs64)
    l.fail("_BitInt of more than 64 bits as an argument or result");
  p.parts[0] = l.valueType(t);
  // Apple's arm64 packs the arguments on the stack, where clang gives four bytes to each _BitInt(N) with N < 32 that no
  // other integer type has.
  if (t->isBitInt() && l.m.target.isMacOS() && !is_result && widthOf(t) < 16 && widthOf(t) != 8)
    p.parts[0] = l.i32;
  if (t->isInteger() && widthOf(t) < 32 && (!is_aapcs64 || l.m.target.isMacOS()))
    p.ext = isSigned(t) ? Extension::Sign : Extension::Zero;
  return p;
}

// Counts the numbers that `t` consists of. Returns false unless all are like `element`, which the first sets.
bool Lowering::addFloats(QualType t, QualType &element, uint64_t &count) const {
  if (t->kind == HK::Atomic)
    t = t.element();
  if (t->isArray()) {
    uint64_t own = 0;
    if (!t->count || !addFloats(t.element(), element, own))
      return false;
    count += own * t->count;
    return true;
  }
  if (t->isRecord()) {
    const Record &r = *t->record;
    for (const BaseClass &b : r.bases)
      if (!b.record->is_empty && !addFloats(b.record->type, element, count))
        return false;
    uint64_t most = 0;
    for (const Field *f : r.fields) {
      const QualType type = elementOf(f->type);
      if ((f->is_bit_field && !f->bit_width) || (options.is_cxx && type->isRecord() && type->record->is_empty))
        continue;
      uint64_t own = 0;
      if (f->is_bit_field || !addFloats(f->type, element, own))
        return false;
      if (r.is_union)
        most = std::max(most, own);
      else
        count += own;
    }
    count += most;
    return true;
  }
  if (t->isComplex())
    return addFloats(t.element(), element, count) && addFloats(t.element(), element, count);
  if (!t->isFloat() && !(t->isVector() && (sizeOf(t) == 8 || sizeOf(t) == 16)))
    return false;
  if (!element)
    element = t;
  ++count;
  // long double and double can be the same.
  return element->isVector() == t->isVector() && sizeOf(t) == sizeOf(element);
}

// Of a record, a complex number, or a vector with no register of its own.
PassInfo Lowering::classifyAAPCS64(QualType t, bool is_result) {
  PassInfo p;
  const uint64_t size = sizeOf(t);
  if (!size || (t->isRecord() && t->record->is_empty))
    return p;
  p.kind = PassInfo::Parts;
  if (is_result && t->isVector() && size < 8) {
    if (t->count != 1)
      fail("result that is a vector of less than 8 bytes"); // clang returns it with wider elements.
    p.num_parts = 1, p.parts[0] = f64;
    return p;
  }
  QualType element;
  uint64_t count = 0;
  if (addFloats(t, element, count) && count && count <= 4 && count * sizeOf(element) == size) {
    p.num_parts = count, p.stride = sizeOf(element);
    std::fill_n(p.parts, count, memoryType(element));
    return p;
  }
  if (size > 16) {
    p.kind = is_result ? PassInfo::Memory : PassInfo::Reference;
    return p;
  }
  if (alignOf(t->canonical) == 16) {
    p.num_parts = 1, p.parts[0] = i128;
    return p;
  }
  p.num_parts = size > 8 ? 2 : 1;
  for (unsigned i = 0; i != p.num_parts; ++i)
    p.parts[i] = hasPointerAt(t, 8 * i) ? ptr : i64;
  return p;
}

// The convention of Windows on x86-64: a record of 1, 2, 4 or 8 bytes is an integer, others are in memory.
PassInfo Lowering::classifyMS(QualType t, bool is_result) {
  PassInfo p;
  if (t->kind == HK::Atomic)
    t = t.element();
  if (t->isVoid())
    return p;
  if (t->isRecord() && !t->record->is_complete)
    define_class(*t->record);
  const uint64_t size = sizeOf(t);
  if (!isInMemory(t) && !t->isComplex()) {
    if (size > 8 || t->isVector())
      fail("argument or result of this type with the attribute 'ms_abi'");
    p.kind = PassInfo::Direct, p.num_parts = 1, p.parts[0] = valueType(t);
    // clang and GCC do not rely on the extension of other types.
    if (t->isBool())
      p.ext = Extension::Zero;
    return p;
  }
  if (size > 8 || !std::has_single_bit(size) || (t->isRecord() && !t->record->is_passed_as_bytes)) {
    p.kind = is_result ? PassInfo::Memory : PassInfo::Reference;
    return p;
  }
  p.kind = PassInfo::Parts, p.num_parts = 1;
  p.parts[0] = hasPointerAt(t, 0) ? ptr : integerType(8 * size);
  return p;
}

PassInfo Lowering::classifyResult(QualType t, CallConv convention) {
  if (convention == CallConv::MS)
    return classifyMS(t, true);
  return classify(*this, t, true,
                  [&] { return m.target.isAArch64() ? classifyAAPCS64(t, true) : classifyAggregate(t, true); });
}

PassInfo Lowering::classifyArgument(QualType t, ArgRegs &regs) {
  if (regs.convention == CallConv::MS)
    return classifyMS(t, false);
  if (m.target.isAArch64())
    return classify(*this, t, false, [&] { return classifyAAPCS64(t, false); });
  PassInfo p = classify(*this, t, false, [&] {
    if (!t->isRecord())
      return classifyAggregate(t, false);
    auto [it, is_new] = record_classes.try_emplace(t->canonical);
    if (is_new)
      it->second = classifyAggregate(t, false);
    return it->second;
  });
  if (p.kind == PassInfo::Reference && regs.num_gp)
    --regs.num_gp;
  if (p.kind != PassInfo::Direct && p.kind != PassInfo::Parts)
    return p;
  unsigned num_gp = 0, num_fp = 0;
  for (unsigned i = 0; i != p.num_parts; ++i) {
    const TypeInfo &part = m.types[p.parts[i]];
    if (part.kind == IK::WideInt)
      num_gp += 2;
    else if (part.kind == IK::Int || part.kind == IK::Ptr)
      ++num_gp;
    else if (part.kind != IK::X87)
      ++num_fp;
  }
  if (num_gp <= regs.num_gp && num_fp <= regs.num_fp) {
    regs.num_gp -= num_gp, regs.num_fp -= num_fp;
  } else if (p.num_parts == 2 || (p.kind == PassInfo::Parts && sizeOf(t) > 8)) {
    // All of it is on the stack, also a second half that has only padding.
    p = {};
    p.kind = PassInfo::Memory;
  }
  return p;
}

//===----------------------------------------------------------------------===//
// Signatures and calls
//===----------------------------------------------------------------------===//

uint32_t Lowering::signatureId(std::span<const Param> params, const Param &result, bool is_vararg,
                               CallConv convention) {
  uint64_t hash = is_vararg | unsigned(convention) << 1;
  auto mix = [&](const Param &p) {
    const uint64_t word = uint64_t(p.type) << 32 ^ uint64_t(p.by_val_size) << 12 ^ p.by_val_align << 4 ^
                          unsigned(p.ext) << 1 ^ p.is_sret ^ uint64_t(p.num_grouped) << 24;
    hash = std::rotl((hash ^ word) * 0x9e3779b97f4a7c15, 29);
  };
  mix(result);
  for (const Param &p : params)
    mix(p);
  // The first ABIInfo is no signature.
  auto first_of = [&](uint32_t id) { return m.abis[id].first_param + id - 1; };
  const uint32_t new_id = m.abis.size(), id = signature_ids.findOrAdd(hash, new_id, [&](uint32_t i) {
    const Param *stored = &signature_params[first_of(i)];
    return m.abis[i].is_vararg == is_vararg && m.abis[i].convention == convention &&
           m.abis[i].num_params == params.size() && *stored == result &&
           std::equal(params.begin(), params.end(), stored + 1);
  });
  if (id == new_id) {
    m.abis.push({m.params.size(), uint32_t(params.size()), result.ext, is_vararg, convention});
    m.uses_preserve_none |= convention == CallConv::PreserveNone;
    signature_params.push(result);
    for (const Param &p : params) {
      m.params.push({p.ext, p.is_sret, p.by_val_size != 0, p.by_val_align, p.by_val_size, p.num_grouped});
      signature_params.push(p);
    }
  }
  return id;
}

uint32_t Lowering::callId(const CallInfo &call) {
  const uint64_t hash = uint64_t(call.kind) << 32 ^ call.abi ^ uint64_t(call.signature) << 16 ^
                        uint64_t(call.atomic.op) << 40 ^ uint64_t(call.dst_align) << 56 ^ call.assembly ^
                        uint64_t(call.src_align) << 50 ^ uint64_t(call.writes_hidden) << 63 ^
                        uint64_t(call.reads) << 62 ^ uint64_t(call.callee) << 24;
  const uint32_t new_id = m.calls.size(),
                 id = call_ids.findOrAdd(hash, new_id, [&](uint32_t i) { return m.calls[i] == call; });
  if (id == new_id)
    m.calls.push(call);
  return id;
}
