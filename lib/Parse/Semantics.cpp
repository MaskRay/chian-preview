//===- Semantics.cpp - Conversions and operators --------------------------===//
#include "Parse/Parser.h"

using namespace lamvil;
using namespace lamvil::hir;

using Int = unsigned __int128;

//===----------------------------------------------------------------------===//
// Nodes
//===----------------------------------------------------------------------===//

NodeId Parser::add(NodeKind kind, QualType type, SourceLoc loc, NodeId a, NodeId b, NodeId c, NodeId d) {
  Node n;
  n.kind = kind;
  n.loc = loc;
  n.type = type;
  n.a = a, n.b = b, n.c = c, n.d = d;
  return body->nodes.push(n);
}

NodeId Parser::constant(Int v, QualType type, SourceLoc loc) {
  Node n;
  n.kind = NodeKind::IntConst;
  n.loc = loc;
  n.type = type.unqualified();
  n.int_value = wrap(v, type);
  return body->nodes.push(n);
}

NodeId Parser::floatConstant(Int bits, QualType type, SourceLoc loc) {
  Node n;
  n.kind = NodeKind::FloatConst;
  n.loc = loc;
  n.type = type.unqualified();
  n.int_value = bits;
  return body->nodes.push(n);
}

NodeId Parser::reference(const Decl *d, SourceLoc loc) {
  const bool is_old_style = d->kind == DeclKind::Function && static_cast<const Function *>(d)->is_old_style;
  NodeId e = add(NodeKind::DeclRef, is_old_style ? types.function(d->type.element(), {}, false, false) : d->type, loc);
  node(e).decl = d;
  node(e).flags = Node::LValue;
  return e;
}

NodeId Parser::stringNode(std::span<const uint8_t> bytes, QualType char_type, SourceLoc loc) {
  uint8_t char_size = sizeOf(char_type);
  uint32_t s = body->strings.push({arena.copy(bytes), char_size});
  NodeId e = add(NodeKind::String, types.arrayOf(char_type, bytes.size() / char_size), loc, NodeId(s));
  node(e).flags = Node::LValue;
  return e;
}

NodeId Parser::opaque(QualType type, SourceLoc loc) { return add(NodeKind::Opaque, type.unqualified(), loc); }

bool Parser::isNullConstant(NodeId n) {
  const Node &e = node(n);
  if (e.type->kind == TypeKind::NullPtr)
    return true;
  if (!e.is(NodeKind::IntConst) || e.int_value)
    return false;
  if (is_cxx && (e.type->isEnum() || (e.type->isBool() && options.lang.standard >= LangOptions::CXX11)))
    return false;
  return e.type->isInteger() || (e.type->isPointer() && e.type.element()->isVoid() && !e.type.element().quals());
}

bool Parser::isZero(NodeId n) {
  const Node &e = node(n);
  if (e.is(NodeKind::FloatConst))
    return SoftFloat(formatOf(e.type)).isZero(e.int_value);
  return e.is(NodeKind::IntConst) && !e.int_value;
}

//===----------------------------------------------------------------------===//
// Conversions
//===----------------------------------------------------------------------===//

// Whether the type is complete, or an instantiation makes it so.
bool Parser::tryComplete(QualType type) {
  QualType element = type;
  while (element->isArray())
    element = element.element();
  if (element->isRecord())
    completeRecord(*element->record);
  return isComplete(type) && !isTemplateName(element) && !failed();
}

// The name of a class template without arguments, which only a declaration or a value can say.
bool Parser::isTemplateName(QualType type) {
  return type->kind == TypeKind::TemplateId && type->decl && type->args.empty();
}

bool Parser::requireComplete(QualType type, SourceLoc loc, const char *problem) {
  if (tryComplete(type) || (type->isArray() && type->is_variable))
    return true;
  if (failed())
    return false;
  QualType element = type;
  while (element->isArray())
    element = element.element();
  fail(loc, isTemplateName(element)
                ? "use of class template '" + std::string(element->decl->name->name) + "' requires template arguments"
                : std::string(problem) + " '" + print(type) + "'");
  return false;
}

// `what`: that something has the type, or null.
void Parser::failIncomplete(QualType type, SourceLoc loc, const char *what) {
  while (type->isArray())
    type = type.element();
  if (type->isRecord() && type->record->instance && type->record->instance->from && !type->record->is_being_defined)
    return fail(loc, "implicit instantiation of undefined template '" + print(type) + "'");
  fail(loc, std::string(what) + " has " + (type->isFunction() || containsAuto(type) ? "invalid" : "incomplete") +
                " type '" + print(type) + "'");
}

NodeId Parser::rvalue(NodeId e) {
  const Node n = node(e);
  if (is_cxx) {
    if (n.is(NodeKind::OverloadSet)) {
      e = resolveName(e);
      return failed() ? e : rvalue(e);
    }
    if (n.is(NodeKind::BracedList) || n.is(NodeKind::Designator)) {
      fail(n.loc, "expected an expression, not a list in braces");
      return errorNode(n.loc);
    }
    if (n.type->isRecord())
      return e;
  }
  if (n.is(NodeKind::DeclRef) && n.decl->kind == DeclKind::Variable)
    if (auto &v = const_cast<Variable &>(static_cast<const Variable &>(*n.decl)); is_cxx || v.is_constexpr) {
      ConstantValue value;
      bool is_known = constantOf(v, value) && value.kind != ConstantValue::Complex;
      // A string that the variable of another function points to is a node of the other body: make one here.
      if (is_known && value.isBase()) {
        ConstantObject *o =
            std::ranges::find(named_constants, e) == named_constants.end() ? nullptr : interpreter.constantVariable(v);
        is_known = o && interpreter.read(*o, 0, v.type, value) && settle(*body, value);
      }
      if (failed())
        return errorNode(n.loc);
      if (is_known) {
        std::erase(named_constants, e);
        return constantNode(value, n.type.unqualified(), n.loc);
      }
    }
  if (n.type->isFunction()) {
    // The value behind it can have the type of a reference.
    if (n.is(NodeKind::Deref))
      return typeOf(n.a)->isReference() ? cast(n.a, types.pointerTo(n.type)) : n.a;
    return add(NodeKind::Decay, types.pointerTo(n.type), n.loc, e);
  }
  if (n.type->isArray())
    return add(NodeKind::Decay, types.pointerTo(types.qualified(n.type.element(), n.type.quals())), n.loc, e);
  if (!n.isLValue() || n.type->isVoid())
    return e;
  // Constants among the operands need no object.
  if (is_cxx && n.is(NodeKind::Conditional)) {
    const NodeId a = rvalue(n.b), b = rvalue(n.c);
    return add(NodeKind::Conditional, typeOf(typeOf(a)->isVoid() ? b : a), n.loc, n.a, a, b);
  }
  if (is_cxx && n.is(NodeKind::Comma)) {
    const NodeId value = rvalue(n.b);
    return add(NodeKind::Comma, typeOf(value), n.loc, n.a, value);
  }
  if (!tryComplete(n.type)) {
    fail(n.loc, "incomplete type '" + print(n.type) + "' where a complete type is required");
    return errorNode(n.loc);
  }
  QualType type = n.type->kind == TypeKind::Atomic ? n.type.element() : n.type;
  e = add(NodeKind::Load, type.unqualified(), n.loc, e);
  return named_constants.empty() ? e : readConstant(e);
}

