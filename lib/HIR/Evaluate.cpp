//===- Evaluate.cpp - The values of constant expressions ------------------===//
#include "HIR/Evaluate.h"

namespace lamvil::hir {
using Int = unsigned __int128;

FloatFormat formatOf(QualType t) {
  switch (t->kind) {
  case TypeKind::Float16:
  case TypeKind::Half:
    return half_format;
  case TypeKind::Float:
    return single_format;
  case TypeKind::LongDouble:
    return x87_format;
  case TypeKind::Float128:
    return quad_format;
  default:
    return double_format;
  }
}

// Whether an object of type `part` can be at the address, as far as the size of the whole one is known: not at its
// end, unless the part has no size.
static bool isInObject(const Body &body, const ConstantValue &v, QualType part) {
  const QualType type = v.literal != NodeId::None                      ? body[v.literal].type
                        : v.decl && v.decl->kind == DeclKind::Variable ? v.decl->type
                                                                       : QualType();
  return !type || !isComplete(type) || isVariable(type) || uint64_t(v.bits) < sizeOf(type) || !sizeOf(part) ||
         (type->isRecord() && type->record->has_flexible_array);
}

bool Evaluator::lvalue(NodeId id, ConstantValue &out) {
  const Node &n = body[id];
  switch (n.kind) {
  case NodeKind::DeclRef:
    // The address of a variable on the stack or of a thread is not constant.
    if (n.decl->kind == DeclKind::Variable)
      if (auto *v = as<Variable>(n.decl); v->is_local || v->tls != TLSKind::None)
        return false;
    out = {.kind = ConstantValue::Address, .decl = n.decl};
    return true;
  case NodeKind::TypeInfoOf:
    out = {.kind = ConstantValue::Address, .literal = id};
    return n.a == NodeId::None;
  case NodeKind::String:
    out = {.kind = ConstantValue::Address, .literal = id};
    return true;
  case NodeKind::CompoundLiteral:
    if (auto *v = as<Variable>(n.decl); v && (v->is_local || v->has_dynamic_init || v->tls != TLSKind::None))
      return false;
    out = {.kind = ConstantValue::Address, .literal = id};
    return true;
  case NodeKind::Deref:
    return evaluate(n.a, out) &&
           (checks_overflow ? out.kind == ConstantValue::Address : out.kind <= ConstantValue::Address) && !out.minus;
  case NodeKind::Member:
    if (!lvalue(n.a, out))
      return false;
    if (checks_overflow && out.kind == ConstantValue::Address && !isInObject(body, out, body[n.a].type))
      return false;
    out.bits += as<Field>(n.decl)->offset;
    return true;
  case NodeKind::Real:
  case NodeKind::Imag:
    if (!lvalue(n.a, out))
      return false;
    out.bits += n.is(NodeKind::Imag) ? sizeOf(n.type) : 0;
    return true;
  default:
    return false;
  }
}

bool castValue(const ConstantValue &from, QualType from_type, QualType to, ConstantValue &out) {
  out = from;
  if (from.kind == ConstantValue::Address) {
    if (to->isBool()) {
      // The address of an object; that of a weak symbol may be 0.
      if (from.decl && as<Entity>(from.decl)->attrs.mayBeNull())
        return false;
      out = {.bits = 1};
      return true;
    }
    return to->isPointer() || to->isReference() ||
           (to->isInteger() && (widthOf(to) == 64 || (from.minus && widthOf(to) == 32)));
  }
  if (to->isComplex()) {
    QualType element = to.element();
    if (!from_type->isComplex()) {
      ConstantValue real, zero;
      if (!castValue(from, from_type, element, real) || !castValue({.kind = from.kind}, from_type, element, zero))
        return false;
      out = {.kind = ConstantValue::Complex, .bits = real.bits, .imaginary = zero.bits};
      return true;
    }
    ConstantValue real, imaginary;
    ConstantValue::Kind kind = from_type.element()->isFloat() ? ConstantValue::Float : ConstantValue::Int;
    if (!castValue({.kind = kind, .bits = from.bits}, from_type.element(), element, real) ||
        !castValue({.kind = kind, .bits = from.imaginary}, from_type.element(), element, imaginary))
      return false;
    out = {.kind = ConstantValue::Complex, .bits = real.bits, .imaginary = imaginary.bits};
    return true;
  }
  if (from.kind == ConstantValue::Float) {
    SoftFloat f(formatOf(from_type));
    if (to->isFloat()) {
      out.bits = f.convertTo(formatOf(to), from.bits);
      return true;
    }
    out.kind = ConstantValue::Int;
    if (to->isBool()) {
      out.bits = !f.isZero(from.bits);
      return true;
    }
    if (!to->isInteger())
      return false;
    const bool is_in_range = f.toInteger(from.bits, widthOf(to), isSigned(to), out.bits);
    out.bits = wrap(out.bits, to);
    return is_in_range;
  }
  if (from.kind != ConstantValue::Int)
    return false;
  if (to->isFloat()) {
    out.kind = ConstantValue::Float;
    out.bits = SoftFloat(formatOf(to)).fromInteger(from.bits, isSigned(from_type));
    return true;
  }
  if (!to->isInteger() && !to->isPointerLike())
    return false;
  out.bits = wrap(from.bits, to);
  return true;
}

bool Evaluator::binary(const Node &n, ConstantValue &out) {
  ConstantValue a, b;
  if (!evaluate(n.a, a) || !evaluate(n.b, b))
    return false;
  QualType type = body[n.a].type;
  const bool is_comparison = n.kind >= NodeKind::Less && n.kind <= NodeKind::NotEqual;
  if (a.kind == ConstantValue::Address || b.kind == ConstantValue::Address) {
    // a + n, and a - b in the same object or of labels.
    const bool same = a.kind == b.kind && a.decl == b.decl && a.literal == b.literal && !a.minus && !b.minus;
    if (same && (n.is(NodeKind::Sub) || is_comparison)) {
      if (is_comparison) {
        int64_t d = int64_t(a.bits) - int64_t(b.bits);
        out = {.bits = n.is(NodeKind::Equal)       ? d == 0
                       : n.is(NodeKind::NotEqual)  ? d != 0
                       : n.is(NodeKind::Less)      ? d < 0
                       : n.is(NodeKind::Greater)   ? d > 0
                       : n.is(NodeKind::LessEqual) ? d <= 0
                                                   : d >= 0};
        return true;
      }
      out = {.bits = wrap(a.bits - b.bits, n.type)};
      return true;
    }
    if (n.is(NodeKind::Sub) && a.decl && b.decl && a.decl->kind == DeclKind::Label && b.decl->kind == DeclKind::Label) {
      out = a;
      out.bits -= b.bits;
      out.minus = as<Label>(b.decl);
      return true;
    }
    if (n.is(NodeKind::Add) && (a.kind == ConstantValue::Int || b.kind == ConstantValue::Int)) {
      out = a.kind == ConstantValue::Address ? a : b;
      out.bits = a.bits + b.bits;
      return true;
    }
    if (n.is(NodeKind::Sub) && b.kind == ConstantValue::Int) {
      out = a;
      out.bits -= b.bits;
      return true;
    }
    if (is_comparison && (n.is(NodeKind::Equal) || n.is(NodeKind::NotEqual))) {
      // An object is not at 0, and not where another one is.
      const ConstantValue &x = a.kind == ConstantValue::Address ? a : b, &y = &x == &a ? b : a;
      if (x.literal != NodeId::None && y.literal != NodeId::None)
        return false;
      if (x.decl && x.decl->kind != DeclKind::Label && as<Entity>(x.decl)->attrs.mayBeNull())
        return false;
      if (y.kind == ConstantValue::Int && y.bits)
        return false;
      if (y.kind == ConstantValue::Address && (x.bits || y.bits))
        return false;
      out = {.bits = n.is(NodeKind::NotEqual)};
      return true;
    }
    return false;
  }
  if (!foldBinary(n.kind, a, b, type, n.type, out))
    return false;
  if (!checks_overflow || is_comparison)
    return true;
  if (out.kind == ConstantValue::Float)
    return !isUndefined(n.kind, b, out, type);
  if (n.is(NodeKind::Shl) && losesBits(n, a, b, type))
    return false;
  return a.kind != ConstantValue::Int || !n.type->isInteger() || !isSigned(n.type) || !overflows(n.kind, a, b, out);
}

bool isUndefined(NodeKind op, const ConstantValue &b, const ConstantValue &out, QualType type) {
  const SoftFloat f(formatOf(type));
  return (op == NodeKind::Div && f.isZero(b.bits)) || f.isNaN(out.bits);
}

bool overflows(NodeKind op, const ConstantValue &a, const ConstantValue &b, const ConstantValue &out) {
  const __int128 x = __int128(a.bits), y = __int128(b.bits);
  __int128 exact = __int128(out.bits);
  const bool is_too_big = op == NodeKind::Add   ? __builtin_add_overflow(x, y, &exact)
                          : op == NodeKind::Sub ? __builtin_sub_overflow(x, y, &exact)
                          : op == NodeKind::Mul ? __builtin_mul_overflow(x, y, &exact)
                                                : false;
  return is_too_big || exact != __int128(out.bits);
}

bool losesBits(const Node &shift, const ConstantValue &a, const ConstantValue &b, QualType type) {
  return shift.extra && b.bits < widthOf(type) &&
         (__int128(a.bits) < 0 || (b.bits && a.bits >> (widthOf(type) - unsigned(b.bits))));
}

// As the functions of the runtime do it: the divisor is scaled by a power of two. Returns false if they would look at
// zeros and infinities.
static bool divideComplex(const ConstantValue &a, const ConstantValue &b, FloatFormat format, ConstantValue &out) {
  const SoftFloat f(format);
  out = {.kind = ConstantValue::Complex};
  const Int ai = a.kind == ConstantValue::Complex ? a.imaginary : Int(0);
  if (b.kind != ConstantValue::Complex) {
    out.bits = f.divide(a.bits, b.bits), out.imaginary = f.divide(ai, b.bits);
    return !f.isZero(b.bits);
  }
  const Int x = f.absolute(b.bits), y = f.absolute(b.imaginary), larger = f.compare(x, y) < 0 ? y : x;
  if (!f.isNormal(larger))
    return false;
  // 2 to the power of -logb(larger).
  const unsigned fraction = format.precision - !format.has_explicit_bit;
  const Int one = f.fromInteger(1, false), scale = one - (((larger >> fraction) - (one >> fraction)) << fraction);
  const Int c = f.multiply(b.bits, scale), d = f.multiply(b.imaginary, scale);
  const Int divisor = f.add(f.multiply(c, c), f.multiply(d, d));
  auto part = [&](Int v) { return f.multiply(f.divide(v, divisor), scale); };
  out.bits = part(f.add(f.multiply(a.bits, c), f.multiply(ai, d)));
  out.imaginary = part(f.subtract(f.multiply(ai, c), f.multiply(a.bits, d)));
  return !f.isNaN(out.bits) && !f.isNaN(out.imaginary);
}

bool foldBinary(NodeKind op, const ConstantValue &a, const ConstantValue &b, QualType type, QualType result,
                ConstantValue &out) {
  const bool is_comparison = op >= NodeKind::Less && op <= NodeKind::NotEqual;
  if (a.kind == ConstantValue::Complex || b.kind == ConstantValue::Complex) {
    QualType element = result.element();
    if (op == NodeKind::Mul && element->isFloat()) {
      SoftFloat f(formatOf(element));
      const bool is_a_real = a.kind != ConstantValue::Complex, is_b_real = b.kind != ConstantValue::Complex;
      out = {.kind = ConstantValue::Complex, .bits = f.multiply(a.bits, b.bits)};
      if (is_a_real || is_b_real) {
        out.imaginary = is_a_real ? f.multiply(a.bits, b.imaginary) : f.multiply(a.imaginary, b.bits);
        return true;
      }
      out.bits = f.subtract(out.bits, f.multiply(a.imaginary, b.imaginary));
      out.imaginary = f.add(f.multiply(a.bits, b.imaginary), f.multiply(a.imaginary, b.bits));
      // Infinite operands need more.
      return !f.isNaN(out.bits) && !f.isNaN(out.imaginary);
    }
    if (op == NodeKind::Mul && !element->isFloat()) {
      const Int ai = a.kind == ConstantValue::Complex ? a.imaginary : Int(0),
                bi = b.kind == ConstantValue::Complex ? b.imaginary : Int(0);
      out = {.kind = ConstantValue::Complex,
             .bits = wrap(a.bits * b.bits - ai * bi, element),
             .imaginary = wrap(a.bits * bi + ai * b.bits, element)};
      return true;
    }
    if (op == NodeKind::Div && element->isFloat())
      return divideComplex(a, b, formatOf(element), out);
    if (op == NodeKind::Div && !element->isFloat()) {
      const Int ai = a.kind == ConstantValue::Complex ? a.imaginary : Int(0),
                bi = b.kind == ConstantValue::Complex ? b.imaginary : Int(0);
      const bool is_signed = isSigned(element);
      auto div = [&](Int x, Int y, Int &q) {
        const __int128 sx = x, sy = y;
        if (!y || (is_signed && sy == -1 && x && wrap(-x, element) == x))
          return false;
        q = wrap(is_signed ? Int(sx / sy) : x / y, element);
        return true;
      };
      out = {.kind = ConstantValue::Complex};
      if (b.kind != ConstantValue::Complex)
        return div(a.bits, b.bits, out.bits) && div(ai, b.bits, out.imaginary);
      const Int denom = wrap(b.bits * b.bits + bi * bi, element);
      return div(wrap(a.bits * b.bits + ai * bi, element), denom, out.bits) &&
             div(wrap(ai * b.bits - a.bits * bi, element), denom, out.imaginary);
    }
    if (op != NodeKind::Add && op != NodeKind::Sub)
      return false;
    out = {.kind = ConstantValue::Complex};
    // A real operand has no imaginary part.
    Int zero = 0;
    Int ai = a.kind == ConstantValue::Complex ? a.imaginary : zero,
        bi = b.kind == ConstantValue::Complex ? b.imaginary : zero;
    if (!element->isFloat()) {
      out.bits = wrap(op == NodeKind::Add ? a.bits + b.bits : a.bits - b.bits, element);
      out.imaginary = wrap(op == NodeKind::Add ? ai + bi : ai - bi, element);
      return true;
    }
    SoftFloat f(formatOf(element));
    out.bits = op == NodeKind::Add ? f.add(a.bits, b.bits) : f.subtract(a.bits, b.bits);
    out.imaginary = b.kind != ConstantValue::Complex   ? ai
                    : a.kind != ConstantValue::Complex ? (op == NodeKind::Add ? bi : f.negate(bi))
                    : op == NodeKind::Add              ? f.add(ai, bi)
                                                       : f.subtract(ai, bi);
    return true;
  }
  if (a.kind == ConstantValue::Float) {
    SoftFloat f(formatOf(type));
    if (is_comparison) {
      int order = f.compare(a.bits, b.bits);
      out = {.bits = op == NodeKind::Equal       ? order == 0
                     : op == NodeKind::NotEqual  ? order != 0
                     : op == NodeKind::Less      ? order == -1
                     : op == NodeKind::Greater   ? order == 1
                     : op == NodeKind::LessEqual ? order == 0 || order == -1
                                                 : order == 0 || order == 1};
      return true;
    }
    out = {.kind = ConstantValue::Float};
    out.bits = op == NodeKind::Add   ? f.add(a.bits, b.bits)
               : op == NodeKind::Sub ? f.subtract(a.bits, b.bits)
               : op == NodeKind::Mul ? f.multiply(a.bits, b.bits)
                                     : f.divide(a.bits, b.bits);
    return true;
  }
  const bool is_signed = isSigned(type);
  const __int128 sa = a.bits, sb = b.bits;
  Int r;
  switch (op) {
  case NodeKind::Mul:
    r = a.bits * b.bits;
    break;
  case NodeKind::Div:
  case NodeKind::Rem:
    if (!b.bits || (is_signed && sb == -1 && a.bits && wrap(-a.bits, type) == a.bits))
      return false;
    if (op == NodeKind::Div)
      r = is_signed ? Int(sa / sb) : a.bits / b.bits;
    else
      r = is_signed ? Int(sa % sb) : a.bits % b.bits;
    break;
  case NodeKind::Add:
    r = a.bits + b.bits;
    break;
  case NodeKind::Sub:
    r = a.bits - b.bits;
    break;
  case NodeKind::Shl:
  case NodeKind::Shr:
    if (b.bits >= widthOf(type))
      return false;
    r = op == NodeKind::Shl ? a.bits << unsigned(b.bits)
        : is_signed         ? Int(sa >> unsigned(b.bits))
                            : a.bits >> unsigned(b.bits);
    break;
  case NodeKind::And:
    r = a.bits & b.bits;
    break;
  case NodeKind::Xor:
    r = a.bits ^ b.bits;
    break;
  case NodeKind::Or:
    r = a.bits | b.bits;
    break;
  case NodeKind::Less:
    r = is_signed ? sa < sb : a.bits < b.bits;
    break;
  case NodeKind::Greater:
    r = is_signed ? sa > sb : a.bits > b.bits;
    break;
  case NodeKind::LessEqual:
    r = is_signed ? sa <= sb : a.bits <= b.bits;
    break;
  case NodeKind::GreaterEqual:
    r = is_signed ? sa >= sb : a.bits >= b.bits;
    break;
  case NodeKind::Equal:
    r = a.bits == b.bits;
    break;
  case NodeKind::NotEqual:
    r = a.bits != b.bits;
    break;
  default:
    return false;
  }
  out = {.bits = wrap(r, result)};
  return true;
}

uint64_t unknownObjectSize(const Body &body, const Node &call) {
  return body[body.list(call)[1]].int_value & 2 ? 0 : ~uint64_t(0);
}

bool isPure(const Body &body, NodeId id) {
  const Node &n = body[id];
  if (n.type.isVolatile())
    return false;
  switch (n.kind) {
  case NodeKind::IntConst:
  case NodeKind::FloatConst:
  case NodeKind::String:
  case NodeKind::DeclRef:
  case NodeKind::LabelAddress:
    return true;
  case NodeKind::InitList:
    return std::ranges::all_of(body.initsOf(n), [&](const Init &i) { return isPure(body, i.value); });
  case NodeKind::Conditional:
    return isPure(body, n.a) && isPure(body, n.b) && isPure(body, n.c);
  default:
    if (n.kind >= NodeKind::Mul && n.kind <= NodeKind::LogicalOr)
      return isPure(body, n.a) && isPure(body, n.b);
    return (n.kind == NodeKind::Load || n.kind == NodeKind::Decay || n.kind == NodeKind::Cast ||
            n.kind == NodeKind::CompoundLiteral || (n.kind >= NodeKind::AddressOf && n.kind <= NodeKind::Member) ||
            (n.kind >= NodeKind::Neg && n.kind <= NodeKind::Imag)) &&
           isPure(body, n.a);
  }
}

std::optional<bool> Evaluator::asCondition(NodeId id) {
  ConstantValue v;
  if (!evaluate(id, v))
    return std::nullopt;
  if (v.kind == ConstantValue::Address) {
    if (v.decl && v.decl->kind != DeclKind::Label && as<Entity>(v.decl)->attrs.mayBeNull())
      return std::nullopt;
    return true;
  }
  if (v.kind == ConstantValue::Float)
    return !SoftFloat(formatOf(body[id].type)).isZero(v.bits);
  if (v.kind == ConstantValue::Complex)
    return std::nullopt;
  return v.bits != 0;
}

Evaluator::Evaluator(const Variable &v, const Evaluator &outer)
    : body(*v.body), checks_overflow(outer.checks_overflow), is_final(false), reads_const(outer.reads_const),
      variable(&v), outer(&outer) {}

// Whether an address is in an object or at its end, as far as the size of that is known.
static bool isInBounds(const Body &body, const ConstantValue &v) {
  const QualType type = v.literal != NodeId::None                      ? body[v.literal].type
                        : v.decl && v.decl->kind == DeclKind::Variable ? v.decl->type
                                                                       : QualType();
  return !type || !isComplete(type) || isVariable(type) || uint64_t(v.bits) <= sizeOf(type) ||
         (type->isRecord() && type->record->has_flexible_array);
}

bool Evaluator::evaluate(NodeId id, ConstantValue &out) {
  const Node &n = body[id];
  switch (n.kind) {
  case NodeKind::IntConst:
    out = {.bits = n.int_value};
    return !checks_overflow || !n.type->isPointer() || !n.int_value;
  case NodeKind::FloatConst:
    out = {.kind = ConstantValue::Float, .bits = n.int_value};
    return true;
  case NodeKind::Decay:
    if (!lvalue(n.a, out))
      return false;
    return !checks_overflow || out.kind != ConstantValue::Address || !body[n.a].type->isArray() ||
           body[n.a].type->is_unbounded || isInObject(body, out, body[n.a].type);
  case NodeKind::AddressOf:
    return lvalue(n.a, out);
  case NodeKind::LabelAddress:
    out = {.kind = ConstantValue::Address, .decl = n.decl};
    return true;
  case NodeKind::Load: {
    // The value of a constexpr object, or of a compound literal at file scope.
    const Node &object = body[n.a];
    if (object.is(NodeKind::DeclRef) && object.decl->kind == DeclKind::Variable)
      if (auto *v = as<Variable>(object.decl);
          v->init != NodeId::None && v->body && !v->type.isVolatile() &&
          (v->is_constexpr || (reads_const && v->type->isArithmetic() && v->type.isConst()))) {
        for (const Evaluator *e = this; e; e = e->outer)
          if (e->variable == v)
            return false;
        // A literal is a node of the other body.
        return Evaluator(*v, *this).evaluate(v->init, out) && out.literal == NodeId::None;
      }
    if (object.is(NodeKind::CompoundLiteral) && !object.type->isAggregate())
      return evaluate(object.a, out);
    return false;
  }
  case NodeKind::Cast: {
    ConstantValue v;
    if (n.type->isVoid() || (checks_overflow && n.extra) || !evaluate(n.a, v))
      return false;
    return castValue(v, body[n.a].type, n.type, out);
  }
  case NodeKind::Neg:
  case NodeKind::Not:
  case NodeKind::Conj: {
    ConstantValue v;
    if (!evaluate(n.a, v) || v.kind == ConstantValue::Address)
      return false;
    out = v;
    QualType element = n.type->isComplex() ? n.type.element() : n.type;
    auto negate = [&](Int x) {
      return element->isFloat() ? SoftFloat(formatOf(element)).negate(x) : wrap(-x, element);
    };
    if (n.is(NodeKind::Not))
      out.bits = wrap(~v.bits, n.type);
    else if (n.is(NodeKind::Neg))
      out.bits = negate(v.bits);
    if (checks_overflow && n.is(NodeKind::Neg) && element->isInteger() && isSigned(element) && v.bits &&
        out.bits == v.bits)
      return false;
    if (!n.is(NodeKind::Not) && n.type->isComplex())
      out.imaginary = negate(v.imaginary);
    return true;
  }
  case NodeKind::LogicalNot: {
    std::optional<bool> v = asCondition(n.a);
    out = {.bits = v && !*v};
    return v.has_value();
  }
  case NodeKind::LogicalAnd:
  case NodeKind::LogicalOr: {
    std::optional<bool> a = asCondition(n.a);
    if (!a)
      return false;
    if (*a != n.is(NodeKind::LogicalOr)) {
      std::optional<bool> b = asCondition(n.b);
      out = {.bits = b && *b};
      return b.has_value();
    }
    out = {.bits = *a};
    return true;
  }
  case NodeKind::Conditional: {
    std::optional<bool> c = asCondition(n.a);
    return c && evaluate(*c ? n.b : n.c, out);
  }
  case NodeKind::Real:
  case NodeKind::Imag: {
    ConstantValue v;
    if (!evaluate(n.a, v) || v.kind != ConstantValue::Complex)
      return false;
    out = {.kind = n.type->isFloat() ? ConstantValue::Float : ConstantValue::Int,
           .bits = n.is(NodeKind::Real) ? v.bits : v.imaginary};
    return true;
  }
  case NodeKind::MakeComplex: {
    ConstantValue a, b;
    if (!evaluate(n.a, a) || !evaluate(n.b, b))
      return false;
    out = {.kind = ConstantValue::Complex, .bits = a.bits, .imaginary = b.bits};
    return true;
  }
  case NodeKind::PointerAdd: {
    ConstantValue index;
    if (!evaluate(n.a, out) || !evaluate(n.b, index) || index.kind != ConstantValue::Int)
      return false;
    QualType pointee = n.type.element();
    out.bits += index.bits * (pointee->isVoid() ? 1 : sizeOf(pointee));
    return !checks_overflow || !index.bits || isInBounds(body, out);
  }
  case NodeKind::PointerDiff: {
    ConstantValue a, b;
    if (!evaluate(n.a, a) || !evaluate(n.b, b) || a.kind != b.kind)
      return false;
    if (a.decl && b.decl && a.decl->kind == DeclKind::Label && b.decl->kind == DeclKind::Label && a.decl != b.decl) {
      out = a;
      out.bits -= b.bits;
      out.minus = as<Label>(b.decl);
      return true;
    }
    if (a.decl != b.decl || a.literal != b.literal)
      return false;
    QualType pointee = body[n.a].type.element();
    int64_t size = pointee->isVoid() || pointee->isFunction() ? 1 : sizeOf(pointee);
    if (!size)
      return false;
    out = {.bits = Int(__int128(int64_t(a.bits - b.bits) / size))};
    return true;
  }
  case NodeKind::BuiltinCall:
    out = {};
    if (Builtin(n.extra) == Builtin::object_size)
      out.bits = unknownObjectSize(body, n);
    return is_final && (Builtin(n.extra) == Builtin::constant_p || Builtin(n.extra) == Builtin::object_size);
  default:
    if (n.kind >= NodeKind::Mul && n.kind <= NodeKind::NotEqual && !n.type->isVector())
      return binary(n, out);
    return false;
  }
}
} // namespace lamvil::hir
