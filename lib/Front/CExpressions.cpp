//===- CExpressions.cpp - Expressions whose rules in C are others ---------===//
#include "Front/References.h"
#include "Support/SoftFloat.h"
#include "Support/TreeMap.h"

namespace lamvil::front {
// The expression behind the assignments to the sizes that its types need, from `first` on.
NodeId Expressions::withSizes(const Cx &cx, NodeId e, size_t first) {
  SmallVector<NodeId> &sizes = cx.state->pending_sizes;
  if (e == Bad || sizes.size() <= first)
    return e;
  NodeId value = u.nodes.rvalue(cx, e);
  for (size_t i = sizes.size(); i-- != first && value != Bad;)
    value = u.nodes.add(cx, NodeKind::Comma, cx.typeOf(value), cx.locOf(value), sizes[i], value);
  sizes.resize(first);
  return value;
}

// Whether the attribute overloadable gives the name of `s` to several functions.
static bool isOverloaded(const Symbol *s) { return s && s->kind == SymbolKind::Function && s->prev && !s->is_local; }

// The one for `args`, or for the address if that is null. Null if this cannot tell.
static Symbol *chooseOverload(Symbol &s, const SmallVector<NodeId> *args) {
  Symbol *best = nullptr;
  std::tuple<size_t, bool, bool> best_order;
  bool is_ambiguous = false;
  for (Symbol *o = &s; o && o->kind == SymbolKind::Function; o = o->prev) {
    const auto &t = *as<FunctionTree>(o->tree);
    const FunctionTypeTree &f = *t.type->function;
    const size_t num_params = f.params.size() - f.num_sizes;
    if (args ? f.has_prototype && (args->size() < num_params || (args->size() > num_params && !f.is_variadic))
             : f.num_sizes != 0)
      continue;
    // An argument for "..." is the worst conversion. glibc has no two with other types for as many parameters.
    const std::tuple order(args ? num_params : 0, f.num_sizes != 0, t.is_overloadable && args);
    is_ambiguous = best && order == best_order;
    if (!best || order > best_order)
      best = o, best_order = order;
    else if (order < best_order)
      is_ambiguous = false;
  }
  return is_ambiguous ? nullptr : best;
}

NodeId Expressions::nameInC(const Cx &cx, NameTree &n, SourceLoc loc, bool is_callee) {
  if (!is_callee && isOverloaded(n.symbol)) {
    Symbol *const s = chooseOverload(*n.symbol, nullptr);
    if (!s)
      return cx.unsupported(loc, "the address of an overloaded function");
    n.symbol = s;
  }
  auto word = [&] { return "'" + std::string(n.id->name) + "'"; };
  if (!n.symbol) {
    const bool is_reserved = n.id->name.starts_with("__"), is_allowed = u.diags.sources.ignores(ImplicitFunctions, loc);
    if (u.isBroken(n.id))
      return cx.follow(loc, {});
    if (!is_callee)
      return cx.fail(loc, "use of undeclared identifier " + word());
    if (n.id->builtin && (is_reserved || is_allowed)) {
      Function *f = u.builtins.builtinFunction(n.id->builtin, n.id, loc);
      return f ? u.nodes.reference(cx, f, loc) : Bad;
    }
    if (!is_allowed)
      return is_reserved ? cx.unsupported(loc, word())
                         : cx.follow(loc, "call to undeclared function " + word(), {n.id});
    // int name(), which later declarations have to match.
    const auto it = u.unseen.find(n.id);
    if (it != u.unseen.end() && it->second->kind == DeclKind::Function)
      return u.nodes.reference(cx, it->second, loc);
    Fn *f = u.create<Fn>(DeclKind::Function, loc, n.id, u.types.function(u.types.intType(), {}, false, false));
    f->linkage = Linkage::External;
    f->is_extern_inline = f->is_extern_c = f->is_hidden = true;
    f->typed = State::Known, f->scope = &u.global_names, f->order = u.num_orders;
    u.redefineName(*f);
    u.unseen.emplace(n.id, f);
    return u.nodes.reference(cx, f, loc);
  }
  Decl *const d = u.lookup.entityOf(cx, *n.symbol);
  if (!d)
    return cx.follow(loc, "the declaration of " + word() + " is invalid");
  u.operators.checkAvailable(cx, *d, loc);
  switch (d->kind) {
  case DeclKind::EnumConstant:
    return u.nodes.constant(cx, as<EnumConstant>(d)->value, d->type, loc);
  case DeclKind::Variable:
    if (auto &v = as<Var>(*d); !u.decls.typed(v) || (!v.is_local && !u.decls.update(v)) || !v.type)
      return cx.follow(loc, "the declaration of " + word() + " is invalid");
    else if (v.alias() != NodeId::None)
      return u.operators.nameVariable(cx, v, loc);
    return u.nodes.reference(cx, d, loc);
  case DeclKind::Function:
    if (auto &f = as<Fn>(*d); !u.decls.typed(f) || !u.decls.update(f))
      return cx.follow(loc, "the declaration of " + word() + " is invalid");
    else if (f.numSizes() && !is_callee)
      return cx.fail(loc, "cannot take address of function " + word() + " with a pass_object_size attribute");
    return u.nodes.reference(cx, d, loc);
  default:
    return cx.follow(loc, "unexpected type name " + word(), {n.id});
  }
}

// None: as in C++.
NodeId Expressions::checkInC(const Cx &cx, const ExprTree &e, SourceLoc loc) {
  Nodes &nodes = u.nodes;
  switch (e.kind) {
  case ExprKind::Name:
    return nameInC(cx, *e.name, loc, /*is_callee=*/false);
  case ExprKind::Unary: {
    const NodeId a = check(cx, *e.a());
    if (e.op == Tok::Extension || a == Bad)
      return a;
    if (e.op != Tok::PlusPlus && e.op != Tok::MinusMinus)
      return nodes.unary(cx, e.op, a, loc);
    return increment(cx, e.op, a, loc, /*is_postfix=*/false);
  }
  case ExprKind::Postfix:
    return increment(cx, e.op, check(cx, *e.a()), loc, /*is_postfix=*/true);
  case ExprKind::Conditional: {
    const NodeId c = check(cx, *e.a());
    if (c == Bad)
      return Bad;
    if (!e.b())
      return nodes.conditionalOrValue(cx, c, check(cx, *e.c), loc);
    const NodeId a = check(cx, *e.b());
    return a == Bad ? Bad : nodes.conditional(cx, c, a, check(cx, *e.c), loc);
  }
  case ExprKind::Call: {
    const ExprTree *named = e.a();
    while (named->kind == ExprKind::Paren)
      named = named->a();
    // (f)(x) does not declare f, if it is no builtin.
    const bool is_named = named->kind == ExprKind::Name && !isDependent(cx, named->mask) &&
                          (named == e.a() || named->name->symbol || named->name->id->builtin);
    const SourceLoc named_loc = cx.loc(named->extent);
    SmallVector<NodeId> args;
    if (is_named && isOverloaded(named->name->symbol)) {
      if (!checkList(cx, e.list(), args))
        return Bad;
      Symbol *const s = chooseOverload(*named->name->symbol, &args);
      if (!s)
        return cx.unsupported(named_loc, "a call of a function with the attribute overloadable");
      named->name->symbol = s;
      return nodes.call(cx, nameInC(cx, *named->name, named_loc, /*is_callee=*/true), args, named_loc);
    }
    const NodeId callee = is_named ? nameInC(cx, *named->name, named_loc, /*is_callee=*/true) : check(cx, *e.a());
    if (callee == Bad || !checkList(cx, e.list(), args))
      return Bad;
    const SourceLoc callee_loc = cx.locOf(callee);
    return nodes.call(cx, callee, args, callee_loc ? callee_loc : loc);
  }
  case ExprKind::Subscript: {
    const NodeId a = check(cx, *e.a());
    if (a == Bad || e.list().size() != 1)
      return a == Bad ? Bad : cx.fail(loc, "expected one subscript");
    const NodeId index = check(cx, *e.list()[0]);
    return index == Bad ? Bad : nodes.subscript(cx, a, index, cx.locOf(a));
  }
  case ExprKind::Member:
    return nodes.member(cx, check(cx, *e.a()), e.name->id, e.op == Tok::Arrow, loc);
  case ExprKind::Cast: {
    const size_t first_size = cx.state->pending_sizes.size();
    const QualType type = u.type_trees.of(cx, *e.type);
    const NodeId a = type ? check(cx, *e.a()) : Bad;
    if (a != Bad && type->isRecord())
      nodes.tryComplete(type);
    if (a == Bad)
      return Bad;
    const NodeId cast = nodes.explicitCast(cx, a, type, loc);
    // A static initializer is a constant, which needs no sizes: (int (*)[n])array. What depends on one is no constant.
    if (const auto *v = cx.initialized_variable ? as<Variable>(cx.initialized_variable) : nullptr;
        v && (!v->is_local || v->storage == Storage::Static)) {
      cx.state->pending_sizes.resize(first_size);
      return cast;
    }
    return withSizes(cx, cast, first_size);
  }
  case ExprKind::CompoundLiteral:
    return compoundLiteral(cx, e, loc);
  case ExprKind::Offsetof: {
    QualType type = u.type_trees.of(cx, *e.type);
    return type && nodes.requireComplete(cx, type, loc) ? offsetInC(cx, *e.a(), type, loc) : Bad;
  }
  case ExprKind::Character: {
    const TextLiteral literal = decodeCharacter(textOf(cx.base[e.extent.at]), u.options.lang.short_wchar);
    if (literal.error)
      return cx.fail(loc, literal.error);
    int64_t value = characterValue(literal, u.options.unsigned_char);
    if (literal.encoding == lamvil::Encoding::None)
      return nodes.constant(cx, value, u.types.intType(), loc);
    if (literal.encoding == lamvil::Encoding::UTF8)
      value = uint8_t(value);
    return nodes.constant(cx, value, u.types.get(nodes.characterType(literal.encoding, true)), loc);
  }
  case ExprKind::BracedList:
    return cx.fail(loc, "expected expression");
  default:
    return NodeId::None;
  }
}

NodeId Expressions::increment(const Cx &cx, Tok op, NodeId e, SourceLoc loc, bool is_postfix) {
  if (!u.nodes.checkIncrement(cx, e, op, loc))
    return Bad;
  const NodeId one = u.nodes.constant(cx, 1, u.types.intType(), loc);
  return u.nodes.compoundAssign(cx, op == Tok::PlusPlus ? NodeKind::Add : NodeKind::Sub, e, one, loc, is_postfix);
}

NodeId Expressions::combineInC(const Cx &cx, Tok op, NodeId a, NodeId b, SourceLoc loc) {
  if (op == Tok::Comma) {
    b = u.nodes.rvalue(cx, b);
    a = u.nodes.toVoid(cx, a);
    return anyBad(a, b) ? Bad : u.nodes.add(cx, NodeKind::Comma, cx.typeOf(b), loc, a, b);
  }
  if (op == Tok::Equal)
    return u.nodes.assign(cx, a, b, loc);
  if (const NodeKind kind = assignmentOperator(op); kind != NodeKind::Null)
    return u.nodes.compoundAssign(cx, kind, a, b, loc);
  return u.nodes.binary(cx, operatorInfo(op).kind, a, b, loc);
}

// The offset of the part `e` of an Object with the type `type`, which becomes that of the part.
NodeId Expressions::offsetInC(const Cx &cx, const ExprTree &e, QualType &type, SourceLoc loc) {
  const QualType size_type = u.types.sizeType();
  if (e.kind == ExprKind::Object)
    return u.nodes.constant(cx, 0, size_type, loc);
  if (e.kind != ExprKind::Member && e.kind != ExprKind::Subscript)
    return cx.fail(loc, "invalid operand of offsetof");
  NodeId offset = offsetInC(cx, *e.a(), type, loc);
  if (offset == Bad)
    return Bad;
  if (e.kind == ExprKind::Member) {
    SmallVector<const Field *> path;
    if (!type->isRecord() || !u.nodes.findField(*type->record, e.name->id, path))
      return cx.fail(cx.loc(e.extent), "expected a member of '" + u.print(type) + "'");
    for (const Field *f : path) {
      if (f->is_bit_field)
        return cx.fail(loc, "cannot compute the offset of a bit-field");
      const NodeId own = u.nodes.constant(cx, f->offset, size_type, loc);
      offset = u.nodes.arithmetic(cx, NodeKind::Add, offset, own, size_type, loc);
      type = f->type;
    }
    return offset;
  }
  NodeId index = u.nodes.rvalue(cx, check(cx, *e.list()[0]));
  if (index == Bad)
    return Bad;
  if (!type->isArray() || !cx.typeOf(index)->isInteger())
    return cx.fail(loc, "invalid subscript in offsetof");
  type = type.element();
  index = u.nodes.arithmetic(cx, NodeKind::Mul, u.nodes.cast(cx, index, size_type),
                             u.nodes.constant(cx, sizeOf(type), size_type, loc), size_type, loc);
  return u.nodes.arithmetic(cx, NodeKind::Add, offset, index, size_type, loc);
}

//===----------------------------------------------------------------------===//
// Initializers
//===----------------------------------------------------------------------===//

namespace {
// Reads one initializer, which may have lists in it.
class InitializerReader {
  // The items of a list that were not read yet. The first one can be what is behind a designator.
  struct Items {
    std::span<ExprTree *const> rest;
    const ExprTree *here;
    explicit Items(std::span<ExprTree *const> list) : rest(list), here(list.empty() ? nullptr : list[0]) {}
    void next() {
      rest = rest.subspan(1);
      here = rest.empty() ? nullptr : rest[0];
    }
    bool atDesignator() const { return here && here->kind == ExprKind::Designated; }
  };