// The width of the bit-field that `e` is or has the value of, or 0.
uint32_t Parser::bitWidthOf(NodeId e) {
  if (e == NodeId::None)
    return 0;
  const Node &n = node(e);
  switch (n.kind) {
  case NodeKind::Opaque:
    return n.extra;
  case NodeKind::Member: {
    const Field *f = static_cast<const Field *>(n.decl);
    return f->is_bit_field ? f->bit_width : 0;
  }
  case NodeKind::Load:
  case NodeKind::Assign:
    return bitWidthOf(n.a);
  case NodeKind::Update:
    return n.flags & Node::Postfix ? 0 : bitWidthOf(n.a);
  case NodeKind::Comma:
  case NodeKind::StatementExpr:
    return bitWidthOf(n.b);
  default:
    return 0;
  }
}

QualType Parser::promotedType(NodeId e) {
  const Node &n = node(e);
  if (n.type->isEnum() && n.type->enumeration->promoted)
    return n.type->enumeration->promoted;
  QualType type = underlying(n.type);
  if (!type->isBuiltinInteger())
    return type;
  // A bit-field counts with its own width.
  const uint32_t width = is_cxx && n.type->isEnum() ? 0 : bitWidthOf(e);
  if (width && width <= 32)
    return types.get(width == 32 && !isSigned(type) ? TypeKind::UInt : TypeKind::Int);
  if (type->kind == TypeKind::Char32)
    return types.get(TypeKind::UInt);
  return type->kind < TypeKind::Int ? types.intType() : type.unqualified();
}

NodeId Parser::promote(NodeId e) {
  if (!typeOf(e)->isInteger())
    return e;
  return cast(e, promotedType(e));
}

static TypeKind commonInteger(TypeKind a, TypeKind b) {
  auto rank = [](TypeKind k) { return (unsigned(k) - unsigned(TypeKind::Int)) / 2; };
  auto is_unsigned = [](TypeKind k) { return (unsigned(k) - unsigned(TypeKind::Int)) & 1; };
  auto width = [](TypeKind k) { return k <= TypeKind::UInt ? 32 : k <= TypeKind::ULongLong ? 64 : 128; };
  if (is_unsigned(a) == is_unsigned(b))
    return rank(a) >= rank(b) ? a : b;
  if (is_unsigned(b))
    std::swap(a, b);
  if (rank(a) >= rank(b))
    return a;
  return width(b) > width(a) ? b : TypeKind(unsigned(b) + 1);
}

QualType Parser::usualArithmetic(NodeId &a, NodeId &b) {
  a = promote(a), b = promote(b);
  QualType ta = typeOf(a).unqualified(), tb = typeOf(b).unqualified();
  if (ta->canonical == tb->canonical)
    return ta->canonical;
  if (ta->isComplex() || tb->isComplex() || ta->isFloat() || tb->isFloat()) {
    auto real = [](QualType t) { return t->isComplex() ? t.element() : t; };
    QualType ra = real(ta), rb = real(tb);
    auto integer = [](QualType t) { return std::max(underlying(t)->kind, TypeKind::Int); };
    QualType common = ra;
    if (!ra->isFloat() && !rb->isFloat())
      common = types.get(commonInteger(integer(ra), integer(rb)));
    else if (!ra->isFloat() || (rb->isFloat() && rb->kind > ra->kind))
      common = rb;
    common = common->canonical;
    if (!ta->isComplex() && !tb->isComplex()) {
      a = cast(a, common), b = cast(b, common);
      return common;
    }
    // A real operand stays real: its imaginary part is not a zero that takes part in the arithmetic.
    QualType complex = types.complexOf(common);
    a = cast(a, ta->isComplex() ? complex : common);
    b = cast(b, tb->isComplex() ? complex : common);
    return complex;
  }
  QualType common = types.get(commonInteger(ta->kind, tb->kind));
  a = cast(a, common), b = cast(b, common);
  return common;
}

NodeId Parser::cast(NodeId e, QualType type, bool is_implicit) {
  const Node n = node(e);
  const SourceLoc loc = n.loc;
  type = type.unqualified();
  if (type->isVoid())
    return toVoid(e);
  if (type->isMemberPointer() && !n.type->isMemberPointer())
    return nullMemberPointer(e, type, loc);
  const bool same = n.type->canonical == type->canonical;
  // Every other number becomes true.
  if (type->isEnum() && underlying(type)->isBool() && !same && !n.type->isBool())
    return cast(cast(e, underlying(type), is_implicit), type, is_implicit);
  if (n.is(NodeKind::IntConst)) {
    Int v = n.int_value;
    if (type->isInteger() || type->isPointerLike()) {
      NodeId c = constant(v, type, loc);
      node(c).flags = n.flags;
      return c;
    }
    if (type->isFloat())
      return floatConstant(SoftFloat(formatOf(type)).fromInteger(v, isSigned(n.type)), type, loc);
  }
  if (n.is(NodeKind::FloatConst)) {
    SoftFloat f(formatOf(n.type));
    if (type->isFloat())
      return floatConstant(f.convertTo(formatOf(type), n.int_value), type, loc);
    if (type->isBool())
      return constant(!f.isZero(n.int_value), type, loc);
    Int v;
    if (type->isInteger() && f.toInteger(n.int_value, widthOf(type), isSigned(type), v))
      return constant(v, type, loc);
  }
  if (same && (n.type == type || !type->isPointer()))
    return e;
  if (type->isComplex() && !n.type->isComplex()) {
    NodeId real = cast(e, type.element());
    NodeId zero = cast(constant(0, types.intType(), loc), type.element());
    return add(NodeKind::MakeComplex, type, loc, real, zero);
  }
  if (!type->isComplex() && n.type->isComplex() && !type->isBool())
    return cast(add(NodeKind::Real, n.type.element(), loc, e), type);
  if (type->isVector() && type->is_ext && n.type->isReal())
    return splat(e, type, loc);
  if (type->isVector() || n.type->isVector()) {
    if (sizeOf(type) != sizeOf(n.type)) {
      fail(loc, "invalid conversion between vector type and '" + print(type) + "'");
      return errorNode(loc);
    }
    return add(NodeKind::BitCast, type, loc, e);
  }
  NodeId result = add(NodeKind::Cast, type, loc, e);
  if (is_implicit)
    node(result).flags |= Node::Implicit;
  return result;
}

// Of C; and what C++ does with scalars.
NodeId Parser::explicitCast(NodeId e, QualType type, SourceLoc loc) {
  if (type->isVoid())
    return toVoid(e);
  if (type->isRecord() && type->record->is_union && !typeOf(e)->isRecord()) {
    e = rvalue(e);
    for (const Field *f : type->record->fields)
      if (types.areCompatible(f->type, typeOf(e)))
        return add(NodeKind::ToUnion, type.unqualified(), loc, e);
  }
  e = rvalue(e);
  QualType from = typeOf(e);
  if (from->isRecord() && types.areCompatible(from, type))
    return e;
  bool valid = (type->isScalar() || type->isVector()) && (from->isScalar() || from->isVector()) &&
               !(type->isPointer() && (from->isFloat() || from->isComplex())) &&
               !(from->isPointer() && (type->isFloat() || type->isComplex()));
  if (!valid || (type->kind == TypeKind::NullPtr && from->kind != TypeKind::NullPtr)) {
    fail(loc, "invalid cast from '" + print(from) + "' to '" + print(type) + "'");
    return errorNode(loc);
  }
  NodeId result = cast(e, type, false);
  // It is no bit-field any more.
  if (result == e && promotedType(e)->canonical != type->canonical && type->isInteger() && widthOf(type) >= 32)
    return add(NodeKind::Cast, type.unqualified(), loc, e);
  if (result != e && node(result).loc)
    node(result).loc = loc;
  return result;
}

