//===- InterpretExpression.cpp - Expressions of a program in the compiler -===//
#include "HIR/Interpreter.h"
#include "HIR/Layout.h"
#include <algorithm>

using namespace lamvil;
using namespace lamvil::hir;

using Int = unsigned __int128;
using Kind = ConstantValue::Kind;

//===----------------------------------------------------------------------===//
// Control flow in expressions
//===----------------------------------------------------------------------===//

// Temporaries end after it, but for those that belong to a variable.
template <class Fn> bool Interpreter::fullExpression(const Node &n, Fn fn) {
  const size_t outer = frame->cleanups.size();
  return fn(n.a) && endTemporaries(outer, n.loc);
}

bool Interpreter::endTemporaries(size_t num_kept, SourceLoc loc) {
  std::vector<Cleanup> kept;
  while (frame->cleanups.size() > num_kept) {
    if (frame->cleanups.back().is_extended) {
      kept.push_back(frame->cleanups.back());
      frame->cleanups.pop_back();
    } else if (!leave(frame->cleanups.size() - 1, loc)) {
      return false;
    }
  }
  frame->cleanups.insert(frame->cleanups.end(), kept.rbegin(), kept.rend());
  return true;
}

template <class Fn> bool Interpreter::statementExpression(const Node &n, Fn fn) {
  const size_t outer = frame->cleanups.size();
  const Node block = node(n.a);
  for (uint32_t i = 0; i != uint32_t(block.c); ++i)
    if (const Flow flow = statement(argument(block, i)); flow != Flow::Normal)
      return flow != Flow::Fail && fail(n.loc, "a jump out of a statement expression") ? false : false;
  return (n.b == NodeId::None || fn(n.b)) && leave(outer, n.loc);
}

// Whether the address of the object may be null.
static bool isWeak(const ConstantObject &o) {
  return o.decl && o.kind != ConstantObject::Temporary && o.decl->kind != DeclKind::Label &&
         as<Entity>(o.decl)->attrs.mayBeNull();
}

bool Interpreter::isTrue(const ConstantValue &v, QualType type, bool &out, SourceLoc loc) {
  switch (v.kind) {
  case ConstantValue::Int:
    out = type->isMemberPointer() ? v.bits != ~Int(0) && uint64_t(v.bits) != ~0ull : v.bits != 0;
    return true;
  case ConstantValue::Float:
    out = !SoftFloat(formatOf(type)).isZero(v.bits);
    return true;
  case ConstantValue::Complex: {
    const QualType element = type.element();
    auto is_zero = [&](Int x) { return element->isFloat() ? SoftFloat(formatOf(element)).isZero(x) : !x; };
    out = !is_zero(v.bits) || !is_zero(v.imaginary);
    return true;
  }
  case ConstantValue::Address:
    if (isWeak(*v.object))
      return fail(loc, "whether a weak symbol has an address");
    out = true;
    return true;
  }
  return false;
}

bool Interpreter::condition(NodeId id, bool &out) {
  const Node n = node(id);
  if (n.is(NodeKind::FullExpr))
    return fullExpression(n, [&](NodeId e) { return condition(e, out); });
  if (isMethodPointer(n.type)) {
    Place p;
    if (!aggregate(id, p) || !access(p, 16, false, n.loc))
      return false;
    auto r = p.object->firstFrom(p.offset);
    out = r != p.object->relocations.end() && r->offset == uint64_t(p.offset);
    return !out || !isWeak(*r->base) || fail(n.loc, "whether a weak symbol has an address");
  }
  ConstantValue v;
  return scalar(id, v) && isTrue(v, n.type, out, n.loc);
}

// Evaluates the condition of a Conditional and calls `fn` with the chosen arm.
template <class Fn> bool Interpreter::conditional(const Node &n, Fn fn) {
  const NodeId a = n.b, b = n.c;
  const bool is_folded = n.extra && !is_gnu_folding;
  bool is_true;
  if (!condition(n.a, is_true))
    return false;
  if (!is_folded)
    return fn(is_true ? a : b);
  const bool was_beyond_rules = is_beyond_rules;
  is_gnu_folding = true;
  const bool is_known = fn(is_true ? a : b);
  is_gnu_folding = false, is_beyond_rules = was_beyond_rules;
  return is_known;
}

//===----------------------------------------------------------------------===//
// Objects
//===----------------------------------------------------------------------===//

// The object of a CompoundLiteral.
bool Interpreter::temporaryObject(const Node &n, Place &out) {
  const Variable &v = *as<Variable>(n.decl);
  if (!v.is_local) {
    if (v.has_dynamic_init && is_folding)
      return fail(n.loc, "a temporary that is set at run time");
    // It lives as long as the program, and is a constant from now on.
    ConstantObject &o = variableObject(v);
    out = {&o, 0};
    if (o.state != ConstantObject::Unknown)
      return o.state != ConstantObject::Failed || fail(n.loc, "a temporary that is no constant");
    if (!beginEvaluation(o, n.loc))
      return false;
    const bool is_known = initialize(out, n.a);
    o.state = is_known ? ConstantObject::Known : ConstantObject::Failed;
    return is_known;
  }
  out = {create(ConstantObject::Temporary, sizeOf(n.type)), 0};
  out.object->decl = &v, out.object->type = v.type;
  // A variable of a structured binding declaration has a name.
  if (v.is_extended)
    frame->locals.push_back({&v, out});
  if (!initialize(out, n.a))
    return false;
  QualType element = v.type;
  while (element->isArray())
    element = element.element();
  const bool is_destroyed = element->isRecord() && !element->record->has_trivial_destructor;
  frame->cleanups.push_back({is_destroyed ? v.type : QualType(), out, v.is_extended});
  return true;
}

// The variable that a member of a lambda captures, if the evaluation does not know the object of the lambda.
const Variable *Interpreter::capturedBy(NodeId member) const {
  const Node &n = node(member);
  if (!n.is(NodeKind::Member) || !typeOf(n.a)->isRecord() || !typeOf(n.a)->record->is_lambda ||
      !node(n.a).is(NodeKind::Deref) || !node(node(n.a).a).is(NodeKind::Load))
    return nullptr;
  const Node &closure = node(node(node(n.a).a).a);
  if (!closure.is(NodeKind::DeclRef) || std::any_of(frame->locals.begin(), frame->locals.end(),
                                                    [&](const Local &l) { return l.variable == closure.decl; }))
    return nullptr;
  return host.capturedVariable(as<Field>(*n.decl));
}

bool Interpreter::capturedPlace(const Variable &v, Place &out, SourceLoc loc) {
  out = {&variableObject(v), 0};
  if (ConstantObject *o = v.type->isReference() ? foreignObject(out, loc) : nullptr) {
    out = {o, 0};
    return true;
  }
  ConstantValue address;
  return !v.type->isReference() || (load(out, v.type, address, loc) && pointee(address, out, loc));
}