  Unit &u;
  const Cx &cx;
  const bool is_exact;
  // Without designators nothing is replaced.
  bool has_designator = false;
  // Sorted by where they begin.
  std::vector<Init> entries;
  // An object or a bit-field gets a value, `active` becomes the active member of a union, or a structure gets values
  // for its parts.
  struct Change {
    uint64_t offset;
    QualType type;
    const Field *bit_field, *active;
    bool is_for_parts;
  };
  // Those of the value of a range, for its other elements.
  OwnedVec<Change> *changes = nullptr;
  // By the place and the type of the union.
  TreeMap<std::pair<uint64_t, const Record *>, const Field *> active_members;
  // The structures whose value from one expression is in parts now, without those that are inside another one.
  SmallVector<Change, 1> split_values;
  // The number of elements of the outermost array, for one without a size.
  uint64_t num_elements = 0;
  // The temporaries for values of ranges, which go ahead of all entries: there no later designator removes them.
  OwnedVec<Init> range_temps;

  bool fail(SourceLoc loc, std::string message) { return cx.failTo(loc, std::move(message)); }
  bool isStringFor(QualType type, const ExprTree &e) const {
    return e.kind == ExprKind::String && type->isArray() && hasElementsOf(type, e);
  }
  // Whether the characters of a string have the size of the elements.
  bool hasElementsOf(QualType type, const ExprTree &string) const;
  NodeId stringInitializer(QualType &type, NodeId string);
  bool add(QualType type, uint64_t offset, const Field *bit_field, NodeId value);
  // Of an object, or its bit-field, which gets another value.
  bool remove(uint64_t offset, uint64_t size, const Field *bit_field = nullptr);
  bool split(size_t entry);
  static uint64_t beginOf(const Init &i) { return i.offset + (i.bit_field ? i.bit_field->offset : 0); }
  uint64_t endOf(const Init &i) const;
  [[gnu::always_inline]] void insert(const Init &i) {
    if (!has_designator || entries.empty() || beginOf(entries.back()) <= beginOf(i))
      entries.push_back(i);
    else
      insertBetween(i);
  }
  void insertBetween(const Init &i);
  // Before an object gets a value: removes the one that it has.
  [[gnu::always_inline]] bool replace(QualType type, uint64_t offset, const Field *bit_field) {
    return !has_designator || replaceValue(type, offset, bit_field);
  }
  bool replaceValue(QualType type, uint64_t offset, const Field *bit_field);
  // Before items without braces for the parts of a structure: a value from one expression goes as a whole.
  bool removeWhole(QualType type, uint64_t offset);
  // Before a member of a union gets a value: removes that of another member.
  bool activate(QualType type, uint64_t offset, const Field &member);
  // Initializes the object from `first`, or the next item, or as many as its parts take.
  bool object(QualType type, uint64_t offset, const Field *bit_field, Items &items, NodeId first = NodeId::None);
  bool list(QualType type, uint64_t offset, const ExprTree &e);
  bool excess(Items &items);
  // From the part `index` on.
  bool elements(QualType type, uint64_t offset, bool has_braces, Items &items, NodeId first, uint64_t index = 0);
  bool members(QualType type, uint64_t offset, bool has_braces, Items &items, NodeId first, size_t index = 0);
  bool flexible(const Field &f, uint64_t offset, Items &items);
  // An object that a designator goes through, and the part of it that it names.
  struct Level {
    QualType type;
    uint64_t offset;
    uint64_t index;
  };
  // Steps into the members of `path`.
  bool enter(std::span<const Field *const> path, QualType &type, uint64_t &offset, const Field *&bit_field,
             SmallVector<Level> &levels);
  // The indices of an array designator; `end` is the last one, another than `begin` for a range.
  bool indices(const ExprTree &e, QualType array, bool is_open, uint64_t &begin, uint64_t &end);
  // The parts behind the first one, the value, and the items behind it for the rest of `levels`. The value is also that
  // of `num_more` elements of `stride` bytes behind.
  bool designated(QualType type, uint64_t offset, const Field *bit_field, Items &items, SmallVector<Level> &levels,
                  uint64_t num_more = 0, uint64_t stride = 0);
  // Without the items behind. Adds to `levels` those that are gone through, of the last element of each range.
  bool designation(QualType type, uint64_t offset, const Field *bit_field, Items &items, SmallVector<Level> &levels,
                   uint64_t num_more, uint64_t stride);