// Whether "a = b" of pointers to these types is at most worth a warning.
static bool isAssignablePointee(TypeTable &types, QualType a, QualType b) {
  a = types.unqualified(a), b = types.unqualified(b);
  if (a->isVoid() || b->isVoid() || types.areCompatible(a, b))
    return true;
  // They differ only in the sign.
  if (a->isInteger() && b->isInteger())
    return underlying(types.corresponding(a, false))->canonical ==
               underlying(types.corresponding(b, false))->canonical &&
           !a->isBool() && !b->isBool();
  if (a->isPointer() && b->isPointer())
    return isAssignablePointee(types, a.element(), b.element()) && !a.element()->isVoid() && !b.element()->isVoid();
  if (a->isArray() && b->isArray())
    return isAssignablePointee(types, a.element(), b.element());
  return false;
}

NodeId Parser::convert(NodeId e, QualType type, const char *what) {
  if (is_cxx)
    return convertCopy(type, e, what, locOf(e));
  e = rvalue(e);
  if (type->kind == TypeKind::Atomic)
    type = type.element();
  type = type.unqualified();
  QualType from = typeOf(e);
  const SourceLoc loc = locOf(e);
  if (from->canonical == type->canonical)
    return cast(e, type);
  if (type->isArithmetic() && from->isArithmetic())
    return cast(e, type);
  if (type->isRecord() && from->isRecord() && types.areCompatible(type, from))
    return e;
  if (type->isPointerLike() && isNullConstant(e))
    return cast(e, type);
  if (type->isBool() && from->isPointerLike())
    return cast(e, type);
  if (type->isPointer() && from->isPointer() &&
      (options.incompatible_pointers ||
       (options.incompatible_functions && type.element()->isFunction() && from.element()->isFunction()) ||
       isAssignablePointee(types, type.element(), from.element())))
    return cast(e, type);
  if (options.int_conversions && ((type->isPointer() && from->isInteger()) || (type->isInteger() && from->isPointer())))
    return cast(e, type);
  if (type->isVector() && (from->isVector() ? sizeOf(type) == sizeOf(from) : type->is_ext && from->isReal()))
    return cast(e, type);
  if (type->isRecord() && type->record->is_transparent_union)
    for (const Field *f : type->record->fields)
      if (f->type->canonical == from->canonical || (f->type->isPointer() && isNullConstant(e)) ||
          (f->type->isPointer() && from->isPointer() && isAssignablePointee(types, f->type.element(), from.element())))
        return add(NodeKind::ToUnion, type, loc, cast(e, f->type));
  fail(loc, conversionProblem(what, type, e));
  return errorNode(loc);
}

NodeId Parser::toVoid(NodeId e) {
  if (is_cxx)
    e = resolveName(e);
  if (typeOf(e)->isVoid())
    return e;
  // The value of a class has to be destroyed.
  if (is_cxx && !node(e).isLValue() && needsDestructor(typeOf(e)))
    e = materialize(e, locOf(e));
  // An object is not read, unless it is volatile.
  if (node(e).isLValue() && typeOf(e).isVolatile())
    e = rvalue(e);
  return add(NodeKind::Cast, types.voidType(), locOf(e), e);
}

NodeId Parser::condition(NodeId e) {
  if (is_cxx)
    return contextualBool(e);
  e = rvalue(e);
  if (typeOf(e)->isScalar())
    return e;
  fail(locOf(e), "a scalar is required, not '" + print(typeOf(e)) + "'");
  return errorNode(locOf(e));
}

//===----------------------------------------------------------------------===//
// Binary operators
//===----------------------------------------------------------------------===//

static bool isComparison(NodeKind op) { return op >= NodeKind::Less && op <= NodeKind::NotEqual; }

NodeId Parser::foldInteger(NodeKind op, NodeId a, NodeId b, QualType type, SourceLoc loc) {
  const Int x = node(a).int_value, y = node(b).int_value;
  const bool is_signed = isSigned(typeOf(a));
  const __int128 sx = x, sy = y;
  Int r;
  switch (op) {
  case NodeKind::Mul:
    r = x * y;
    break;
  case NodeKind::Div:
  case NodeKind::Rem:
    // Undefined: evaluated only if the program gets there.
    if (!y || (is_signed && sy == -1 && wrap(-x, type) == x && x))
      return NodeId::None;
    if (is_signed)
      r = op == NodeKind::Div ? sx / sy : sx % sy;
    else
      r = op == NodeKind::Div ? x / y : x % y;
    break;
  case NodeKind::Add:
    r = x + y;
    break;
  case NodeKind::Sub:
    r = x - y;
    break;
  case NodeKind::Shl:
  case NodeKind::Shr:
    if (y >= widthOf(type))
      return NodeId::None;
    r = op == NodeKind::Shl ? x << unsigned(y) : is_signed ? Int(sx >> unsigned(y)) : x >> unsigned(y);
    break;
  case NodeKind::And:
    r = x & y;
    break;
  case NodeKind::Xor:
    r = x ^ y;
    break;
  case NodeKind::Or:
    r = x | y;
    break;
  case NodeKind::Less:
    r = is_signed ? sx < sy : x < y;
    break;
  case NodeKind::Greater:
    r = is_signed ? sx > sy : x > y;
    break;
  case NodeKind::LessEqual:
    r = is_signed ? sx <= sy : x <= y;
    break;
  case NodeKind::GreaterEqual:
    r = is_signed ? sx >= sy : x >= y;
    break;
  case NodeKind::Equal:
    r = x == y;
    break;
  case NodeKind::NotEqual:
    r = x != y;
    break;
  default:
    return NodeId::None;
  }
  if ((checks_overflow || is_exact) && is_signed && !isComparison(op) &&
      overflows(op, {.bits = x}, {.bits = y}, {.bits = hir::wrap(r, type)}))
    return NodeId::None;
  NodeId result = constant(r, type, loc);
  node(result).flags = (node(a).flags | node(b).flags) & Node::Folded;
  return result;
}

NodeId Parser::arithmetic(NodeKind op, NodeId a, NodeId b, QualType type, SourceLoc loc) {
  if (isIntConst(a) && isIntConst(b))
    if (NodeId r = foldInteger(op, a, b, type, loc); r != NodeId::None)
      return r;
  if (node(a).is(NodeKind::FloatConst) && node(b).is(NodeKind::FloatConst)) {
    SoftFloat f(formatOf(typeOf(a)));
    Int x = node(a).int_value, y = node(b).int_value;
    if (isComparison(op)) {
      int order = f.compare(x, y);
      bool r = op == NodeKind::Less           ? order == -1
               : op == NodeKind::Greater      ? order == 1
               : op == NodeKind::LessEqual    ? order == -1 || order == 0
               : op == NodeKind::GreaterEqual ? order == 0 || order == 1
               : op == NodeKind::Equal        ? order == 0
                                              : order != 0;
      return constant(r, type, loc);
    }
    ConstantValue r;
    const ConstantValue vy{.kind = ConstantValue::Float, .bits = y};
    if (foldBinary(op, {.kind = ConstantValue::Float, .bits = x}, vy, typeOf(a), type, r) &&
        !isUndefined(op, vy, r, typeOf(a)))
      return floatConstant(r.bits, type, loc);
  }
  return add(op, type, loc, a, b);
}

NodeId Parser::splat(NodeId scalar, QualType vector, SourceLoc loc) {
  // As in OpenCL, true has all bits set.
  if (vector->is_ext && typeOf(scalar)->isBool() && !vector.element()->isBool())
    scalar = unary(Tok::Minus, cast(scalar, types.intType()), loc);
  return add(NodeKind::Splat, vector.unqualified(), loc, cast(scalar, vector.element(), false));
}

