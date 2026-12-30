//===- ConstantEvaluation.cpp - Values that the compiler has to know ------===//
#include "HIR/Layout.h"
#include "Parse/Parser.h"

using namespace lamvil;
using namespace lamvil::hir;

const Body *Parser::bodyOf(const Function &cf) {
  Function &f = const_cast<Function &>(cf);
  if (!f.body && !f.is_deleted)
    parseBodyOf(f);
  return failed() ? nullptr : f.body;
}

// A static member may have its value outside of the class template.
void Parser::findInitializer(Variable &v) {
  if (v.is_static_member && !v.init_token && v.init == NodeId::None && !failed())
    instantiateVariable(v);
  ensureInitializer(v);
}

bool Parser::readInitializer(const Variable &v) {
  findInitializer(const_cast<Variable &>(v));
  return !failed() && (v.init != NodeId::None || v.is_constexpr);
}

const Variable *Parser::capturedVariable(const Field &f) {
  if (isInLambda())
    for (const Capture &c : currentCaptures())
      if (c.field == &f)
        return c.variable;
  return nullptr;
}

//===----------------------------------------------------------------------===//
// Values
//===----------------------------------------------------------------------===//

// Says what the object of an address is without the interpreter. Returns false if it does not live long enough.
bool Parser::settle(Body &b, ConstantValue &value) {
  const ConstantObject *o = std::exchange(value.object, nullptr);
  if (!o)
    return true;
  switch (o->kind) {
  case ConstantObject::Variable:
    if (const auto &v = static_cast<const Variable &>(*o->decl); v.is_local || v.tls != TLSKind::None)
      return false;
    [[fallthrough]];
  case ConstantObject::Function:
    value.decl = o->decl;
    return true;
  case ConstantObject::String: {
    Node n;
    n.kind = NodeKind::String, n.flags = Node::LValue;
    const uint8_t size = o->literal.char_size;
    n.type = types.arrayOf(size == 1 ? types.charType() : types.integer(size, false), o->size / size);
    n.a = NodeId(b.strings.push(o->literal));
    value.literal = b.nodes.push(n);
    return true;
  }
  case ConstantObject::TypeInfo: {
    Node n;
    n.kind = NodeKind::TypeInfoOf, n.flags = Node::LValue;
    n.type = typeInfoType(SourceLoc());
    n.a = NodeId::None;
    Node type;
    type.kind = NodeKind::Opaque, type.type = o->type;
    n.b = b.nodes.push(type);
    value.literal = b.nodes.push(n);
    return true;
  }
  default:
    return false;
  }
}

// The value of an expression that the compiler has to know.
bool Parser::evaluate(const Body &b, NodeId n, ConstantValue &value) {
  if (Evaluator(b, checks_overflow, !is_cxx).evaluate(n, value))
    return true;
  if (options.lang.standard < LangOptions::C23 || failed() || !b[n].type->isScalar() || isMethodPointer(b[n].type))
    return false;
  value = {};
  return interpreter.evaluate(b, n, value) && !failed() && settle(const_cast<Body &>(b), value);
}

bool Parser::foldConst(NodeId n, ConstantValue &v) {
  if (Evaluator(*body, false, false, /*reads_const=*/true).evaluate(n, v))
    return true;
  if (failed() || !typeOf(n)->isScalar())
    return false;
  v = {};
  interpreter.is_folding = true;
  const bool is_constant = interpreter.evaluate(*body, n, v);
  interpreter.is_folding = false;
  return is_constant && !failed() && settle(*body, v);
}

bool Parser::constantInteger(NodeId e, __int128 &value) {
  e = rvalue(e);
  if (failed())
    return false;
  if (isIntConst(e) && typeOf(e)->isInteger()) {
    value = node(e).int_value;
    return true;
  }
  ConstantValue v;
  if (!typeOf(e)->isInteger() || !evaluate(*body, e, v) || v.kind != ConstantValue::Int || v.isBase())
    return false;
  value = v.bits;
  return true;
}

// Why the last evaluation failed, for messages.
std::string Parser::evaluationNote() const { return interpreter.reason.empty() ? "" : " (" + interpreter.reason + ")"; }

