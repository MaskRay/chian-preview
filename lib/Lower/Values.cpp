//===- Values.cpp - Constants, memory and simple operations ---------------===//
#include "Lower/FunctionLowering.h"
#include <numeric>

using namespace lamvil;
using namespace lamvil::hir;
using Int = unsigned __int128;
using IK = lamvil::TypeKind;
using HK = hir::TypeKind;

static uint64_t maskOf(unsigned bits) { return bits >= 64 ? ~0ull : (1ull << bits) - 1; }

//===----------------------------------------------------------------------===//
// Constants
//===----------------------------------------------------------------------===//

OpId FunctionLowering::integer(TypeId type, uint64_t v) {
  if (type == l.i128)
    return constant(Int(__int128(int64_t(v))), {});
  return f.getConst(Opcode::ConstInt, type, v & maskOf(m.types[type].bits));
}

// `type`: null for 128 bits.
OpId FunctionLowering::constant(Int bits, QualType type) {
  TypeId t = type ? l.valueType(type) : l.i128;
  if (type && type->isPointerLike()) {
    if (!bits)
      return f.getConst(Opcode::ConstNull, t, 0);
    return append(Opcode::IntToPtr, t, 0, {longInteger(int64_t(bits))});
  }
  if (t != l.i128 && t != l.x87)
    return m.types[t].kind == IK::Float ? f.getConst(Opcode::ConstFP, t, uint64_t(bits)) : integer(t, uint64_t(bits));
  return f.getConst(Opcode::ConstOpaque, t, uint64_t(l.opaqueConstant(bits)) << 32);
}

//===----------------------------------------------------------------------===//
// Addresses
//===----------------------------------------------------------------------===//

OpId FunctionLowering::symbolAddress(uint32_t symbol, int64_t offset) {
  OpId base = f.getConst(Opcode::ConstSymbol, l.ptr, uint64_t(symbol) << 32);
  return offset ? materialize({base, offset}) : base;
}

// `is_direct`: of a thread_local variable, without its initialization.
OpId FunctionLowering::entityAddress(const Entity &e, bool is_direct) {
  const Variable *v = e.kind == DeclKind::Variable ? as<Variable>(&e) : nullptr;
  if (v && v->thread_wrapper() && !is_direct &&
      (!v->is_defined || v->has_dynamic_init ||
       (needsDestructor(v->type) && !v->attrs.no_destroy && !v->has_constant_destruction))) {
    CallInfo call;
    call.abi = call.signature = l.signatureId({}, {l.ptr, Extension::None, false, 0, 0}, false);
    return append(Opcode::Call, l.ptr, 0, {symbolAddress(l.threadWrapperSymbol(*v))}, l.callId(call));
  }
  OpId address = symbolAddress(l.symbolOf(e));
  if (v && v->tls != TLSKind::None)
    return intrinsic(Intrinsic::ThreadLocalAddress, l.ptr, {address});
  return address;
}

OpId FunctionLowering::materialize(Address a) {
  if (!a.offset)
    return a.base;
  const Op base = f[a.base];
  if (base.opc == Opcode::ConstSymbol) {
    const int64_t offset = f.symbolOffset(a.base) + a.offset;
    if (offset == int32_t(offset))
      return f.getConst(Opcode::ConstSymbol, l.ptr, f.constBits(a.base) >> 32 << 32 | uint32_t(offset),
                        l.options.wrapv ? 0 : InBounds | NSW);
  }
  return append(Opcode::GEP, l.ptr, l.options.wrapv ? 0 : InBounds | NSW, {a.base, longInteger(a.offset)}, 1);
}

OpId FunctionLowering::newSlot(TypeId type, uint32_t align) {
  // The parameters come before the first suspension.
  if (frame && (l.lifetime_start == ~0u || suspensions.empty()))
    return newFrameSlot(m.types[type].size, align);
  const OpId slot = newStackSlot(type, align);
  if (frame)
    movable_slots.push_back(slot);
  return slot;
}

// In the first block.
OpId FunctionLowering::newStackSlot(TypeId type, uint32_t align) {
  OpId id = f.create(Opcode::Alloca, l.ptr, std::countr_zero(align), {}, uint32_t(type));
  f.insertBefore(f.last(BlockId(0)), id);
  return id;
}