// Which elements of a vector are (not) 0: as if all of them were compared.
NodeId Parser::compareWithZero(NodeKind op, NodeId e, SourceLoc loc) {
  return vectorBinary(op, e, constant(0, types.intType(), loc), loc);
}

// `a` is `c` if there is no second operand: then it is evaluated once.
NodeId Parser::vectorConditional(NodeId c, NodeId a, NodeId b, SourceLoc loc) {
  a = rvalue(a), b = rvalue(b);
  if (failed())
    return errorNode(loc);
  const QualType tc = typeOf(c);
  auto wrong = [&](const std::string &message) {
    fail(loc, message);
    return errorNode(loc);
  };
  if (!tc.element()->isInteger())
    return wrong("value of type '" + print(tc) + "' is not contextually convertible to 'bool'");
  for (const NodeId e : {a, b})
    if (typeOf(e)->isVoid())
      return wrong(std::string("GNU vector conditional operand cannot be ") +
                   (node(e).is(NodeKind::Throw) ? "a throw expression" : "void"));
  if (typeOf(a)->isVector() && typeOf(b)->isVector()) {
    if (typeOf(a)->is_ext != tc->is_ext)
      return wrong("cannot mix vectors and extended vectors in a vector conditional");
    if (typeOf(a)->canonical != typeOf(b)->canonical)
      return wrong("vector operands to the vector conditional must be the same type ('" + print(typeOf(a)) + "' and '" +
                   print(typeOf(b)) + "')");
  } else if (typeOf(a)->isVector() || typeOf(b)->isVector()) {
    if (!matchVectors(a, b, loc))
      return errorNode(loc);
  } else {
    if (!typeOf(a)->isReal() || !typeOf(b)->isReal())
      return wrong("incompatible operand types ('" + print(typeOf(a)) + "' and '" + print(typeOf(b)) + "')");
    const QualType element = typeOf(a)->canonical == typeOf(b)->canonical ? typeOf(a) : usualArithmetic(a, b);
    if (element->isEnum())
      return wrong("enumeration type '" + print(element) + "' is not allowed in a vector conditional");
    const QualType vector = types.vectorOf(element, tc->count, tc->is_ext);
    a = add(NodeKind::Splat, vector, loc, cast(a, element)), b = add(NodeKind::Splat, vector, loc, cast(b, element));
  }
  const QualType type = typeOf(a).unqualified();
  const bool has_count = type->count == tc->count;
  const bool is_bool = tc.element()->isBool();
  if (!has_count || (!is_bool && sizeOf(type.element()) != sizeOf(tc.element())))
    return wrong("vector condition type '" + print(tc) + "' and result type '" + print(type) + "' do not have " +
                 (has_count ? "elements of the same size" : "the same number of elements"));
  return add(NodeKind::Conditional, type, loc, c, a, b);
}

// v.x, v.xyz, v.s01, v.lo and the like.
NodeId Parser::vectorComponents(NodeId v, const Identifier *name, SourceLoc loc) {
  const std::string_view text = name->name;
  const uint64_t count = typeOf(v)->count;
  std::vector<uint64_t> chosen;
  if (text == "lo" || text == "hi" || text == "even" || text == "odd") {
    // The element behind the last one of an odd number has any value.
    const uint64_t half = (count + 1) / 2;
    for (uint64_t i = 0; i != half; ++i)
      chosen.push_back(text == "lo" ? i : text == "hi" ? half + i : 2 * i + (text == "odd"));
  } else {
    const bool is_hex = (text[0] == 's' || text[0] == 'S') && text.size() > 1;
    const std::string_view digits = "0123456789abcdef", points = "xyzw", colors = "rgba";
    const std::string_view names = is_hex || points.find(text[0]) + colors.find(text[0]) == 2 * points.npos ? digits
                                   : points.find(text[0]) != points.npos                                    ? points
                                                                                                            : colors;
    for (const char c : text.substr(is_hex)) {
      const size_t at = names.find(names == digits && c >= 'A' && c <= 'F' ? char(c + 32) : c);
      if (at == names.npos) {
        fail(loc, std::string("illegal vector component name '") + c + "'");
        return errorNode(loc);
      }
      chosen.push_back(at);
    }
    if (*std::max_element(chosen.begin(), chosen.end()) >= count) {
      fail(loc, "vector component access exceeds type '" + print(typeOf(v)) + "'");
      return errorNode(loc);
    }
  }
  // v.xyz.x is an element of v.
  if (node(v).is(NodeKind::BuiltinCall) && (node(v).flags & Node::Components)) {
    const std::span<const NodeId> args = body->list(node(v));
    for (uint64_t &i : chosen)
      i = i < count ? uint64_t(node(args[2 + i]).int_value) : ~0ull;
    v = node(args[0]).a;
  }
  if (chosen.size() == 1)
    return subscript(v, constant(chosen[0], types.intType(), loc), loc);
  if (!node(v).isLValue())
    return elementsOf(v, chosen, loc);
  const NodeId r = elementsOf(rvalue(v), chosen, loc);
  if (!failed() && node(body->list(node(r))[0]).is(NodeKind::Load))
    node(r).flags |= Node::Components;
  return r;
}

// Those behind the last element have any value.
NodeId Parser::elementsOf(NodeId v, std::span<const uint64_t> chosen, SourceLoc loc) {
  const QualType type = typeOf(v).unqualified();
  std::vector<NodeId> args{v, add(NodeKind::Splat, type, loc, constant(0, type.element(), loc))};
  for (const uint64_t i : chosen)
    args.push_back(constant(i < type->count ? __int128(i) : -1, types.intType(), loc));
  return shuffleVector(args, loc);
}

// v.xy = e and v.xy += e: the whole vector is stored again. `op`: Assign, or the operation.
NodeId Parser::assignComponents(NodeKind op, NodeId a, NodeId b, SourceLoc loc) {
  const std::vector<NodeId> args(body->list(node(a)).begin(), body->list(node(a)).end());
  const NodeId v = node(args[0]).a;
  std::vector<uint64_t> chosen;
  for (const NodeId i : std::span(args).subspan(2)) {
    chosen.push_back(uint64_t(node(i).int_value));
    if (std::find(chosen.begin(), chosen.end() - 1, chosen.back()) != chosen.end() - 1) {
      fail(loc, "vector is not assignable (contains duplicate components)");
      return errorNode(loc);
    }
  }
  if (!checkAssignable(v, loc))
    return errorNode(loc);
  const QualType whole = typeOf(v).unqualified(), type = typeOf(a);
  if (op == NodeKind::Assign)
    b = convert(b, type, "assigning to");
  else
    b = rvalue(b);
  if (failed())
    return errorNode(loc);
  // One behind the other, as an Update has them.
  const NodeId old = opaque(whole, loc);
  NodeId value = opaque(typeOf(b), loc);
  if (op != NodeKind::Assign)
    value = convert(binary(op, elementsOf(old, chosen, loc), value, loc), type, "assigning to");
  if (failed())
    return errorNode(loc);
  std::vector<uint64_t> places(whole->count, ~0ull);
  std::vector<NodeId> all{old, NodeId::None};
  for (uint64_t i = 0; i != whole->count; ++i) {
    const uint64_t at = std::find(chosen.begin(), chosen.end(), i) - chosen.begin();
    if (at != chosen.size())
      places[i] = at;
    all.push_back(constant(at != chosen.size() ? whole->count + i : i, types.intType(), loc));
  }
  all[1] = elementsOf(value, places, loc);
  return elementsOf(add(NodeKind::Update, whole, loc, v, b, shuffleVector(all, loc), old), chosen, loc);
}

