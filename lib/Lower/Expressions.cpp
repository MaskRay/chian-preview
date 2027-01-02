//===- Expressions.cpp - Values, objects and conditions -------------------===//
#include "Lower/FunctionLowering.h"

using namespace lamvil;
using namespace lamvil::hir;
using Int = unsigned __int128;
using HK = hir::TypeKind;

static Pred integerPredicate(NodeKind op, bool is_signed) {
  switch (op) {
  case NodeKind::Less:
    return is_signed ? Pred::SLT : Pred::ULT;
  case NodeKind::Greater:
    return is_signed ? Pred::SGT : Pred::UGT;
  case NodeKind::LessEqual:
    return is_signed ? Pred::SLE : Pred::ULE;
  case NodeKind::GreaterEqual:
    return is_signed ? Pred::SGE : Pred::UGE;
  case NodeKind::Equal:
    return Pred::EQ;
  default:
    return Pred::NE;
  }
}

static unsigned floatPredicate(NodeKind op) {
  switch (op) {
  case NodeKind::Less:
    return OLT;
  case NodeKind::Greater:
    return OGT;
  case NodeKind::LessEqual:
    return OLE;
  case NodeKind::GreaterEqual:
    return OGE;
  case NodeKind::Equal:
    return OEQ;
  default:
    return UNE;
  }
}

static bool isComparison(NodeKind op) { return op >= NodeKind::Less && op <= NodeKind::NotEqual; }

//===----------------------------------------------------------------------===//
// Control flow in expressions
//===----------------------------------------------------------------------===//

const FunctionLowering::OpaqueValue &FunctionLowering::opaque(NodeId n) {
  size_t i = opaque_values.size();
  while (opaque_values[--i].node != n)
    ;
  return opaque_values[i];
}

template <class Fn> ComplexValue FunctionLowering::select(const Node &n, Fn fn) {
  const LabelId if_true = newLabel(), if_false = newLabel(), end = newLabel();
  NodeId arms[] = {n.b, n.c};
  requireBlock();
  const BlockId before = block, outer_conditional = conditional_block;
  const size_t num_opaque = opaque_values.size();
  if (n.is(NodeKind::ConditionalOrValue)) {
    ComplexValue v = value(n.a);
    opaque_values.push_back({n.d, v});
    OpId c = isNotZero(v.real, body[n.a].type->isComplex() ? body[n.a].type.element() : body[n.a].type);
    if (v.imaginary != OpId::None)
      c = append(Opcode::Or, l.i1, 0, {c, isNotZero(v.imaginary, body[n.a].type.element())});
    branch(c, if_true, if_false);
    arms[0] = n.c, arms[1] = n.b;
  } else {
    branchOn(n.a, if_true, if_false);
  }
  if (conditional_block == BlockId::None)
    conditional_block = before;
  OwnedVec<Incoming> real, imaginary;
  for (unsigned i = 0; i != 2; ++i) {
    place(i ? if_false : if_true);
    if (block == BlockId::None)
      continue;
    if (body[arms[i]].type->isVoid() && !n.type->isVoid()) {
      discard(arms[i]); // throw
      requireBlock();
      unreachable();
      continue;
    }
    ComplexValue v = fn(arms[i]);
    requireBlock();
    if (v.real != OpId::None)
      real.push({OpId::None, block, v.real});
    if (v.imaginary != OpId::None)
      imaginary.push({OpId::None, block, v.imaginary});
    branch(end);
  }
  opaque_values.resize(num_opaque);
  conditional_block = outer_conditional;
  place(end);
  requireBlock();
  ComplexValue result;
  if (!real.empty())
    result.real = phi(f[real[0].value].type, {real.begin(), real.size()});
  else if (n.isLValue() || n.type->isVector() ||
           (n.type->isScalar() && !(n.type->isMemberPointer() && n.type.element()->isFunction())))
    // Every arm that is reached throws. Pointers to member functions are in memory, vectors are addresses.
    result.real = poison(
        n.isLValue() || n.type->isVector() ? l.ptr : l.valueType(n.type->isComplex() ? n.type.element() : n.type));
  if (real.empty() && n.type->isComplex())
    result.imaginary = result.real;
  if (!imaginary.empty())
    result.imaginary = phi(f[imaginary[0].value].type, {imaginary.begin(), imaginary.size()});
  return result;
}

template <class Fn> void FunctionLowering::statementExpression(const Node &n, Fn fn) {
  const BlockId outer_conditional = std::exchange(conditional_block, BlockId::None);
  const uint32_t count = cleanups.size(), outer_before = std::exchange(num_before_expression, ~0u);
  open_expressions.push_back({uint32_t(body[n.a].a), count, std::min(outer_before, count)});
  const auto outer = enterBlock(body[n.a]);
  requireBlock();
  if (n.b != NodeId::None)
    fn(n.b);
  leaveBlock(outer);
  requireBlock();
  open_expressions.pop_back();
  num_before_expression = outer_before;
  conditional_block = outer_conditional;
}

OpId FunctionLowering::isNotZero(OpId v, QualType type) {
  if (type->isBool())
    return f[v].type == l.i1 ? v : compare(Pred::NE, v, integer(f[v].type, 0));
  if (type->isFloat())
    return compareFloat(UNE, v, constant(0, type));
  if (type->isPointerLike())
    return compare(Pred::NE, v, f.getConst(Opcode::ConstNull, l.ptr, 0));
  if (type->isMemberPointer())
    return compare(Pred::NE, v, longInteger(-1));
  return compare(Pred::NE, v, integer(f[v].type, 0));
}

OpId FunctionLowering::condition(NodeId id) {
  const AtNode at(*this, body[id].loc);
  const Node &n = body[id];
  if (isComparison(n.kind))
    return comparison(n);
  switch (n.kind) {
  case NodeKind::IntConst:
    // A null pointer to a data member is -1.
    if (n.type->isMemberPointer())
      break;
    return integer(l.i1, n.int_value != 0);
  case NodeKind::LogicalNot:
    return arithmetic(Opcode::Xor, condition(n.a), integer(l.i1, 1));
  case NodeKind::LogicalAnd:
  case NodeKind::LogicalOr: {
    // The value where the first operand decides is known.
    const bool is_or = n.is(NodeKind::LogicalOr);
    const LabelId second = newLabel(), end = newLabel();
    OwnedVec<Incoming> values;
    const BlockId before = block, outer_conditional = conditional_block;
    OpId a = condition(n.a);
    if (f[a].opc == Opcode::ConstInt)
      return bool(f.constBits(a)) == is_or ? a : condition(n.b);
    values.push({OpId::None, block, integer(l.i1, is_or)});
    branch(a, is_or ? end : second, is_or ? second : end);
    place(second);
    if (outer_conditional == BlockId::None)
      conditional_block = before;
    OpId b = condition(n.b);
    conditional_block = outer_conditional;
    values.push({OpId::None, block, b});
    branch(end);
    place(end);
    return phi(l.i1, {values.begin(), values.size()});
  }
  case NodeKind::Cast:
    // From a comparison.
    if (n.type->isInteger() && !n.type->isBool() && body[n.a].type->isInteger() &&
        widthOf(n.type) >= widthOf(body[n.a].type))
      return condition(n.a);
    break;
  case NodeKind::FullExpr: {
    OpId v;
    fullExpression(n, [&](NodeId e) { v = condition(e); });
    return v;
  }
  default:
    break;
  }
  if (isMethodPointer(n.type)) {
    const Place p = aggregate(id);
    OpId target = loadValue(l.i64, materialize(p.address), 8);
    if (m.target.isMacOS()) // The first virtual function has offset 0.
      target = arithmetic(
          Opcode::Or, target,
          arithmetic(Opcode::And, loadValue(l.i64, materialize(part(p, p.type, 8).address), 8), longInteger(1)));
    return compare(Pred::NE, target, longInteger(0));
  }
  if (n.type->isComplex()) {
    ComplexValue v = complex(id);
    OpId a = isNotZero(v.real, n.type.element()), b = isNotZero(v.imaginary, n.type.element());
    return append(Opcode::Or, l.i1, 0, {a, b});
  }
  return isNotZero(scalar(id), n.type);
}

void FunctionLowering::branchOn(NodeId id, LabelId if_true, LabelId if_false, Likelihood likelihood) {
  const AtNode at(*this, body[id].loc);
  const Node &n = body[id];
  switch (n.kind) {
  case NodeKind::LogicalNot:
    return branchOn(n.a, if_false, if_true, opposite(likelihood));
  case NodeKind::LogicalAnd:
  case NodeKind::LogicalOr: {
    const LabelId second = newLabel();
    const BlockId before = block, outer_conditional = conditional_block;
    // If "a && b" is likely, so are a and b. If it is unlikely, nothing is known about a.
    const bool is_and = n.is(NodeKind::LogicalAnd);
    const Likelihood first =
        likelihood == (is_and ? Likelihood::Likely : Likelihood::Unlikely) ? likelihood : Likelihood::Unknown;
    is_and ? branchOn(n.a, second, if_false, first) : branchOn(n.a, if_true, second, first);
    place(second);
    if (outer_conditional == BlockId::None)
      conditional_block = before;
    if (block != BlockId::None)
      branchOn(n.b, if_true, if_false, likelihood);
    conditional_block = outer_conditional;
    return;
  }
  case NodeKind::Comma:
    discard(n.a);
    requireBlock();
    return branchOn(n.b, if_true, if_false, likelihood);
  default:
    return branch(condition(id), if_true, if_false, likelihood);
  }
}