TypeId FunctionLowering::slotType(QualType type) {
  // The IR has no vectors of bool, long double and __int128.
  const bool has_type = !type->isVector() || (!type.element()->isBool() && sizeOf(type.element()) <= 8);
  if (has_type && !isInMemory(type) && !type->isComplex() && type->kind != HK::Atomic)
    return l.memoryType(type);
  return m.getBytesType(isComplete(type) ? sizeOf(type) : 0);
}

static bool hasArray(QualType type) {
  if (!type->isRecord())
    return type->isArray();
  const Record &r = *type->record;
  return std::ranges::any_of(r.bases, [](const BaseClass &b) { return hasArray(b.record->type); }) ||
         std::ranges::any_of(r.fields, [](const hir::Field *f) { return hasArray(f->type); });
}

OpId FunctionLowering::markArray(OpId slot, QualType type) {
  if (info.stack_protector != StackProtector::None && f[slot].opc == Opcode::Alloca && hasArray(type))
    f[slot].flags |= HasArray;
  return slot;
}

OpId FunctionLowering::newSlot(QualType type) { return markArray(newSlot(slotType(type), alignOf(type)), type); }

uint32_t FunctionLowering::alignOfSlot(const Variable &v) const {
  uint32_t align = std::max(alignOf(v.type), v.attrs.align);
  if (v.type->isArray() && !isVariable(v.type) && sizeOf(v.type) >= 16)
    align = std::max(align, 16u);
  return align;
}

OpId FunctionLowering::slotOf(const Variable &v) {
  if (v.function && v.function != &fn)
    return fail("variable of another function", l.ptr);
  if (v.slot == ~0u) {
    // Its declaration is in code that is not reached, although there is a label behind it.
    if (isVariable(v.type))
      return undefined(l.ptr);
    if (v.is_result) {
      v.slot = uint32_t(resultPlace().address.base);
      return OpId(v.slot);
    }
    v.slot = uint32_t(markArray(newSlot(slotType(v.type), alignOfSlot(v)), v.type));
    // A jump can pass the declaration, which zeroes it.
    if (isBypassed(v) && isZeroed(v)) {
      if (frame)
        return fail("-ftrivial-auto-var-init=zero for a variable of a coroutine that a jump bypasses", l.ptr);
      setMemory(OpId(v.slot), integer(l.i8, 0), longInteger(sizeOf(v.type)), alignOfSlot(v), false, f.last(BlockId(0)));
    }
  }
  return OpId(v.slot);
}

//===----------------------------------------------------------------------===//
// Arithmetic
//===----------------------------------------------------------------------===//

OpId FunctionLowering::arithmetic(Opcode opc, OpId a, OpId b, unsigned flags) {
  const TypeId type = f[a].type;
  const bool is_right_const = f[b].opc == Opcode::ConstInt;
  if (is_right_const && m.types[type].kind == IK::Int) {
    const uint64_t y = f.constBits(b), mask = maskOf(m.types[type].bits);
    const bool has_neutral_zero = opc == Opcode::Add || opc == Opcode::Sub ||
                                  (opc >= Opcode::Shl && opc <= Opcode::AShr) || opc == Opcode::Or ||
                                  opc == Opcode::Xor;
    if (opc == Opcode::Mul ? y == 1 : opc == Opcode::And ? y == mask : has_neutral_zero && !y)
      return a;
    if (f[a].opc == Opcode::ConstInt) {
      const uint64_t x = f.constBits(a);
      switch (opc) {
      case Opcode::Add:
        return integer(type, x + y);
      case Opcode::Sub:
        return integer(type, x - y);
      case Opcode::Mul:
        return integer(type, x * y);
      case Opcode::And:
        return integer(type, x & y);
      case Opcode::Or:
        return integer(type, x | y);
      case Opcode::Xor:
        return integer(type, x ^ y);
      case Opcode::Shl:
        return integer(type, y < 64 ? x << y : 0);
      case Opcode::LShr:
        return integer(type, y < 64 ? x >> y : 0);
      default:
        break;
      }
    }
  }
  return append(opc, type, flags, {a, b});
}