// Whether all elements can be the number. For a vector of GCC it may lose nothing.
bool Parser::isElementOf(NodeId scalar, QualType vector) {
  const QualType from = typeOf(scalar), to = vector.element();
  if (is_cxx && from->isEnum())
    return false;
  if (vector->is_ext || from->canonical == to->canonical)
    return !to->isInteger() || from->isInteger();
  if (from->isFloat() && to->isInteger())
    return sizeOf(from) == sizeOf(to);
  ConstantValue v;
  const bool is_known = evaluate(*body, scalar, v) && !v.isBase();
  if (from->isFloat()) {
    const SoftFloat f(formatOf(from)), g(formatOf(to));
    return is_known
               ? f.isNaN(v.bits) || !f.compare(g.convertTo(formatOf(from), f.convertTo(formatOf(to), v.bits)), v.bits)
               : sizeOf(from) <= sizeOf(to);
  }
  if (to->isFloat()) {
    const SoftFloat f(formatOf(to));
    unsigned __int128 back;
    return is_known ? f.toInteger(f.fromInteger(v.bits, isSigned(from)), 128, true, back) && back == v.bits
                    : 8 * sizeOf(from) <= formatOf(to).precision;
  }
  if (is_known) {
    const bool is_negative = isSigned(from) && __int128(v.bits) < 0;
    const unsigned __int128 magnitude = is_negative ? ~v.bits : v.bits;
    const unsigned width = uint64_t(magnitude >> 64) ? 64 + std::bit_width(uint64_t(magnitude >> 64))
                                                     : std::bit_width(uint64_t(magnitude));
    return width + is_negative <= widthOf(to);
  }
  return widthOf(from) < widthOf(to) || (widthOf(from) == widthOf(to) && (isSigned(from) || !isSigned(to)));
}

// Makes a vector like the other operand of a number. False after an error.
bool Parser::matchVectors(NodeId &a, NodeId &b, SourceLoc loc) {
  const QualType ta = typeOf(a), tb = typeOf(b);
  if (ta->isVector() && tb->isVector())
    return true;
  const QualType vector = ta->isVector() ? ta : tb, from = ta->isVector() ? tb : ta;
  NodeId &scalar = ta->isVector() ? b : a;
  const std::string both = "('" + print(ta) + "' and '" + print(tb) + "')";
  if (!from->isReal() || (is_cxx && from->isEnum() && from->enumeration->is_scoped)) {
    fail(loc, "cannot convert between vector and non-scalar values " + both);
    return false;
  }
  if (!isElementOf(scalar, vector)) {
    fail(loc, vector->is_ext ? "cannot convert between vector values of different size " + both
                             : "cannot convert between scalar type '" + print(from) + "' and vector type '" +
                                   print(vector) + "' as implicit conversion would cause truncation");
    return false;
  }
  scalar = add(NodeKind::Splat, vector.unqualified(), loc, cast(scalar, vector.element()));
  return true;
}

NodeId Parser::vectorBinary(NodeKind op, NodeId a, NodeId b, SourceLoc loc) {
  const bool is_shift = op == NodeKind::Shl || op == NodeKind::Shr;
  if (is_shift && typeOf(a)->isVector() && typeOf(b)->isInteger())
    b = add(NodeKind::Splat, typeOf(a).unqualified(), loc, cast(b, typeOf(a).element()));
  if (!matchVectors(a, b, loc))
    return errorNode(loc);
  QualType ta = typeOf(a), tb = typeOf(b);
  if (!ta->isVector() || !tb->isVector() || (is_shift && ta->count != tb->count) || sizeOf(ta) != sizeOf(tb)) {
    fail(loc, "invalid operands to binary expression ('" + print(ta) + "' and '" + print(tb) + "')");
    return errorNode(loc);
  }
  if ((op >= NodeKind::And && op <= NodeKind::Or) || is_shift || op == NodeKind::Rem)
    if (!ta.element()->isInteger() || !tb.element()->isInteger()) {
      fail(loc, "invalid operands to binary expression ('" + print(ta) + "' and '" + print(tb) + "')");
      return errorNode(loc);
    }
  // The bits of the right one are taken as they are.
  if (!ta->is_ext && tb->is_ext && !is_shift && ta.element()->canonical == tb.element()->canonical)
    a = add(NodeKind::BitCast, tb.unqualified(), loc, a), ta = tb;
  else if (ta->canonical != tb->canonical)
    b = add(NodeKind::BitCast, ta.unqualified(), loc, b);
  QualType type = ta.unqualified();
  if (isComparison(op))
    type = types.maskOf(ta);
  return add(op, type, loc, a, b);
}

NodeId Parser::binary(NodeKind op, NodeId a, NodeId b, SourceLoc loc) {
  if (op == NodeKind::LogicalAnd || op == NodeKind::LogicalOr)
    return logical(op, a, b, loc);
  a = rvalue(a), b = rvalue(b);
  if (typeOf(a)->isVector() || typeOf(b)->isVector())
    return vectorBinary(op, a, b, loc);
  if (isComparison(op))
    return comparison(op, a, b, loc);
  QualType ta = typeOf(a), tb = typeOf(b);
  auto invalid = [&] {
    fail(loc, "invalid operands to binary expression ('" + print(ta) + "' and '" + print(tb) + "')");
    return errorNode(loc);
  };
  switch (op) {
  case NodeKind::Add:
    if (ta->isPointer() && tb->isInteger())
      return pointerAdd(a, b, false, loc);
    if (ta->isInteger() && tb->isPointer())
      return pointerAdd(b, a, false, loc);
    break;
  case NodeKind::Sub:
    if (ta->isPointer() && tb->isInteger())
      return pointerAdd(a, b, true, loc);
    if (ta->isPointer() && tb->isPointer())
      return pointerDifference(a, b, loc);
    break;
  case NodeKind::Shl:
  case NodeKind::Shr: {
    if (!ta->isInteger() || !tb->isInteger())
      return invalid();
    a = promote(a), b = promote(b);
    QualType type = typeOf(a);
    // Both operands of the operator have one type; the count is too large long before it is cut off.
    if (widthOf(typeOf(b)) > widthOf(type) && !isIntConst(b))
      return arithmetic(op, a, cast(b, type), type, loc);
    if (!isIntConst(b) || node(b).int_value < widthOf(type))
      b = cast(b, type);
    return arithmetic(op, a, b, type, loc);
  }
  case NodeKind::Rem:
  case NodeKind::And:
  case NodeKind::Xor:
  case NodeKind::Or:
    if (!ta->isInteger() || !tb->isInteger())
      return invalid();
    break;
  default:
    break;
  }
  if (!ta->isArithmetic() || !tb->isArithmetic())
    return invalid();
  QualType type = usualArithmetic(a, b);
  return arithmetic(op, a, b, type, loc);
}

NodeId Parser::comparison(NodeKind op, NodeId a, NodeId b, SourceLoc loc) {
  QualType ta = typeOf(a), tb = typeOf(b), result = types.get(is_cxx ? TypeKind::Bool : TypeKind::Int);
  const bool is_equality = op == NodeKind::Equal || op == NodeKind::NotEqual;
  if (ta->isArithmetic() && tb->isArithmetic()) {
    if (!is_equality && (ta->isComplex() || tb->isComplex())) {
      fail(loc, "complex numbers have no order");
      return errorNode(loc);
    }
    usualArithmetic(a, b);
    return arithmetic(op, a, b, result, loc);
  }
  if (ta->isPointerLike() && tb->isPointerLike()) {
    // clang only warns about different types.
    if (tb->canonical != ta->canonical)
      isNullConstant(a) && !isNullConstant(b) ? a = cast(a, tb) : b = cast(b, ta);
    return arithmetic(op, a, b, result, loc);
  }
  if (ta->isPointer() && tb->isInteger())
    return arithmetic(op, a, cast(b, ta), result, loc);
  if (ta->isInteger() && tb->isPointer())
    return arithmetic(op, cast(a, tb), b, result, loc);
  fail(loc, "invalid operands to binary expression ('" + print(ta) + "' and '" + print(tb) + "')");
  return errorNode(loc);
}