//===----------------------------------------------------------------------===//
// Conversions
//===----------------------------------------------------------------------===//

OpId FunctionLowering::cast(OpId v, QualType from, QualType to) {
  if (from->kind == HK::Atomic)
    from = from.element();
  if (to->isBool())
    return from->isBool() ? v : isNotZero(v, from);
  const TypeId type = l.valueType(to);
  if (from->kind != to->kind && from->kind == HK::Float16) {
    v = widen(v);
    if (to->kind == HK::Float)
      return v;
    return append(to->isFloat() ? Opcode::FPExt : isSigned(to) ? Opcode::FPToSI : Opcode::FPToUI, type, 0, {v});
  }
  if (to->kind == HK::Float16 && from->isInteger())
    return append(Opcode::FPTrunc, type, 0, {append(isSigned(from) ? Opcode::SIToFP : Opcode::UIToFP, l.f32, 0, {v})});
  if (from->isMemberPointer() && to->isMemberPointer())
    return v;
  if (from->isPointerLike()) {
    if (to->isPointerLike())
      return v;
    v = append(Opcode::PtrToInt, l.i64, 0, {v});
    if (registerWidthOf(to) != 64)
      v = append(registerWidthOf(to) < 64 ? Opcode::Trunc : Opcode::ZExt, type, 0, {v});
    return extend(v, to);
  }
  if (from->isInteger()) {
    const unsigned width = registerWidthOf(from);
    const bool is_signed = isSigned(from);
    if (to->isFloat())
      return append(is_signed ? Opcode::SIToFP : Opcode::UIToFP, type, 0, {v});
    const unsigned to_width = to->isPointerLike() ? 64 : registerWidthOf(to);
    if (f[v].opc == Opcode::ConstInt && to_width <= 64) {
      const uint64_t bits = f.constBits(v);
      v = integer(l.integerType(to_width), is_signed ? uint64_t(int64_t(bits << (64 - width)) >> (64 - width)) : bits);
    } else if (width != to_width) {
      v = append(to_width < width ? Opcode::Trunc
                 : is_signed      ? Opcode::SExt
                                  : Opcode::ZExt,
                 l.integerType(to_width), 0, {v});
    }
    return to->isPointerLike() ? append(Opcode::IntToPtr, l.ptr, 0, {v}) : extend(v, to);
  }
  if (!from->isFloat())
    return fail("conversion of a value", type);
  if (!to->isFloat())
    return append(isSigned(to) ? Opcode::FPToSI : Opcode::FPToUI, type, 0, {v});
  if (from->kind == to->kind || type == f[v].type) // long double may be double.
    return v;
  return append(to->kind > from->kind ? Opcode::FPExt : Opcode::FPTrunc, type, 0, {v});
}

ComplexValue FunctionLowering::castComplex(ComplexValue v, QualType from, QualType to) {
  return {cast(v.real, from.element(), to.element()), cast(v.imaginary, from.element(), to.element())};
}

//===----------------------------------------------------------------------===//
// Operators
//===----------------------------------------------------------------------===//

static uint32_t numUses(const Func &f, OpId v) {
  uint32_t n = 0;
  for ([[maybe_unused]] UseRef u : f.uses(v))
    ++n;
  return n;
}

// The factors of `v`, if it is the product of vectors and nothing else uses it: an assignment does, and rounds it.
const FunctionLowering::VectorProduct *FunctionLowering::unusedProduct(OpId v) const {
  const auto it = vector_products.find(uint32_t(v));
  return it != vector_products.end() && numUses(f, v) == it->second.num_uses ? &it->second : nullptr;
}

OpId FunctionLowering::negate(OpId v, QualType type) {
  if (type->isVector()) {
    const VectorProduct *const product = unusedProduct(v);
    // The map moves it when it gets the new one.
    VectorProduct negated = product ? *product : VectorProduct();
    const auto part = vectorPartType(type);
    const OpId r =
        part ? makeVectorOfParts(type,
                                 [&](uint64_t offset) {
                                   const OpId x = vectorPart(v, type, offset);
                                   if (type.element()->isFloat())
                                     return append(Opcode::FNeg, *part, 0, {x});
                                   return append(Opcode::Sub, *part, 0, {f.getConst(Opcode::ConstSplat, *part, 0), x});
                                 })
             : makeVector(type, [&](uint64_t i) { return negate(vectorElement(v, type, i), type.element()); });
    if (product) {
      negated.is_negated ^= true, negated.num_uses = numUses(f, r);
      vector_products[uint32_t(r)] = std::move(negated);
    }
    return r;
  }
  if (type->kind == HK::Float16)
    return append(Opcode::FPTrunc, l.f16, 0, {append(Opcode::FNeg, l.f32, 0, {widen(v)})});
  if (type->isFloat())
    return append(Opcode::FNeg, f[v].type, 0, {v});
  const OpId zero = integer(f[v].type, 0);
  return extend(isSigned(type) && widthOf(type) >= 32 ? signedArithmetic(Opcode::Sub, zero, v, type)
                                                      : arithmetic(Opcode::Sub, zero, v),
                type);
}

// a + b or a - b with one rounding if one of them is a product that has no use yet, which is one of the same
// expression. None otherwise.
OpId FunctionLowering::multiplyAdd(OpId a, OpId b, bool is_sub) {
  for (const bool is_second : {false, true}) {
    OpId product = is_second ? b : a, other = is_second ? a : b;
    bool is_negative = is_sub && is_second;
    if (f.hasUses(product))
      continue;
    const OpId neg = f[product].opc == Opcode::FNeg ? product : OpId::None;
    if (neg != OpId::None)
      product = f.operand(neg, 0), is_negative = !is_negative;
    if (f[product].opc != Opcode::FMul || (neg != OpId::None && !f.hasOneUse(product)))
      continue;
    const TypeId type = f[product].type;
    OpId x = f.operand(product, 0);
    const OpId y = f.operand(product, 1);
    if (neg != OpId::None)
      f.erase(neg);
    f.erase(product);
    if (is_negative)
      x = append(Opcode::FNeg, type, 0, {x});
    if (is_sub && !is_second)
      other = append(Opcode::FNeg, type, 0, {other});
    return intrinsic(Intrinsic::FMulAdd, type, {x, y, other});
  }
  return OpId::None;
}

// `a` * `b`. A sum with the product can still become a fused operation.
OpId FunctionLowering::vectorMultiply(OpId a, OpId b, QualType type) {
  std::vector<std::pair<OpId, OpId>> factors;
  auto multiply = [&](OpId x, OpId y) {
    factors.push_back({x, y});
    return append(Opcode::FMul, f[x].type, 0, {x, y});
  };
  const OpId product =
      vectorPartType(type)
          ? makeVectorOfParts(type,
                              [&](uint64_t i) { return multiply(vectorPart(a, type, i), vectorPart(b, type, i)); })
          : makeVector(type,
                       [&](uint64_t i) { return multiply(vectorElement(a, type, i), vectorElement(b, type, i)); });
  vector_products[uint32_t(product)] = {.factors = std::move(factors), .num_uses = numUses(f, product)};
  return product;
}

// The same as multiplyAdd() for vectors, whose products are in memory.
OpId FunctionLowering::vectorMultiplyAdd(OpId a, OpId b, QualType type, bool is_sub) {
  for (const bool is_second : {false, true}) {
    const VectorProduct *const product = unusedProduct(is_second ? b : a);
    if (!product)
      continue;
    const OpId other = is_second ? a : b;
    const bool has_parts = bool(vectorPartType(type));
    size_t i = 0;
    auto add = [&](uint64_t at) {
      auto [x, y] = product->factors[i++];
      OpId z = has_parts ? vectorPart(other, type, at) : vectorElement(other, type, at);
      if (product->is_negated != (is_sub && is_second))
        x = append(Opcode::FNeg, f[x].type, 0, {x});
      if (is_sub && !is_second)
        z = append(Opcode::FNeg, f[z].type, 0, {z});
      return intrinsic(Intrinsic::FMulAdd, f[x].type, {x, y, z});
    };
    return has_parts ? makeVectorOfParts(type, add) : makeVector(type, add);
  }
  return OpId::None;
}

static Opcode operatorOpcode(NodeKind op, QualType type) {
  const bool is_float = type->isFloat(), is_signed = isSigned(type);
  switch (op) {
  case NodeKind::Add:
    return is_float ? Opcode::FAdd : Opcode::Add;
  case NodeKind::Sub:
    return is_float ? Opcode::FSub : Opcode::Sub;
  case NodeKind::Mul:
    return is_float ? Opcode::FMul : Opcode::Mul;
  case NodeKind::Div:
    return is_float ? Opcode::FDiv : is_signed ? Opcode::SDiv : Opcode::UDiv;
  case NodeKind::Rem:
    return is_signed ? Opcode::SRem : Opcode::URem;
  case NodeKind::Shl:
    return Opcode::Shl;
  case NodeKind::Shr:
    return is_signed ? Opcode::AShr : Opcode::LShr;
  case NodeKind::And:
    return Opcode::And;
  case NodeKind::Xor:
    return Opcode::Xor;
  default:
    return Opcode::Or;
  }
}