bool Interpreter::place(NodeId id, Place &out) {
  const Node n = node(id);
  switch (n.kind) {
  case NodeKind::DeclRef: {
    if (n.decl->kind == DeclKind::Function) {
      out = {&functionObject(as<Function>(*n.decl)), 0};
      return true;
    }
    if (n.decl->kind != DeclKind::Variable)
      return fail(n.loc, "use of this name");
    const auto *v = as<Variable>(n.decl);
    for (size_t i = frame->locals.size(); i--;)
      if (frame->locals[i].variable == v) {
        out = frame->locals[i].place;
        return true;
      }
    if (v->tls != TLSKind::None)
      return fail(n.loc, "use of a variable of a thread");
    // That of a ?: b has no declaration.
    if (v->is_temporary && v->is_local) {
      out = {create(ConstantObject::Temporary, sizeOf(v->type)), 0};
      out.object->decl = v, out.object->type = v->type;
      frame->locals.push_back({v, out});
      return true;
    }
    out = {&variableObject(*v), 0};
    return true;
  }
  case NodeKind::TypeInfoOf: {
    QualType type = node(n.b).type;
    if (n.a != NodeId::None) {
      Place object;
      const ConstantObject *const table = place(n.a, object) ? dynamicType(object, n.loc) : nullptr;
      if (!table)
        return false;
      type = table->table.record->type;
    }
    out = {&typeInfoObject(type), 0};
    return true;
  }
  case NodeKind::String:
    out = {&stringObject(frame->body.strings[uint32_t(n.a)]), 0};
    return true;
  case NodeKind::CompoundLiteral:
    return temporaryObject(n, out);
  case NodeKind::Deref: {
    if (node(n.a).is(NodeKind::Load) && typeOf(node(n.a).a)->isReference())
      if (const Variable *v = capturedBy(node(n.a).a))
        return capturedPlace(*v, out, n.loc);
    ConstantValue v;
    return scalar(n.a, v) && pointee(v, out, n.loc);
  }
  case NodeKind::Member: {
    if (const Variable *v = n.type->isReference() ? nullptr : capturedBy(id))
      return capturedPlace(*v, out, n.loc);
    if (!(node(n.a).isLValue() ? place(n.a, out) : aggregate(n.a, out)))
      return false;
    if (!isInObject(out, typeOf(n.a)))
      return fail(n.loc, "access to a field of a pointer past the end");
    const auto &field = as<Field>(*n.decl);
    if (const Record *r = typeOf(n.a)->record; r->is_union)
      if (const Field *active = out.object->activeMember(uint64_t(out.offset), *r))
        out.is_inactive |= active != &field;
    if (field.is_bit_field)
      out.bit_field = &field;
    else
      out.offset += int64_t(field.offset);
    return true;
  }
  case NodeKind::Element: {
    ConstantValue i;
    if (!(node(n.a).isLValue() ? place(n.a, out) : aggregate(n.a, out)) || !scalar(n.b, i))
      return false;
    if (i.kind != ConstantValue::Int || i.bits >= typeOf(n.a)->count || n.type->isBool())
      return fail(n.loc, "an element of a vector that is not there");
    out.offset += int64_t(uint64_t(i.bits) * sizeOf(n.type));
    return true;
  }
  case NodeKind::Real:
  case NodeKind::Imag:
    if (!place(n.a, out))
      return false;
    out.offset += n.is(NodeKind::Imag) ? int64_t(sizeOf(n.type)) : 0;
    return true;
  case NodeKind::ToBase: {
    if (!(node(n.a).isLValue() ? place(n.a, out) : aggregate(n.a, out)))
      return false;
    if (!isInObject(out, typeOf(n.a)))
      return fail(n.loc, "base class of a pointer past the end");
    const BaseClass &b = typeOf(n.a)->record->bases[uint32_t(n.b)];
    if (b.is_virtual)
      return toVirtualBase(out, *b.record, n.loc);
    out.offset += int64_t(b.offset);
    return true;
  }
  case NodeKind::ToDerived:
    if (!place(n.a, out))
      return false;
    out.offset -= int64_t(n.type->record->bases[uint32_t(n.b)].offset);
    if (const ConstantObject &o = *out.object; o.kind != ConstantObject::Foreign && o.type)
      if (const uint64_t size = o.is_array ? sizeOf(o.type) : 0;
          out.offset < 0 ||
          !mayHaveObject(o.type, size ? uint64_t(out.offset) % size : uint64_t(out.offset), *n.type->record))
        return fail(n.loc, "a conversion to a class that the object does not have");
    return true;
  case NodeKind::MemberAccess: {
    ConstantValue v;
    if (!place(n.a, out) || !scalar(n.b, v))
      return false;
    if (v.kind != ConstantValue::Int || int64_t(v.bits) == -1)
      return fail(n.loc, "use of a null pointer to a member");
    out.offset += int64_t(v.bits);
    return true;
  }
  case NodeKind::FullExpr:
    return fullExpression(n, [&](NodeId e) { return place(e, out); });
  case NodeKind::Comma:
    return discard(n.a) && place(n.b, out);
  case NodeKind::Conditional: {
    if (!n.isLValue())
      return aggregate(id, out);
    return conditional(n, [&](NodeId arm) { return place(arm, out); });
  }
  case NodeKind::Update: {
    ConstantValue v;
    return update(n, &out, v);
  }
  case NodeKind::Assign: {
    ConstantValue v;
    return isEvaluatedInMemory(n.type) ? aggregate(id, out) : assign(n, &out, v);
  }
  default:
    if (isEvaluatedInMemory(n.type))
      return aggregate(id, out);
    return fail(n.loc, "an object that constant expressions cannot have");
  }
}

// A value in memory: where it is.
bool Interpreter::aggregate(NodeId id, Place &out) {
  const Node n = node(id);
  switch (n.kind) {
  case NodeKind::Load:
    return place(n.a, out);
  case NodeKind::Member:
  case NodeKind::CompoundLiteral:
  case NodeKind::DeclRef:
  case NodeKind::Deref:
    return place(id, out);
  case NodeKind::Comma:
    return discard(n.a) && aggregate(n.b, out);
  case NodeKind::Assign: {
    Place from;
    // The copy forgets which members of unions in these bytes are active.
    return aggregate(n.b, from) && place(n.a, out) && modify(out, n.type, n.loc) &&
           activate(n.a, out, /*is_assignment=*/true) && copyObject(out, from, n.type, n.loc) &&
           activate(n.a, out, /*is_assignment=*/false);
  }
  case NodeKind::Opaque: {
    ConstantValue v;
    return scalar(id, v) && pointee(v, out, n.loc);
  }
  case NodeKind::Update: {
    ConstantValue v;
    return update(n, &out, v);
  }
  default:
    if (!isComplete(n.type))
      return fail(n.loc, "object of an incomplete type");
    out = {create(ConstantObject::Temporary, sizeOf(n.type)), 0};
    return initialize(out, id);
  }
}

// Nothing else refers to `to` yet.
bool Interpreter::initialize(const Place &to, NodeId id) {
  const Node n = node(id);
  switch (n.kind) {
  case NodeKind::FullExpr:
    return fullExpression(n, [&](NodeId e) { return initialize(to, e); });
  case NodeKind::InitList:
    return initializeList(to, n);
  case NodeKind::String: {
    const StringLiteral s = frame->body.strings[uint32_t(n.a)];
    const uint64_t size = s.bytes.size(), whole = sizeOf(n.type);
    return copyBytes(to, {&stringObject(s), 0}, size, n.loc) &&
           (whole <= size || setZero({to.object, to.offset + int64_t(size)}, whole - size, n.type, n.loc));
  }
  case NodeKind::Construct:
    return construct(n, to);
  case NodeKind::Fill:
    return initializeFill(to, n);
  case NodeKind::ThreeWay:
    return threeWay(n, to);
  case NodeKind::ToUnion:
    return initialize(to, n.a);
  default:
    break;
  }
  if (n.type->isVoid())
    return discard(id);
  if (!isEvaluatedInMemory(n.type)) {
    ConstantValue v;
    return scalar(id, v) && store(to, n.type, v, n.loc);
  }
  switch (n.kind) {
  case NodeKind::Call:
    return call(n, &to, nullptr);
  case NodeKind::MemberConstant: {
    if (!access(to, 16, true, n.loc) || !setZero(to, 16, frame->body[id].type, n.loc))
      return false;
    ConstantObject &o = *to.object;
    if (n.decl) {
      const auto &f = as<Function>(*targetOf(const_cast<Decl *>(n.decl)));
      o.relocations.insert(o.firstFrom(to.offset), {uint64_t(to.offset), &functionObject(f)});
    }
    const int64_t adjustment = int32_t(uint32_t(n.b));
    memcpy(o.bytes + to.offset + 8, &adjustment, 8);
    return true;
  }
  case NodeKind::Cast:
    if (n.type->isVector() && typeOf(n.a)->canonical != n.type->canonical)
      return fail(n.loc, "a conversion of a vector");
    return initialize(to, n.a);
  case NodeKind::BitCast:
    return initialize(to, n.a);
  case NodeKind::AdjustMemberPointer: {
    ConstantValue v;
    if (!initialize(to, n.a) || !scalar(n.b, v))
      return false;
    int64_t adjustment;
    memcpy(&adjustment, to.object->bytes + to.offset + 8, 8);
    adjustment += int64_t(v.bits);
    memcpy(to.object->bytes + to.offset + 8, &adjustment, 8);
    return true;
  }
  case NodeKind::Comma:
    return discard(n.a) && initialize(to, n.b);
  case NodeKind::StatementExpr:
    return statementExpression(n, [&](NodeId e) { return initialize(to, e); });
  case NodeKind::Conditional:
    return conditional(n, [&](NodeId arm) { return initialize(to, arm); });
  case NodeKind::Load:
  case NodeKind::Member:
  case NodeKind::CompoundLiteral:
  case NodeKind::DeclRef:
  case NodeKind::Deref:
  case NodeKind::Assign:
  case NodeKind::Update:
  case NodeKind::Opaque: {
    Place from;
    return aggregate(id, from) && copyObject(to, from, n.type, n.loc);
  }
  default:
    if (n.type->isVector() && (n.is(NodeKind::Splat) || n.is(NodeKind::Neg) || n.is(NodeKind::Not) ||
                               (n.kind >= NodeKind::Mul && n.kind <= NodeKind::NotEqual)))
      return vectorOperation(to, n);
    if (n.is(NodeKind::BuiltinCall) &&
        (Builtin(n.extra) == Builtin::ConvertVector || Builtin(n.extra) == Builtin::ShuffleVector))
      return vectorBuiltin(to, n);
    return fail(n.loc, "a value that constant expressions cannot have");
  }
}