// Only C computes with addresses of functions and of nothing.
bool Parser::checkPointerArithmetic(QualType pointee, SourceLoc loc) {
  if (!is_cxx || (!pointee->isVoid() && !pointee->isFunction()))
    return true;
  fail(loc, std::string("arithmetic on a pointer to ") + (pointee->isVoid() ? "void" : "a function type"));
  return false;
}

NodeId Parser::pointerAdd(NodeId pointer, NodeId index, bool is_negative, SourceLoc loc) {
  QualType type = typeOf(pointer).unqualified(), pointee = type.element();
  if (!checkPointerArithmetic(pointee, loc))
    return errorNode(loc);
  if (!pointee->isVoid() && !pointee->isFunction() &&
      !requireComplete(pointee, loc, "arithmetic on a pointer to an incomplete type"))
    return pointer;
  QualType long_type = types.get(TypeKind::Long);
  index = cast(index, long_type);
  if (is_negative)
    index = isIntConst(index) ? constant(-node(index).int_value, long_type, loc)
                              : add(NodeKind::Neg, long_type, loc, index);
  if (isVariable(pointee)) {
    QualType char_pointer = types.pointerTo(types.charType());
    NodeId size = cast(sizeOfNode(pointee, loc), long_type);
    index = arithmetic(NodeKind::Mul, index, size, long_type, loc);
    return cast(add(NodeKind::PointerAdd, char_pointer, loc, cast(pointer, char_pointer), index), type);
  }
  if (isIntConst(pointer) && isIntConst(index)) {
    uint64_t size = pointee->isVoid() ? 1 : sizeOf(pointee);
    NodeId r = constant(node(pointer).int_value + node(index).int_value * size, type, loc);
    // An offset from null is no null pointer constant, even if it is 0.
    node(r).flags |= Node::Folded;
    return r;
  }
  return add(NodeKind::PointerAdd, type, loc, pointer, index);
}

NodeId Parser::pointerDifference(NodeId a, NodeId b, SourceLoc loc) {
  QualType ta = typeOf(a).element(), tb = typeOf(b).element(), long_type = types.get(TypeKind::Long);
  if (!types.areCompatible(types.unqualified(ta), types.unqualified(tb))) {
    fail(loc, "'" + print(typeOf(a)) + "' and '" + print(typeOf(b)) + "' are not pointers to compatible types");
    return errorNode(loc);
  }
  if (!checkPointerArithmetic(ta, loc))
    return errorNode(loc);
  if (isVariable(ta)) {
    QualType char_pointer = types.pointerTo(types.charType());
    NodeId bytes = add(NodeKind::PointerDiff, long_type, loc, cast(a, char_pointer), cast(b, char_pointer));
    return arithmetic(NodeKind::Div, bytes, cast(sizeOfNode(ta, loc), long_type), long_type, loc);
  }
  if (!ta->isVoid() && !ta->isFunction() && !requireComplete(ta, loc, "arithmetic on a pointer to an incomplete type"))
    return errorNode(loc);
  return add(NodeKind::PointerDiff, long_type, loc, a, b);
}

NodeId Parser::logical(NodeKind op, NodeId a, NodeId b, SourceLoc loc) {
  if (typeOf(a)->isVector() || typeOf(b)->isVector()) {
    a = rvalue(a), b = rvalue(b);
    const QualType vector = typeOf(typeOf(a)->isVector() ? a : b);
    if (is_cxx || vector->is_ext) {
      if (!matchVectors(a, b, loc))
        return errorNode(loc);
      if (typeOf(a)->canonical == typeOf(b)->canonical)
        return vectorBinary(op == NodeKind::LogicalOr ? NodeKind::Or : NodeKind::And,
                            compareWithZero(NodeKind::NotEqual, a, loc), compareWithZero(NodeKind::NotEqual, b, loc),
                            loc);
    }
    fail(loc, "invalid operands to binary expression ('" + print(typeOf(a)) + "' and '" + print(typeOf(b)) + "')");
    return errorNode(loc);
  }
  a = condition(a), b = condition(b);
  const bool is_or = op == NodeKind::LogicalOr;
  QualType type = types.get(is_cxx ? TypeKind::Bool : TypeKind::Int);
  if (node(a).is(NodeKind::IntConst) || node(a).is(NodeKind::FloatConst)) {
    if (isZero(a) != is_or)
      return constant(is_or, type, loc);
    if (node(b).is(NodeKind::IntConst) || node(b).is(NodeKind::FloatConst))
      return constant(!isZero(b), type, loc);
  }
  return add(op, type, loc, a, b);
}

//===----------------------------------------------------------------------===//
// Unary operators, members
//===----------------------------------------------------------------------===//

NodeId Parser::unary(Tok op, NodeId e, SourceLoc loc) {
  if (op == Tok::Amp)
    return addressOf(e, loc);
  if (op == Tok::Real || op == Tok::Imag) {
    NodeKind kind = op == Tok::Real ? NodeKind::Real : NodeKind::Imag;
    QualType type = typeOf(e);
    if (type->isComplex()) {
      if (node(e).is(NodeKind::MakeComplex))
        return op == Tok::Real ? node(e).a : node(e).b;
      NodeId r = add(kind, types.qualified(type.element(), type.quals()), loc, e);
      node(r).flags = node(e).flags & Node::LValue;
      return r;
    }
    if (type->isReal() && op == Tok::Real)
      return e;
    e = rvalue(e);
    if (!typeOf(e)->isReal()) {
      fail(loc, "invalid type '" + print(type) + "' to __real or __imag");
      return errorNode(loc);
    }
    if (op == Tok::Real)
      return e;
    return add(NodeKind::Comma, typeOf(e), loc, toVoid(e), cast(constant(0, types.intType(), loc), typeOf(e)));
  }
  e = rvalue(e);
  QualType type = typeOf(e);
  if (op == Tok::Star)
    return dereference(e, loc);
  if (op == Tok::Exclaim) {
    if (type->isVector() && type->is_ext)
      return compareWithZero(NodeKind::Equal, rvalue(e), loc);
    e = condition(e);
    if (node(e).is(NodeKind::IntConst) || node(e).is(NodeKind::FloatConst))
      return constant(isZero(e), types.intType(), loc);
    return add(NodeKind::LogicalNot, types.intType(), loc, e);
  }
  bool is_valid = type->isVector()   ? op != Tok::Tilde || type.element()->isInteger()
                  : op == Tok::Tilde ? type->isInteger() || type->isComplex()
                                     : type->isArithmetic();
  if (!is_valid) {
    fail(loc, "invalid argument type '" + print(type) + "' to unary expression");
    return errorNode(loc);
  }
  e = promote(e);
  type = typeOf(e);
  if (op == Tok::Plus)
    return e;
  if (op == Tok::Tilde && type->isComplex())
    return add(NodeKind::Conj, type, loc, e);
  const Int value = isIntConst(e) ? node(e).int_value : 0;
  const bool is_overflow =
      checks_overflow && op == Tok::Minus && value && isSigned(type) && hir::wrap(-value, type) == value;
  if (isIntConst(e) && !is_overflow) {
    NodeId r = constant(op == Tok::Minus ? -node(e).int_value : ~node(e).int_value, type, loc);
    node(r).flags = node(e).flags & Node::Folded;
    return r;
  }
  if (node(e).is(NodeKind::FloatConst))
    return floatConstant(SoftFloat(formatOf(type)).negate(node(e).int_value), type, loc);
  if (op == Tok::Minus && node(e).is(NodeKind::MakeComplex))
    return add(NodeKind::MakeComplex, type, loc, unary(op, node(e).a, loc), unary(op, node(e).b, loc));
  return add(op == Tok::Minus ? NodeKind::Neg : NodeKind::Not, type, loc, e);
}