// Whether a product of `type` and a sum with it may become one instruction.
bool FunctionLowering::canFuse(QualType type) const {
  return l.contracts && l.hasFMA() &&
         (type->kind == HK::Float || type->kind == HK::Double || type->kind == HK::LongDouble) && sizeOf(type) <= 8;
}

// Opcode::Add, Sub or Mul of operands of the signed `type`, whose overflow is undefined, wraps or traps.
OpId FunctionLowering::signedArithmetic(Opcode opc, OpId a, OpId b, QualType type) {
  if (!l.options.trapv)
    return arithmetic(opc, a, b, l.options.wrapv ? 0 : NSW);
  if (type->isBitInt())
    return fail("-ftrapv with a _BitInt", f[a].type);
  const TypeId int_type = f[a].type;
  OpId result, overflow;
  if (opc == Opcode::Mul && widthOf(type) == 128) {
    result = arithmetic(opc, a, b);
    overflow = productOverflow(a, b, int_type, true);
  } else {
    const Intrinsic kind = opc == Opcode::Add   ? Intrinsic::SAddOverflow
                           : opc == Opcode::Sub ? Intrinsic::SSubOverflow
                                                : Intrinsic::SMulOverflow;
    const OpId both = intrinsic(kind, l.pairType(int_type, l.i1), {a, b});
    result = extract(both, 0, int_type), overflow = extract(both, 1, l.i1);
  }
  const LabelId traps = newLabel(), next = newLabel();
  branch(overflow, traps, next, Likelihood::Unlikely);
  place(traps);
  intrinsic(Intrinsic::Trap, l.void_type, {}, true);
  unreachable();
  place(next);
  return result;
}

// `a`, `b`: of the type, except for the count of a shift.
OpId FunctionLowering::binary(NodeKind op, OpId a, OpId b, QualType type, bool can_wrap) {
  if (type->isVector()) {
    if (canFuse(type.element())) {
      if (op == NodeKind::Mul)
        return vectorMultiply(a, b, type);
      if (op == NodeKind::Add || op == NodeKind::Sub)
        if (const OpId sum = vectorMultiplyAdd(a, b, type, op == NodeKind::Sub); sum != OpId::None)
          return sum;
    }
    const bool is_quotient = op == NodeKind::Rem || (op == NodeKind::Div && !type.element()->isFloat());
    if (const auto part = vectorPartType(type); part && !is_quotient)
      return makeVectorOfParts(type, [&](uint64_t offset) {
        const OpId x = vectorPart(a, type, offset), y = vectorPart(b, type, offset);
        return append(operatorOpcode(op, type.element()), *part, 0, {x, y});
      });
    return makeVector(type, [&](uint64_t i) {
      return binary(op, vectorElement(a, type, i), vectorElement(b, type, i), type.element(), true);
    });
  }
  if (type->isFloat()) {
    const Opcode opc = operatorOpcode(op, type);
    if (type->kind == HK::Float16)
      return append(Opcode::FPTrunc, l.f16, 0, {append(opc, l.f32, 0, {widen(a), widen(b)})});
    if (canFuse(type) && (opc == Opcode::FAdd || opc == Opcode::FSub))
      if (const OpId sum = multiplyAdd(a, b, opc == Opcode::FSub); sum != OpId::None)
        return sum;
    return append(opc, f[a].type, 0, {a, b});
  }
  const Opcode opc = operatorOpcode(op, type);
  switch (op) {
  case NodeKind::Add:
  case NodeKind::Sub:
  case NodeKind::Mul:
    return extend(isSigned(type) && !can_wrap ? signedArithmetic(opc, a, b, type) : arithmetic(opc, a, b), type);
  case NodeKind::Div:
  case NodeKind::Rem:
    return append(opc, f[a].type, 0, {a, b});
  case NodeKind::Shl:
  case NodeKind::Shr:
    if (f[b].opc == Opcode::ConstInt) {
      // Undefined, but it must not become a shift that the IR does not have.
      const uint64_t count = f.constBits(b), width = registerWidthOf(type);
      b = integer(f[a].type, count & (width - 1));
    } else if (f[b].type != f[a].type) {
      b = append(m.types[f[b].type].size > m.types[f[a].type].size ? Opcode::Trunc : Opcode::ZExt, f[a].type, 0, {b});
    }
    [[fallthrough]];
  default:
    return extend(arithmetic(opc, a, b), type);
  }
}

OpId FunctionLowering::binary(const Node &n) {
  OpId a = scalar(n.a), b = scalar(n.b);
  return binary(n.kind, a, b, n.type);
}

OpId FunctionLowering::comparison(const Node &n) {
  const QualType type = body[n.a].type;
  if (isMethodPointer(type)) {
    // The adjustments of null pointers do not matter.
    const Place a = aggregate(n.a), b = aggregate(n.b);
    auto word = [&](const Place &p, unsigned at) {
      return loadValue(l.i64, materialize(part(p, p.type, at).address), 8);
    };
    OpId x = word(a, 0), adjustment = word(a, 8), other = word(b, 8), zero = x;
    if (m.target.isMacOS())
      zero =
          arithmetic(Opcode::Or, x, arithmetic(Opcode::And, arithmetic(Opcode::Or, adjustment, other), longInteger(1)));
    OpId is_same = compare(Pred::EQ, adjustment, other);
    is_same = append(Opcode::Or, l.i1, 0, {compare(Pred::EQ, zero, longInteger(0)), is_same});
    is_same = append(Opcode::And, l.i1, 0, {compare(Pred::EQ, x, word(b, 0)), is_same});
    return n.is(NodeKind::Equal) ? is_same : arithmetic(Opcode::Xor, is_same, integer(l.i1, 1));
  }
  if (type->isComplex() || body[n.b].type->isComplex()) {
    const QualType element = type->isComplex() ? type.element() : type;
    ComplexValue a = complexOrReal(n.a), b = complexOrReal(n.b);
    const bool is_equal = n.is(NodeKind::Equal);
    auto compare_parts = [&](OpId x, OpId y) {
      if (x == OpId::None || y == OpId::None)
        (x == OpId::None ? x : y) = constant(0, element);
      return element->isFloat() ? compareFloat(is_equal ? OEQ : UNE, x, y)
                                : compare(is_equal ? Pred::EQ : Pred::NE, x, y);
    };
    OpId real = compare_parts(a.real, b.real), imaginary = compare_parts(a.imaginary, b.imaginary);
    return append(is_equal ? Opcode::And : Opcode::Or, l.i1, 0, {real, imaginary});
  }
  OpId a = scalar(n.a), b = scalar(n.b);
  if (type->isFloat())
    return compareFloat(floatPredicate(n.kind), a, b, (n.kind < NodeKind::Equal) != bool(n.extra));
  return compare(integerPredicate(n.kind, type->isInteger() && isSigned(type)), a, b);
}

OpId FunctionLowering::compareFloatVectors(unsigned predicate, OpId a, OpId b, QualType type) {
  const uint64_t size = sizeOf(type.element());
  const TypeId integer_type = l.integerType(8 * size);
  if (const auto part = vectorPartType(type))
    return makeVectorOfParts(type, [&](uint64_t offset) {
      const OpId x = vectorPart(a, type, offset), y = vectorPart(b, type, offset);
      const OpId c = append(Opcode::FCmp, l.maskType(16 / size), predicate << PredShift, {x, y});
      const OpId mask = append(Opcode::SExt, l.vectorType(integer_type, 16 / size), 0, {c});
      return append(Opcode::BitCast, *part, 0, {mask});
    });
  return makeVector(type, [&](uint64_t i) {
    const OpId c = compareFloat(predicate, vectorElement(a, type, i), vectorElement(b, type, i));
    return bitCast(append(Opcode::SExt, integer_type, 0, {c}), l.valueType(type.element()));
  });
}

// All bits of an element of the result are 1 if it is true.
OpId FunctionLowering::vectorComparison(const Node &n) {
  const OpId a = scalar(n.a), b = scalar(n.b);
  const QualType type = body[n.a].type, element = type.element();
  if (vectorPartType(type) && !n.type.element()->isBool())
    return makeVectorOfParts(n.type, [&](uint64_t offset) {
      const OpId x = vectorPart(a, type, offset), y = vectorPart(b, type, offset);
      const TypeId mask = l.maskType(16 / sizeOf(element));
      const OpId c =
          element->isFloat()
              ? append(Opcode::FCmp, mask, floatPredicate(n.kind) << PredShift, {x, y})
              : append(Opcode::ICmp, mask, predFlags(integerPredicate(n.kind, isSigned(element))), {x, y});
      return append(Opcode::SExt, *vectorPartType(n.type), 0, {c});
    });
  return makeVector(n.type, [&](uint64_t i) {
    const OpId x = vectorElement(a, type, i), y = vectorElement(b, type, i);
    const OpId c = element->isFloat() ? compareFloat(floatPredicate(n.kind), x, y)
                                      : compare(integerPredicate(n.kind, isSigned(element)), x, y);
    return n.type.element()->isBool() ? c : append(Opcode::SExt, l.valueType(n.type.element()), 0, {c});
  });
}