// Null if it is not clear: a list without braces for a member that is an aggregate has the values of its parts.
static const Field *initializedMember(const Record &r, const Init &init, QualType type) {
  const Field *found = nullptr;
  for (const Field *f : r.fields) {
    const bool is_same = init.bit_field ? f == init.bit_field : f->type->canonical == type->canonical;
    const bool may_have_it = f->type->isAggregate() && (!type->isScalar() || mayHaveNumber(f->type, 0, type));
    if (is_same ? found != nullptr : may_have_it)
      return nullptr;
    if (is_same)
      found = f;
  }
  return found;
}

static bool hasUnion(QualType type) {
  while (type->isArray())
    type = type.element();
  if (!type->isRecord())
    return false;
  const Record &r = *type->record;
  return r.is_union || std::ranges::any_of(r.bases, [](const BaseClass &b) { return hasUnion(b.record->type); }) ||
         std::ranges::any_of(r.fields, [](const Field *f) { return hasUnion(f->type); });
}

// `init` is a value for the part of an object at `offset` in `type`: sets the active members of the unions around it.
static void setActiveIn(ConstantObject &o, uint64_t base, QualType type, uint64_t offset, const Init &init,
                        QualType value_type) {
  while (type->isArray()) {
    if (type->is_unbounded || type->is_variable)
      return;
    const uint64_t step = sizeOf(type.element());
    if (!step)
      return;
    const uint64_t index = offset / step;
    if (index >= type->count)
      return;
    base += index * step;
    offset %= step;
    type = type.element();
  }
  if (!type->isRecord())
    return;
  const Record &r = *type->record;
  if (r.is_union) {
    if (!offset || init.member)
      if (const Field *f = init.member ? r.fields[init.member - 1] : initializedMember(r, init, value_type)) {
        o.setActive(base, r, *f);
        Init inner = init;
        inner.member = 0;
        if (!f->is_bit_field && f->type->canonical != value_type->canonical)
          setActiveIn(o, base, f->type, offset, inner, value_type);
      }
    return;
  }
  for (const BaseClass &b : r.bases)
    if (!b.is_virtual && offset >= b.offset && offset < b.offset + b.record->data_size)
      setActiveIn(o, base + b.offset, b.record->type, offset - b.offset, init, value_type);
  for (const Field *f : r.fields)
    if ((f->type->isRecord() || (f->type->isArray() && !f->type->is_unbounded && !f->type->is_variable)) &&
        offset >= f->offset && offset < f->offset + sizeOf(f->type))
      setActiveIn(o, base + f->offset, f->type, offset - f->offset, init, value_type);
}

bool Interpreter::initializeList(const Place &to, const Node &n) {
  uint64_t size = sizeOf(n.type);
  if (n.type->isRecord())
    size = n.type->record->is_empty ? 0 : n.type->record->data_size;
  const size_t num_opaque = frame->opaques.size();
  if (n.a != NodeId::None)
    frame->opaques.push_back({n.a, pointerTo(to)});
  if (!setZero(to, size, n.type, n.loc))
    return false;
  std::optional<Transition> transition;
  if (n.type->isRecord())
    transition.emplace(*this, to, *n.type->record, /*is_base=*/false);
  // Until it is initialized, a part has no value for those before it.
  ConstantObject &o = *to.object;
  for (const Init &init : std::span(frame->body.inits.begin() + uint32_t(n.b), uint32_t(n.c)))
    if (const QualType type = typeOf(init.value); !init.bit_field && isComplete(type) && !type->isVoid())
      if (const uint64_t at = uint64_t(to.offset) + init.offset; at < o.size)
        std::fill_n(o.is_set + at, std::min(copiedSize(type), o.size - at), 0);
  // {} gives a value to the first member.
  if (n.type->isRecord() && n.type->record->is_union && !uint32_t(n.c)) {
    const Record &r = *n.type->record;
    const auto first = std::ranges::find_if(r.fields, [](const Field *f) { return f->name || f->is_anonymous; });
    if (first != r.fields.end())
      o.setActive(uint64_t(to.offset), r, **first);
  }
  const bool has_union = hasUnion(n.type);
  // The values of a union's only member can be several.
  const bool has_parts = n.type->isRecord() && n.type->record->is_union && uint32_t(n.c) != 1;
  for (uint32_t i = 0; i != uint32_t(n.c); ++i) {
    const Init init = frame->body.inits[uint32_t(n.b) + i];
    if (!initialize({to.object, to.offset + int64_t(init.offset), init.bit_field}, init.value))
      return false;
    if (has_union && (!has_parts || init.member))
      setActiveIn(o, uint64_t(to.offset), n.type, init.offset, init, typeOf(init.value));
  }
  frame->opaques.resize(num_opaque);
  return true;
}

// Also what is done to each element, a value without a type.
bool Interpreter::initializeFill(const Place &to, const Node &n) {
  if (!n.type->isArray())
    return fail(n.loc, "an array of this kind");
  const bool is_effect = typeOf(n.a)->isVoid();
  const int64_t size = is_effect ? 0 : int64_t(sizeOf(n.type.element()));
  for (uint64_t i = 0; i != n.type->count; ++i) {
    if (!step(n.loc))
      return false;
    if (n.b != NodeId::None)
      frame->opaques.push_back({n.b, {.bits = i}});
    if (!(is_effect ? discard(n.a) : initialize({to.object, to.offset + int64_t(i) * size}, n.a)))
      return false;
    if (n.b != NodeId::None)
      frame->opaques.pop_back();
  }
  return true;
}

bool Interpreter::threeWay(const Node &n, const Place &to) {
  ConstantValue a, b;
  if (!scalar(n.a, a) || !scalar(n.b, b))
    return false;
  const QualType type = typeOf(n.a);
  uint8_t result;
  if (type->isFloat()) {
    const int order = SoftFloat(formatOf(type)).compare(a.bits, b.bits);
    result = order == 2 ? uint8_t(n.extra) : uint8_t(int8_t(order));
  } else {
    ConstantValue is_equal, is_less;
    if (a.kind == ConstantValue::Address || b.kind == ConstantValue::Address) {
      if (!comparePointers(NodeKind::Equal, a, b, is_equal, n.loc) ||
          (!is_equal.bits && !comparePointers(NodeKind::Less, a, b, is_less, n.loc)))
        return false;
    } else {
      is_equal.bits = a.bits == b.bits;
      is_less.bits = isSigned(type) ? __int128(a.bits) < __int128(b.bits) : a.bits < b.bits;
    }
    result = is_equal.bits ? 0 : is_less.bits ? 0xff : 1;
  }
  const uint64_t size = sizeOf(n.type), value = uint64_t(int8_t(result));
  if (!access(to, size, true, n.loc))
    return false;
  memcpy(to.object->bytes + to.offset, &value, size);
  std::fill_n(to.object->is_set + to.offset, size, 1);
  return true;
}

//===----------------------------------------------------------------------===//
// Operators
//===----------------------------------------------------------------------===//

// `count`: in objects of the type `pointee`.
bool Interpreter::pointerAdd(const ConstantValue &p, __int128 count, QualType pointee, ConstantValue &out,
                             SourceLoc loc) {
  out = p;
  if (!count)
    return true;
  if (p.kind != ConstantValue::Address)
    return fail(loc, "arithmetic on a null pointer");
  const __int128 size = pointee->isVoid() || pointee->isFunction() ? 1 : __int128(sizeOf(pointee));
  const __int128 offset = __int128(p.bits) + count * size;
  const ConstantObject &o = *p.object;
  const bool is_known = o.size || o.kind != ConstantObject::Variable;
  if (is_known && (offset < 0 || offset > __int128(o.size)))
    return fail(loc, "an address outside of the bounds of an object");
  out.bits = Int(offset);
  return true;
}