OpId FunctionLowering::compare(unsigned predicate, OpId a, OpId b) {
  return append(Opcode::ICmp, l.i1, predicate << PredShift, {a, b});
}

// _Float16 only has loads, stores and conversions from and to float: that has room for exact results.
OpId FunctionLowering::widen(OpId v) {
  if (f[v].type != l.f16)
    return v;
  if (f[v].opc == Opcode::ConstFP)
    return f.getConst(Opcode::ConstFP, l.f32,
                      uint64_t(SoftFloat(half_format).convertTo(single_format, f.constBits(v))));
  return append(Opcode::FPExt, l.f32, 0, {v});
}

OpId FunctionLowering::compareFloat(unsigned predicate, OpId a, OpId b, bool is_signaling) {
  a = widen(a), b = widen(b);
  if (body.is_strict_fp)
    return strictCompare(predicate, a, b, is_signaling);
  return append(Opcode::FCmp, l.i1, predicate << PredShift, {a, b});
}

//===----------------------------------------------------------------------===//
// Memory
//===----------------------------------------------------------------------===//

OpId FunctionLowering::loadValue(TypeId type, OpId address, uint32_t align, bool is_volatile, uint32_t tag) {
  return append(Opcode::Load, type, std::countr_zero(align) | is_volatile * unsigned(Volatile), {address}, tag);
}

void FunctionLowering::storeValue(OpId v, OpId address, uint32_t align, bool is_volatile, uint32_t tag) {
  append(Opcode::Store, l.void_type, std::countr_zero(align) | is_volatile * unsigned(Volatile), {v, address}, tag);
}

uint32_t FunctionLowering::aliasTag(const Place &p) {
  return p.may_alias || fn.attrs.no_strict_aliasing ? 0 : l.aliasTag(p.type, p.outer, p.outer_offset);
}

// Whether the object, or the one that a pointer is made from, is a part of a union or of something else that may
// alias everything.
bool FunctionLowering::mayAlias(NodeId id) const {
  const Node &n = body[id];
  switch (n.kind) {
  case NodeKind::Member: {
    const QualType record = body[n.a].type;
    return record->record->is_union || hasMayAlias(record) || n.type->isVector() || mayAlias(n.a);
  }
  case NodeKind::Element:
    return body[n.a].type->isVector() || hasMayAlias(body[n.a].type) || mayAlias(n.a);
  case NodeKind::Deref:
  case NodeKind::Decay:
  case NodeKind::AddressOf:
  case NodeKind::PointerAdd:
    return mayAlias(n.a);
  case NodeKind::Cast:
    return body[n.a].type->isPointer() && (hasMayAlias(body[n.a].type.element()) || mayAlias(n.a));
  default:
    return false;
  }
}

// The least alignment of the members, of packed records, whose elements `id` is or points to.
uint32_t FunctionLowering::alignOfMember(NodeId id) const {
  const Node &n = body[id];
  switch (n.kind) {
  case NodeKind::Member: {
    const uint64_t offset = as<Field>(n.decl)->offset;
    const uint32_t align = std::min(alignOf(body[n.a].type), alignOfMember(n.a));
    return std::min<uint64_t>(align, offset ? offset & -offset : ~0u);
  }
  case NodeKind::Deref:
  case NodeKind::Decay:
  case NodeKind::PointerAdd:
    return alignOfMember(n.a);
  default:
    return ~0u;
  }
}

OpId FunctionLowering::toMemoryType(OpId v, QualType type) {
  return type->isBool() ? append(Opcode::ZExt, l.i8, 0, {v}) : v;
}

OpId FunctionLowering::fromMemoryType(OpId v, QualType type) {
  // Reading a bool that is neither 0 nor 1 is undefined. At -O0 only its low bit
  // counts, as with clang.
  return type->isBool() ? append(Opcode::Trunc, l.i1, l.options.opt_level ? NUW : 0, {v}) : extend(v, type);
}