//===----------------------------------------------------------------------===//
// Complex numbers
//===----------------------------------------------------------------------===//

ComplexValue FunctionLowering::complexOrReal(NodeId n) {
  return body[n].type->isComplex() ? complex(n) : ComplexValue{scalar(n), OpId::None};
}

// __mulsc3 and its like, which know about infinities.
ComplexValue FunctionLowering::complexLibrary(std::string_view operation, ComplexValue a, ComplexValue b,
                                              QualType element) {
  if (element->kind == HK::Float16)
    return l.fail("complex _Float16"), a;
  const char suffix = element->kind == HK::Float ? 's' : element->kind == HK::LongDouble ? 'x' : 'd';
  const TypeId part = l.valueType(element);
  OpId zero = constant(0, element);
  for (ComplexValue *v : {&a, &b})
    if (v->imaginary == OpId::None)
      v->imaginary = zero;
  // x86-64 returns both floats in one register.
  const bool is_vector = suffix == 's' && !l.m.target.isAArch64();
  const TypeId type = is_vector ? l.vectorType(part, 2) : l.pairType(part, part);
  const OpId args[] = {a.real, a.imaginary, b.real, b.imaginary};
  OpId v = libraryCall("__" + std::string(operation) + suffix + "c3", type, args);
  if (is_vector)
    return {append(Opcode::ExtractElement, part, 0, {v, longInteger(0)}),
            append(Opcode::ExtractElement, part, 0, {v, longInteger(1)})};
  return {extract(v, 0, part), extract(v, 1, part)};
}

ComplexValue FunctionLowering::complexBinary(const Node &n) {
  ComplexValue a = complexOrReal(n.a), b = complexOrReal(n.b);
  const QualType element = n.type.element();
  auto op = [&](NodeKind kind, OpId x, OpId y) { return binary(kind, x, y, element); };
  const bool has_a = a.imaginary != OpId::None, has_b = b.imaginary != OpId::None;
  switch (n.kind) {
  case NodeKind::Add:
    return {op(NodeKind::Add, a.real, b.real), !has_a   ? b.imaginary
                                               : !has_b ? a.imaginary
                                                        : op(NodeKind::Add, a.imaginary, b.imaginary)};
  case NodeKind::Sub:
    return {op(NodeKind::Sub, a.real, b.real), !has_a   ? negate(b.imaginary, element)
                                               : !has_b ? a.imaginary
                                                        : op(NodeKind::Sub, a.imaginary, b.imaginary)};
  case NodeKind::Mul: {
    if (!has_a)
      std::swap(a, b);
    if (!has_a || !has_b) {
      OpId real = op(NodeKind::Mul, a.real, b.real);
      return {real, op(NodeKind::Mul, a.imaginary, b.real)};
    }
    OpId ac = op(NodeKind::Mul, a.real, b.real), bd = op(NodeKind::Mul, a.imaginary, b.imaginary);
    OpId ad = op(NodeKind::Mul, a.real, b.imaginary), bc = op(NodeKind::Mul, a.imaginary, b.real);
    ComplexValue v{op(NodeKind::Sub, ac, bd), op(NodeKind::Add, ad, bc)};
    if (!element->isFloat())
      return v;
    // Two NaNs may stand for an infinity.
    const LabelId both = newLabel(), library = newLabel(), end = newLabel();
    OwnedVec<Incoming> real, imaginary;
    auto add = [&](ComplexValue x) {
      real.push({OpId::None, block, x.real});
      imaginary.push({OpId::None, block, x.imaginary});
    };
    add(v);
    branch(compareFloat(UNO, v.real, v.real), both, end);
    place(both);
    add(v);
    branch(compareFloat(UNO, v.imaginary, v.imaginary), library, end);
    place(library);
    add(complexLibrary("mul", a, b, element));
    branch(end);
    place(end);
    v.real = phi(f[v.real].type, {real.begin(), real.size()});
    v.imaginary = phi(f[v.imaginary].type, {imaginary.begin(), imaginary.size()});
    return v;
  }
  default: {
    if (!has_b) {
      OpId real = op(NodeKind::Div, a.real, b.real);
      return {real, op(NodeKind::Div, a.imaginary, b.real)};
    }
    if (element->isFloat())
      return complexLibrary("div", a, b, element);
    if (!has_a)
      a.imaginary = constant(0, element);
    OpId square = op(NodeKind::Add, op(NodeKind::Mul, b.real, b.real), op(NodeKind::Mul, b.imaginary, b.imaginary));
    OpId real = op(NodeKind::Add, op(NodeKind::Mul, a.real, b.real), op(NodeKind::Mul, a.imaginary, b.imaginary));
    OpId imaginary = op(NodeKind::Sub, op(NodeKind::Mul, a.imaginary, b.real), op(NodeKind::Mul, a.real, b.imaginary));
    real = op(NodeKind::Div, real, square);
    return {real, op(NodeKind::Div, imaginary, square)};
  }
  }
}

ComplexValue FunctionLowering::complex(NodeId id) {
  const Node &n = body[id];
  switch (n.kind) {
  case NodeKind::Load:
    if (body[n.a].is(NodeKind::Assign) && !body[n.a].type.isVolatile())
      return assign(body[n.a]);
    return loadComplex(lvalue(n.a));
  case NodeKind::FullExpr: {
    ComplexValue v;
    fullExpression(n, [&](NodeId e) { v = complex(e); });
    return v;
  }
  case NodeKind::InitList: {
    const Place p = temporary(n.type);
    initializeList(p, n);
    return loadComplex(p);
  }
  case NodeKind::Member:
    return loadComplex(lvalue(id));
  case NodeKind::Opaque:
    return opaque(id).value;
  case NodeKind::MakeComplex: {
    OpId real = scalar(n.a);
    return {real, scalar(n.b)};
  }
  case NodeKind::Cast: {
    const QualType from = body[n.a].type;
    if (from->isComplex())
      return castComplex(complex(n.a), from, n.type);
    return {cast(scalar(n.a), from, n.type.element()), constant(0, n.type.element())};
  }
  case NodeKind::Neg: {
    ComplexValue v = complex(n.a);
    OpId real = negate(v.real, n.type.element());
    return {real, negate(v.imaginary, n.type.element())};
  }
  case NodeKind::Conj: {
    ComplexValue v = complex(n.a);
    return {v.real, negate(v.imaginary, n.type.element())};
  }
  case NodeKind::Mul:
  case NodeKind::Div:
  case NodeKind::Add:
  case NodeKind::Sub:
    return complexBinary(n);
  case NodeKind::Conditional:
  case NodeKind::ConditionalOrValue:
    return select(n, [&](NodeId arm) { return complex(arm); });
  case NodeKind::Await:
    return awaitComplex(n);
  case NodeKind::Comma:
    discard(n.a);
    requireBlock();
    return complex(n.b);
  case NodeKind::StatementExpr: {
    ComplexValue v;
    statementExpression(n, [&](NodeId result) { v = complex(result); });
    return v;
  }
  case NodeKind::Assign:
    return assign(n);
  case NodeKind::Update:
    return update(n);
  case NodeKind::Call:
    return loadComplex(callForObject(n, nullptr));
  case NodeKind::VAArg:
    return loadComplex({{vaArg(n), 0}, n.type, std::min(8u, alignOf(n.type))});
  case NodeKind::BuiltinCall:
    return loadComplex({{builtin(n), 0}, n.type, alignOf(n.type)});
  default:
    fail("complex expression");
    return {poison(l.valueType(n.type.element())), poison(l.valueType(n.type.element()))};
  }
}

//===----------------------------------------------------------------------===//
// Assignment
//===----------------------------------------------------------------------===//

ComplexValue FunctionLowering::value(NodeId n) {
  const AtNode at(*this, body[n].loc);
  return body[n].type->isComplex() ? complex(n) : ComplexValue{scalar(n), OpId::None};
}

ComplexValue FunctionLowering::assign(const Node &n, Place *object) {
  ComplexValue v = value(n.b);
  const Place to = lvalue(n.a);
  if (object)
    *object = to;
  if (n.type->isComplex())
    storeComplex(to, v);
  else if (to.bit_field)
    v.real = storeBitField(to, v.real);
  else
    store(to, v.real);
  return v;
}

ComplexValue FunctionLowering::update(const Node &n, Place *object) {
  const size_t num_opaque = opaque_values.size();
  if (n.b != NodeId::None)
    opaque_values.push_back({NodeId(uint32_t(n.d) + 1), value(n.b)});
  const Place p = lvalue(n.a);
  if (object)
    *object = p;
  ComplexValue result;
  if (p.isAtomic()) {
    result = atomicUpdate(n, p);
  } else {
    const bool is_complex = n.type->isComplex();
    ComplexValue old = is_complex ? loadComplex(p) : ComplexValue{load(p), OpId::None};
    opaque_values.push_back({n.d, old});
    ComplexValue v = value(n.c);
    if (is_complex)
      storeComplex(p, v);
    else if (p.bit_field)
      v.real = storeBitField(p, v.real);
    else
      store(p, v.real);
    result = n.flags & Node::Postfix ? old : v;
  }
  opaque_values.resize(num_opaque);
  return result;
}