// Whether two literals can share their bytes so that both addresses are the same.
static bool canOverlap(const ConstantObject &x, const ConstantObject &y, int64_t distance) {
  for (int64_t i = std::max<int64_t>(distance, 0), end = std::min<int64_t>(x.size, y.size + distance); i < end; ++i)
    if (x.bytes[i] != y.bytes[i - distance])
      return false;
  return true;
}

bool Interpreter::comparePointers(NodeKind op, const ConstantValue &a, const ConstantValue &b, ConstantValue &out,
                                  SourceLoc loc) {
  const bool is_equality = op == NodeKind::Equal || op == NodeKind::NotEqual;
  if (a.object != b.object) {
    if (!is_equality)
      return fail(loc, "order of addresses in different objects");
    const ConstantValue &x = a.object ? a : b, &y = a.object ? b : a;
    if (!y.object && y.bits)
      return fail(loc, "comparison of an address and a number");
    if (y.object && (x.object->kind == ConstantObject::Foreign || y.object->kind == ConstantObject::Foreign))
      return fail(loc, "comparison with the address of an object that is not known");
    if (isWeak(*x.object))
      return fail(loc, "comparison of the address of a weak symbol");
    // One may be behind the other.
    if (y.object && ((x.object->kind == ConstantObject::String && y.object->kind == ConstantObject::String &&
                      canOverlap(*x.object, *y.object, int64_t(x.bits) - int64_t(y.bits))) ||
                     (x.object->size && x.bits == x.object->size && !y.bits) ||
                     (y.object->size && y.bits == y.object->size && !x.bits)))
      return fail(loc, "comparison of addresses that is not specified");
    out = {.bits = op == NodeKind::NotEqual};
    return true;
  }
  const int64_t d = int64_t(a.bits) - int64_t(b.bits);
  out = {.bits = op == NodeKind::Equal       ? d == 0
                 : op == NodeKind::NotEqual  ? d != 0
                 : op == NodeKind::Less      ? d < 0
                 : op == NodeKind::Greater   ? d > 0
                 : op == NodeKind::LessEqual ? d <= 0
                                             : d >= 0};
  return true;
}

bool Interpreter::compareMethods(const Node &n, ConstantValue &out) {
  Place a, b;
  if (!aggregate(n.a, a) || !aggregate(n.b, b) || !access(a, 16, false, n.loc) || !access(b, 16, false, n.loc))
    return false;
  auto target = [](const Place &p) {
    auto r = p.object->firstFrom(p.offset);
    return r != p.object->relocations.end() && r->offset == uint64_t(p.offset) ? r->base : nullptr;
  };
  if (target(a) != target(b) && isWeak(*(target(a) ? target(a) : target(b))))
    return fail(n.loc, "comparison of the address of a weak symbol");
  const bool is_same = target(a) == target(b) &&
                       (!target(a) || !memcmp(a.object->bytes + a.offset + 8, b.object->bytes + b.offset + 8, 8));
  out = {.bits = is_same == n.is(NodeKind::Equal)};
  return true;
}

bool Interpreter::binary(const Node &n, ConstantValue &out) {
  const QualType type = typeOf(n.a);
  if (isMethodPointer(type))
    return compareMethods(n, out);
  ConstantValue a, b;
  if (!scalar(n.a, a) || !scalar(n.b, b))
    return false;
  const bool is_comparison = n.kind >= NodeKind::Less && n.kind <= NodeKind::NotEqual;
  if (a.kind == ConstantValue::Address || b.kind == ConstantValue::Address)
    return is_comparison ? comparePointers(n.kind, a, b, out, n.loc) : fail(n.loc, "arithmetic on addresses");
  return arithmetic(n, type, n.type, a, b, out);
}

// Why foldBinary() has no result for the operator of `n` with the right operand `b`.
static std::string whyUndefined(const Node &n, QualType type, const ConstantValue &b) {
  if (n.is(NodeKind::Div) || n.is(NodeKind::Rem))
    return b.bits || b.imaginary ? "overflow of a signed number" : "division by zero";
  if (n.is(NodeKind::Shl) || n.is(NodeKind::Shr))
    return "shift count " + std::to_string(int64_t(b.bits)) + " for a type of " + std::to_string(8 * sizeOf(type)) +
           " bits";
  return "undefined arithmetic";
}

// `n`: which operator on numbers of the type `type`.
bool Interpreter::arithmetic(const Node &n, QualType type, QualType result, const ConstantValue &a,
                             const ConstantValue &b, ConstantValue &out) {
  const bool is_comparison = n.kind >= NodeKind::Less && n.kind <= NodeKind::NotEqual;
  // C: a shift by too much is a constant all the same, as in clang, but not for constexpr objects:
  // 1 << 32 => 1 << 31, 8 >> -2 => 8 << 2.
  if ((n.is(NodeKind::Shl) || n.is(NodeKind::Shr)) && !reads_const && !frame->is_constexpr && b.bits >= widthOf(type)) {
    const bool is_negative = __int128(b.bits) < 0;
    ConstantValue count = b;
    count.bits = std::min<Int>(is_negative ? -b.bits : b.bits, widthOf(type) - 1);
    return foldBinary(n.is(NodeKind::Shl) != is_negative ? NodeKind::Shl : NodeKind::Shr, a, count, type, result, out);
  }
  // C: INT_MIN / -1 and INT_MIN % -1 are constants too, as in clang and GCC. The quotient wraps around.
  if ((n.is(NodeKind::Div) || n.is(NodeKind::Rem)) && !reads_const && !frame->is_constexpr &&
      a.kind == ConstantValue::Int && b.kind == ConstantValue::Int && type->isInteger() && isSigned(type) &&
      __int128(b.bits) == -1) {
    out = a;
    out.bits = n.is(NodeKind::Div) ? wrap(-a.bits, type) : Int(0);
    return true;
  }
  if (!foldBinary(n.kind, a, b, type, result, out))
    return fail(n.loc, whyUndefined(n, type, b));
  if (out.kind == ConstantValue::Float && isUndefined(n.kind, b, out, type) && !(is_folding && foldBeyondRules(n.loc)))
    return fail(n.loc, n.is(NodeKind::Div) && !SoftFloat(formatOf(type)).isNaN(b.bits)
                           ? "division by zero"
                           : "arithmetic with the result NaN");
  if (n.is(NodeKind::Shl) && losesBits(n, a, b, type) && !failIfStrict(n.loc, "a shift of a signed number"))
    return false;
  if (wraps || is_comparison || a.kind != ConstantValue::Int || !result->isInteger() || !isSigned(result))
    return true;
  return !overflows(n.kind, a, b, out) || fail(n.loc, "overflow of a signed number");
}

// -v or ~v.
bool Interpreter::negate(const Node &n, QualType type, ConstantValue &v) {
  const QualType element = type->isComplex() ? type.element() : type;
  auto negated = [&](Int x) { return element->isFloat() ? SoftFloat(formatOf(element)).negate(x) : wrap(-x, element); };
  if (n.is(NodeKind::Not)) {
    v.bits = wrap(~v.bits, type);
    return true;
  }
  if (n.is(NodeKind::Neg)) {
    const Int old = std::exchange(v.bits, negated(v.bits));
    if (!wraps && element->isInteger() && isSigned(element) && old && old == v.bits)
      return fail(n.loc, "overflow of a signed number");
  }
  if (type->isComplex())
    v.imaginary = negated(v.imaginary);
  return true;
}

// An operator that works on each element.
bool Interpreter::vectorOperation(const Place &to, const Node &n) {
  const QualType element = n.type.element();
  const bool is_splat = n.is(NodeKind::Splat), is_unary = n.is(NodeKind::Neg) || n.is(NodeKind::Not);
  const QualType from = is_splat ? element : typeOf(n.a).element();
  if (element->isBool() || from->isBool())
    return fail(n.loc, "a vector of bool");
  Place a, b;
  ConstantValue x, y, value;
  if (is_splat ? !scalar(n.a, value) : !aggregate(n.a, a) || !(is_unary || aggregate(n.b, b)))
    return false;
  auto load_from = [&](const Place &p, QualType type, uint64_t i, ConstantValue &v) {
    return load({p.object, p.offset + int64_t(i * sizeOf(type))}, type.unqualified(), v, n.loc);
  };
  for (uint64_t i = 0; i != n.type->count; ++i) {
    if (!is_splat && !load_from(a, from, i, x))
      return false;
    if (is_unary) {
      value = x;
      if (!negate(n, from, value))
        return false;
    } else if (!is_splat) {
      if (!load_from(b, typeOf(n.b).element(), i, y) || !arithmetic(n, from, element, x, y, value))
        return false;
      // True has all bits set.
      if (n.kind >= NodeKind::Less && n.kind <= NodeKind::NotEqual)
        value.bits = wrap(-value.bits, element);
    }
    if (!store({to.object, to.offset + int64_t(i * sizeOf(element))}, element, value, n.loc))
      return false;
  }
  return true;
}