OpId FunctionLowering::extendBitInt(OpId v, QualType type) {
  const unsigned unused = registerWidthOf(type) - widthOf(type);
  if (!unused)
    return v;
  const TypeId t = l.valueType(type);
  if (!isSigned(type) && widthOf(type) <= 64)
    return arithmetic(Opcode::And, v, integer(t, maskOf(widthOf(type))));
  const OpId count = integer(t, unused);
  return arithmetic(isSigned(type) ? Opcode::AShr : Opcode::LShr, arithmetic(Opcode::Shl, v, count), count);
}

OpId FunctionLowering::load(const Place &p) {
  if (p.bit_field)
    return loadBitField(p);
  if (p.isAtomic()) {
    QualType type = p.type.element();
    return fromMemoryType(atomicLoad(l.memoryType(type), materialize(p.address), 5), type);
  }
  if (p.type->isVector()) {
    const Place copy = temporary(p.type);
    copyObject(copy, p);
    return copy.address.base;
  }
  return fromMemoryType(loadValue(l.memoryType(p.type), materialize(p.address), p.align, p.is_volatile, aliasTag(p)),
                        p.type);
}

void FunctionLowering::store(const Place &p, OpId v) {
  if (p.bit_field) {
    storeBitField(p, v);
    return;
  }
  if (p.isAtomic())
    return atomicStore(toMemoryType(v, p.type.element()), materialize(p.address), integer(l.i32, 5));
  if (p.type->isVector())
    return copyObject(p, vectorPlace(v, p.type));
  storeValue(toMemoryType(v, p.type), materialize(p.address), p.align, p.is_volatile, aliasTag(p));
}

// The code generators have no operations of vectors: each element is computed on its own.
OpId FunctionLowering::makeVector(QualType type, const std::function<OpId(uint64_t)> &element) {
  if (const auto part = vectorPartType(type))
    return makeVectorOfParts(type, [&](uint64_t offset) {
      const uint64_t count = std::min<uint64_t>(16 / sizeOf(type.element()), type->count);
      OpId v = f.getConst(Opcode::ConstPoison, *part, 0);
      for (uint64_t i = 0; i != count; ++i) {
        const OpId x = element(offset / 16 * count + i);
        v = append(Opcode::InsertElement, *part, 0, {v, x, longInteger(i)});
      }
      return v;
    });
  const Place p = temporary(type);
  if (type.element()->isBool()) {
    for (uint64_t i = 0; i != 8 * sizeOf(type); i += 8) {
      OpId bits = integer(l.i8, 0);
      for (uint64_t j = i; j != std::min(i + 8, type->count); ++j)
        bits = arithmetic(Opcode::Or, bits,
                          arithmetic(Opcode::Shl, append(Opcode::ZExt, l.i8, 0, {element(j)}), integer(l.i8, j - i)));
      storeValue(bits, pointerOffset(p.address.base, i / 8), 1);
    }
    return p.address.base;
  }
  for (uint64_t i = 0, size = sizeOf(type.element()); i != type->count; ++i)
    store(part(p, type.element(), i * size), element(i));
  return p.address.base;
}

std::optional<TypeId> FunctionLowering::vectorPartType(QualType type) {
  const QualType element = type.element();
  const uint64_t size = sizeOf(element);
  const bool is_half = sizeOf(type) == 8 && m.target.isAArch64();
  if (!l.options.whole_vectors || (sizeOf(type) % 16 && !is_half) || type->count * size != sizeOf(type) || size > 8 ||
      element->isBool() || (element->isFloat() && size < 4))
    return std::nullopt;
  m.has_vector_operators = true;
  return l.vectorType(l.valueType(element), 16 / size);
}

OpId FunctionLowering::makeVectorOfParts(QualType type, const std::function<OpId(uint64_t)> &compute) {
  const Place p = temporary(type);
  const TypeId stored = storedPartType(type);
  for (uint64_t offset = 0, size = sizeOf(type); offset < size; offset += 16) {
    OpId v = compute(offset);
    if (f[v].type != stored)
      v = resizeVector(v, stored, type->count, type->count);
    storeValue(v, pointerOffset(p.address.base, offset), std::min(p.align, 16u));
  }
  return p.address.base;
}

// The type of a part in memory, where it can have 8 bytes.
TypeId FunctionLowering::storedPartType(QualType type) {
  return l.vectorType(l.valueType(type.element()), std::min<uint64_t>(type->count, 16 / sizeOf(type.element())));
}