// Tries until no other thread has changed the object in between. Returns the old value. `type`: an integer.
OpId FunctionLowering::atomicLoop(TypeId type, OpId address, const std::function<OpId(OpId)> &update) {
  OpId first = atomicLoad(type, address, 5);
  const LabelId loop = newLabel(), done = newLabel();
  BlockId before = block;
  branch(loop);
  place(loop, true);
  OpId seen = f.createPhi(type, 0, 2);
  f.append(block, seen);
  incoming.push({seen, before, first});
  const OpId v = update(seen);
  OpId is_equal;
  OpId now = compareExchange(address, seen, v, is_equal);
  incoming.push({seen, block, now});
  branch(is_equal, done, loop);
  place(done);
  return seen;
}

// Returns the old value and the new one.
std::pair<OpId, OpId> FunctionLowering::atomicLoop(QualType type, OpId address,
                                                   const std::function<OpId(OpId)> &update) {
  const TypeId bits = l.integerType(8 * sizeOf(type));
  OpId old, v;
  atomicLoop(bits, address, [&](OpId seen) {
    old = fromMemoryType(bitCast(seen, l.memoryType(type)), type);
    v = update(old);
    return bitCast(toMemoryType(v, type), bits);
  });
  return {old, v};
}

ComplexValue FunctionLowering::atomicUpdate(const Node &n, const Place &p) {
  const QualType type = p.type.element();
  if (type->isComplex()) {
    const OpId part = fail("atomic update of a complex number", l.memoryType(type.element()));
    return {part, part};
  }
  if (sizeOf(type) > (type->isInteger() && !type->isBitInt() ? 16 : 8) || p.bit_field)
    return {fail("atomic update of this type", l.memoryType(type)), OpId::None};
  const auto [old, v] = atomicLoop(type, materialize(p.address), [&](OpId value) {
    opaque_values.push_back({n.d, {value, OpId::None}});
    return scalar(n.c);
  });
  return {n.flags & Node::Postfix ? old : v, OpId::None};
}

//===----------------------------------------------------------------------===//
// Objects
//===----------------------------------------------------------------------===//

Address FunctionLowering::pointer(NodeId id) {
  const AtNode at(*this, body[id].loc);
  const Node &n = body[id];
  switch (n.kind) {
  case NodeKind::Decay:
  case NodeKind::AddressOf:
    if (body[n.a].type->isFunction() && body[n.a].is(NodeKind::DeclRef))
      return {entityAddress(*as<Entity>(body[n.a].decl)), 0};
    if (body[n.a].isLValue() || !body[n.a].type->isAggregate())
      return lvalue(n.a).address;
    return aggregate(n.a).address;
  case NodeKind::Cast:
    if (body[n.a].type->isPointer())
      return pointer(n.a);
    break;
  case NodeKind::PointerAdd: {
    // Of "1[p]" the index comes first.
    const bool is_index_first = n.extra && !body[n.b].is(NodeKind::IntConst);
    const OpId first = is_index_first ? scalar(n.b) : OpId();
    Address a = pointer(n.a);
    const QualType pointee = n.type.element();
    const uint64_t size = pointee->isVoid() || pointee->isFunction() ? 1 : sizeOf(pointee);
    const Node &index = body[n.b];
    if (index.is(NodeKind::IntConst))
      return {a.base, int64_t(uint64_t(a.offset) + uint64_t(index.int_value) * size)};
    OpId base = materialize(a), op = is_index_first ? first : scalar(n.b);
    if (!size)
      return {base, 0};
    uint32_t scale = size;
    if (size > INT32_MAX) {
      op = arithmetic(Opcode::Mul, op, longInteger(size));
      scale = 1;
    }
    return {append(Opcode::GEP, l.ptr, l.options.wrapv ? 0 : InBounds | NSW, {base, op}, scale), 0};
  }
  default:
    break;
  }
  return {scalar(id), 0};
}

Place FunctionLowering::lvalue(NodeId id) {
  const AtNode at(*this, body[id].loc);
  const Node &n = body[id];
  Place p;
  p.type = n.type;
  p.is_volatile = n.type.isVolatile();
  switch (n.kind) {
  case NodeKind::DeclRef: {
    if (n.decl->kind != DeclKind::Variable) {
      p.address.base = entityAddress(*as<Entity>(n.decl));
      return p;
    }
    const Variable &v = *as<Variable>(n.decl);
    p.address.base = v.is_local ? slotOf(v) : entityAddress(v);
    p.align = v.is_local && !isVariable(v.type) ? alignOfSlot(v)
              : isComplete(v.type)              ? std::max(alignOf(v.type), v.attrs.align)
                                                : 1;
    return p;
  }
  case NodeKind::String:
    p.address.base = symbolAddress(l.stringSymbol(body.strings[uint32_t(n.a)]));
    p.align = body.strings[uint32_t(n.a)].char_size;
    return p;
  case NodeKind::CompoundLiteral: {
    const Variable &v = *as<Variable>(n.decl);
    p.align = alignOfSlot(v);
    p.address.base = v.is_local ? slotOf(v) : entityAddress(v);
    p.is_whole_object = true;
    // A variable of a structured binding declaration.
    if (v.is_extended && v.is_local && v.name)
      recordVariable(v);
    if (v.is_temporary)
      initializeTemporary(n, p);
    else if (v.is_local)
      initialize(p, n.a);
    requireBlock();
    return p;
  }
  case NodeKind::Deref:
    p.address = pointer(n.a);
    p.may_alias = mayAlias(n.a);
    p.align = n.type->isFunction() || n.type->isVoid() || !isComplete(elementOf(n.type)) ? 1 : alignOf(n.type);
    p.align = std::min(p.align, alignOfMember(n.a));
    return p;
  case NodeKind::Member: {
    const Field &field = *as<Field>(n.decl);
    const Place record = body[n.a].isLValue() ? lvalue(n.a) : aggregate(n.a);
    if (record.isAtomic())
      l.fail("member of an atomic record");
    if (!field.is_bit_field)
      return part(record, n.type, field.offset);
    p = record;
    p.type = n.type;
    p.is_volatile |= n.type.isVolatile();
    p.bit_field = &field;
    return p;
  }
  case NodeKind::Real:
  case NodeKind::Imag:
    return part(lvalue(n.a), n.type, n.is(NodeKind::Imag) ? sizeOf(n.type) : 0);
  case NodeKind::Element: {
    p = lvalue(n.a);
    const uint64_t size = sizeOf(n.type);
    if (body[n.b].is(NodeKind::IntConst))
      return part(p, n.type, (uint64_t(body[n.b].int_value) % p.type->count) * size);
    OpId base = materialize(p.address);
    p.address = {append(Opcode::GEP, l.ptr, 0, {base, scalar(n.b)}, size), 0};
    p.may_alias |= p.type->isVector() || hasMayAlias(p.type);
    p.outer = nullptr;
    p.type = n.type;
    p.align = std::min<uint64_t>(p.align, size);
    return p;
  }
  case NodeKind::ToBase:
    return baseOf(n);
  case NodeKind::ToDerived: {
    p = lvalue(n.a);
    p.address.offset -= n.type->record->bases[uint32_t(n.b)].offset;
    p.type = n.type;
    p.outer = nullptr;
    p.align = n.type->record->nonvirtual_align;
    return p;
  }
  case NodeKind::MemberAccess: {
    const Place object = lvalue(n.a);
    OpId base = materialize(object.address);
    p.address.base = append(Opcode::GEP, l.ptr, InBounds, {base, scalar(n.b)}, 1);
    p.align = alignOf(n.type);
    p.is_volatile |= object.is_volatile;
    p.may_alias = object.may_alias;
    return p;
  }
  case NodeKind::TypeInfoOf:
    return typeInfoOf(n);
  case NodeKind::FullExpr:
    fullExpression(n, [&](NodeId e) { p = lvalue(e); });
    return p;
  case NodeKind::Await:
    return awaitPlace(n);
  case NodeKind::Comma:
    discard(n.a);
    requireBlock();
    return lvalue(n.b);
  case NodeKind::Conditional:
    if (n.isLValue()) {
      p.align = ~0u;
      p.address.base = select(n, [&](NodeId arm) {
                         const Place a = lvalue(arm);
                         if (a.bit_field)
                           l.fail("conditional operator with bit-fields as objects");
                         p.align = std::min(p.align, a.align);
                         p.is_volatile |= a.is_volatile;
                         p.may_alias |= a.may_alias;
                         return ComplexValue{materialize(a.address), OpId::None};
                       }).real;
      return p;
    }
    return aggregate(id);
  case NodeKind::Update:
    update(n, &p);
    return p;
  case NodeKind::Assign:
    if (!isInMemory(n.type)) {
      assign(n, &p);
      return p;
    }
    return aggregate(id);
  case NodeKind::Load:
  case NodeKind::Call:
  case NodeKind::StatementExpr:
    if (isInMemory(n.type))
      return aggregate(id);
    [[fallthrough]];
  default:
    if (n.type->isVector()) {
      p.address.base = scalar(id);
      return p;
    }
    p.address.base = fail("kind " + std::to_string(int(n.kind)) + " of an object", l.ptr);
    return p;
  }
}