  // The class of the object that read() initializes, or null.
  const Record *whole = nullptr;

public:
  uint64_t flexible_end = 0;
  InitializerReader(Unit &u, const Cx &cx, bool is_exact) : u(u), cx(cx), is_exact(is_exact) {}
  NodeId read(QualType &type, const ExprTree &e, SourceLoc loc);
  NodeId convert(NodeId e, QualType type);
};
} // namespace

bool InitializerReader::hasElementsOf(QualType type, const ExprTree &string) const {
  if (!type.element()->isInteger())
    return false;
  const uint64_t size = sizeOf(type.element());
  for (const Token *t = cx.base + string.extent.first; t <= cx.base + string.extent.last; ++t)
    switch (t->is(Tok::String) ? encodingOf(textOf(*t), u.options.lang.short_wchar) : lamvil::Encoding::None) {
    case lamvil::Encoding::Wide:
    case lamvil::Encoding::UTF32:
      return size == 4;
    case lamvil::Encoding::UTF16:
      return size == 2;
    default:
      break;
    }
  return size == 1;
}

// Gives an unbounded array its size, and the string the size of the array.
NodeId InitializerReader::stringInitializer(QualType &type, NodeId string) {
  if (string == Bad)
    return Bad;
  const QualType element = u.types.unqualified(type.element()), own = u.types.unqualified(cx.typeOf(string).element());
  if (!element->isInteger() || element->isBool() ||
      (sizeOf(element) == 1 ? sizeOf(own) != 1 : !u.types.areCompatible(element, own)))
    return u.init.failString(cx, element, own, cx.locOf(string));
  const StringLiteral literal = cx.body().strings[uint32_t(cx.node(string).a)];
  const uint64_t count = literal.bytes.size() / literal.char_size;
  if (type->is_unbounded)
    type = u.types.arrayOf(type.element(), count);
  if (count == type->count)
    return string;
  if (type->count > 1 << 26)
    return cx.unsupported(cx.locOf(string), "string in a large array");
  std::vector<uint8_t> bytes(literal.bytes.begin(), literal.bytes.end());
  bytes.resize(type->count * literal.char_size);
  return u.nodes.stringNode(cx, bytes, u.types.unqualified(type).element(), cx.locOf(string));
}

// A number in messages.
static std::string valueText(const ConstantValue &v, QualType type) {
  if (v.kind != ConstantValue::Float)
    return isSigned(type) && __int128(v.bits) < 0 ? "-" + std::to_string(uint64_t(-v.bits))
                                                  : std::to_string(uint64_t(v.bits));
  char text[32];
  const auto bits = uint64_t(SoftFloat(formatOf(type)).convertTo(double_format, v.bits));
  snprintf(text, sizeof text, "%e", std::bit_cast<double>(bits));
  return text;
}

NodeId InitializerReader::convert(NodeId e, QualType type) {
  if (!is_exact || e == Bad)
    return u.nodes.convert(cx, e, type, "initializing");
  e = u.nodes.rvalue(cx, e);
  if (e == Bad)
    return Bad;
  const SourceLoc loc = cx.locOf(e);
  const QualType from = cx.typeOf(e);
  ConstantValue v;
  if (type->isReal() && (from->isReal() || from->isComplex())) {
    using Narrowing = Initialization::Narrowing;
    const Narrowing n = from->isComplex() ? Narrowing::Type : u.init.narrowing(cx, e, type, v);
    // What is no constant is an error of the whole initializer.
    if (n == Narrowing::Type && u.constants.evaluate(cx, cx.body(), e, v))
      return cx.fail(loc, "constexpr initializer for type '" + u.print(type) + "' is of type '" + u.print(from) + "'");
    if (n == Narrowing::Value)
      return cx.fail(loc, "constexpr initializer evaluates to " + valueText(v, from) +
                              " which is not exactly representable in type '" + u.print(type) + "'");
    return u.nodes.convert(cx, e, type, "initializing");
  }
  e = u.nodes.convert(cx, e, type, "initializing");
  if (e != Bad && type->isPointer() && u.constants.evaluate(cx, cx.body(), e, v) &&
      (v.kind == ConstantValue::Address || v.bits))
    return cx.fail(loc, "constexpr pointer initializer is not null");
  return e;
}

bool InitializerReader::add(QualType type, uint64_t offset, const Field *bit_field, NodeId value) {
  if (value == Bad)
    return false;
  if (cx.node(value).is(NodeKind::InitList)) {
    // The entries of a list that has a type of its own, as of a compound literal, move here.
    for (const Init &i : cx.body().initsOf(cx.node(value)))
      insert({offset + i.offset, i.value, i.bit_field});
    return true;
  }
  if (!type->isArray() && (value = convert(value, type)) == Bad)
    return false;
  insert({offset, value, bit_field});
  return true;
}

uint64_t InitializerReader::endOf(const Init &i) const {
  const QualType type = cx.typeOf(i.value);
  return beginOf(i) + (i.bit_field ? 1 : type->isVoid() ? 0 : sizeOf(type));
}

void InitializerReader::insertBetween(const Init &i) {
  entries.insert(std::ranges::upper_bound(entries, beginOf(i), {}, beginOf), i);
}

bool InitializerReader::remove(uint64_t offset, uint64_t size, const Field *bit_field) {
  if (bit_field)
    offset += bit_field->offset;
  if (entries.empty() || endOf(entries.back()) <= offset)
    return true;
  // The entries do not overlap, but bit-fields can begin at the same place.
  size_t k = std::ranges::lower_bound(entries, offset, {}, beginOf) - entries.begin();
  while (k && endOf(entries[k - 1]) > offset)
    --k;
  while (k != entries.size() && beginOf(entries[k]) < offset + size) {
    const Init &i = entries[k];
    const QualType type = cx.typeOf(i.value);
    const uint64_t begin = beginOf(i), end = endOf(i);
    if (end <= offset || (bit_field && i.bit_field && i.bit_field != bit_field))
      ++k;
    else if ((begin >= offset && end <= offset + size) || !(type->isRecord() || type->isArray()))
      entries.erase(entries.begin() + k);
    else if (!split(k))
      return false;
  }
  return true;
}

static bool hasDesignator(const ExprTree &list) {
  for (const ExprTree *e : list.list())
    if (e->kind == ExprKind::Designated || (e->kind == ExprKind::BracedList && hasDesignator(*e)))
      return true;
  return false;
}

// Whether an object of the type `outer` has one of the class `r`, or is one, that is as large.
static bool containsAtStart(QualType outer, const Record &r) {
  while (outer->isArray())
    outer = outer.element();
  return outer->isRecord() && (outer->record == &r || std::ranges::any_of(outer->record->fields, [&](const Field *f) {
                                 return !f->offset && !f->is_bit_field && containsAtStart(f->type, r);
                               }));
}

bool InitializerReader::removeWhole(QualType type, uint64_t offset) {
  if (changes)
    changes->push({offset, type, nullptr, nullptr, true});
  if (std::ranges::any_of(split_values,
                          [&](const Change &c) { return c.offset == offset && c.type->record == type->record; }))
    return replaceValue(type, offset, nullptr);
  const auto at = std::ranges::lower_bound(entries, offset, {}, beginOf);
  if (at != entries.end() && at->offset == offset && !at->bit_field)
    if (const QualType own = cx.typeOf(at->value); own->isRecord() && own->record == type->record)
      entries.erase(at);
  return true;
}

bool InitializerReader::replaceValue(QualType type, uint64_t offset, const Field *bit_field) {
  if (!bit_field && !isComplete(type))
    return true;
  if (changes)
    changes->push({offset, type, bit_field, nullptr, false});
  const uint64_t size = bit_field ? 1 : sizeOf(type);
  if (!bit_field)
    erase_if(split_values, [&](const Change &c) { return c.offset >= offset && c.offset < offset + size; });
  // Not for the unions around it, which can start at the same place.
  if (type->isAggregate())
    for (auto i = active_members.lower_bound({offset, nullptr});
         i != active_members.end() && i->first.first < offset + size;)
      i = i->first.second->size < size || containsAtStart(type, *i->first.second) ? active_members.erase(i) : ++i;
  return remove(offset, size, bit_field);
}

bool InitializerReader::activate(QualType type, uint64_t offset, const Field &member) {
  if (!has_designator)
    return true;
  if (changes)
    changes->push({offset, type, nullptr, &member, false});
  const Field *&active = active_members[{offset, type->record}];
  const Field *const before = std::exchange(active, &member);
  return !before || before == &member || remove(offset, type->record->size);
}

// Puts the members or elements of a value in its place.
bool InitializerReader::split(size_t entry) {
  const Init whole = entries[entry];
  const Node n = cx.node(whole.value);
  NodeId from = n.is(NodeKind::Load) ? n.a : NodeId::None;
  const Node object = from != NodeId::None ? cx.node(from) : Node();
  const SourceLoc loc = cx.locOf(whole.value);
  std::vector<Init> parts;
  auto load = [&](uint64_t offset, NodeId part, const Field *bit_field) {
    parts.push_back({offset, u.nodes.add(cx, NodeKind::Load, cx.typeOf(part).unqualified(), loc, part), bit_field});
  };
  if (object.is(NodeKind::CompoundLiteral) && cx.node(object.a).is(NodeKind::InitList)) {
    const std::span<const Init> own = cx.body().initsOf(cx.node(object.a));
    // The parts of another member of a union go.
    const auto active = active_members.find({whole.offset, n.type->record});
    if (own.empty() || !own[0].member || active == active_members.end() || active->second->index + 1 == own[0].member)
      parts.assign(own.begin(), own.end());
  } else if (n.is(NodeKind::String)) {
    const std::span<const uint8_t> bytes = cx.body().strings[uint32_t(n.a)].bytes;
    const QualType element = n.type.element();
    for (uint64_t at = 0, size = sizeOf(element); at + size <= bytes.size(); at += size) {
      uint32_t character = 0;
      memcpy(&character, bytes.data() + at, size);
      parts.push_back({at, u.nodes.constant(cx, character, element.unqualified(), loc), nullptr});
    }
  } else {
    // It is evaluated once.
    if (from == NodeId::None || !isPure(cx.body(), from)) {
      Var *v = u.init.createLocal(cx, n.type, nullptr, loc);
      parts.push_back({0, u.stmts.declareNode(cx, v, whole.value, loc), nullptr});
      from = u.nodes.reference(cx, v, loc);
    }
    if (n.type->isArray()) {
      for (uint64_t k = 0; k != n.type->count; ++k)
        load(k * sizeOf(n.type.element()),
             u.nodes.subscript(cx, from, u.nodes.constant(cx, k, u.types.sizeType(), loc), loc), nullptr);
    } else {
      const auto fields = n.type->record->fields;
      // Of a union the member that a designator goes through, or the largest one.
      const auto active = active_members.find({whole.offset, n.type->record});
      const Field *member = active != active_members.end() ? active->second : nullptr;
      if (!member)
        for (const Field *f : fields)
          if (!f->is_bit_field && (!member || sizeOf(f->type) > sizeOf(member->type)))
            member = f;
      for (const Field *f : fields)
        if ((f->name || f->is_anonymous) && (!n.type->record->is_union || f == member))
          load(f->is_bit_field ? 0 : f->offset, u.nodes.member(cx, from, f, loc), f->is_bit_field ? f : nullptr);
    }
  }
  if (n.type->isRecord() && std::ranges::none_of(split_values, [&](const Change &c) {
        return whole.offset >= c.offset && whole.offset < c.offset + sizeOf(c.type);
      }))
    split_values.push_back({whole.offset, n.type, nullptr, nullptr, false});
  for (Init &i : parts)
    i.offset += whole.offset;
  entries.erase(entries.begin() + entry);
  entries.insert(entries.begin() + entry, parts.begin(), parts.end());
  return true;
}

bool InitializerReader::object(QualType type, uint64_t offset, const Field *bit_field, Items &items, NodeId first) {
  if (first == NodeId::None) {
    const ExprTree &e = *items.here;
    if (e.kind == ExprKind::BracedList) {
      items.next();
      if (type->isAggregate() || type->isVector())
        return replace(type, offset, nullptr) && list(type, offset, e);
      for (const ExprTree *item : e.list())
        if (item->kind == ExprKind::Designated)
          return fail(cx.loc(item->extent), "initialization of non-aggregate type '" + u.print(type) +
                                                "' with a designated initializer list");
      if (type->isComplex() && e.list().size() == 2) {
        // As an extension of clang: the real and the imaginary part.
        NodeId parts[2];
        for (int i = 0; i != 2; ++i) {
          const ExprTree *part = e.list()[i];
          while (part->kind == ExprKind::BracedList && part->list().size() == 1)
            part = part->list()[0];
          if ((parts[i] = convert(u.exprs.check(cx, *part), type.element())) == Bad)
            return false;
        }
        return replace(type, offset, nullptr) &&
               add(type, offset, nullptr,
                   u.nodes.add(cx, NodeKind::MakeComplex, type.unqualified(), cx.loc(e.extent), parts[0], parts[1]));
      }
      // A scalar in braces. {} is 0, also if the scalar had a value.
      Items own(e.list());
      return own.here ? object(type, offset, bit_field, own) && excess(own) : replace(type, offset, bit_field);
    }
    items.next();
    first = u.exprs.check(cx, e);
    if (first == Bad)
      return false;
    if (isStringFor(type, e))
      return replace(type, offset, nullptr) && add(type, offset, nullptr, stringInitializer(type, first));
  }
  const QualType from = cx.typeOf(first);
  if (type->isAggregate()) {
    // GNU: an array from a compound literal.
    if (type->isArray() && from->isArray() && cx.node(first).is(NodeKind::CompoundLiteral) &&
        u.types.areCompatible(u.types.unqualified(type), u.types.unqualified(from)))
      return replace(type, offset, nullptr) && add(type, offset, nullptr, cx.node(first).a);
    if (type->isArray() && cx.node(first).is(NodeKind::String) && sizeOf(type.element()) == sizeOf(from.element()) &&
        type.element()->isInteger())
      return replace(type, offset, nullptr) && add(type, offset, nullptr, stringInitializer(type, first));
    if (!type->isRecord() || !from->isRecord() || !u.types.areCompatible(type.unqualified(), from.unqualified())) {
      if (has_designator && type->isRecord() && !removeWhole(type, offset))
        return false;
      return elements(type, offset, /*has_braces=*/false, items, first);
    }
  }
  if (type->isVector() && !from->isVector())
    return elements(type, offset, /*has_braces=*/false, items, first);
  return replace(type, offset, bit_field) && add(type, offset, bit_field, first);
}

bool InitializerReader::list(QualType type, uint64_t offset, const ExprTree &e) {
  if (e.list().empty())
    return true;
  Items items(e.list());
  if (e.list().size() == 1 && isStringFor(type, *items.here)) {
    // char s[] = {"abc"};
    const NodeId string = stringInitializer(type, u.exprs.check(cx, *items.here));
    num_elements = type->count;
    return add(type, offset, nullptr, string);
  }
  // {v} with a vector v is v.
  const bool is_value = type->isVector() && items.here->kind != ExprKind::BracedList && !items.atDesignator();
  if (!(is_value ? object(type, offset, nullptr, items)
                 : elements(type, offset, /*has_braces=*/true, items, NodeId::None)))
    return false;
  if (is_value && items.atDesignator())
    return fail(cx.loc(items.here->extent), "initialization of a vector with a designated initializer list");
  return excess(items);
}

// Elements that are too many, about which clang only warns.
bool InitializerReader::excess(Items &items) {
  for (; items.here; items.next())
    if (items.here->kind != ExprKind::BracedList && !items.atDesignator() && u.exprs.check(cx, *items.here) == Bad)
      return false;
  return true;
}

// The array `f` at the end of a structure, whose length the initializer gives. In a structure that is a part of another
// object there is no place for elements.
bool InitializerReader::flexible(const Field &f, uint64_t offset, Items &items) {
  const QualType type = f.type;
  const SourceLoc loc = items.here ? cx.loc(items.here->extent) : 0;
  num_elements = 0;
  if (!object(type, offset, nullptr, items))
    return false;
  if (!entries.empty() && cx.typeOf(entries.back().value)->isArray())
    num_elements = cx.typeOf(entries.back().value)->count;
  const bool is_last_of_whole = whole && f.index < whole->fields.size() && whole->fields[f.index] == &f;
  if (num_elements && !is_last_of_whole)
    return fail(loc, "initialization of flexible array member is not allowed");
  flexible_end = offset + num_elements * sizeOf(type.element());
  return true;
}

static bool hasMoreFields(const Record &r, size_t index, bool has_braces) {
  for (; index < r.fields.size(); ++index) {
    const Field *f = r.fields[index];
    if ((f->name || f->is_anonymous) && (has_braces || !f->type->isArray() || !f->type->is_unbounded))
      return true;
  }
  return false;
}

bool InitializerReader::members(QualType type, uint64_t offset, bool has_braces, Items &items, NodeId first,
                                size_t index) {
  if (!u.nodes.requireComplete(cx, type, items.here ? cx.loc(items.here->extent) : cx.locOf(first)))
    return false;
  const Record &r = *type->record;
  for (bool is_first = true;; is_first = false, first = NodeId::None) {
    if (has_braces && items.atDesignator()) {
      const ExprTree &e = *items.here;
      const SourceLoc loc = cx.loc(e.extent);
      if (e.b())
        return fail(loc, "array designator in the initializer of a structure");
      SmallVector<const Field *> path;
      if (!u.nodes.findField(r, e.word, path))
        return fail(loc, "no such field in '" + u.print(type) + "'");
      u.operators.checkAvailable(cx, *path.back(), loc);
      if (u.references)
        u.references->choose(cx, loc, *path.back());
      index = path[0]->index;
      uint64_t at_offset = offset;
      QualType inner = type;
      const Field *bits = nullptr;
      SmallVector<Level> levels;
      if (!enter(path, inner, at_offset, bits, levels))
        return false;
      // This function goes on behind the first one.
      levels.erase(levels.begin());
      items.here = e.a();
      if (inner->isArray() && inner->is_unbounded && !items.atDesignator()
              ? !flexible(*path.back(), at_offset, items)
              : !designated(inner, at_offset, bits, items, levels))
        return false;
    } else {
      while (index != r.fields.size() &&
             ((!r.fields[index]->name && !r.fields[index]->is_anonymous) ||
              (!has_braces && r.fields[index]->type->isArray() && r.fields[index]->type->is_unbounded)))
        ++index;
      if (index == r.fields.size()) {
        // Nothing took the expression: an empty structure.
        if (first != NodeId::None && is_first)
          insert({offset, u.nodes.toVoid(cx, first), nullptr});
        return true;
      }
      const Field *f = r.fields[index];
      if (r.is_union && !activate(type, offset, *f))
        return false;
      u.operators.checkAvailable(cx, *f, items.here ? cx.loc(items.here->extent) : cx.locOf(first));
      const bool is_valid = f->type->isArray() && f->type->is_unbounded
                                ? flexible(*f, offset + f->offset, items)
                                : object(f->type, offset + (f->is_bit_field ? 0 : f->offset),
                                         f->is_bit_field ? f : nullptr, items, first);
      if (!is_valid)
        return false;
    }
    index = r.is_union ? r.fields.size() : index + 1;
    if (!items.here || (items.atDesignator() ? !has_braces : !hasMoreFields(r, index, has_braces)))
      return true;
  }
}

bool InitializerReader::elements(QualType type, uint64_t offset, bool has_braces, Items &items, NodeId first,
                                 uint64_t index) {
  if (type->isRecord())
    return members(type, offset, has_braces, items, first, index);
  const QualType element = type.element();
  if (!u.nodes.requireComplete(cx, element, items.here ? cx.loc(items.here->extent) : cx.locOf(first)))
    return false;
  const uint64_t size = sizeOf(element);
  const bool is_open = type->isArray() && type->is_unbounded;
  for (;;) {
    if (has_braces && items.atDesignator()) {
      const ExprTree &e = *items.here;
      const SourceLoc loc = cx.loc(e.extent);
      if (!e.b())
        return fail(loc, "field designator in the initializer of an array");
      uint64_t begin = 0, end = 0;
      if (!indices(e, type, is_open, begin, end))
        return false;
      items.here = e.a();
      SmallVector<Level> levels;
      if (!designated(element, offset + begin * size, nullptr, items, levels, end - begin, size))
        return false;
      index = end;
    } else {
      if (!is_open && index >= type->count) {
        if (first != NodeId::None)
          insert({offset, u.nodes.toVoid(cx, first), nullptr});
        return true;
      }
      if (!object(element, offset + index * size, nullptr, items, first))
        return false;
    }
    first = NodeId::None;
    ++index;
    if (is_open)
      num_elements = std::max(num_elements, index);
    if (!items.here || (items.atDesignator() ? !has_braces : !is_open && index >= type->count))
      return true;
  }
}

bool InitializerReader::enter(std::span<const Field *const> path, QualType &type, uint64_t &offset,
                              const Field *&bit_field, SmallVector<Level> &levels) {
  // More than one: through records without a name.
  for (const Field *f : path) {
    if (type->record->is_union && !activate(type, offset, *f))
      return false;
    levels.push_back({type, offset, f->index});
    bit_field = f->is_bit_field ? f : nullptr;
    offset += bit_field ? 0 : f->offset;
    type = f->type;
  }
  return true;
}

bool InitializerReader::indices(const ExprTree &e, QualType array, bool is_open, uint64_t &begin, uint64_t &end) {
  const SourceLoc loc = cx.loc(e.extent);
  __int128 first = 0, last = 0;
  if (!u.exprs.constant(cx, *e.b(), first, "an array designator"))
    return false;
  last = first;
  if (e.c && !u.exprs.constant(cx, *e.c, last, "an array designator"))
    return false;
  if (first < 0 || last < first || (!is_open && uint64_t(last) >= array->count))
    return fail(loc, "array designator index is out of bounds");
  if (last - first > 1 << 20)
    return cx.unsupported(loc, "large range of designators"), false;
  begin = uint64_t(first), end = uint64_t(last);
  return true;
}

bool InitializerReader::designated(QualType type, uint64_t offset, const Field *bit_field, Items &items,
                                   SmallVector<Level> &levels, uint64_t num_more, uint64_t stride) {
  if (!designation(type, offset, bit_field, items, levels, num_more, stride))
    return false;
  // C11 6.7.9p17: the next items are for the parts behind, of the last element of a range. A union has one.
  for (size_t k = levels.size(); k-- && items.here && !items.atDesignator();)
    if (const Level &l = levels[k]; !(l.type->isRecord() && l.type->record->is_union) &&
                                    !elements(l.type, l.offset, /*has_braces=*/false, items, NodeId::None, l.index + 1))
      return false;
  return true;
}

bool InitializerReader::designation(QualType type, uint64_t offset, const Field *bit_field, Items &items,
                                    SmallVector<Level> &levels, uint64_t num_more, uint64_t stride) {
  // The value of a range is read as if nothing was there, and is given to each element then.
  OwnedVec<Change> own_changes;
  decltype(active_members) outer_members;
  std::vector<Init> own;
  OwnedVec<Change> *const outer_changes = changes;
  if (num_more)
    changes = &own_changes, std::swap(own, entries), std::swap(outer_members, active_members);
  const SourceLoc start = cx.loc(items.here->extent);
  const size_t first_level = levels.size();
  const Field *member = nullptr;
  bool has_value = false;
  while (items.atDesignator() && !has_value) {
    const ExprTree &e = *items.here;
    const SourceLoc loc = cx.loc(e.extent);
    items.here = e.a();
    if (!e.b()) {
      SmallVector<const Field *> path;
      if (!type->isRecord() || !u.nodes.requireComplete(cx, type, loc) ||
          !u.nodes.findField(*type->record, e.word, path))
        return fail(loc, "no such field in '" + u.print(type) + "'");
      u.operators.checkAvailable(cx, *path.back(), loc);
      if (u.references)
        u.references->choose(cx, loc, *path.back());
      if (!enter(path, type, offset, bit_field, levels))
        return false;
      member = path.back();
    } else {
      uint64_t begin = 0, end = 0;
      if (!type->isArray())
        return fail(loc, "array designator index is out of bounds");
      if (!indices(e, type, /*is_open=*/false, begin, end))
        return false;
      levels.push_back({type, offset, end});
      type = type.element();
      offset += begin * sizeOf(type);
      // A range in it reads the rest, so that the ranges multiply.
      if (end != begin) {
        if (!designation(type, offset, nullptr, items, levels, end - begin, sizeOf(type)))
          return false;
        has_value = true;
      }
    }
  }
  const bool is_flexible = member && type->isArray() && type->is_unbounded;
  if (!has_value && !(is_flexible ? flexible(*member, offset, items) : object(type, offset, bit_field, items)))
    return false;
  if (num_more) {
    changes = outer_changes, std::swap(own, entries), std::swap(outer_members, active_members);
    if (own_changes.size() > ((1 << 20) + 1) / (num_more + 1))
      return cx.unsupported(start, "large range of designators"), false;
    // GCC evaluates it once. A temporary takes its place in the elements.
    for (Init &i : own) {
      const QualType from = cx.typeOf(i.value);
      if (!cx.function() || (!from->isVoid() && isPure(cx.body(), i.value)))
        continue;
      const SourceLoc loc = cx.locOf(i.value);
      if (from->isVoid()) {
        range_temps.push({0, i.value, nullptr});
        i.value = NodeId::None;
      } else {
        Var *v = u.init.createLocal(cx, from, nullptr, loc);
        range_temps.push({0, u.stmts.declareNode(cx, v, i.value, loc), nullptr});
        i.value = u.nodes.add(cx, NodeKind::Load, from, loc, u.nodes.reference(cx, v, loc));
      }
    }
    for (uint64_t k = 0; k <= num_more; ++k) {
      for (const Change &c : own_changes) {
        const uint64_t at = c.offset + k * stride;
        if (!(c.is_for_parts ? removeWhole(c.type, at)
              : c.active     ? activate(c.type, at, *c.active)
                             : replace(c.type, at, c.bit_field)))
          return false;
      }
      for (const Init &i : own)
        if (i.value != NodeId::None)
          insert({i.offset + k * stride, i.value, i.bit_field});
    }
    for (size_t k = first_level; k != levels.size(); ++k)
      levels[k].offset += num_more * stride;
  }
  return true;
}

NodeId InitializerReader::read(QualType &type, const ExprTree &e, SourceLoc loc) {
  const bool is_list = e.kind == ExprKind::BracedList;
  has_designator = is_list && hasDesignator(e);
  whole = type->isRecord() ? type->record : nullptr;
  if (type->kind == TypeKind::Atomic)
    return u.nodes.convert(cx, u.exprs.check(cx, e), type, "initializing");
  if (!type->isAggregate() && !type->isVector()) {
    if (!is_list)
      return convert(u.exprs.check(cx, e), type);
    ExprTree *const only = const_cast<ExprTree *>(&e);
    Items items({&only, 1});
    if (!object(type, 0, nullptr, items))
      return Bad;
    return entries.empty() ? u.nodes.cast(cx, u.nodes.constant(cx, 0, u.types.intType(), loc), type) : entries[0].value;
  }
  if (isVariable(type)) {
    // C23: only {}.
    if (!is_list || !e.list().empty())
      return cx.fail(loc, "a variable array may not be initialized");
    return u.nodes.add(cx, NodeKind::InitList, type.unqualified(), loc, NodeId::None, NodeId(cx.body().inits.size()),
                       NodeId(0));
  }
  if (!is_list && !isStringFor(type, e)) {
    const NodeId value = u.exprs.check(cx, e);
    if (value == Bad || !type->isArray())
      return u.nodes.convert(cx, value, type, "initializing");
    const Node n = cx.node(value);
    // GNU: the value of a compound literal.
    if (n.is(NodeKind::CompoundLiteral) && n.type->isArray() &&
        type.element()->canonical == n.type.element()->canonical) {
      if (type->is_unbounded)
        type = u.types.arrayOf(type.element(), n.type->count);
      if (type->count == n.type->count)
        return n.a;
    }
    if (n.is(NodeKind::String))
      return stringInitializer(type, value);
    return cx.fail(loc, "array initializer must be an initializer list or string literal");
  }
  if (!u.nodes.requireComplete(cx, type->isArray() ? type.element() : type, loc))
    return Bad;
  if (!is_list)
    return stringInitializer(type, u.exprs.check(cx, e));
  if (!list(type, 0, e))
    return Bad;
  entries.insert(entries.begin(), range_temps.begin(), range_temps.end());
  if (type->isArray() && type->is_unbounded)
    type = u.types.arrayOf(type.element(), num_elements);
  const QualType own = u.types.unqualified(type);
  // The whole object from one value.
  if (entries.size() == 1 && !entries[0].bit_field && !entries[0].offset &&
      cx.typeOf(entries[0].value)->canonical == own->canonical)
    return entries[0].value;
  if (const auto active = active_members.find({0, own->record}); active != active_members.end())
    for (Init &i : entries)
      i.member = active->second->index + 1;
  Body &body = cx.body();
  const uint32_t first = body.inits.extend(entries.size());
  std::copy(entries.begin(), entries.end(), body.inits.begin() + first);
  return u.nodes.add(cx, NodeKind::InitList, own, loc, NodeId::None, NodeId(first), NodeId(entries.size()));
}

NodeId Expressions::initializerInC(const Cx &cx, QualType &type, const ExprTree &e, SourceLoc loc, bool is_exact) {
  InitializerReader reader(u, cx, is_exact);
  if (u.init.containsAuto(type)) {
    const NodeId value = u.nodes.rvalue(cx, check(cx, e));
    if (value == Bad)
      return Bad;
    type = u.init.deduceAuto(cx, type, value, loc);
    return type ? reader.convert(value, type) : Bad;
  }
  const NodeId value = reader.read(type, e, loc);
  cx.state->flexible_end = reader.flexible_end;
  return value;
}

NodeId Expressions::compoundLiteral(const Cx &cx, const ExprTree &e, SourceLoc loc) {
  const size_t first_size = cx.state->pending_sizes.size();
  QualType type = u.type_trees.of(cx, *e.type);
  if (!type)
    return Bad;
  if (type->isFunction() || type->isVoid() || isVariable(type))
    return cx.fail(loc, "compound literal has invalid type '" + u.print(type) + "'");
  NodeId init = initializerInC(cx, type, *e.a(), loc, /*is_exact=*/false);
  if (init == Bad)
    return Bad;
  if (!cx.node(init).is(NodeKind::InitList))
    init = withSizes(cx, init, first_size);
  Var *v = u.create<Var>(DeclKind::Variable, loc, nullptr, type);
  v->typed = v->initialized = State::Known;
  v->is_local = cx.function();
  const NodeId r = u.nodes.add(cx, NodeKind::CompoundLiteral, type, loc, init);
  cx.node(r).decl = v;
  cx.node(r).flags = Node::LValue;
  if (!v->is_local)
    v->init = init, v->body = &cx.body();
  return r;
}
} // namespace lamvil::front