bool Interpreter::vectorBuiltin(const Place &to, const Node &n) {
  const bool is_conversion = Builtin(n.extra) == Builtin::ConvertVector;
  const QualType from = typeOf(argument(n, 0)), element = n.type.element();
  if (element->isBool() || from.element()->isBool())
    return fail(n.loc, "a vector of bool");
  Place operands[2];
  if (!aggregate(argument(n, 0), operands[0]) || (!is_conversion && !aggregate(argument(n, 1), operands[1])))
    return false;
  for (uint64_t i = 0; i != n.type->count; ++i) {
    const int64_t at = is_conversion ? i : int64_t(node(argument(n, 2 + i)).int_value);
    if (at < 0)
      return fail(n.loc, "an element of a vector that is not there");
    const Place &p = operands[at / from->count];
    ConstantValue x, value;
    if (!load({p.object, p.offset + int64_t(at % from->count * sizeOf(from.element()))}, from.element().unqualified(),
              x, n.loc))
      return false;
    if (!castValue(x, from.element(), element, value))
      return fail(n.loc, "a conversion whose result is not defined");
    if (!store({to.object, to.offset + int64_t(i * sizeOf(element))}, element, value, n.loc))
      return false;
  }
  return true;
}

// Whether constant expressions can use __builtin_bit_cast from and to the type.
static bool hasOnlyBits(QualType type) {
  type = elementOf(type);
  if (!type->isRecord())
    return !type->isPointer() && !type->isMemberPointer() && !type->isReference();
  const Record &r = *type->record;
  return !r.is_union && std::ranges::all_of(r.bases, [](const BaseClass &b) { return hasOnlyBits(b.record->type); }) &&
         std::ranges::all_of(r.fields, [](const Field *f) { return hasOnlyBits(f->type) && !f->type.isVolatile(); });
}

bool Interpreter::checkRule(const Node &n) {
  switch (CastRule(n.extra)) {
  case AnyCast:
    return true;
  case ReinterpretCast:
    // enum { zero = (long)nullptr };
    return is_gnu_folding ? foldBeyondRules(n.loc) : failIfStrict(n.loc, "a reinterpret_cast");
  case CastOfBits:
    return (hasOnlyBits(typeOf(n.a).element()) && hasOnlyBits(n.type.element())) ||
           failIfStrict(n.loc, "a bit_cast of a pointer or union");
  case CastFromVoid:
    for (const Frame *f = frame; f; f = f->caller)
      if (f->function && f->function->parent && f->function->parent->name)
        if (const std::string_view name = f->function->parent->name->name;
            name == "allocator" || name == "source_location")
          return true;
    return failIfStrict(n.loc, "a cast from 'void *'");
  }
  return true;
}

bool Interpreter::cast(const Node &n, ConstantValue &out) {
  const QualType from = typeOf(n.a);
  if (n.type->isBool()) {
    bool is_true;
    if (!condition(n.a, is_true))
      return false;
    out = {.bits = is_true};
    return true;
  }
  ConstantValue v;
  if (!scalar(n.a, v))
    return false;
  if (from->isMemberPointer() || v.kind == ConstantValue::Address) {
    out = v;
    if (!checkRule(n))
      return false;
    return (n.type->isPointerLike() || n.type->isMemberPointer()) || fail(n.loc, "an address as a number");
  }
  if (!checkRule(n))
    return false;
  if (castValue(v, from, n.type, out))
    return true;
  // The nearest number, as in clang.
  const char *const reason = "a conversion whose result is not defined";
  return v.kind == ConstantValue::Float && n.type->isInteger() ? failIfStrict(n.loc, reason) : fail(n.loc, reason);
}

bool Interpreter::assign(const Node &n, Place *object, ConstantValue &out) {
  Place to;
  if (!scalar(n.b, out) || !place(n.a, to))
    return false;
  if (!modify(to, n.type, n.loc) || !store(to, n.type, out, n.loc) || !activate(n.a, to, /*is_assignment=*/true))
    return false;
  if (object)
    *object = to;
  return !to.bit_field || load(to, n.type.unqualified(), out, n.loc);
}

// The operands are the addresses of copies.
bool Interpreter::updateVector(const Node &n, Place *object, ConstantValue &out) {
  const size_t num_opaque = frame->opaques.size();
  auto temporary = [&](QualType type) { return Place{create(ConstantObject::Temporary, sizeOf(type)), 0}; };
  if (n.b != NodeId::None) {
    const QualType type = typeOf(n.b);
    ConstantValue v;
    if (const Place p = temporary(type); isEvaluatedInMemory(type) ? !initialize(p, n.b) : !scalar(n.b, v))
      return false;
    else
      frame->opaques.push_back({NodeId(uint32_t(n.d) + 1), isEvaluatedInMemory(type) ? pointerTo(p) : v});
  }
  Place p;
  const Place old = temporary(n.type), value = temporary(n.type);
  if (!place(n.a, p) || !copyObject(old, p, n.type, n.loc))
    return false;
  frame->opaques.push_back({n.d, pointerTo(old)});
  if (!initialize(value, n.c) || !modify(p, n.type, n.loc) || !copyObject(p, value, n.type, n.loc))
    return false;
  frame->opaques.resize(num_opaque);
  if (object)
    *object = n.flags & Node::Postfix ? old : p;
  out = {};
  return true;
}

bool Interpreter::update(const Node &n, Place *object, ConstantValue &out) {
  if (n.type->isVector())
    return updateVector(n, object, out);
  const size_t num_opaque = frame->opaques.size();
  ConstantValue v;
  if (n.b != NodeId::None) {
    if (!scalar(n.b, v))
      return false;
    frame->opaques.push_back({NodeId(uint32_t(n.d) + 1), v});
  }
  Place p;
  ConstantValue old;
  if (!place(n.a, p) || !load(p, n.type, old, n.loc))
    return false;
  if (object)
    *object = p;
  frame->opaques.push_back({n.d, old});
  if (!scalar(n.c, v) || !modify(p, n.type, n.loc) || !store(p, n.type, v, n.loc))
    return false;
  frame->opaques.resize(num_opaque);
  if (p.bit_field && !(n.flags & Node::Postfix))
    return load(p, n.type.unqualified(), out, n.loc);
  out = n.flags & Node::Postfix ? old : v;
  return true;
}

bool Interpreter::dynamicCast(const Node &n, ConstantValue &out) {
  ConstantValue v;
  if (!scalar(n.a, v))
    return false;
  out = v;
  if (v.kind != ConstantValue::Address)
    return true;
  Place p;
  const ConstantObject *const table = pointee(v, p, n.loc) ? dynamicType(p, n.loc) : nullptr;
  if (!table)
    return false;
  const Record &dynamic = *table->table.record;
  const int64_t whole = p.offset - int64_t(table->place), start = int64_t(table->complete.offset);
  const QualType to = n.type.element();
  if (to->isVoid()) {
    out = pointerTo({p.object, whole + start});
    return true;
  }
  // Calls `fn` with where each object of the class `wanted` is in one of `r`, and whether all bases on the way are
  // public. A virtual base is visited once for each way.
  auto visit = [&](auto &self, const Record &r, int64_t at, const Record &wanted, bool is_public, auto fn) -> void {
    if (&r == &wanted)
      return fn(at, is_public);
    for (const BaseClass &b : r.bases)
      self(self, *b.record,
           b.is_virtual ? int64_t(findVirtualBase(*table->complete.record, b.record)->offset) : at + int64_t(b.offset),
           wanted, is_public && b.access == Access::Public, fn);
  };
  // First the one around this object, then any other of the whole.
  const Record &from = *typeOf(n.a).element()->record;
  unsigned num_around = 0, count = 0;
  bool is_known = false, is_base = false, is_other = false;
  int64_t found = 0, other = 0;
  visit(visit, dynamic, start, *to->record, true, [&](int64_t at, bool is_public) {
    is_other = is_public || (is_other && count && other == at);
    count += !count || other != at, other = at;
    visit(visit, *to->record, at, from, true, [&](int64_t part, bool is_part_public) {
      if (whole + part != p.offset)
        return;
      is_known = is_part_public || (is_known && found == at);
      num_around += !num_around || found != at, found = at;
    });
  });
  visit(visit, dynamic, start, from, true,
        [&](int64_t at, bool is_public) { is_base |= is_public && whole + at == p.offset; });
  if (num_around == 1 && is_known)
    out = pointerTo({p.object, whole + found});
  else if (count == 1 && is_other && is_base)
    out = pointerTo({p.object, whole + other});
  else if (n.extra)
    return fail(n.loc, "a reference to an object that is not there");
  else
    out = {};
  return true;
}