// The elements 0 to `num_used` - 1 of `v` as a vector of the type `to` with `count` elements.
OpId FunctionLowering::resizeVector(OpId v, TypeId to, uint32_t count, uint32_t num_used) {
  std::vector<uint32_t> mask(count, ~0u);
  std::iota(mask.begin(), mask.begin() + num_used, 0);
  return append(Opcode::ShuffleVector, to, count, {v, f.getConst(Opcode::ConstPoison, f[v].type, 0)}, f.addWords(mask));
}

OpId FunctionLowering::vectorPart(OpId v, QualType type, uint64_t offset) {
  const TypeId part = *vectorPartType(type), stored = storedPartType(type);
  const OpId r = loadValue(stored, pointerOffset(v, offset), std::min(alignOf(type), 16u));
  return stored == part ? r : resizeVector(r, part, 2 * type->count, type->count);
}

OpId FunctionLowering::splat(OpId v, TypeId part) {
  if (f[v].opc == Opcode::ConstInt || f[v].opc == Opcode::ConstFP)
    return f.getConst(Opcode::ConstSplat, part, f.constBits(v));
  const std::vector<uint32_t> mask(m.types[part].size / m.types[f[v].type].size, 0);
  const OpId poison = f.getConst(Opcode::ConstPoison, part, 0);
  const OpId first = append(Opcode::InsertElement, part, 0, {poison, v, longInteger(0)});
  return append(Opcode::ShuffleVector, part, mask.size(), {first, poison}, f.addWords(mask));
}

Place FunctionLowering::vectorPlace(OpId v, QualType type) { return {{v, 0}, type.unqualified(), alignOf(type)}; }

OpId FunctionLowering::vectorElement(OpId v, QualType type, uint64_t i) {
  if (type.element()->isBool()) {
    const OpId bits = loadValue(l.i8, pointerOffset(v, i / 8), 1);
    return append(Opcode::Trunc, l.i1, 0, {arithmetic(Opcode::LShr, bits, integer(l.i8, i % 8))});
  }
  const uint64_t size = sizeOf(type.element());
  if (vectorPartType(type))
    return append(Opcode::ExtractElement, l.valueType(type.element()), 0,
                  {vectorPart(v, type, i * size & -16), longInteger(i % (16 / size))});
  return load(part(vectorPlace(v, type), type.element(), i * size));
}

Place FunctionLowering::part(const Place &p, QualType type, uint64_t offset) {
  if (p.type->isVector() && type->isBool())
    fail("element of a vector of bool");
  Place result = p;
  result.address.offset += offset;
  result.type = type;
  result.is_whole_object = false;
  result.align = offset ? std::min<uint64_t>(p.align, offset & -offset) : p.align;
  result.is_volatile |= type.isVolatile();
  if (p.type->isRecord()) {
    result.may_alias |= p.type->record->is_union || hasMayAlias(p.type);
    result.outer = p.outer ? p.outer : p.type->record;
    result.outer_offset = p.outer ? p.outer_offset + offset : offset;
  } else {
    result.may_alias |= p.type->isVector() || hasMayAlias(p.type);
    result.outer = nullptr;
  }
  return result;
}

ComplexValue FunctionLowering::loadComplex(const Place &p) {
  if (p.isAtomic())
    return {fail("atomic complex number"), {}};
  QualType element = p.type.element();
  OpId real = load(part(p, element, 0));
  return {real, load(part(p, element, sizeOf(element)))};
}

void FunctionLowering::storeComplex(const Place &p, ComplexValue v) {
  if (p.isAtomic())
    return l.fail("atomic complex number");
  QualType element = p.type.element();
  store(part(p, element, 0), v.real);
  store(part(p, element, sizeOf(element)), v.imaginary);
}

Place FunctionLowering::temporary(QualType type) {
  const Place p = permanentSlot(type);
  beginLifetime(p.address.base);
  return p;
}

Place FunctionLowering::permanentSlot(QualType type) {
  // Whole registers are stored to it.
  const uint64_t size = (sizeOf(type) + 7) & -8;
  const uint32_t align = std::max(8u, alignOf(type));
  Place p{{markArray(newSlot(m.getBytesType(size), align), type), 0}, type.unqualified(), align};
  p.is_whole_object = true;
  return p;
}