Place FunctionLowering::aggregate(NodeId id) {
  const AtNode at(*this, body[id].loc);
  const Node &n = body[id];
  switch (n.kind) {
  case NodeKind::Load: {
    Place p = lvalue(n.a);
    if (p.isAtomic())
      l.fail("atomic record");
    return p;
  }
  case NodeKind::Call:
    return callForObject(n, nullptr);
  case NodeKind::Conditional:
  case NodeKind::ConditionalOrValue: {
    if (l.options.is_cxx) {
      const Place p = temporary(n.type);
      aggregateInto(id, p);
      return p;
    }
    Place p{{}, n.type, alignOf(n.type)};
    p.address.base = select(n, [&](NodeId arm) {
                       const Place a = aggregate(arm);
                       p.align = std::min(p.align, a.align);
                       p.is_volatile |= a.is_volatile;
                       return ComplexValue{materialize(a.address), OpId::None};
                     }).real;
    return p;
  }
  case NodeKind::Await:
    return awaitPlace(n);
  case NodeKind::Comma:
    discard(n.a);
    requireBlock();
    return aggregate(n.b);
  case NodeKind::Assign: {
    // C leaves the order open; gcc and clang begin on the left if it is a structure.
    Place to, from;
    if (l.options.is_cxx)
      from = aggregate(n.b), to = lvalue(n.a);
    else
      to = lvalue(n.a), from = aggregate(n.b);
    if (to.isAtomic())
      l.fail("atomic record");
    copyObject(to, from);
    return to;
  }
  case NodeKind::StatementExpr: {
    Place p{{poison(l.ptr), 0}, n.type, 1};
    statementExpression(n, [&](NodeId result) {
      p = aggregate(result);
      p.address = {materialize(p.address), 0};
      if (cleanups.empty())
        return;
      // A temporary would end with the scope of the statements.
      const Place copy = permanentSlot(n.type);
      copyObject(copy, p);
      p = copy;
    });
    return p;
  }
  case NodeKind::VAArg:
    return {{vaArg(n), 0}, n.type, std::min(8u, alignOf(n.type))};
  case NodeKind::BuiltinCall:
    return {{builtin(n), 0}, n.type, alignOf(n.type)};
  case NodeKind::Member:
  case NodeKind::CompoundLiteral:
    return lvalue(id);
  case NodeKind::Opaque:
    return {{opaque(id).value.real, 0}, n.type, alignOf(n.type)};
  case NodeKind::InitList:
  case NodeKind::ToUnion:
  case NodeKind::Construct:
  case NodeKind::Fill:
  case NodeKind::FullExpr:
  case NodeKind::ThreeWay:
  case NodeKind::MemberConstant:
  case NodeKind::AdjustMemberPointer:
  case NodeKind::Cast: {
    const Place p = temporary(n.type);
    aggregateInto(id, p);
    return p;
  }
  default:
    l.fail("kind " + std::to_string(int(n.kind)) + " of an aggregate");
    return temporary(n.type);
  }
}

// Nothing else refers to `to` yet.
void FunctionLowering::aggregateInto(NodeId id, const Place &to) {
  const AtNode at(*this, body[id].loc);
  const Node &n = body[id];
  switch (n.kind) {
  case NodeKind::Call:
    callForObject(n, &to);
    return;
  case NodeKind::InitList:
    return initializeList(to, n);
  case NodeKind::Construct:
    return construct(n, to);
  case NodeKind::Fill:
    return fill(n, to);
  case NodeKind::FullExpr:
    return fullExpression(n, [&](NodeId e) { aggregateInto(e, to); });
  case NodeKind::ThreeWay:
    return threeWay(n, to);
  case NodeKind::MemberConstant:
    return memberConstant(n, to);
  case NodeKind::Cast:
    return aggregateInto(n.a, to);
  case NodeKind::AdjustMemberPointer: {
    aggregateInto(n.a, to);
    OpId address = materialize(part(to, to.type, 8).address), offset = scalar(n.b);
    if (m.target.isMacOS())
      offset = arithmetic(Opcode::Shl, offset, longInteger(1));
    return storeValue(arithmetic(Opcode::Add, loadValue(l.i64, address, 8), offset), address, 8);
  }
  case NodeKind::Await:
    return awaitInto(n, to);
  case NodeKind::Comma:
    discard(n.a);
    requireBlock();
    return aggregateInto(n.b, to);
  case NodeKind::StatementExpr:
    if (!l.options.is_cxx)
      break;
    return statementExpression(n, [&](NodeId e) { initialize(to, e); });
  case NodeKind::Conditional:
    if (!l.options.is_cxx)
      break;
    select(n, [&](NodeId arm) {
      aggregateInto(arm, to);
      return ComplexValue{};
    });
    return;
  case NodeKind::ToUnion: {
    Place member = to;
    member.type = body[n.a].type;
    return initialize(member, n.a);
  }
  case NodeKind::Load:
    if (!l.options.is_cxx && body[n.a].is(NodeKind::CompoundLiteral) && as<Variable>(body[n.a].decl)->is_local)
      return initialize(to, body[n.a].a);
    break;
  default:
    break;
  }
  copyObject(to, aggregate(id));
}

// The object of a CompoundLiteral that is a temporary, and its destructor.
void FunctionLowering::initializeTemporary(const Node &n, const Place &to) {
  const Variable &v = *as<Variable>(n.decl);
  if (!v.is_local && !v.has_dynamic_init)
    return;
  if (v.is_local && !v.is_extended)
    beginLifetime(to.address.base);
  initialize(to, n.a);
  requireBlock();
  if (!v.is_local)
    return registerDestructor(v);
  if (!needsDestructor(v.type))
    return;
  if (!v.is_extended)
    return pushDestroy(v.type, to.address, true);
  // Until the end of the full-expression only exceptions and jumps destroy it.
  Cleanup c{.kind = Cleanup::Destroy, .scope = scope};
  c.is_normal = false, c.is_unwinding = true, c.is_jumping = true;
  c.type = v.type, c.address = to.address;
  extended.push_back(pushCleanup(std::move(c)));
}

void FunctionLowering::initialize(const Place &to, NodeId init) {
  const Node &n = body[init];
  Place object = to;
  if (object.isAtomic()) {
    object.type = object.type.element();
    // The padding is compared, too.
    const QualType number = object.type->isComplex() ? object.type.element() : object.type;
    if (dataSizeOf(object.type) != sizeOf(to.type) || number->kind == HK::LongDouble)
      setMemory(materialize(to.address), integer(l.i8, 0), longInteger(sizeOf(to.type)), to.align);
  }
  if (n.is(NodeKind::FullExpr))
    return fullExpression(n, [&](NodeId e) { initialize(to, e); });
  if (n.is(NodeKind::InitList) && !hasAllElements(n))
    return initializeList(object, n);
  if (n.is(NodeKind::String)) {
    const StringLiteral &s = body.strings[uint32_t(n.a)];
    return copyMemory(materialize(object.address), symbolAddress(l.stringSymbol(s)), s.bytes.size(), object.align,
                      s.char_size, object.is_volatile);
  }
  if (n.type->isVoid()) {
    discard(init); // throw
    return requireBlock();
  }
  if (isInMemory(n.type))
    return aggregateInto(init, object);
  ComplexValue v = value(init);
  requireBlock();
  n.type->isComplex() ? storeComplex(object, v) : store(object, v.real);
}

// Whether `list` has a value for each element of a vector that has parts.
bool FunctionLowering::hasAllElements(const Node &list) {
  if (!list.type->isVector() || !vectorPartType(list.type) || list.a != NodeId::None)
    return false;
  uint64_t end = 0;
  const uint64_t size = sizeOf(list.type.element());
  for (const Init &i : body.initsOf(list)) {
    if (i.offset != end || body[i.value].type->isVector())
      return false;
    end += size;
  }
  return end == sizeOf(list.type);
}

bool FunctionLowering::isConstantInit(NodeId id) const {
  const Node &n = body[id];
  if (n.is(NodeKind::InitList))
    return n.a == NodeId::None &&
           std::ranges::all_of(body.initsOf(n), [&](const Init &i) { return isConstantInit(i.value); });
  ConstantValue v;
  return n.is(NodeKind::String) || Evaluator(body).evaluate(id, v);
}