NodeId Parser::addressOf(NodeId e, SourceLoc loc) {
  const Node n = node(e);
  if (n.type->isFunction() && n.is(NodeKind::Deref))
    return typeOf(n.a)->isPointer() ? n.a : cast(n.a, types.pointerTo(n.type));
  if (n.type->isFunction())
    return add(NodeKind::Decay, types.pointerTo(n.type), loc, e);
  if (n.is(NodeKind::Deref))
    return typeOf(n.a)->isPointer() && n.type == typeOf(n.a).element() ? n.a : cast(n.a, types.pointerTo(n.type));
  const Field *f = n.is(NodeKind::Member) ? static_cast<const Field *>(n.decl) : nullptr;
  if (!n.isLValue() || n.is(NodeKind::Element) || (f && f->is_bit_field)) {
    fail(loc, n.is(NodeKind::Element) ? "address of vector element requested"
              : f && f->is_bit_field  ? "address of bit-field requested"
                                      : "cannot take the address of this expression");
    return errorNode(loc);
  }
  return add(NodeKind::AddressOf, types.pointerTo(n.type), loc, e);
}

NodeId Parser::dereference(NodeId e, SourceLoc loc) {
  QualType type = typeOf(e);
  if (!type->isPointer()) {
    fail(loc, "indirection requires pointer operand ('" + print(type) + "' invalid)");
    return errorNode(loc);
  }
  if (is_cxx && type.element()->isVoid()) {
    fail(loc, "indirection not permitted on operand of type '" + print(type) + "'");
    return errorNode(loc);
  }
  NodeId r = add(NodeKind::Deref, type.element(), loc, e);
  node(r).flags = Node::LValue;
  return r;
}

NodeId Parser::subscript(NodeId a, NodeId b, SourceLoc loc) {
  if (typeOf(a)->isVector()) {
    b = rvalue(b);
    if (!typeOf(b)->isInteger()) {
      fail(loc, "the subscript of a vector is not an integer");
      return errorNode(loc);
    }
    QualType vector = typeOf(a);
    NodeId r = add(NodeKind::Element, types.qualified(vector.element(), vector.quals()), loc, a,
                   cast(b, types.get(TypeKind::Long)));
    node(r).flags = node(a).flags & Node::LValue;
    return r;
  }
  a = rvalue(a), b = rvalue(b);
  const bool is_swapped = typeOf(a)->isInteger();
  if (is_swapped)
    std::swap(a, b);
  if (!typeOf(a)->isPointer() || !typeOf(b)->isInteger()) {
    fail(loc, typeOf(a)->isPointer() ? "array subscript is not an integer"
                                     : "subscripted value is not an array, pointer, or vector");
    return errorNode(loc);
  }
  const NodeId element = pointerAdd(a, b, false, loc);
  if (is_swapped && is_cxx && node(element).is(NodeKind::PointerAdd))
    node(element).extra = 1;
  return dereference(element, loc);
}

bool Parser::findField(const Record &r, const Identifier *name, std::vector<const Field *> &path) {
  for (const Field *f : r.fields)
    if (f->name == name) {
      path.push_back(f);
      return true;
    }
  for (const Field *f : r.fields)
    if (f->is_anonymous) {
      path.push_back(f);
      if (findField(*f->type->record, name, path))
        return true;
      path.pop_back();
    }
  return false;
}

NodeId Parser::member(NodeId base, const Field *f, SourceLoc loc) {
  const unsigned quals = typeOf(base).quals() & ~(f->is_mutable ? unsigned(QualType::Const) : 0);
  const QualType type = f->type->isReference() ? f->type : types.qualified(f->type, quals);
  NodeId r = add(NodeKind::Member, type, loc, base);
  node(r).decl = f;
  node(r).flags = node(base).flags & (Node::LValue | Node::XValue);
  return r;
}

NodeId Parser::member(NodeId e, Identifier *name, bool is_arrow, SourceLoc loc) {
  if (is_arrow)
    e = dereference(rvalue(e), loc);
  if (failed())
    return e;
  QualType type = typeOf(e);
  if (type->isVector() && type->is_ext)
    return vectorComponents(e, name, loc);
  if (!type->isRecord()) {
    fail(loc, "member reference base type '" + print(type) + "' is not a structure or union");
    return errorNode(loc);
  }
  if (!requireComplete(type, loc, "member access into incomplete type"))
    return errorNode(loc);
  std::vector<const Field *> path;
  if (!findField(*type->record, name, path)) {
    fail(loc, "no member named '" + std::string(name->name) + "' in '" + print(type) + "'");
    return errorNode(loc);
  }
  for (const Field *f : path)
    e = member(e, f, loc);
  return e;
}

//===----------------------------------------------------------------------===//
// Assignment, conditional expression
//===----------------------------------------------------------------------===//

// Clang's rule for vectors; the rest is checked where 1 is added.
bool Parser::checkIncrement(NodeId e, Tok op, SourceLoc loc) {
  if (!typeOf(e)->isVector())
    return true;
  fail(loc, std::string("cannot ") + (op == Tok::PlusPlus ? "increment" : "decrement") + " value of type '" +
                print(typeOf(e)) + "'");
  return false;
}

bool Parser::checkAssignable(NodeId e, SourceLoc loc) {
  const Node &n = node(e);
  if (!n.isLValue() || n.type->isFunction() || n.type->isArray() || n.type->isVoid()) {
    fail(loc, "expression is not assignable");
    return false;
  }
  if (n.type.isConst() || (n.type->isRecord() && n.type->record->has_const_field)) {
    const bool is_named = n.is(NodeKind::DeclRef) && n.decl->name;
    fail(loc, is_named ? "cannot assign to variable '" + std::string(n.decl->name->name) +
                             "' with const-qualified type '" + print(n.type) + "'"
                       : std::string("read-only variable is not assignable"));
    return false;
  }
  return requireComplete(n.type, loc);
}

static bool isComponents(const Node &n) { return n.is(NodeKind::BuiltinCall) && (n.flags & Node::Components); }

NodeId Parser::assign(NodeId a, NodeId b, SourceLoc loc) {
  if (isComponents(node(a)))
    return assignComponents(NodeKind::Assign, a, b, loc);
  if (!checkAssignable(a, loc))
    return a;
  b = convert(b, typeOf(a), "assigning to");
  QualType type = typeOf(a)->kind == TypeKind::Atomic ? typeOf(a).element() : typeOf(a);
  return add(NodeKind::Assign, type.unqualified(), loc, a, b);
}