// Where a result goes that is not one value.
Place FunctionLowering::resultPlace() {
  if (result_slot == OpId::None)
    result_slot = permanentSlot(result_type).address.base;
  Place p{{result_slot, 0}, result_type.unqualified(), alignOf(result_type)};
  // A result in memory can be a part of an object of the caller.
  p.is_whole_object = result_info.kind != PassInfo::Memory;
  return p;
}

void FunctionLowering::copyMemory(OpId to, OpId from, uint64_t size, uint32_t to_align, uint32_t from_align,
                                  bool is_volatile) {
  moveMemory(Intrinsic::Memcpy, to, from, longInteger(size), to_align, from_align, is_volatile);
}

void FunctionLowering::moveMemory(Intrinsic kind, OpId to, OpId from, OpId size, uint32_t to_align, uint32_t from_align,
                                  bool is_volatile) {
  CallInfo call;
  call.kind = kind;
  call.arg_mem_only = call.is_intrinsic = true;
  call.writes_hidden = call.may_not_return = call.may_unwind = call.may_free = false;
  call.no_capture = 3;
  call.dst_align = std::countr_zero(to_align), call.src_align = std::countr_zero(from_align);
  append(Opcode::Call, l.void_type, 0,
         {to, from, size, integer(l.i1, is_volatile), f.getConst(Opcode::ConstPoison, l.ptr, 0)}, l.callId(call));
}

void FunctionLowering::setMemory(OpId to, OpId byte, OpId size, uint32_t align, bool is_volatile, OpId before) {
  CallInfo call;
  call.kind = Intrinsic::Memset;
  call.reads = call.writes_hidden = call.may_not_return = call.may_unwind = call.may_free = false;
  call.arg_mem_only = call.is_intrinsic = true;
  call.no_capture = 1;
  call.dst_align = std::countr_zero(align);
  const std::initializer_list<OpId> operands = {to, byte, size, integer(l.i1, is_volatile),
                                                f.getConst(Opcode::ConstPoison, l.ptr, 0)};
  if (before == OpId::None)
    append(Opcode::Call, l.void_type, 0, operands, l.callId(call));
  else
    f.insert(before, Opcode::Call, l.void_type, 0, operands, l.callId(call));
}

// Without the padding at the end, where a base can have something else.
uint64_t FunctionLowering::dataSizeOf(QualType type) const {
  if (l.options.is_cxx && type->isRecord())
    return type->record->is_empty ? 0 : type->record->data_size;
  return sizeOf(type);
}

// Returns how many bytes of `p` can be written without changing another object.
uint64_t FunctionLowering::writableSizeOf(const Place &p) const {
  return p.is_whole_object ? sizeOf(p.type) : dataSizeOf(p.type);
}

void FunctionLowering::copyObject(const Place &to, const Place &from) {
  const uint64_t size = dataSizeOf(to.type);
  const bool is_volatile = to.is_volatile || from.is_volatile;
  if (to.type->isVector() && !is_volatile && vectorPartType(to.type)) {
    // SROA cannot tell from a memcpy that the slot holds vectors.
    const OpId dst = materialize(to.address), src = materialize(from.address);
    for (uint64_t offset = 0; offset < size; offset += 16)
      storeValue(loadValue(storedPartType(to.type), pointerOffset(src, offset), std::min(from.align, 16u)),
                 pointerOffset(dst, offset), std::min(to.align, 16u));
    return;
  }
  if (size == 8 && l.hasPointerAt(to.type, 0))
    storeValue(loadValue(l.ptr, materialize(from.address), from.align, is_volatile), materialize(to.address), to.align,
               is_volatile);
  else if (size)
    copyMemory(materialize(to.address), materialize(from.address), size, to.align, from.align, is_volatile);
}

//===----------------------------------------------------------------------===//
// Bit-fields
//===----------------------------------------------------------------------===//