// The value of a call that must be known now.
NodeId Parser::evaluateImmediate(NodeId e, SourceLoc loc) {
  const Node n = node(e);
  auto reject = [&] {
    if (!failed())
      fail(loc, "call to consteval function is not a constant expression" + evaluationNote());
    return errorNode(loc);
  };
  if (n.is(NodeKind::Deref) && n.isLValue()) {
    const NodeId address = evaluateImmediate(n.a, loc);
    NodeId r = failed() ? address : add(NodeKind::Deref, n.type, loc, address);
    node(r).flags = n.flags;
    return r;
  }
  ConstantValue value;
  if (n.type->isVoid()) {
    const NodeId zero = constant(0, types.intType(), loc);
    if (!evaluate(*body, add(NodeKind::Comma, types.intType(), loc, e, zero), value))
      return reject();
    return cast(zero, n.type);
  }
  if (!isEvaluatedInMemory(n.type)) {
    if (!evaluate(*body, e, value))
      return reject();
    return constantNode(value, n.type, loc);
  }
  const std::unique_ptr<ConstantObject> o = interpreter.evaluateObject(*body, e);
  const NodeId r = o && !failed() ? objectNode(*o, n.type, loc) : NodeId::None;
  return r == NodeId::None ? reject() : r;
}

//===----------------------------------------------------------------------===//
// Values as nodes
//===----------------------------------------------------------------------===//

NodeId Parser::constantNode(const ConstantValue &value, QualType type, SourceLoc loc) {
  if (value.minus)
    return errorNode(loc);
  if (!value.isBase()) {
    if (value.kind == ConstantValue::Complex) {
      const QualType element = type.element();
      auto part = [&](unsigned __int128 v) {
        return element->isFloat() ? floatConstant(v, element, loc) : constant(v, element, loc);
      };
      const NodeId real = part(value.bits);
      return add(NodeKind::MakeComplex, type.unqualified(), loc, real, part(value.imaginary));
    }
    return type->isFloat() ? floatConstant(value.bits, type, loc) : constant(value.bits, type, loc);
  }
  const NodeId object = value.decl ? reference(value.decl, loc) : value.literal;
  const QualType object_type = typeOf(object), byte = types.charType();
  NodeId p = object_type->isFunction() ? add(NodeKind::Decay, types.pointerTo(object_type), loc, object)
                                       : add(NodeKind::AddressOf, types.pointerTo(object_type), loc, object);
  if (value.bits) {
    const NodeId offset = constant(value.bits, types.get(TypeKind::Long), loc);
    p = add(NodeKind::PointerAdd, types.pointerTo(byte), loc, cast(p, types.pointerTo(byte)), offset);
  }
  return add(NodeKind::Cast, type.unqualified(), loc, p);
}