NodeId Parser::compoundAssign(NodeKind op, NodeId a, NodeId b, SourceLoc loc, bool is_postfix) {
  if (isComponents(node(a)))
    return assignComponents(op, a, b, loc);
  if (!checkAssignable(a, loc))
    return a;
  b = rvalue(b);
  QualType type = typeOf(a)->kind == TypeKind::Atomic ? typeOf(a).element() : typeOf(a);
  type = type.unqualified();
  NodeId old = opaque(type, loc);
  if (node(a).is(NodeKind::Member))
    if (const Field *f = static_cast<const Field *>(node(a).decl); f->is_bit_field)
      node(old).extra = f->bit_width;
  // A constant needs no evaluation before.
  NodeId operand = NodeId::None, right = b;
  if (!node(b).is(NodeKind::IntConst) && !node(b).is(NodeKind::FloatConst)) {
    operand = b;
    right = opaque(typeOf(b), loc);
    if (QualType promoted = promotedType(b); typeOf(b)->isInteger() && promoted->canonical != typeOf(b)->canonical) {
      operand = cast(b, promoted);
      node(right).type = promoted;
    }
  }
  NodeId value = binary(op, old, right, loc);
  if (!failed())
    value = convert(value, type, "assigning to");
  NodeId r = add(NodeKind::Update, type, loc, a, operand, value, old);
  if (is_postfix)
    node(r).flags |= Node::Postfix;
  return r;
}

QualType Parser::conditionalType(NodeId &a, NodeId &b) {
  QualType ta = typeOf(a), tb = typeOf(b);
  if (ta->isArithmetic() && tb->isArithmetic()) {
    if (ta->canonical == tb->canonical && !ta->isInteger())
      return ta.unqualified();
    QualType type = usualArithmetic(a, b);
    // Here a real number becomes a complex one.
    a = cast(a, type), b = cast(b, type);
    return type;
  }
  if (ta->isVoid() || tb->isVoid()) {
    a = toVoid(a), b = toVoid(b);
    return types.voidType();
  }
  if (ta->isRecord() || ta->isVector())
    return types.areCompatible(ta, tb) ? ta.unqualified() : QualType();
  QualType type;
  if (ta->isPointerLike() && isNullConstant(b) && !(isNullConstant(a) && tb->isPointer())) {
    type = ta;
  } else if (tb->isPointerLike() && isNullConstant(a)) {
    type = tb;
  } else if (ta->isPointer() && tb->isPointer()) {
    QualType pa = ta.element(), pb = tb.element();
    unsigned quals = pa.quals() | pb.quals();
    QualType common = types.composite(types.unqualified(pa), types.unqualified(pb));
    // clang warns about types that do not agree and uses void *.
    if (!common || pa->isVoid() || pb->isVoid())
      common = types.voidType();
    if (pa->isArray() || pb->isArray())
      common = common->isVoid() ? common : pa;
    type = types.pointerTo(types.qualified(common, quals));
  } else if (ta->isPointer() && tb->isInteger()) {
    type = ta;
  } else if (ta->isInteger() && tb->isPointer()) {
    type = tb;
  } else {
    return {};
  }
  type = type.unqualified();
  a = cast(a, type), b = cast(b, type);
  return type;
}

NodeId Parser::conditional(NodeId c, NodeId a, NodeId b, SourceLoc loc) {
  c = rvalue(c), a = rvalue(a), b = rvalue(b);
  if (typeOf(c)->isVector() && typeOf(c)->is_ext)
    return vectorConditional(c, a, b, loc);
  c = condition(c);
  QualType type = conditionalType(a, b);
  if (!type) {
    fail(loc, "incompatible operand types ('" + print(typeOf(a)) + "' and '" + print(typeOf(b)) + "')");
    return errorNode(loc);
  }
  if (node(c).is(NodeKind::IntConst) || node(c).is(NodeKind::FloatConst))
    return isZero(c) ? b : a;
  return add(NodeKind::Conditional, type, loc, c, a, b);
}

NodeId Parser::conditionalOrValue(NodeId a, NodeId b, SourceLoc loc) {
  if (typeOf(a)->isVector() && (is_cxx || typeOf(a)->is_ext)) {
    a = rvalue(a);
    return vectorConditional(a, a, b, loc);
  }
  a = is_cxx ? rvalue(a) : condition(a), b = rvalue(b);
  // The value is evaluated once and used twice.
  NodeId value = opaque(typeOf(a), loc);
  if (isIntConst(a))
    value = a;
  NodeId test = value;
  QualType type = conditionalType(value, b);
  if (!type) {
    fail(loc, "incompatible operand types ('" + print(typeOf(a)) + "' and '" + print(typeOf(b)) + "')");
    return errorNode(loc);
  }
  if (isIntConst(a))
    return isZero(a) ? b : value;
  // The value as the result, with the opaque node inside.
  NodeId r = add(NodeKind::ConditionalOrValue, type, loc, a, b, value, test);
  return r;
}

//===----------------------------------------------------------------------===//
// Calls, sizes
//===----------------------------------------------------------------------===//

NodeId Parser::callNode(NodeId callee, QualType result, std::span<const NodeId> args, SourceLoc loc) {
  uint32_t first = body->lists.extend(args.size());
  std::copy(args.begin(), args.end(), body->lists.begin() + first);
  return add(NodeKind::Call, result.unqualified(), loc, callee, NodeId(first), NodeId(args.size()));
}

NodeId Parser::call(NodeId callee, std::vector<NodeId> &args, SourceLoc loc) {
  if (node(callee).is(NodeKind::DeclRef) && node(callee).decl->kind == DeclKind::Function) {
    auto *f = static_cast<const Function *>(node(callee).decl);
    if (f->builtin) {
      NodeId r = builtinCall(f->builtin, args, loc);
      if (r != NodeId::None || failed())
        return r;
    }
    node(callee).type = f->type;
  }
  callee = rvalue(callee);
  QualType type = typeOf(callee);
  if (!type->isPointer() || !type.element()->isFunction()) {
    fail(loc, "called object type '" + print(type) + "' is not a function or function pointer");
    return errorNode(loc);
  }
  QualType f = type.element();
  if (f->has_prototype && (args.size() < f->params.size() || (args.size() > f->params.size() && !f->is_variadic))) {
    fail(loc, "wrong number of arguments: expected " + std::to_string(f->params.size()) + ", have " +
                  std::to_string(args.size()));
    return errorNode(loc);
  }
  for (size_t i = 0; i != args.size(); ++i) {
    if (failed())
      return errorNode(loc);
    // With the attributes of the parameter types: they may align a copy.
    if (i < f->params.size()) {
      args[i] =
          convert(args[i], type.element().raw()->params.size() > i ? type.element().raw()->params[i] : f->params[i],
                  "passing to a parameter of type");
      continue;
    }
    NodeId a = rvalue(args[i]);
    if (typeOf(a)->isInteger())
      a = promote(a);
    else if (typeOf(a)->kind == TypeKind::Float || typeOf(a)->kind == TypeKind::Float16)
      a = cast(a, types.get(TypeKind::Double));
    else if (typeOf(a)->isVoid() || !requireComplete(typeOf(a), locOf(a)))
      fail(locOf(a), "argument type '" + print(typeOf(a)) + "' is incomplete");
    args[i] = a;
  }
  QualType result = f.element();
  if (!result->isVoid() && !requireComplete(result, loc))
    return errorNode(loc);
  return callNode(callee, result, args, loc);
}

NodeId Parser::sizeOfNode(QualType type, SourceLoc loc) {
  if (!isVariable(type)) {
    if (type->isVoid() || type->isFunction())
      return constant(1, types.sizeType(), loc);
    return requireComplete(type, loc, "invalid application of 'sizeof' to an incomplete type")
               ? constant(sizeOf(type), types.sizeType(), loc)
               : errorNode(loc);
  }
  NodeId element = sizeOfNode(type.element(), loc);
  NodeId count =
      type->is_variable ? rvalue(reference(type->size_variable, loc)) : constant(type->count, types.sizeType(), loc);
  return arithmetic(NodeKind::Mul, count, element, types.sizeType(), loc);
}