OpId FunctionLowering::loadBitField(const Place &p) {
  const Field &field = *p.bit_field;
  const unsigned width = field.bit_width, bits = registerWidthOf(p.type);
  const bool is_signed = isSigned(p.type);
  const TypeId type = l.valueType(p.type);
  if (width > 64)
    return fail("bit-field of more than 64 bits", type);
  OpId v;
  unsigned unit_bits;
  if (std::has_single_bit(field.unit_size)) {
    unit_bits = 8 * field.unit_size;
    const TypeId unit = l.integerType(unit_bits);
    const unsigned shift = field.bit_offset - 8 * field.unit_offset;
    v = loadValue(unit, pointerOffset(p.address.base, p.address.offset + field.unit_offset),
                  part(p, p.type, field.unit_offset).align, p.is_volatile);
    if (is_signed) {
      v = arithmetic(Opcode::Shl, v, integer(unit, unit_bits - width - shift));
      v = arithmetic(Opcode::AShr, v, integer(unit, unit_bits - width));
    } else {
      v = arithmetic(Opcode::LShr, v, integer(unit, shift));
      if (shift + width != unit_bits)
        v = arithmetic(Opcode::And, v, integer(unit, maskOf(width)));
    }
  } else {
    // Byte by byte: no larger access fits.
    unit_bits = 64;
    v = longInteger(0);
    for (uint64_t at = field.bit_offset / 8; 8 * at < field.bit_offset + width; ++at) {
      OpId byte = append(Opcode::ZExt, l.i64, 0,
                         {loadValue(l.i8, pointerOffset(p.address.base, p.address.offset + at), 1, p.is_volatile)});
      const int64_t shift = int64_t(8 * at) - int64_t(field.bit_offset);
      byte = arithmetic(shift < 0 ? Opcode::LShr : Opcode::Shl, byte, longInteger(std::abs(shift)));
      v = f[v].opc == Opcode::ConstInt ? byte : arithmetic(Opcode::Or, v, byte);
    }
    v = arithmetic(Opcode::Shl, v, longInteger(64 - width));
    v = arithmetic(is_signed ? Opcode::AShr : Opcode::LShr, v, longInteger(64 - width));
  }
  if (bits == unit_bits)
    return v;
  return append(bits < unit_bits ? Opcode::Trunc : is_signed ? Opcode::SExt : Opcode::ZExt, type, 0, {v});
}

OpId FunctionLowering::storeBitField(const Place &p, OpId v) {
  const Field &field = *p.bit_field;
  const unsigned width = field.bit_width, bits = registerWidthOf(p.type);
  if (width > 64)
    return fail("bit-field of more than 64 bits", l.valueType(p.type));
  auto resize = [&](OpId x, unsigned from, unsigned to) {
    return from == to ? x : append(to < from ? Opcode::Trunc : Opcode::ZExt, l.integerType(to), 0, {x});
  };
  if (std::has_single_bit(field.unit_size)) {
    const unsigned unit_bits = 8 * field.unit_size, shift = field.bit_offset - 8 * field.unit_offset;
    const TypeId unit = l.integerType(unit_bits);
    OpId address = pointerOffset(p.address.base, p.address.offset + field.unit_offset);
    const uint32_t align = part(p, p.type, field.unit_offset).align;
    OpId x = resize(v, bits, unit_bits);
    if (width != unit_bits) {
      x = arithmetic(Opcode::And, x, integer(unit, maskOf(width)));
      x = arithmetic(Opcode::Shl, x, integer(unit, shift));
      OpId old = loadValue(unit, address, align, p.is_volatile);
      old = arithmetic(Opcode::And, old, integer(unit, ~(maskOf(width) << shift)));
      x = append(Opcode::Or, unit, 0, {old, x});
    }
    storeValue(x, address, align, p.is_volatile);
  } else {
    OpId x = resize(v, bits, 64);
    for (uint64_t at = field.bit_offset / 8; 8 * at < field.bit_offset + width; ++at) {
      const int64_t shift = int64_t(8 * at) - int64_t(field.bit_offset);
      const uint64_t mask = (shift < 0 ? maskOf(width) << -shift : maskOf(width) >> shift) & 0xff;
      OpId byte = arithmetic(shift < 0 ? Opcode::Shl : Opcode::LShr, x, longInteger(std::abs(shift)));
      byte = resize(byte, 64, 8);
      OpId address = pointerOffset(p.address.base, p.address.offset + at);
      if (mask != 0xff) {
        OpId old = loadValue(l.i8, address, 1, p.is_volatile);
        byte = append(
            Opcode::Or, l.i8, 0,
            {arithmetic(Opcode::And, old, integer(l.i8, ~mask)), arithmetic(Opcode::And, byte, integer(l.i8, mask))});
      }
      storeValue(byte, address, 1, p.is_volatile);
    }
  }
  if (width == bits)
    return v;
  const TypeId type = l.valueType(p.type);
  if (!isSigned(p.type))
    return arithmetic(Opcode::And, v, integer(type, maskOf(width)));
  v = arithmetic(Opcode::Shl, v, integer(type, bits - width));
  return arithmetic(Opcode::AShr, v, integer(type, bits - width));
}