// Adds the parts of an object of the type at `at` that are not 0. Returns false if one cannot be a constant.
bool Parser::collectParts(ConstantObject &o, QualType type, uint64_t at, std::vector<Init> &out, SourceLoc loc) {
  const uint64_t size = std::min(sizeOf(type), o.size - at);
  const bool has_address = [&] {
    auto r = o.firstFrom(at);
    return r != o.relocations.end() && r->offset < at + size;
  }();
  const bool is_zero = !has_address && std::all_of(o.bytes + at, o.bytes + at + size, [](uint8_t c) { return !c; });
  if (is_zero && !hasMemberPointer(type))
    return true;
  auto address = [&](const ConstantObject::Relocation &r, QualType pointer) {
    int64_t offset;
    memcpy(&offset, o.bytes + r.offset, 8);
    ConstantValue v{.kind = ConstantValue::Address, .bits = (unsigned __int128)(__int128(offset)), .object = r.base};
    if (r.base->kind == ConstantObject::VTable) {
      const Record &record = *r.base->table.record;
      const std::vector<VTablePointer> pointers = vtablePointers(record);
      uint32_t i = 0;
      while (pointers[i].base.offset != r.base->table.offset)
        ++i;
      const NodeId n = add(NodeKind::VTableAddress, types.pointerTo(types.voidType()), loc, NodeId(i));
      node(n).decl = &record;
      out.push_back({r.offset, n, nullptr});
      return true;
    }
    if (!settle(*body, v))
      return false;
    out.push_back({r.offset, constantNode(v, pointer, loc), nullptr});
    return true;
  };
  if (type->isArray()) {
    const QualType element = type.element();
    const uint64_t n = sizeOf(element);
    if (!has_address && n <= 4 && element->isBuiltinInteger() && size > 8) {
      const NodeId s = stringNode({o.bytes + at, size}, types.integer(n, false), loc);
      node(s).type = type;
      out.push_back({at, s, nullptr});
      return true;
    }
    for (uint64_t i = 0; n && i * n < size; ++i)
      if (!collectParts(o, element, at + i * n, out, loc))
        return false;
    return true;
  }
  if (type->isVector()) {
    const uint64_t n = sizeOf(type.element());
    for (uint64_t i = 0; i != type->count; ++i)
      if (type.element()->isBool() || !collectParts(o, type.element(), at + i * n, out, loc))
        return false;
    return true;
  }
  if (type->isRecord() && type->record->is_union) {
    // Which member it is does not matter.
    const QualType word = types.pointerTo(types.voidType());
    for (uint64_t i = at, end = at + size; i < end;) {
      if (auto r = o.firstFrom(i); r != o.relocations.end() && r->offset == i) {
        if (!address(*r, word))
          return false;
        i += 8;
        continue;
      }
      uint64_t n = 8;
      while (n > end - i || i % n || (o.firstFrom(i) != o.relocations.end() && o.firstFrom(i)->offset < i + n))
        n /= 2;
      uint64_t v = 0;
      memcpy(&v, o.bytes + i, n);
      if (v)
        out.push_back({i, constant(v, types.integer(n, false), loc), nullptr});
      i += n;
    }
    return true;
  }
  if (type->isRecord()) {
    const Record &r = *type->record;
    if (r.is_dynamic && !r.primary) {
      auto p = o.firstFrom(at);
      if (p != o.relocations.end() && p->offset == at && !address(*p, {}))
        return false;
    }
    for (const BaseClass &b : r.bases)
      if (b.is_virtual || !collectParts(o, b.record->type, at + b.offset, out, loc))
        return false;
    for (const Field *f : r.fields) {
      if (!f->is_bit_field) {
        if (!collectParts(o, f->type, at + f->offset, out, loc))
          return false;
        continue;
      }
      ConstantValue v;
      if (!interpreter.readField(o, at, *f, v))
        continue;
      if (v.bits)
        out.push_back({at, constant(v.bits, f->type, loc), f});
    }
    return true;
  }
  if (isMethodPointer(type)) {
    int64_t adjustment;
    memcpy(&adjustment, o.bytes + at + 8, 8);
    const NodeId n = add(NodeKind::MemberConstant, type.unqualified(), loc, NodeId::None, NodeId(adjustment));
    node(n).decl = has_address ? o.firstFrom(at)->base->decl : nullptr;
    out.push_back({at, n, nullptr});
    return true;
  }
  if (has_address)
    return address(*o.firstFrom(at), type->kind == TypeKind::Atomic ? type.element() : type);
  ConstantValue v;
  if (!interpreter.read(o, at, type, v))
    return true;
  if (type->isMemberPointer() ? int64_t(v.bits) != -1 : true)
    out.push_back({at, constantNode(v, type->kind == TypeKind::Atomic ? type.element() : type, loc), nullptr});
  return true;
}

// The value of a class or an array, or None if it has parts that the object file cannot have.
NodeId Parser::objectNode(ConstantObject &o, QualType type, SourceLoc loc) {
  std::vector<Init> parts;
  if (isMethodPointer(type)) {
    collectParts(o, type, 0, parts, loc);
    // No function: None and an adjustment of 0.
    return parts.empty() ? add(NodeKind::MemberConstant, type.unqualified(), loc, NodeId::None, NodeId(0))
                         : parts[0].value;
  }
  if (!collectParts(o, type, 0, parts, loc))
    return NodeId::None;
  const uint32_t first = body->inits.extend(parts.size());
  std::copy(parts.begin(), parts.end(), body->inits.begin() + first);
  return add(NodeKind::InitList, type.unqualified(), loc, NodeId::None, NodeId(first), NodeId(parts.size()));
}

//===----------------------------------------------------------------------===//
// Variables
//===----------------------------------------------------------------------===//