void FunctionLowering::initializeList(const Place &to, const Node &list) {
  std::span<const Init> inits = body.initsOf(list);
  const uint64_t size = dataSizeOf(list.type);
  const size_t num_opaque = opaque_values.size();
  std::vector<size_t> parts;
  if (list.a != NodeId::None)
    opaque_values.push_back({list.a, {materialize(to.address), OpId::None}});
  uint32_t num_constants = 0;
  bool is_complete = true, has_padding = false;
  const QualType element = elementOf(list.type);
  // A base or a [[no_unique_address]] member is written up to its data size: its tail padding can have other members.
  auto end_of = [&](const Init &i) {
    const QualType type = body[i.value].type;
    const bool is_element = list.type->isArray() && type->canonical == element->canonical;
    return i.offset + (type->isVoid() ? 0 : is_element ? sizeOf(type) : dataSizeOf(type));
  };
  uint64_t end = 0, written_end = 0;
  for (const Init &i : inits) {
    const Node &v = body[i.value];
    num_constants += v.is(NodeKind::IntConst) || v.is(NodeKind::FloatConst) || v.is(NodeKind::String) ||
                     v.is(NodeKind::Decay) || v.is(NodeKind::Cast);
    is_complete &=
        i.offset >= written_end && !i.bit_field && !v.type->isVoid() && l.isPadding(list.type, written_end, i.offset);
    has_padding |= i.offset > end;
    end = i.offset + (v.type->isVoid() ? 0 : sizeOf(v.type));
    written_end = end_of(i);
  }
  has_padding |= size > end;
  is_complete &= l.isPadding(list.type, written_end, size);
  // This can be the value of a constructor that has zeroed the padding, too.
  if (is_complete && has_padding && std::ranges::all_of(inits, [&](const Init &i) { return isConstantInit(i.value); }))
    is_complete = false;
  if (!size && !l.options.is_cxx) {
    for (const Init &i : inits)
      discard(i.value);
    return;
  }

  std::vector<Init> rest;
  // The object has been set to 0, so entries with the value 0 need no store. Null pointers to members are -1.
  bool is_zero = false;
  // Whether members without an entry in `inits` have their values already.
  bool has_values = false;
  // Few parts are stored one by one if one is not known: a copy of the object would wait for a store on top of others.
  const size_t num_unknown = inits.size() - num_constants;
  if (size >= 16 && inits.size() > (num_unknown ? 8 : 4) && num_constants > num_unknown) {
    const uint32_t symbol = l.constantSymbol(body, inits, list.type, size, 16, rest);
    copyMemory(materialize(to.address), symbolAddress(symbol), size, to.align, 16, to.is_volatile);
    inits = rest;
    has_values = true;
  } else if (!is_complete && size) {
    has_values = true;
    setMemory(materialize(to.address), integer(l.i8, 0), longInteger(size), to.align, to.is_volatile);
    is_zero = !l.options.is_cxx || !hasMemberPointer(list.type);
    if (!is_zero)
      nullMemberPointers(to, list.type);
  }
  const bool may_leave = l.options.is_cxx && canLeaveExpressions() && inits.size() > 1;
  // How many elements of the array exist. They have one cleanup, which runs after those of all temporaries.
  OpId num_done = OpId::None;
  if (may_leave && list.type->isArray() && needsDestructor(element)) {
    parts.push_back(cleanups.size());
    num_done = pushDestroyElements(element, materialize(to.address), longInteger(0));
  }
  for (const Init &i : inits) {
    const Node &v = body[i.value];
    if (v.type->isVoid()) {
      discard(i.value);
      requireBlock();
      continue;
    }
    if (is_zero && !v.type->isMemberPointer() && (v.is(NodeKind::IntConst) || v.is(NodeKind::FloatConst)) &&
        !v.int_value)
      continue;
    Place p = part(to, i.bit_field ? i.bit_field->type : v.type, i.offset);
    p.bit_field = i.bit_field;
    if (num_done != OpId::None && v.is(NodeKind::Fill)) {
      p.type = v.type.element();
      fillArray(p, longInteger(0), longInteger(v.type->count), v.a, v.b, num_done, i.offset / sizeOf(element));
      requireBlock();
      continue;
    }
    // A function that returns an object in memory can write to its tail padding. Keep the members that are there.
    const uint64_t tail = end_of(i), tail_end = std::min(i.offset + sizeOf(v.type), size);
    Place saved;
    if (has_values && tail < tail_end && !(list.type->isRecord() && list.type->record->is_union) &&
        !v.is(NodeKind::Construct) && classifyResultOf(v).kind == PassInfo::Memory &&
        !l.isPadding(list.type, tail, tail_end)) {
      saved = temporary(v.type);
      copyMemory(materialize(saved.address), materialize(part(to, v.type, tail).address), tail_end - tail, 1, 1);
    }
    initialize(p, i.value);
    requireBlock();
    if (saved.type)
      copyMemory(materialize(part(to, v.type, tail).address), materialize(saved.address), tail_end - tail, 1, 1);
    // Until the whole object belongs to someone.
    if (!may_leave || !needsDestructor(v.type) || &i == &inits.back() ||
        (v.is(NodeKind::InitList) && v.extra & ZeroFirst))
      continue;
    if (num_done != OpId::None) {
      storeValue(longInteger((i.offset + sizeOf(v.type)) / sizeOf(element)), num_done, 8);
    } else {
      parts.push_back(cleanups.size());
      pushDestroy(v.type, p.address, false);
    }
  }
  opaque_values.resize(num_opaque);
  while (!parts.empty()) {
    deactivate(parts.back());
    parts.pop_back();
  }
}

//===----------------------------------------------------------------------===//
// Scalars
//===----------------------------------------------------------------------===//

bool hir::isStackPointer(const Node &n) {
  const Variable *v = n.is(NodeKind::DeclRef) && n.decl->kind == DeclKind::Variable ? as<Variable>(n.decl) : nullptr;
  return v && v->storage == Storage::Register && !v->is_local;
}