//===----------------------------------------------------------------------===//
// Other operations
//===----------------------------------------------------------------------===//

// `has_effect`: it stays although nothing uses the result.
OpId FunctionLowering::intrinsic(Intrinsic kind, TypeId type, std::vector<OpId> args, bool has_effect,
                                 AtomicInfo atomic, uint32_t assembly) {
  if (body.is_strict_fp && kind >= Intrinsic::MinNum && kind <= Intrinsic::FPow)
    return fail("#pragma STDC FENV_ACCESS with this operation", type);
  CallInfo call;
  call.kind = kind;
  call.is_intrinsic = true;
  call.speculatable = !has_effect;
  call.reads = call.writes = call.writes_hidden = call.may_free = has_effect;
  call.may_not_return = call.may_unwind = false;
  call.atomic = atomic;
  call.assembly = assembly;
  // __builtin_return_address() and __builtin_frame_address() can be inlined, as in clang and GCC: they are then those
  // of the caller.
  call.is_pinned = kind == Intrinsic::VaStart;
  if (kind == Intrinsic::ObjectSize)
    call.no_capture = 1;
  // FPSR.QC is memory that loads cannot reach.
  if (kind == Intrinsic::NeonInstruction && f.constBits(args[0]) >> 33 & 1)
    call.writes_hidden = true, call.speculatable = false;
  if (kind == Intrinsic::NeonLoad || kind == Intrinsic::NeonStore) {
    (kind == Intrinsic::NeonLoad ? call.reads : call.writes) = true;
    call.arg_mem_only = true, call.speculatable = false;
    call.no_capture = 1 << 1;
  }
  args.push_back(f.getConst(Opcode::ConstPoison, l.ptr, 0));
  return append(Opcode::Call, type, 0, args, l.callId(call));
}

OpId FunctionLowering::bitCast(OpId v, TypeId to) {
  const TypeId from = f[v].type;
  if (from == to)
    return v;
  const TypeInfo a = m.types[from], b = m.types[to];
  auto is_simple = [](const TypeInfo &t) { return t.kind == IK::Int || t.kind == IK::Float; };
  if (is_simple(a) && is_simple(b))
    return append(Opcode::BitCast, to, 0, {v});
  if (a.kind == IK::Ptr || b.kind == IK::Ptr)
    return append(a.kind == IK::Ptr ? Opcode::PtrToInt : Opcode::IntToPtr, to, 0, {v});
  // Vectors are in memory anyway.
  const uint32_t align = std::min<uint64_t>(16, std::bit_ceil(std::max(a.size, b.size)));
  OpId slot = newSlot(m.getBytesType(std::max(a.size, b.size)), align);
  storeValue(v, slot, align);
  return loadValue(to, slot, align);
}

OpId FunctionLowering::extract(OpId aggregate, uint32_t i, TypeId type) {
  return append(Opcode::ExtractValue, type, 1, {aggregate}, f.addWords({&i, 1}));
}

OpId FunctionLowering::structOf(TypeId type, std::span<const OpId> fields) {
  OpId v = f.getConst(Opcode::ConstPoison, type, 0);
  for (uint32_t i = 0; i != fields.size(); ++i)
    v = append(Opcode::InsertValue, type, 1, {v, fields[i]}, f.addWords({&i, 1}));
  return v;
}