//===----------------------------------------------------------------------===//
// Values
//===----------------------------------------------------------------------===//

bool Interpreter::scalar(NodeId id, ConstantValue &out) {
  const QualType type = typeOf(id);
  if (!type->isPointer() || is_in_pointer || !(is_folding || is_gnu_folding))
    return scalarByRules(id, out);
  const std::string outer_reason = reason;
  is_in_pointer = true;
  const bool is_known = scalarByRules(id, out);
  is_in_pointer = false;
  if (is_known)
    return true;
  // enum { offset = (long)&((S *)0)->member };
  if (!Evaluator(frame->body).evaluate(id, out) || out.kind != ConstantValue::Int ||
      !foldBeyondRules(frame->body[id].loc))
    return false;
  reason = outer_reason;
  return true;
}

bool Interpreter::scalarByRules(NodeId id, ConstantValue &out) {
  const Node n = node(id);
  switch (n.kind) {
  case NodeKind::IntConst:
    out = {.bits = n.int_value};
    return !n.type->isPointer() || !n.int_value || failIfStrict(n.loc, "a number as an address");
  case NodeKind::FloatConst:
    out = {.kind = ConstantValue::Float, .bits = n.int_value};
    return true;
  case NodeKind::Opaque:
    for (size_t i = frame->opaques.size(); i--;)
      if (frame->opaques[i].first == id) {
        out = frame->opaques[i].second;
        return true;
      }
    // The old value of a bit-field has its width in `extra`.
    if (!n.extra || !n.type->isPointer())
      return fail(n.loc, "a value that is not known");
    out = foreignAddress(n.type);
    frame->opaques.push_back({id, out});
    return true;
  case NodeKind::Load: {
    // Copied: the evaluation can add nodes.
    const Node object = node(n.a);
    if (object.is(NodeKind::Assign) && !isEvaluatedInMemory(object.type))
      return assign(object, nullptr, out);
    Place p;
    if (const Variable *v = object.type->isReference() ? capturedBy(n.a) : nullptr)
      return capturedPlace(*v, p, n.loc) && (out = pointerTo(p), true);
    const bool is_volatile = object.type.isVolatile();
    if (!place(n.a, p))
      return false;
    if (ConstantObject *o = foreignObject(p, n.loc)) {
      out = {.kind = ConstantValue::Address, .object = o};
      return true;
    }
    if (has_foreign && p.object->kind == ConstantObject::Foreign && n.type->isPointer() &&
        object.is(NodeKind::Member) && object.decl->name && object.decl->name->name == "this") {
      // Captured by a lambda.
      out = foreignAddress(n.type);
      return true;
    }
    return load(p, is_volatile ? typeOf(n.a) : n.type, out, n.loc);
  }
  case NodeKind::Member:
  case NodeKind::Element:
  case NodeKind::DeclRef: {
    Place p;
    return place(id, p) && load(p, n.type, out, n.loc);
  }
  case NodeKind::FullExpr:
    return fullExpression(n, [&](NodeId e) { return scalar(e, out); });
  case NodeKind::Decay:
  case NodeKind::AddressOf: {
    Place p;
    const Node object = node(n.a);
    if (!(object.isLValue() || !object.type->isAggregate() ? place(n.a, p) : aggregate(n.a, p)))
      return false;
    if (n.is(NodeKind::Decay) && object.type->isArray() && !object.type->is_unbounded && !isInObject(p, object.type))
      return fail(n.loc, "array element of a pointer past the end");
    out = pointerTo(p);
    return true;
  }
  case NodeKind::VTableAddress: {
    const auto &r = as<Record>(*n.decl);
    out = pointerTo({&tableObject(r, vtablePointers(r)[uint32_t(n.a)].base), 0});
    return true;
  }
  case NodeKind::PointerAdd: {
    ConstantValue p, i;
    if (n.extra ? !scalar(n.b, i) || !scalar(n.a, p) : !scalar(n.a, p) || !scalar(n.b, i))
      return false;
    if (i.kind != ConstantValue::Int)
      return fail(n.loc, "an address as a number");
    return pointerAdd(p, __int128(int64_t(i.bits)), n.type.element(), out, n.loc);
  }
  case NodeKind::PointerDiff: {
    ConstantValue a, b;
    if (!scalar(n.a, a) || !scalar(n.b, b))
      return false;
    const QualType type = typeOf(n.a).element();
    const int64_t size = type->isVoid() || type->isFunction() ? 1 : int64_t(sizeOf(type));
    if (a.object != b.object || !size)
      return fail(n.loc, "difference of addresses in different objects");
    out = {.bits = Int(__int128(int64_t(a.bits - b.bits) / size))};
    return true;
  }
  case NodeKind::New:
    return newObject(n, out);
  case NodeKind::DynamicCast:
    return dynamicCast(n, out);
  case NodeKind::AdjustPointer: {
    ConstantValue p;
    if (!scalar(n.a, p))
      return false;
    out = p;
    if (p.kind != ConstantValue::Address)
      return !p.bits || fail(n.loc, "a conversion of a pointer that is a number");
    frame->opaques.push_back({n.d, p});
    if (!scalar(n.c, out))
      return false;
    frame->opaques.pop_back();
    return true;
  }
  case NodeKind::MemberConstant: {
    out = {.bits = ~Int(0)};
    if (!n.decl)
      return true;
    const auto &field = as<Field>(*targetOf(const_cast<Decl *>(n.decl)));
    lacks_layout |= !memberClass(field).first->is_complete;
    out.bits = Int(__int128(int64_t(memberClass(field).second) + int32_t(uint32_t(n.b))));
    return true;
  }
  case NodeKind::AdjustMemberPointer: {
    ConstantValue v;
    if (!scalar(n.a, out) || !scalar(n.b, v))
      return false;
    if (int64_t(out.bits) != -1)
      out.bits = Int(__int128(int64_t(out.bits) + int64_t(v.bits)));
    return true;
  }
  case NodeKind::Cast:
    return cast(n, out);
  case NodeKind::Neg:
  case NodeKind::Not:
  case NodeKind::Conj: {
    if (!scalar(n.a, out))
      return false;
    if (out.kind == ConstantValue::Address)
      return fail(n.loc, "arithmetic on addresses");
    return negate(n, n.type, out);
  }
  case NodeKind::BitCast: {
    // Of a vector.
    const Place p{create(ConstantObject::Temporary, sizeOf(n.type)), 0};
    return initialize(p, n.a) && load(p, n.type, out, n.loc);
  }
  case NodeKind::LogicalNot:
  case NodeKind::LogicalAnd:
  case NodeKind::LogicalOr: {
    bool v;
    if (!condition(n.a, v))
      return false;
    if (n.is(NodeKind::LogicalNot))
      v = !v;
    else if (v != n.is(NodeKind::LogicalOr) && !condition(n.b, v))
      return false;
    out = {.bits = v};
    return true;
  }
  case NodeKind::Real:
  case NodeKind::Imag: {
    ConstantValue v;
    if (!scalar(n.a, v))
      return false;
    const bool is_complex = v.kind == ConstantValue::Complex;
    out = {.kind = n.type->isFloat() ? ConstantValue::Float : ConstantValue::Int,
           .bits = n.is(NodeKind::Real) ? v.bits
                   : is_complex         ? v.imaginary
                                        : 0};
    return true;
  }
  case NodeKind::MakeComplex: {
    ConstantValue a, b;
    if (!scalar(n.a, a) || !scalar(n.b, b))
      return false;
    out = {.kind = ConstantValue::Complex, .bits = a.bits, .imaginary = b.bits};
    return true;
  }
  case NodeKind::Conditional:
    return conditional(n, [&](NodeId arm) {
      return typeOf(arm)->isVoid() ? discard(arm) && fail(n.loc, "no value") : scalar(arm, out);
    });
  case NodeKind::ConditionalOrValue: {
    ConstantValue v;
    bool is_true;
    if (!scalar(n.a, v) || !isTrue(v, typeOf(n.a), is_true, n.loc))
      return false;
    if (!is_true)
      return scalar(n.b, out);
    frame->opaques.push_back({n.d, v});
    if (!scalar(n.c, out))
      return false;
    frame->opaques.pop_back();
    return true;
  }
  case NodeKind::Comma:
    return discard(n.a) && scalar(n.b, out);
  case NodeKind::Assign:
    return assign(n, nullptr, out);
  case NodeKind::Update:
    return update(n, nullptr, out);
  case NodeKind::Call:
    return call(n, nullptr, &out);
  case NodeKind::BuiltinCall:
    return builtin(n, out);
  case NodeKind::StatementExpr:
    return statementExpression(n, [&](NodeId e) { return scalar(e, out); });
  case NodeKind::InitList: {
    // A complex number.
    if (n.type->isVector())
      break;
    const Place p{create(ConstantObject::Temporary, sizeOf(n.type)), 0};
    return initializeList(p, n) && load(p, n.type, out, n.loc);
  }
  default:
    if (n.kind >= NodeKind::Mul && n.kind <= NodeKind::NotEqual && !n.type->isVector() && !typeOf(n.a)->isVector())
      return binary(n, out);
    break;
  }
  return fail(n.loc, "an expression that is no constant");
}