// Whether the constant value of a variable may stand for it.
bool Parser::isUsableInConstants(Variable &v) {
  if (v.type->isReference())
    return true;
  if (v.is_constexpr)
    return true;
  return v.type.isConst() && !v.type.isVolatile() && v.type->isInteger();
}

// The value of a scalar variable that is a constant.
bool Parser::constantOf(Variable &v, ConstantValue &value) {
  if (v.type->isReference() || !isUsableInConstants(v) || v.type->isAggregate() || v.type->isVector())
    return false;
  // The initializer may use the variable, also through other ones.
  if (v.is_evaluating)
    return false;
  v.is_evaluating = true;
  findInitializer(v);
  v.is_evaluating = false;
  if (failed() || v.init == NodeId::None || !v.body)
    return false;
  if (Evaluator(*v.body, checks_overflow).evaluate(v.init, value))
    return true;
  if (isMethodPointer(v.type))
    return false;
  v.is_evaluating = true;
  ConstantObject *o = interpreter.constantVariable(v);
  v.is_evaluating = false;
  return o && !failed() && interpreter.read(*o, 0, v.type, value) && settle(*const_cast<Body *>(v.body), value);
}

// Replaces the initializer by its value. Returns false if it is not constant.
bool Parser::foldInitializer(Variable &v) {
  ConstantObject *o = interpreter.evaluateVariable(v);
  if (!o || failed())
    return false;
  if (v.init == NodeId::None)
    return true;
  Body *const outer = std::exchange(body, const_cast<Body *>(v.body));
  const SourceLoc loc = node(v.init).loc;
  NodeId value = NodeId::None;
  if (isEvaluatedInMemory(v.type)) {
    value = objectNode(*o, v.type, loc);
  } else if (ConstantValue c; interpreter.read(*o, 0, v.type, c) && settle(*body, c)) {
    value = constantNode(c, v.type, loc);
  }
  body = outer;
  if (value == NodeId::None)
    return false;
  v.init = value;
  return true;
}

bool Parser::checkConstant(Variable &v) {
  if (v.init == NodeId::None || is_signature)
    return true;
  ConstantValue value;
  if (!isEvaluatedInMemory(v.type) && Evaluator(*v.body, checks_overflow || !is_cxx).evaluate(v.init, value))
    return true;
  if (foldInitializer(v)) {
    const ConstantObject *const o =
        v.is_constexpr && !v.is_static_member && needsDestructor(v.type) ? interpreter.constantVariable(v) : nullptr;
    return !o || interpreter.hasConstantDestruction(*o, v.type, v.loc) || failed() ||
           complain(v.loc, "constexpr variable '" + std::string(v.name ? v.name->name : "") +
                               "' must have constant destruction");
  }
  if (!failed())
    fail(v.loc, !v.is_constexpr ? "variable does not have a constant initializer" + evaluationNote()
                                : "constexpr variable '" + std::string(v.name ? v.name->name : "") +
                                      "' must be initialized by a constant expression" + evaluationNote());
  return false;
}

// Whether code has to run for a variable with static storage.
bool Parser::needsDynamicInitialization(Variable &v) {
  // The code for a temporary is in the initializer of its reference.
  if (v.is_temporary && needsDestructor(v.type))
    return true;
  if (v.init == NodeId::None || isConstantInitializer(*v.body, v.init))
    return false;
  interpreter.is_folding = true;
  const bool is_constant = foldInitializer(v);
  interpreter.is_folding = false;
  return !is_constant;
}

// Whether the bytes of an object are known without running anything.
bool Parser::isConstantInitializer(const Body &b, NodeId id) {
  const Node &n = b[id];
  switch (n.kind) {
  case NodeKind::InitList:
    return n.a == NodeId::None && std::all_of(b.initsOf(n).begin(), b.initsOf(n).end(),
                                              [&](const Init &i) { return isConstantInitializer(b, i.value); });
  case NodeKind::String:
  case NodeKind::VTableAddress:
  case NodeKind::MemberConstant:
    return true;
  case NodeKind::Splat:
    return isConstantInitializer(b, n.a);
  case NodeKind::Fill:
    return n.b == NodeId::None && isConstantInitializer(b, n.a);
  default:
    break;
  }
  ConstantValue value;
  return !n.type->isAggregate() && !n.type->isVoid() && Evaluator(b, checks_overflow).evaluate(id, value);
}