OpId FunctionLowering::scalar(NodeId id) {
  const AtNode at(*this, body[id].loc);
  const Node &n = body[id];
  switch (n.kind) {
  case NodeKind::IntConst:
  case NodeKind::FloatConst:
    return constant(n.int_value, n.type);
  case NodeKind::Opaque:
    return opaque(id).value.real;
  case NodeKind::Load: {
    // Reading a std::nullptr_t gives null, whatever its memory has.
    if (n.type->isNullPtr()) {
      discard(n.a);
      requireBlock();
      return f.getConst(Opcode::ConstNull, l.ptr, 0);
    }
    const Node &object = body[n.a];
    if (isStackPointer(object)) {
      const OpId sp = intrinsic(Intrinsic::StackSave, l.ptr, {}, true);
      return n.type->isPointer() ? sp : append(Opcode::PtrToInt, l.i64, 0, {sp});
    }
    // The value that was just assigned.
    const bool is_plain = object.isLValue() && !object.type.isVolatile() && object.type->kind != HK::Atomic;
    if (is_plain && object.is(NodeKind::Assign) && !isInMemory(object.type))
      return assign(object).real;
    if (is_plain && object.is(NodeKind::Update))
      return update(object).real;
    // Each arm may be a bit-field.
    if (object.isLValue() && object.is(NodeKind::Conditional))
      return select(object, [&](NodeId arm) { return ComplexValue{load(lvalue(arm)), OpId::None}; }).real;
    return load(lvalue(n.a));
  }
  case NodeKind::Member:
    return load(lvalue(id));
  case NodeKind::FullExpr: {
    OpId v = OpId::None;
    fullExpression(n, [&](NodeId e) { v = scalar(e); });
    return v;
  }
  case NodeKind::New:
    return newObject(n);
  case NodeKind::DynamicCast:
    return dynamicCast(n);
  case NodeKind::AdjustPointer:
    return adjustPointer(n);
  case NodeKind::MemberConstant: {
    if (!n.decl)
      return longInteger(-1);
    const auto &field = *as<Field>(targetOf(const_cast<Decl *>(n.decl)));
    return longInteger(int64_t(memberClass(field).second) + int32_t(uint32_t(n.b)));
  }
  case NodeKind::VTableAddress: {
    const auto &r = as<Record>(*n.decl);
    return symbolAddress(l.tableSymbol(r), 8 * l.groupOf(r).addressPoint(vtablePointers(r)[uint32_t(n.a)].base));
  }
  case NodeKind::AdjustMemberPointer: {
    OpId v = scalar(n.a);
    return select(compare(Pred::EQ, v, longInteger(-1)), v, arithmetic(Opcode::Add, v, scalar(n.b)));
  }
  case NodeKind::Decay:
  case NodeKind::AddressOf:
  case NodeKind::PointerAdd:
    return materialize(pointer(id));
  case NodeKind::Cast: {
    const QualType from = body[n.a].type;
    if (n.type->isBool())
      return condition(n.a);
    if (from->isVoid() || from->isComplex())
      return fail("conversion of a value", l.valueType(n.type));
    return cast(scalar(n.a), from, n.type);
  }
  case NodeKind::BitCast: {
    const bool is_vector = body[n.a].type->isVector();
    OpId v = scalar(n.a);
    if (is_vector && n.type->isVector()) {
      const QualType from = body[n.a].type;
      if (from.element().unqualified() == n.type.element().unqualified() || !vectorPartType(from) || !vectorPartType(n.type))
        return v;
      return makeVectorOfParts(n.type, [&](uint64_t offset) {
        return append(Opcode::BitCast, *vectorPartType(n.type), 0, {vectorPart(v, from, offset)});
      });
    }
    if (is_vector)
      return load(vectorPlace(v, n.type));
    if (!n.type->isVector())
      return extend(bitCast(v, l.valueType(n.type)), n.type);
    const Place p = temporary(n.type);
    storeValue(v, p.address.base, p.align);
    return p.address.base;
  }
  case NodeKind::Splat: {
    OpId v = scalar(n.a);
    if (const auto part = vectorPartType(n.type)) {
      const OpId elements = splat(v, *part);
      return makeVectorOfParts(n.type, [&](uint64_t) { return elements; });
    }
    return makeVector(n.type, [&](uint64_t) { return v; });
  }
  case NodeKind::Element: {
    OpId v = scalar(n.a), index = scalar(n.b);
    const QualType vector = body[n.a].type;
    if (f[index].opc == Opcode::ConstInt && vectorPartType(vector) && f.constBits(index) < vector->count)
      return vectorElement(v, vector, f.constBits(index));
    const uint32_t size = sizeOf(n.type);
    return loadValue(l.memoryType(n.type), append(Opcode::GEP, l.ptr, InBounds, {v, index}, size), size);
  }
  case NodeKind::Neg:
    return negate(scalar(n.a), n.type);
  case NodeKind::Not: {
    OpId v = scalar(n.a);
    auto invert = [&](OpId x) { return arithmetic(Opcode::Xor, x, integer(f[x].type, ~0ull)); };
    if (!n.type->isVector())
      return extend(invert(v), n.type);
    if (const auto part = vectorPartType(n.type))
      return makeVectorOfParts(n.type, [&](uint64_t offset) {
        const uint64_t ones = ~0ull >> (64 - 8 * sizeOf(n.type.element()));
        return append(Opcode::Xor, *part, 0,
                      {vectorPart(v, n.type, offset), f.getConst(Opcode::ConstSplat, *part, ones)});
      });
    return makeVector(n.type, [&](uint64_t i) { return invert(vectorElement(v, n.type, i)); });
  }
  case NodeKind::Real:
    return complexOrReal(n.a).real;
  case NodeKind::Imag:
    return complexOrReal(n.a).imaginary;
  case NodeKind::Mul:
  case NodeKind::Div:
  case NodeKind::Rem:
  case NodeKind::Add:
  case NodeKind::Sub:
  case NodeKind::Shl:
  case NodeKind::Shr:
  case NodeKind::And:
  case NodeKind::Xor:
  case NodeKind::Or:
    return binary(n);
  case NodeKind::Less:
  case NodeKind::Greater:
  case NodeKind::LessEqual:
  case NodeKind::GreaterEqual:
  case NodeKind::Equal:
  case NodeKind::NotEqual:
    if (n.type->isVector())
      return vectorComparison(n);
    [[fallthrough]];
  case NodeKind::LogicalNot:
  case NodeKind::LogicalAnd:
  case NodeKind::LogicalOr: {
    OpId v = condition(id);
    if (n.type->isBool())
      return v;
    return f[v].opc == Opcode::ConstInt ? integer(l.i32, f.constBits(v)) : append(Opcode::ZExt, l.i32, 0, {v});
  }
  case NodeKind::PointerDiff: {
    const QualType pointee = body[n.a].type.element();
    const uint64_t size = pointee->isVoid() || pointee->isFunction() ? 1 : sizeOf(pointee);
    OpId a = append(Opcode::PtrToInt, l.i64, 0, {scalar(n.a)});
    OpId b = append(Opcode::PtrToInt, l.i64, 0, {scalar(n.b)});
    OpId d = append(Opcode::Sub, l.i64, 0, {a, b});
    return size <= 1 ? d : append(Opcode::SDiv, l.i64, Exact, {d, longInteger(size)});
  }
  case NodeKind::Conditional:
    if (const QualType mask = body[n.a].type; mask->isVector()) {
      const OpId c = scalar(n.a), a = n.b == n.a ? c : scalar(n.b), b = scalar(n.c);
      // Of an extended vector only the highest bit of each element counts.
      const Pred test = mask->is_ext && !mask.element()->isBool() ? Pred::SLT : Pred::NE;
      if (const auto part = vectorPartType(mask); part && vectorPartType(n.type))
        return makeVectorOfParts(n.type, [&](uint64_t offset) {
          const OpId x = vectorPart(a, n.type, offset), y = vectorPart(b, n.type, offset);
          const OpId elements = vectorPart(c, mask, offset), zero = f.getConst(Opcode::ConstSplat, *part, 0);
          const TypeId bits = l.maskType(16 / sizeOf(mask.element()));
          return append(Opcode::Select, f[x].type, 0,
                        {append(Opcode::ICmp, bits, predFlags(test), {elements, zero}), x, y});
        });
      return makeVector(n.type, [&](uint64_t i) {
        const OpId x = vectorElement(a, n.type, i), y = vectorElement(b, n.type, i);
        const OpId element = vectorElement(c, mask, i);
        return append(Opcode::Select, f[x].type, 0, {compare(test, element, integer(f[element].type, 0)), x, y});
      });
    }
    [[fallthrough]];
  case NodeKind::ConditionalOrValue:
    return select(n, [&](NodeId arm) { return ComplexValue{scalar(arm), OpId::None}; }).real;
  case NodeKind::Await:
    return awaitScalar(n);
  case NodeKind::Comma:
    discard(n.a);
    requireBlock();
    return scalar(n.b);
  case NodeKind::Assign:
    return assign(n).real;
  case NodeKind::Update:
    return update(n).real;
  case NodeKind::Call:
    return n.type->isVector() ? callForObject(n, nullptr).address.base : extend(call(n, nullptr), n.type);
  case NodeKind::BuiltinCall:
    return builtin(n);
  case NodeKind::VAArg: {
    Place p{{vaArg(n), 0}, n.type, std::min(8u, alignOf(n.type))};
    p.may_alias = true;
    return load(p);
  }
  case NodeKind::StatementExpr: {
    if (n.type->isVector()) {
      // A temporary would end with the scope of the statements.
      const Place p = permanentSlot(n.type);
      statementExpression(n, [&](NodeId result) { initialize(p, result); });
      return p.address.base;
    }
    OpId v = OpId::None;
    statementExpression(n, [&](NodeId result) { v = scalar(result); });
    return v;
  }
  case NodeKind::LabelAddress:
    return f.getConst(Opcode::ConstInt, l.ptr, as<Label>(n.decl)->number);
  case NodeKind::InitList: {
    // A vector.
    if (hasAllElements(n)) {
      SmallVector<OpId, 16> elements;
      for (const Init &i : body.initsOf(n))
        elements.push_back(scalar(i.value));
      return makeVector(n.type, [&](uint64_t i) { return elements[i]; });
    }
    const Place p = temporary(n.type);
    initializeList(p, n);
    return p.address.base;
  }
  default:
    return fail("kind " + std::to_string(int(n.kind)) + " of an expression", l.valueType(n.type));
  }
}

void FunctionLowering::discard(NodeId id) {
  const AtNode at(*this, body[id].loc);
  const Node &n = body[id];
  switch (n.kind) {
  case NodeKind::IntConst:
  case NodeKind::FloatConst:
  case NodeKind::String:
  case NodeKind::DeclRef:
  case NodeKind::Opaque:
  case NodeKind::LabelAddress:
    return;
  case NodeKind::Declare:
    // The size of a variable array.
    return declare(n);
  case NodeKind::Load:
    // The value of a volatile object is read.
    if (body[n.a].type.isVolatile() || body[n.a].type->kind == HK::Atomic)
      break;
    return discard(n.a);
  case NodeKind::Cast:
    if (body.is_strict_fp && !n.type->isVoid())
      break;
    return discard(n.a);
  case NodeKind::Decay:
  case NodeKind::AddressOf:
  case NodeKind::Member:
  case NodeKind::Deref:
  case NodeKind::Real:
  case NodeKind::Imag:
  case NodeKind::ToBase:
  case NodeKind::ToDerived:
    return discard(n.a);
  case NodeKind::FullExpr:
    return fullExpression(n, [&](NodeId e) { discard(e); });
  case NodeKind::Destroy:
    return destroyNode(n);
  case NodeKind::Delete:
    return deleteObject(n);
  case NodeKind::Throw:
    throwException(n);
    return requireBlock();
  case NodeKind::Fill:
    if (body[n.a].type->isVoid())
      return fill(n, {});
    break;
  case NodeKind::MemberConstant:
    return;
  case NodeKind::Await:
    return awaitNothing(n);
  case NodeKind::Comma:
    discard(n.a);
    requireBlock();
    return discard(n.b);
  case NodeKind::Conditional:
  case NodeKind::ConditionalOrValue:
    select(n, [&](NodeId arm) {
      discard(arm);
      return ComplexValue{};
    });
    return;
  case NodeKind::StatementExpr:
    return statementExpression(n, [&](NodeId result) { discard(result); });
  case NodeKind::Call:
    if (n.type->isVoid()) {
      call(n, nullptr);
      return;
    }
    break;
  case NodeKind::BuiltinCall:
    builtin(n);
    return;
  case NodeKind::CompoundLiteral:
    lvalue(id);
    return;
  default:
    break;
  }
  if (n.isLValue() && l.options.is_cxx)
    lvalue(id);
  else if (isInMemory(n.type))
    aggregate(id);
  else if (n.type->isComplex())
    complex(id);
  else if (!n.type->isVoid())
    scalar(id);
  else
    l.fail("kind " + std::to_string(int(n.kind)) + " of a statement");
}