bool Interpreter::discard(NodeId id) {
  const Node n = node(id);
  ConstantValue v;
  Place p;
  switch (n.kind) {
  case NodeKind::IntConst:
  case NodeKind::FloatConst:
  case NodeKind::String:
  case NodeKind::DeclRef:
  case NodeKind::Opaque:
  case NodeKind::MemberConstant:
    return true;
  case NodeKind::Load:
  case NodeKind::Cast:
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
    return fullExpression(n, [&](NodeId e) { return discard(e); });
  case NodeKind::Destroy: {
    const auto &destructor = as<Function>(*n.decl);
    return place(n.a, p) && destroyObject(destructor, p, n.extra, n.loc);
  }
  case NodeKind::Delete:
    return deleteObject(n);
  case NodeKind::Throw:
    return fail(n.loc, "an exception");
  case NodeKind::Fill:
    if (typeOf(n.a)->isVoid())
      return initializeFill({}, n);
    break;
  case NodeKind::Comma:
    return discard(n.a) && discard(n.b);
  case NodeKind::Conditional:
    return conditional(n, [&](NodeId arm) { return discard(arm); });
  case NodeKind::StatementExpr:
    return statementExpression(n, [&](NodeId e) { return discard(e); });
  case NodeKind::Call:
    if (n.type->isVoid())
      return call(n, nullptr, &v);
    break;
  case NodeKind::BuiltinCall:
    return builtin(n, v);
  case NodeKind::CompoundLiteral:
    return place(id, p);
  default:
    break;
  }
  if (n.isLValue())
    return place(id, p);
  if (isEvaluatedInMemory(n.type))
    return aggregate(id, p);
  if (n.type->isVoid())
    return fail(n.loc, "an expression that is no constant");
  return scalar(id, v);
}

//===----------------------------------------------------------------------===//
// new and delete
//===----------------------------------------------------------------------===//

// The function of the library that only gives back its argument.
static bool isPlacementNew(const Function &f) {
  return !f.parent && f.type->params.size() == 2 && f.type->params[1]->isPointer() &&
         f.type->params[1].element()->isVoid() && !f.type->params[1].element().quals();
}

// new (std::nothrow) T: the allocation succeeds.
static bool isNothrowNew(const Function &f) {
  const auto params = f.type->params;
  const QualType tag = !f.parent && params.size() >= 2 && params[1]->isReference() ? params[1].element() : QualType();
  return tag && tag->isRecord() && tag->record->name && tag->record->name->name == "nothrow_t";
}

bool Interpreter::newObject(const Node &n, ConstantValue &out) {
  const NewInfo info = frame->body.news[uint32_t(n.a)];
  const uint64_t size = sizeOf(info.type);
  uint64_t count = 1;
  if (info.count != NodeId::None) {
    ConstantValue v;
    if (!scalar(info.count, v))
      return false;
    if (v.kind != ConstantValue::Int || v.bits > (1 << 26) || size * uint64_t(v.bits) > (1 << 28) ||
        v.bits < info.num_inits)
      return fail(n.loc, "the size of an array");
    count = uint64_t(v.bits);
  }
  Place p;
  if (isPlacementNew(*info.allocate)) {
    ConstantValue v;
    if (!scalar(info.placement[0], v) || !pointee(v, p, n.loc))
      return false;
    // The object can be a member of a union.
    p.object->forgetActive(uint64_t(p.offset), count * size);
    if (!modify(p, info.type, n.loc))
      return false;
  } else {
    if (info.allocate->parent || !(info.placement.empty() || isNothrowNew(*info.allocate)))
      return fail(n.loc, "an operator new of the program");
    p.object = create(ConstantObject::Heap, count * size);
    p.object->is_array = info.count != NodeId::None, p.object->type = info.type;
    ++num_heap;
  }
  if (info.init != NodeId::None && !initialize(p, info.init))
    return false;
  if (info.filler != NodeId::None)
    for (uint64_t i = info.num_inits; i < count; ++i)
      if (!step(n.loc) || !initialize({p.object, p.offset + int64_t(i * size)}, info.filler))
        return false;
  out = pointerTo(p);
  return true;
}

bool Interpreter::deleteObject(const Node &n) {
  ConstantValue v;
  if (!scalar(n.a, v))
    return false;
  if (v.kind != ConstantValue::Address)
    return true;
  Place p;
  if (!pointee(v, p, n.loc))
    return false;
  const QualType type = typeOf(n.a).element();
  const Record *r = type->isRecord() && !type->record->has_trivial_destructor ? type->record : nullptr;
  ConstantObject &o = *p.object;
  if (o.kind != ConstantObject::Heap || !o.is_alive || o.is_raw || o.is_array != bool(n.extra & DeleteArray))
    return fail(n.loc, "delete of something that is not from new");
  if (type->isRecord() && o.type && o.type->isRecord() && o.type->record != type->record &&
      (n.extra & DeleteArray || !type->record->destructor || !type->record->destructor->is_virtual))
    return fail(n.loc, "delete of an object of another class");
  if (o.type && type->isRecord() != o.type->isRecord())
    return fail(n.loc, "delete of a part of an object");
  if (n.extra & DeleteArray) {
    if (p.offset)
      return fail(n.loc, "delete of a part of an array");
    const uint64_t size = sizeOf(type);
    for (uint64_t i = size ? o.size / size : 0; i--;)
      if (!destroy(type, {&o, int64_t(i * size)}, n.loc))
        return false;
  } else if (r && r->destructor) {
    if (!destroyObject(*r->destructor, p, r->destructor->is_virtual, n.loc))
      return false;
  } else if (p.offset) {
    return fail(n.loc, "delete of a part of an object");
  }
  o.is_alive = false;
  --num_heap;
  return true;
}

//===----------------------------------------------------------------------===//
// Functions that the compiler knows
//===----------------------------------------------------------------------===//

bool Interpreter::overflowing(const Node &n, Builtin id, ConstantValue &out) {
  ConstantValue a, b, p;
  Place to;
  if (!scalar(argument(n, 0), a) || !scalar(argument(n, 1), b) || !scalar(argument(n, 2), p) || !pointee(p, to, n.loc))
    return false;
  const QualType x = typeOf(argument(n, 0)), y = typeOf(argument(n, 1)), type = typeOf(argument(n, 2)).element();
  if (a.kind != ConstantValue::Int || b.kind != ConstantValue::Int)
    return fail(n.loc, "an address as a number");
  // Signs and magnitudes, since a number without a sign may have all of the 128 bits.
  auto is_negative = [](Int v, QualType t) { return isSigned(t) && __int128(v) < 0; };
  bool minus_a = is_negative(a.bits, x), minus_b = is_negative(b.bits, y);
  const Int l = minus_a ? -a.bits : a.bits, r = minus_b ? -b.bits : b.bits;
  Int exact;
  bool overflows = false;
  if (id == Builtin::MulWithOverflow) {
    overflows = __builtin_mul_overflow(l, r, &exact);
    minus_a ^= minus_b;
  } else if (minus_a == (minus_b ^ (id == Builtin::SubWithOverflow))) {
    overflows = __builtin_add_overflow(l, r, &exact);
  } else {
    exact = l < r ? r - l : l - r;
    minus_a ^= l < r;
  }
  // To bool, it is no conversion: only the lowest bit stays.
  const Int result = type->isBool() ? exact & 1 : wrap(minus_a ? -exact : exact, type);
  const bool is_minus = is_negative(result, type);
  overflows |= (is_minus ? -result : result) != exact || (exact && is_minus != minus_a);
  out = {.bits = overflows};
  return store(to, type, {.bits = result}, n.loc);
}

// As the pass does for the calls that are left: modes 0 and 1 give the bytes up to the end of the whole object.
bool Interpreter::objectSize(const Node &n, ConstantValue &out) {
  // An operand without a value, such as a parameter of a function that is not called now, is no error.
  const std::string outer_reason = reason;
  ConstantValue p;
  const bool is_known = scalar(argument(n, 0), p) && p.kind == ConstantValue::Address && p.object;
  reason = outer_reason;
  out = {.bits = unknownObjectSize(frame->body, n)};
  if (num_steps >= max_steps)
    return fail(n.loc, "the evaluation has too many steps");
  if (!is_known)
    return true;
  const ConstantObject &o = *p.object;
  const auto offset = int64_t(p.bits);
  const bool has_size = o.kind == ConstantObject::String || o.kind == ConstantObject::Heap ||
                        ((o.kind == ConstantObject::Variable || o.kind == ConstantObject::Temporary) && o.type &&
                         isComplete(o.type) && !isVariable(o.type));
  if (has_size && o.is_alive)
    out.bits = offset >= 0 && uint64_t(offset) < o.size ? o.size - offset : 0;
  return true;
}

bool Interpreter::builtin(const Node &n, ConstantValue &out) {
  const Builtin id = Builtin(n.extra);
  switch (id) {
  case Builtin::AddWithOverflow:
  case Builtin::SubWithOverflow:
  case Builtin::MulWithOverflow:
    return overflowing(n, id, out);
  case Builtin::expect:
  case Builtin::expect_with_probability:
    return scalar(argument(n, 0), out);
  case Builtin::is_constant_evaluated:
    out = {.bits = 1};
    asks_if_constant = true;
    return !is_beyond_rules || foldBeyondRules(n.loc);
  case Builtin::constant_p: {
    // Why the operand has no value does not matter. It is folded, as by clang.
    const std::string outer_reason = reason;
    const bool was_folding = std::exchange(is_folding, true);
    const bool is_known = scalar(argument(n, 0), out);
    is_folding = was_folding;
    reason = outer_reason;
    const bool is_text = out.object && out.object->kind == ConstantObject::String && !out.bits;
    out = {.bits = is_known && !out.isBase() && (!out.object || is_text)};
    return num_steps < max_steps || fail(n.loc, "the evaluation has too many steps");
  }
  case Builtin::object_size:
  case Builtin::dynamic_object_size:
    return objectSize(n, out);
  case Builtin::prefetch:
    out = {};
    return true;
  case Builtin::memcpy:
  case Builtin::memmove:
  case Builtin::memcpy_inline:
  case Builtin::strchr:
  case Builtin::strlen:
  case Builtin::wcslen:
  case Builtin::wcscmp:
  case Builtin::wcsncmp:
  case Builtin::wcschr:
  case Builtin::wmemcmp:
  case Builtin::wmemchr:
    return libraryCall(id, n, out);
  default:
    break;
  }
  std::vector<ConstantValue> args(uint32_t(n.c));
  std::vector<QualType> types;
  for (uint32_t i = 0; i != args.size(); ++i) {
    types.push_back(typeOf(argument(n, i)));
    if (!types[i]->isScalar() || !scalar(argument(n, i), args[i]))
      return fail(n.loc, "a call of this function of the compiler");
  }
  return foldCall(id, args, types, n.type, out) || fail(n.loc, "a call of this function of the compiler");
}

// Functions on bytes and strings.
bool Interpreter::libraryCall(Builtin id, const Node &n, ConstantValue &out) {
  std::vector<ConstantValue> args(uint32_t(n.c));
  for (uint32_t i = 0; i != args.size(); ++i)
    if (!typeOf(argument(n, i))->isScalar() || !scalar(argument(n, i), args[i]))
      return false;
  auto number = [&](size_t i) { return uint64_t(args[i].bits); };
  auto byte = [&](size_t i, uint64_t at, uint8_t &c) {
    const ConstantValue p = args[i];
    Place place;
    if (!pointee(p, place, n.loc))
      return false;
    place.offset += int64_t(at);
    if (!access(place, 1, false, n.loc))
      return false;
    c = place.object->bytes[place.offset];
    return place.object->is_set[place.offset] || fail(n.loc, "read of an object without a value");
  };
  // The units of the functions: bytes, or wchar_t.
  const bool is_wide = id == Builtin::wcslen || id == Builtin::wcscmp || id == Builtin::wcsncmp ||
                       id == Builtin::wcschr || id == Builtin::wmemcmp || id == Builtin::wmemchr;
  const QualType wide = is_wide ? typeOf(argument(n, 0)).element() : QualType();
  const uint64_t unit_size = is_wide ? sizeOf(wide) : 1;
  auto unit = [&](size_t i, uint64_t at, Int &c) {
    c = 0;
    for (uint64_t k = 0; k != unit_size; ++k) {
      uint8_t part;
      if (!byte(i, at * unit_size + k, part))
        return false;
      c |= Int(part) << 8 * k;
    }
    if (is_wide && isSigned(wide) && c >> (8 * unit_size - 1))
      c |= ~Int(0) << 8 * unit_size;
    return true;
  };
  switch (id) {
  case Builtin::memcpy:
  case Builtin::memmove:
  case Builtin::memcpy_inline: {
    Place to, from;
    out = args[0];
    uint64_t size = number(2);
    if (!size)
      return true;
    // As by an assignment, what is in the padding at the end of the last object stays.
    NodeId object = argument(n, 0);
    while (node(object).is(NodeKind::Cast) && typeOf(node(object).a)->isPointer())
      object = node(object).a;
    if (const QualType type = typeOf(object).element();
        type->isRecord() && type->record->size && size % type->record->size == 0)
      size -= type->record->size - type->record->data_size;
    return pointee(args[0], to, n.loc) && pointee(args[1], from, n.loc) && copyBytes(to, from, size, n.loc);
  }
  case Builtin::strlen:
  case Builtin::wcslen: {
    uint64_t length = 0;
    for (Int c;; ++length) {
      if (!step(n.loc) || !unit(0, length, c))
        return false;
      if (!c)
        break;
    }
    out = {.bits = length};
    return true;
  }
  case Builtin::memcmp:
  case Builtin::bcmp:
  case Builtin::strcmp:
  case Builtin::strncmp:
  case Builtin::wmemcmp:
  case Builtin::wcscmp:
  case Builtin::wcsncmp: {
    const bool has_size = id != Builtin::strcmp && id != Builtin::wcscmp;
    const bool is_string = !has_size || id == Builtin::strncmp || id == Builtin::wcsncmp;
    const uint64_t size = has_size ? number(2) : ~0ull;
    out = {};
    for (uint64_t i = 0; i != size; ++i) {
      Int a, b;
      if (!step(n.loc) || !unit(0, i, a) || !unit(1, i, b))
        return false;
      if (a != b) {
        out.bits = __int128(a) < __int128(b) ? ~Int(0) : 1;
        break;
      }
      if (is_string && !a)
        break;
    }
    return true;
  }
  case Builtin::memchr:
  case Builtin::strchr:
  case Builtin::wmemchr:
  case Builtin::wcschr: {
    const bool is_string = id == Builtin::strchr || id == Builtin::wcschr;
    const uint64_t size = is_string ? ~0ull : number(2);
    const Int wanted = is_wide ? args[1].bits : Int(uint8_t(number(1)));
    out = {};
    for (uint64_t i = 0; i != size; ++i) {
      Int c;
      if (!step(n.loc) || !unit(0, i, c))
        return false;
      if (c == wanted) {
        out = args[0];
        out.bits += i * unit_size;
        break;
      }
      if (is_string && !c)
        break;
    }
    return true;
  }
  default: {
    std::vector<QualType> types;
    for (uint32_t i = 0; i != args.size(); ++i)
      types.push_back(typeOf(argument(n, i)));
    return foldCall(id, args, types, n.type, out) || fail(n.loc, "a call of a function that is not constexpr");
  }
  }
}
