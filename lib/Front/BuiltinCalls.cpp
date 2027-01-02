//===- BuiltinCalls.cpp - Calls of functions that the compiler knows ------===//
#include "Front/Unit.h"
#include "HIR/X86CpuModel.h"

namespace lamvil::front {
using Int = unsigned __int128;

static bool isAnyBad(std::span<const NodeId> list) { return std::ranges::find(list, Bad) != list.end(); }

// The values of the arguments. False after an error.
static bool readAll(const Cx &cx, Nodes &nodes, std::span<NodeId> args) {
  for (NodeId &a : args)
    if (a = nodes.rvalue(cx, a); a == Bad)
      return false;
  return true;
}

//===----------------------------------------------------------------------===//
// What every file begins with
//===----------------------------------------------------------------------===//

void Builtins::declare(SymbolKind kind, Decl &d, Scope &scope) {
  Symbol *s = u.arena.create<Symbol>();
  s->kind = kind;
  s->name = d.name, s->entity = &d;
  d.scope = scope.entity() ? &scope.entity()->members : &u.global_names;
  scope.add(*s, u.arena);
  // <new> declares it again.
  if (d.kind == DeclKind::Function)
    u.unseen.emplace(d.name, &as<Entity>(d));
}

void Builtins::addPredefined() {
  auto type_name = [&](std::string_view name, QualType type) {
    Alias *a = u.create<Alias>(DeclKind::Typedef, 0, &u.identifiers.get(name), type);
    a->typed = State::Known;
    declare(SymbolKind::Typedef, *a, u.global);
  };
  type_name("__int128_t", u.types.get(TypeKind::Int128));
  type_name("__uint128_t", u.types.get(TypeKind::UInt128));
  if (u.options.target.isAArch64()) {
    type_name("__fp16", u.types.get(TypeKind::Half));
    type_name("__mfp8", u.types.get(TypeKind::MFloat8));
  }
  if (u.options.target.isMacOS()) {
    u.va_list_type = u.types.pointerTo(u.types.charType());
    return type_name("__builtin_va_list", u.va_list_type);
  }
  // What va_start fills, as the psABI says.
  Class *c = u.create<Class>(DeclKind::Record, 0, &u.identifiers.get("__va_list_tag"), {});
  c->type = u.types.record(c);
  c->members.kind = DeclScope::Class, c->members.owner = c, c->members.parent = &u.global_names;
  std::vector<Field *> fields;
  const QualType unsigned_type = u.types.get(TypeKind::UInt), pointer = u.types.pointerTo(u.types.voidType());
  for (auto [name, type] : {std::pair("gp_offset", unsigned_type), std::pair("fp_offset", unsigned_type),
                            std::pair("overflow_arg_area", pointer), std::pair("reg_save_area", pointer)}) {
    fields.push_back(u.create<FieldDecl>(DeclKind::Field, 0, &u.identifiers.get(name), type));
    fields.back()->index = fields.size() - 1;
  }
  Scratch scratch;
  Cx cx;
  cx.state = &scratch.state, cx.errors = &u.loud;
  u.classes.completeOwnRecord(cx, *c, fields, 0);
  c->bases_known = c->completed = State::Known;
  u.va_list_type = u.types.arrayOf(c->type, 1);
  type_name("__builtin_va_list", u.va_list_type);
}

// `op`: New or Delete.
static Identifier *allocationName(Unit &u, Tok op, bool is_array) {
  return u.lookup.special(std::string(op == Tok::New ? "operator new" : "operator delete") + (is_array ? "[]" : ""));
}

void Builtins::declareAllocation(Tok op, bool is_array, std::span<const QualType> params) {
  const bool is_new = op == Tok::New;
  QualType type =
      u.types.function(is_new ? u.types.pointerTo(u.types.voidType()) : u.types.voidType(), params, true, false);
  if (!is_new)
    type = u.types.method(type, 0, 0, true);
  Fn *f = u.create<Fn>(DeclKind::Function, 0, allocationName(u, op, is_array), type);
  f->typed = f->exception_known = State::Known;
  f->function_kind = FunctionKind::Operator;
  f->op = op;
  f->is_array_operator = is_array;
  f->linkage = Linkage::External;
  f->num_required = params.size();
  f->is_implicit = true;
  std::vector<Variable *> variables;
  for (QualType p : params) {
    Var *v = u.create<Var>(DeclKind::Variable, 0, nullptr, p);
    v->is_local = true;
    v->typed = State::Known;
    variables.push_back(v);
  }
  f->params = u.arena.copy(std::span<Variable *const>(variables));
  declare(SymbolKind::Function, *f, u.global);
}

void Builtins::declareOperatorsNew() {
  const QualType pointer = u.types.pointerTo(u.types.voidType()), size = u.types.sizeType();
  const QualType one[] = {size}, freed[] = {pointer}, sized[] = {pointer, size};
  for (bool is_array : {false, true}) {
    declareAllocation(Tok::New, is_array, one);
    declareAllocation(Tok::Delete, is_array, freed);
    if (u.options.sized_deallocation)
      declareAllocation(Tok::Delete, is_array, sized);
  }
}

// Those with a std::align_val_t exist without <new>, too, but few programs need them. <new> can have declared them.
void Builtins::declareAlignedAllocations(QualType alignment) {
  if (std::exchange(has_aligned_allocations, true))
    return;
  const QualType pointer = u.types.pointerTo(u.types.voidType()), size = u.types.sizeType();
  const QualType one[] = {size, alignment}, freed[] = {pointer, alignment}, sized[] = {pointer, size, alignment};
  Cx cx;
  cx.errors = &u.loud;
  auto declare_one = [&](Tok op, bool is_array, std::span<const QualType> params) {
    for (const Symbol *s = u.global.find(allocationName(u, op, is_array)); s; s = s->prev) {
      Decl *const d = u.lookup.entityOf(cx, const_cast<Symbol &>(*s));
      if (d && d->kind == DeclKind::Function && u.decls.typed(as<Fn>(*d)) &&
          std::ranges::equal(d->type->params, params,
                             [](QualType a, QualType b) { return a->canonical == b->canonical; }))
        return;
    }
    declareAllocation(op, is_array, params);
  };
  for (bool is_array : {false, true}) {
    declare_one(Tok::New, is_array, one);
    declare_one(Tok::Delete, is_array, freed);
    if (u.options.sized_deallocation)
      declare_one(Tok::Delete, is_array, sized);
  }
}

QualType Builtins::alignmentType() {
  if (Decl *known = u.lookup.inStd("align_val_t")) {
    if (known->type)
      declareAlignedAllocations(known->type);
    return known->type;
  }
  Identifier *std_name = u.lookup.special("std");
  Symbol *s = u.global.find(std_name);
  if (!s) {
    Space *ns = u.create<Space>(DeclKind::Namespace, 0, std_name, {});
    ns->members.parent = &u.global_names;
    ns->members.owner = ns;
    declare(SymbolKind::Namespace, *ns, u.global);
    s = u.global.find(std_name);
    s->setMembers(u.arena.create<Scope>(Scope{.kind = Scope::Namespace, .parent = &u.global}));
    Scope::Rare &rare = s->members()->ownRare(u.arena);
    rare.symbol = s, rare.entity = ns;
    ns->names = s->members();
  }
  if (s->kind != SymbolKind::Namespace)
    return {};
  EnumDecl *e = u.create<EnumDecl>(DeclKind::Enum, 0, u.lookup.special("align_val_t"), {});
  e->type = u.types.enumeration(e);
  e->completed = State::Known;
  e->members.kind = DeclScope::Enum;
  e->members.owner = e;
  e->underlying = u.types.sizeType();
  e->is_scoped = e->is_complete = e->is_fixed = true;
  declare(SymbolKind::Enum, *e, *s->members());
  e->members.parent = e->scope;
  declareAlignedAllocations(e->type);
  return e->type;
}

//===----------------------------------------------------------------------===//
// Builtin functions
//===----------------------------------------------------------------------===//

QualType Builtins::typeOfSignature(const char *&s) {
  auto unsigned_of = [&](QualType t) { return u.types.corresponding(t, false); };
  switch (*s++) {
  case 'v':
    return u.types.voidType();
  case 'b':
    return u.types.get(TypeKind::Bool);
  case 'c':
    return u.types.charType();
  case 'a':
    return u.types.get(TypeKind::SChar);
  case 's':
    return u.types.get(TypeKind::Short);
  case 'i':
    return u.types.intType();
  case 'l':
    return u.types.get(TypeKind::Long);
  case 'q':
    return u.types.get(TypeKind::LongLong);
  case 'n':
    return u.types.get(TypeKind::Int128);
  case 'f':
    return u.types.get(TypeKind::Float);
  case 'd':
    return u.types.get(TypeKind::Double);
  case 'e':
    return u.types.get(TypeKind::LongDouble);
  case 'g':
    return u.types.get(TypeKind::Float128);
  case 'z':
    return u.types.sizeType();
  case 'w':
    return u.types.get(u.nodes.characterType(lamvil::Encoding::Wide, false));
  case 'A':
    return u.va_list_type->isArray() ? u.types.pointerTo(u.va_list_type.element()) : u.va_list_type;
  case 'X':
    return u.types.complexOf(typeOfSignature(s));
  case 'P':
    return u.types.pointerTo(typeOfSignature(s));
  case 'K':
    return typeOfSignature(s).with(QualType::Const);
  case 'V': {
    uint64_t count = 0;
    while (*s >= '0' && *s <= '9')
      count = 10 * count + (*s++ - '0');
    return u.types.vectorOf(typeOfSignature(s), count);
  }
  case 'U':
    return unsigned_of(typeOfSignature(s));
  default:
    return u.types.intType();
  }
}

QualType Builtins::builtinType(const BuiltinInfo &info) {
  const char *s = info.type;
  if (!*s)
    return u.types.function(u.types.intType(), {}, false, false);
  QualType result = typeOfSignature(s);
  std::vector<QualType> params;
  while (*s && *s != '.')
    params.push_back(typeOfSignature(s));
  std::string_view name = info.name;
  bool is_noreturn = name == "abort" || name == "exit" || name == "_exit" || name == "_Exit";
  return u.types.function(result, params, true, *s == '.', is_noreturn);
}

bool Builtins::isCompatibleBuiltin(QualType type, uint16_t id) {
  QualType expected = builtinType(builtinInfo(id));
  if (!type->has_prototype)
    return sizeOf(type.element()) == sizeOf(expected.element()) || type.element()->isVoid();
  if (type->params.size() != expected->params.size() || type->is_variadic != expected->is_variadic)
    return false;
  // FILE is any structure here, and qualifiers do not matter.
  auto is_similar = [](QualType a, QualType b) {
    if (a->isPointer() && b->isPointer())
      return true;
    return a->canonical == b->canonical || (a->isInteger() && b->isInteger() && sizeOf(a) == sizeOf(b));
  };
  for (size_t i = 0; i != type->params.size(); ++i)
    if (!is_similar(type->params[i], expected->params[i]))
      return false;
  return is_similar(type.element(), expected.element());
}

// The function that __builtin_name or an undeclared name stands for.
Function *Builtins::builtinFunction(uint16_t id, Identifier *name, SourceLoc loc) {
  const BuiltinInfo &info = builtinInfo(id);
  // __builtin___memcpy_chk is __memcpy_chk.
  Identifier *own_name = std::string_view(info.name).starts_with("__builtin_") ? name : &u.identifiers.get(info.name);
  // __builtin_memcpy is not the declared memcpy, which can still get another name for its symbol, but it calls one that
  // this file defines.
  const bool is_prefixed = own_name != name;
  Decl *d = nullptr;
  if (Symbol *s = u.global.find(own_name)) {
    Cx cx;
    cx.errors = &u.loud;
    d = u.lookup.entityOf(cx, *s);
  } else if (auto it = u.block_externals.find(own_name); it != u.block_externals.end()) {
    d = it->second;
  } else if (auto it = u.unseen.find(own_name); it != u.unseen.end() && !u.options.lang.isCXX()) {
    d = it->second;
  }
  if (d && d->kind == DeclKind::Function) {
    Fn &f = as<Fn>(*d);
    if (f.tree)
      u.decls.typed(f);
    const bool is_of_file = (f.is_defined || f.linkage == Linkage::Internal) && !u.emission.isInlineOnly(f);
    if (f.builtin == id && (!is_prefixed || (is_of_file && f.attrs.rare->asm_name.empty())))
      return &f;
  }
  if (is_prefixed)
    if (auto it = u.block_externals.find(name); it != u.block_externals.end())
      return as<Function>(it->second);
  Fn *f = u.create<Fn>(DeclKind::Function, loc, own_name, builtinType(info));
  f->typed = State::Known;
  f->linkage = Linkage::External;
  f->is_extern_inline = f->is_extern_c = true;
  f->builtin = id;
  f->attrs.is_noreturn = isNoReturn(Builtin(id));
  f->attrs.nothrow = is_prefixed;
  // In C the next declaration adds to its type.
  if (is_prefixed)
    u.block_externals[name] = f;
  else if (!d && !u.options.lang.isCXX())
    f->is_hidden = true, f->scope = &u.global_names, u.unseen.emplace(own_name, f);
  else if (!d)
    u.block_externals[own_name] = f;
  return f;
}

NodeId Builtins::builtinNode(const Cx &cx, Builtin id, QualType type, std::span<const NodeId> args, SourceLoc loc) {
  if (isAnyBad(args))
    return Bad;
  uint32_t first = cx.body().lists.extend(args.size());
  std::copy(args.begin(), args.end(), cx.body().lists.begin() + first);
  NodeId n = u.nodes.add(cx, NodeKind::BuiltinCall, type, loc, NodeId(0), NodeId(first), NodeId(args.size()));
  cx.node(n).extra = uint16_t(id);
  return n;
}

namespace {
// What __builtin_object_size knows of an object or of what a pointer points to.
struct Place {
  // From the start of a variable, or of a member behind an unknown pointer, which has no size.
  __int128 offset = 0;
  std::optional<uint64_t> size;
  // The end of the array or member that it is a part of, unless it is the whole object.
  std::optional<__int128> end;
  bool is_in_array = false;
  // The number of elements of that array.
  uint64_t count = 0;
  // Whether nothing follows that array or member in the object.
  bool is_last = true;
  // A cast has hidden what it is a part of.
  bool is_cast = false;

  // `type`: that of the part, at the offset.
  void enter(QualType type, uint64_t part_offset, bool is_last_part, bool is_array, uint64_t outer_size) {
    is_last &= is_last_part && (!is_in_array || !end || offset + outer_size == *end);
    offset += part_offset, is_in_array = is_array, count = is_array ? type->count : 0;
    end = isComplete(type) && !isVariable(type) ? std::optional(offset + sizeOf(type)) : std::nullopt;
  }
};
} // namespace

namespace {
// An argument of a builtin that becomes the immediate of an instruction of x86, and the largest value it can have, or
// 0 for any value.
struct Immediate {
  uint8_t argument, max;
};
} // namespace

static std::optional<Immediate> immediateOf(Builtin id) {
  switch (id) {
  case Builtin::__builtin_ia32_vec_ext_v2di:
    return Immediate{1, 1};
  case Builtin::__builtin_ia32_vec_ext_v4si:
  case Builtin::__builtin_ia32_vec_ext_v4sf:
  case Builtin::__builtin_ia32_vec_ext_v4hi:
    return Immediate{1, 3};
  case Builtin::__builtin_ia32_vec_ext_v8hi:
    return Immediate{1, 7};
  case Builtin::__builtin_ia32_vec_ext_v16qi:
    return Immediate{1, 15};
  case Builtin::__builtin_ia32_vec_set_v2di:
    return Immediate{2, 1};
  case Builtin::__builtin_ia32_vec_set_v4si:
  case Builtin::__builtin_ia32_vec_set_v4hi:
    return Immediate{2, 3};
  case Builtin::__builtin_ia32_vec_set_v8hi:
    return Immediate{2, 7};
  case Builtin::__builtin_ia32_vec_set_v16qi:
    return Immediate{2, 15};
  case Builtin::__builtin_ia32_pshufd:
  case Builtin::__builtin_ia32_pshuflw:
  case Builtin::__builtin_ia32_pshufhw:
  case Builtin::__builtin_ia32_pslldqi128_byteshift:
  case Builtin::__builtin_ia32_psrldqi128_byteshift:
    return Immediate{1, 255};
  case Builtin::__builtin_ia32_shufps:
  case Builtin::__builtin_ia32_palignr128:
    return Immediate{2, 255};
  case Builtin::__builtin_ia32_shufpd:
  case Builtin::__builtin_ia32_blendpd:
  case Builtin::__builtin_ia32_sha1rnds4:
    return Immediate{2, 3};
  case Builtin::__builtin_ia32_blendps:
  case Builtin::__builtin_ia32_roundss:
  case Builtin::__builtin_ia32_roundsd:
    return Immediate{2, 15};
  case Builtin::__builtin_ia32_roundps:
  case Builtin::__builtin_ia32_roundpd:
    return Immediate{1, 15};
  case Builtin::__builtin_ia32_pblendw128:
    return Immediate{2, 255};
  case Builtin::__builtin_ia32_aeskeygenassist128:
    return Immediate{1, 0};
  case Builtin::__builtin_ia32_pclmulqdq128:
  case Builtin::__builtin_ia32_dpps:
  case Builtin::__builtin_ia32_dppd:
  case Builtin::__builtin_ia32_mpsadbw128:
  case Builtin::__builtin_ia32_insertps128:
    return Immediate{2, 0};
  default:
    return std::nullopt;
  }
}

static bool pointsTo(const Body &body, NodeId id, Place &p);
static std::optional<uint64_t> objectSize(const Body &body, NodeId id, unsigned mode, unsigned strict_flex_arrays);

// The argument of the attribute of a parameter of `f`.
static bool sizeMode(Unit &u, const Fn &f, const ParamTree &p, unsigned &mode) {
  Scratch scratch;
  __int128 value;
  if (!u.exprs.constant(u.decls.contextOf(f, scratch.state, u.loud), *sizeAttribute(p)->args[0], value,
                        "the argument of pass_object_size"))
    return false;
  mode = unsigned(value) & 3;
  return true;
}

namespace {
// The member whose attribute counted_by can give the size behind a pointer: that the pointer is the address of, or an
// element of, or when `is_loaded`, that it is the value of.
struct CountedAccess {
  NodeId member = NodeId::None;
  bool is_loaded = false;
  // The subscript and the type of what it indexes, or None and null.
  NodeId index = NodeId::None;
  QualType indexed;
};
} // namespace

// Follows `id` through casts, &, * and one subscript to a member, as clang does. A pointer such as p->a + 1 has none.
static CountedAccess countedAccess(const Body &body, NodeId id) {
  CountedAccess r;
  for (bool is_address = false;;) {
    const Node &n = body[id];
    switch (n.kind) {
    case NodeKind::Cast:
    case NodeKind::Decay:
      id = n.a;
      break;
    case NodeKind::AddressOf:
      is_address = true, id = n.a;
      break;
    case NodeKind::Deref:
      is_address = false, id = n.a;
      break;
    case NodeKind::PointerAdd:
      if (!(n.flags & Node::Subscript) || r.index != NodeId::None)
        return {};
      r.index = n.b, r.indexed = body[n.a].type;
      is_address = false, id = n.a;
      break;
    case NodeKind::Load:
      if (body[n.a].is(NodeKind::Member))
        r.member = n.a, r.is_loaded = true;
      return r;
    case NodeKind::Member:
      // &p->array is the array as a whole.
      if (!is_address || !n.type->isArray())
        r.member = id;
      return r;
    default:
      return {};
    }
  }
}

// Appends to `path` the members from `r` to the one named `name`, through anonymous ones.
static bool findMember(const Record &r, const Identifier *name, SmallVector<const Field *> &path) {
  for (const Field *f : r.fields) {
    path.push_back(f);
    if (f->name == name || (f->is_anonymous && findMember(*f->type->record, name, path)))
      return true;
    path.pop_back();
  }
  return false;
}

// Appends to `path` the members from `r` to its first flexible array, which may be in a member.
static bool findFlexibleArray(const Record &r, SmallVector<const Field *> &path) {
  for (const Field *f : r.fields) {
    path.push_back(f);
    if ((f->type->isArray() && !isComplete(f->type)) || (f->type->isRecord() && findFlexibleArray(*f->type->record, path)))
      return true;
    path.pop_back();
  }
  return false;
}

NodeId Builtins::countedSize(const Cx &cx, NodeId pointer, unsigned mode, bool &ignores_object, SourceLoc loc) {
  ignores_object = false;
  const CountedAccess access = countedAccess(cx.body(), pointer);
  if (access.member == NodeId::None)
    return NodeId::None;
  const auto *field = as<Field>(cx.node(access.member).decl);
  if (access.is_loaded && !(field->counted_by && field->type->isPointer()))
    return NodeId::None;
  ignores_object = field->counted_by != nullptr;
  // The object that has the count, and the array or pointer that it counts.
  NodeId object = cx.node(access.member).a;
  const Field *counted = field;
  // `field` is another member of a struct with a flexible array: its offset in the struct, and the size of that.
  std::optional<uint64_t> offset;
  uint64_t size = 0;
  if (!access.is_loaded && !(field->type->isArray() && !isComplete(field->type))) {
    // The struct is the one that `field` is written in.
    offset = field->bit_offset / 8;
    for (Node n = cx.node(object);
         n.is(NodeKind::Member) && (as<Field>(n.decl)->is_anonymous || !n.type->record->name); n = cx.node(object)) {
      *offset += as<Field>(n.decl)->bit_offset / 8;
      object = n.a;
    }
    const Record &r = *cx.typeOf(object)->record;
    SmallVector<const Field *> path;
    if (!findFlexibleArray(r, path))
      return NodeId::None;
    size = r.size;
    counted = path.back();
    path.pop_back();
    while (!path.empty() && path.back()->is_anonymous)
      path.pop_back();
    for (const Field *f : path)
      object = u.nodes.member(cx, object, f, loc);
  } else {
    while (cx.node(object).is(NodeKind::Member) && as<Field>(cx.node(object).decl)->is_anonymous)
      object = cx.node(object).a;
  }
  // clang refuses a use where the size of the elements is not known.
  if (!counted->counted_by || (!counted->type.element()->isVoid() && !isComplete(counted->type.element())))
    return NodeId::None;
  SmallVector<const Field *> path;
  // clang does not load a count that is a bit-field either.
  if (!findMember(*cx.typeOf(object)->record, counted->counted_by, path) || path.back()->is_bit_field ||
      !path.back()->type->isInteger())
    return NodeId::None;
  const QualType size_type = u.types.get(TypeKind::ULong), type = u.types.get(TypeKind::Long);
  if (mode == 3)
    return u.nodes.constant(cx, 0, size_type, loc);

  NodeId count = object;
  for (const Field *f : path)
    count = u.nodes.member(cx, count, f, loc);
  count = u.nodes.cast(cx, u.nodes.rvalue(cx, count), type);
  auto number = [&](uint64_t n) { return u.nodes.constant(cx, n, type, loc); };
  auto combine = [&](NodeKind op, NodeId a, NodeId b) { return u.nodes.arithmetic(cx, op, a, b, type, loc); };
  auto choose = [&](NodeKind op, NodeId a, NodeId if_true, NodeId if_false) {
    return u.nodes.conditional(cx, u.nodes.binary(cx, op, a, number(0), loc), if_true, if_false, loc);
  };
  // void has size 1.
  auto element_size = [](QualType t) { return t.element()->isVoid() ? 1 : sizeOf(t.element()); };
  if (counted->counted_by_or_null) {
    const NodeId value = u.nodes.rvalue(cx, u.nodes.member(cx, object, counted, loc));
    count = u.nodes.conditional(cx, value, count, number(0), loc);
  }
  NodeId result = combine(NodeKind::Mul, count, number(element_size(counted->type)));
  NodeId index = NodeId::None;
  if (access.index != NodeId::None) {
    index = u.nodes.cast(cx, access.index, type);
    const uint64_t step = access.indexed->isPointer() ? element_size(access.indexed) : element_size(field->type);
    const NodeId bytes = combine(NodeKind::Mul, index, number(step));
    result = combine(NodeKind::Sub, result, bytes);
  }
  if (offset)
    result = combine(NodeKind::Add, result, number(size - *offset));
  // A negative count or an index out of range leaves nothing.
  result = choose(NodeKind::Less, result, number(0), result);
  if (index != NodeId::None)
    result = choose(NodeKind::Less, index, number(0), result);
  return u.nodes.cast(cx, result, size_type);
}

NodeId Builtins::knownObjectSize(const Cx &cx, NodeId pointer, unsigned mode, bool is_dynamic, SourceLoc loc) {
  bool ignores_object = false;
  const NodeId counted = is_dynamic && isPure(cx.body(), pointer)
                             ? countedSize(cx, pointer, mode, ignores_object, loc)
                             : NodeId::None;
  if (ignores_object)
    return counted;
  if (const std::optional<uint64_t> size = objectSize(cx.body(), pointer, mode, u.options.strict_flex_arrays))
    return u.nodes.constant(cx, *size, u.types.get(TypeKind::ULong), loc);
  return counted;
}

NodeId Builtins::passedObjectSize(const Cx &cx, NodeId pointer, unsigned mode, bool is_dynamic, SourceLoc loc) {
  const QualType type = u.types.get(TypeKind::ULong);
  if (Variable *v = sizeParameter(cx, pointer, mode))
    return u.nodes.rvalue(cx, u.nodes.reference(cx, v, loc));
  if (const NodeId size = knownObjectSize(cx, pointer, mode, is_dynamic, loc); size != NodeId::None)
    return size;
  if (mode == 3 || !cx.function())
    return u.nodes.constant(cx, mode & 2 ? 0 : ~Int(0), type, loc);
  const NodeId value = u.nodes.opaque(cx, cx.typeOf(pointer), loc);
  cx.node(value).a = pointer;
  const NodeId args[] = {value, u.nodes.constant(cx, mode, u.types.intType(), loc)};
  return builtinNode(cx, is_dynamic ? Builtin::dynamic_object_size : Builtin::object_size, type, args, loc);
}

bool Builtins::addObjectSizes(const Cx &cx, const Fn &f, SmallVector<NodeId> &args, size_t begin, SourceLoc loc) {
  const unsigned num_sizes = f.numSizes();
  if (!num_sizes)
    return true;
  const std::span<ParamTree *const> params = f.tree->type->function->params;
  for (const ParamTree *size : params.last(num_sizes)) {
    unsigned mode;
    if (!sizeMode(u, f, *size->sized, mode))
      return false;
    const size_t i = std::ranges::find(params, size->sized) - params.begin();
    const bool is_dynamic = plainAttribute(sizeAttribute(*size->sized)->name->name) == "pass_dynamic_object_size";
    args.push_back(passedObjectSize(cx, args[begin + i], mode, is_dynamic, loc));
  }
  return true;
}

Variable *Builtins::sizeParameter(const Cx &cx, NodeId pointer, unsigned mode) {
  const Fn *f = as<Fn>(cx.function());
  if (!f || !f->numSizes())
    return nullptr;
  while (cx.node(pointer).is(NodeKind::Cast) || cx.node(pointer).is(NodeKind::Load))
    pointer = cx.node(pointer).a;
  const Node &n = cx.node(pointer);
  const auto v = n.is(NodeKind::DeclRef) ? std::ranges::find(f->params, n.decl) : f->params.end();
  if (v == f->params.end() || !(*v)->type.isConst())
    return nullptr;
  const std::span<ParamTree *const> params = f->tree->type->function->params;
  for (size_t i = params.size() - f->numSizes(); i != params.size(); ++i)
    if (unsigned own; params[i]->sized == params[v - f->params.begin()] && sizeMode(u, *f, *params[i]->sized, own))
      return own == mode ? f->params[i] : nullptr;
  return nullptr;
}

static bool placeOf(const Body &body, NodeId id, Place &p) {
  const Node &n = body[id];
  switch (n.kind) {
  case NodeKind::DeclRef:
  case NodeKind::String:
  case NodeKind::CompoundLiteral:
    if (n.type->isFunction() || !isComplete(n.type) || isVariable(n.type))
      return false;
    p.size = sizeOf(n.type);
    if (n.is(NodeKind::DeclRef) && n.decl->kind == DeclKind::Variable)
      p.size = std::max(*p.size, as<Variable>(n.decl)->flexible_end());
    return true;
  case NodeKind::Member: {
    const auto *f = as<Field>(n.decl);
    if (!placeOf(body, n.a, p))
      p = {};
    const Record &r = *body[n.a].type->record;
    p.enter(n.type, f->offset, r.is_union || f == r.fields.back(), /*is_array=*/false, r.size);
    return true;
  }
  case NodeKind::ToBase: {
    const BaseClass &b = body[n.a].type->record->bases[uint32_t(n.b)];
    if (b.is_virtual || !placeOf(body, n.a, p))
      return false;
    p.enter(n.type, b.offset, /*is_last_part=*/false, /*is_array=*/false, 0);
    return true;
  }
  case NodeKind::Deref:
    return pointsTo(body, n.a, p);
  default:
    return false;
  }
}

static bool pointsTo(const Body &body, NodeId id, Place &p) {
  const Node &n = body[id];
  switch (n.kind) {
  case NodeKind::Cast:
    p.is_cast |= !n.type.element()->isVoid();
    return body[n.a].type->isPointer() && pointsTo(body, n.a, p);
  case NodeKind::PointerAdd:
    if (!pointsTo(body, n.a, p) || !body[n.b].is(NodeKind::IntConst) || !isComplete(n.type.element()))
      return false;
    p.offset += __int128(body[n.b].int_value) * sizeOf(n.type.element());
    return true;
  case NodeKind::AddressOf:
    return placeOf(body, n.a, p);
  case NodeKind::Decay: {
    const QualType type = body[n.a].type;
    if (!type->isArray() || !placeOf(body, n.a, p))
      return false;
    p.enter(type, 0, true, /*is_array=*/true, isComplete(type) ? sizeOf(type) : 0);
    return true;
  }
  default:
    return false;
  }
}

// The bytes from what `id` points to to the end of the object, or for odd modes of the array or member; or None. Modes
// from 2 on ask for a lower bound.
static std::optional<uint64_t> objectSize(const Body &body, NodeId id, unsigned mode, unsigned strict_flex_arrays) {
  while (body[id].is(NodeKind::Cast) && body[body[id].a].type->isPointer())
    id = body[id].a;
  Place p;
  if (!pointsTo(body, id, p))
    return std::nullopt;
  if (p.offset < 0)
    return 0;
  std::optional<__int128> end = p.end;
  if (!(mode & 1) || p.is_cast || !end) {
    if (!p.size || (mode == 3 && p.is_cast))
      return std::nullopt;
    end = *p.size;
  } else if (mode == 1 && !p.size && p.is_in_array && p.is_last &&
             (!strict_flex_arrays || p.count + strict_flex_arrays < 3)) {
    // GNU: an array at the end can go on behind it. -fstrict-flex-arrays=1 allows that for a[1] and a[0], 2 for a[0].
    return std::nullopt;
  }
  return *end > p.offset ? uint64_t(*end - p.offset) : 0;
}

// Null if it is not a string literal: its characters without the 0 at the end.
static const char *literalText(const Body &body, NodeId n, std::string &text) {
  while (body[n].is(NodeKind::Cast))
    n = body[n].a;
  if (!body[n].is(NodeKind::Decay) || !body[body[n].a].is(NodeKind::String))
    return nullptr;
  const StringLiteral &s = body.strings[uint32_t(body[body[n].a].a)];
  if (s.char_size != 1)
    return nullptr;
  text = std::string(reinterpret_cast<const char *>(s.bytes.data()), s.bytes.size());
  return text.c_str();
}

NodeId Builtins::foldBuiltin(const Cx &cx, Builtin id, std::span<const NodeId> args, QualType type, SourceLoc loc) {
  std::string text;
  switch (id) {
  case Builtin::huge_val:
  case Builtin::huge_valf:
  case Builtin::huge_vall:
  case Builtin::inf:
  case Builtin::inff:
  case Builtin::infl:
    return u.nodes.floatConstant(cx, SoftFloat(formatOf(type)).infinity(), type, loc);
  case Builtin::nan:
  case Builtin::nanf:
  case Builtin::nanl:
  case Builtin::nans:
  case Builtin::nansf:
  case Builtin::nansl:
  case Builtin::nansf128:
    if (!literalText(cx.body(), args[0], text))
      return NodeId::None;
    return u.nodes.floatConstant(
        cx,
        SoftFloat(formatOf(type))
            .nan(strtoull(text.c_str(), nullptr, 0), id >= Builtin::nans && id <= Builtin::nansf128),
        type, loc);
  case Builtin::strlen: {
    if (literalText(cx.body(), args[0], text))
      return u.nodes.constant(cx, strlen(text.c_str()), type, loc);
    // In C, a call that can be evaluated is an integer constant expression, as in clang, which reads no signed char
    // or unsigned char here.
    NodeId s = args[0];
    while (cx.node(s).is(NodeKind::Cast) && cx.typeOf(cx.node(s).a)->isPointer())
      s = cx.node(s).a;
    ConstantValue length;
    if (u.options.lang.isCXX() || cx.typeOf(s).element().unqualified() != u.types.charType() ||
        !u.constants.foldConst(cx, builtinNode(cx, id, type, args, loc), length) || length.kind != ConstantValue::Int ||
        length.isBase())
      return NodeId::None;
    return u.nodes.constant(cx, length.bits, type, loc);
  }
  case Builtin::LINE:
    return u.nodes.constant(cx, u.diags.sources.presumed(cx.default_loc ? cx.default_loc : loc).line, type, loc);
  case Builtin::COLUMN:
    return u.nodes.constant(cx, u.diags.sources.presumed(cx.default_loc ? cx.default_loc : loc).column, type, loc);
  default:
    break;
  }
  std::vector<ConstantValue> values;
  std::vector<QualType> arg_types;
  for (NodeId a : args) {
    const Node &n = cx.node(a);
    if (!n.is(NodeKind::IntConst) && !n.is(NodeKind::FloatConst))
      return NodeId::None;
    values.push_back(
        {.kind = n.is(NodeKind::IntConst) ? ConstantValue::Int : ConstantValue::Float, .bits = n.int_value});
    arg_types.push_back(n.type);
  }
  ConstantValue v;
  return foldCall(id, values, arg_types, type, v) ? u.constants.constantNode(cx, v, type, loc) : NodeId::None;
}

bool Builtins::readImmediate(const Cx &cx, NodeId &a, std::string_view name, int64_t max, SourceLoc loc) {
  __int128 value;
  if (!u.constants.foldedInteger(cx, a, value))
    return cx.failTo(loc, "argument to '" + std::string(name) + "' must be a constant integer");
  if (max && (value < 0 || value > max))
    return cx.failTo(loc, "argument value " + std::to_string(int64_t(value)) + " is outside the valid range [0, " +
                              std::to_string(max) + "]");
  a = u.nodes.constant(cx, value, cx.typeOf(a), loc);
  return true;
}

NodeId Builtins::classifyBuiltin(const Cx &cx, Builtin id, SmallVector<NodeId> &args, SourceLoc loc) {
  QualType int_type = u.types.intType();
  auto need = [&](size_t n) {
    if (args.size() != n)
      return cx.failTo(loc, "wrong number of arguments of a builtin function");
    return readAll(cx, u.nodes, args);
  };
  auto test = [&](unsigned classes) {
    if (!need(1))
      return Bad;
    QualType type = cx.typeOf(args[0]);
    // Only finite() of the library has a parameter that an integer is converted to.
    if (type->isInteger() && id == Builtin::finite)
      args[0] = u.nodes.cast(cx, args[0], u.types.get(TypeKind::Double)), type = cx.typeOf(args[0]);
    if (!type->isFloat())
      return cx.fail(loc, "floating point classification requires an argument of floating point type");
    if (cx.node(args[0]).is(NodeKind::FloatConst))
      return u.nodes.constant(cx, (classOf(formatOf(type), cx.node(args[0]).int_value) & classes) != 0, int_type, loc);
    NodeId list[] = {args[0], u.nodes.constant(cx, classes, int_type, loc)};
    return builtinNode(cx, Builtin::IsFPClass, int_type, list, loc);
  };
  auto compare = [&](NodeKind op) {
    if (!need(2))
      return Bad;
    // int also in C++.
    const NodeId n = u.nodes.comparison(cx, op, args[0], args[1], loc);
    if (n != Bad && cx.node(n).kind >= NodeKind::Less && cx.node(n).kind <= NodeKind::NotEqual)
      cx.node(n).extra = 1;
    return n == Bad ? Bad : u.nodes.cast(cx, n, int_type);
  };
  switch (id) {
  case Builtin::isnan:
    return test(AnyNaN);
  case Builtin::isinf:
    return test(AnyInfinity);
  case Builtin::isfinite:
  case Builtin::finite:
    return test(AnyNormal | AnySubnormal | AnyZero);
  case Builtin::isnormal:
    return test(AnyNormal);
  case Builtin::issubnormal:
    return test(AnySubnormal);
  case Builtin::iszero:
    return test(AnyZero);
  case Builtin::issignaling:
    return test(SignalingNaN);
  case Builtin::isfpclass: {
    if (!need(2) || !readImmediate(cx, args[1], "__builtin_isfpclass", 0x3ff, loc))
      return Bad;
    const unsigned classes = cx.node(args[1]).int_value;
    args.pop_back();
    if (cx.typeOf(args[0])->isVector())
      return cx.unsupported(loc, "__builtin_isfpclass of a vector");
    return test(classes);
  }
  case Builtin::isgreater:
    return compare(NodeKind::Greater);
  case Builtin::isgreaterequal:
    return compare(NodeKind::GreaterEqual);
  case Builtin::isless:
    return compare(NodeKind::Less);
  case Builtin::islessequal:
    return compare(NodeKind::LessEqual);
  case Builtin::iseqsig:
    return compare(NodeKind::Equal);
  case Builtin::islessgreater:
  case Builtin::isunordered: {
    if (!need(2))
      return Bad;
    if (!u.nodes.usualArithmetic(cx, args[0], args[1]))
      return Bad;
    if (!cx.typeOf(args[0])->isFloat())
      return cx.fail(loc, "comparison requires floating point arguments");
    if (cx.node(args[0]).is(NodeKind::FloatConst) && cx.node(args[1]).is(NodeKind::FloatConst)) {
      int order =
          SoftFloat(formatOf(cx.typeOf(args[0]))).compare(cx.node(args[0]).int_value, cx.node(args[1]).int_value);
      return u.nodes.constant(cx, id == Builtin::isunordered ? order == 2 : order == 1 || order == -1, int_type, loc);
    }
    return builtinNode(cx, id, int_type, args, loc);
  }
  case Builtin::signbit:
  case Builtin::signbitf:
  case Builtin::signbitl:
  case Builtin::isinf_sign:
    if (!need(1))
      return Bad;
    if (cx.typeOf(args[0])->isInteger() && (id == Builtin::signbitf || id == Builtin::signbitl))
      args[0] = u.nodes.cast(cx, args[0], u.types.get(TypeKind::Double));
    if (!cx.typeOf(args[0])->isFloat())
      return cx.fail(loc, "floating point classification requires an argument of floating point type");
    if (const Node &n = cx.node(args[0]); n.is(NodeKind::FloatConst)) {
      SoftFloat f(formatOf(n.type));
      bool is_negative = f.isNegative(n.int_value);
      return u.nodes.constant(cx,
                              id != Builtin::isinf_sign    ? is_negative
                              : !f.isInfinite(n.int_value) ? 0
                              : is_negative                ? -1
                                                           : 1,
                              int_type, loc);
    }
    return builtinNode(cx, id == Builtin::isinf_sign ? id : Builtin::signbit, int_type, args, loc);
  case Builtin::fpclassify: {
    if (!need(6))
      return Bad;
    for (size_t i = 0; i != 5; ++i)
      args[i] = u.nodes.convert(cx, args[i], int_type, "passing to a parameter of type");
    if (isAnyBad(args))
      return Bad;
    if (!cx.typeOf(args[5])->isFloat())
      return cx.fail(loc, "floating point classification requires an argument of floating point type");
    if (const Node &n = cx.node(args[5]); n.is(NodeKind::FloatConst)) {
      unsigned c = classOf(formatOf(n.type), n.int_value);
      return args[c & AnyNaN ? 0 : c & AnyInfinity ? 1 : c & AnyNormal ? 2 : c & AnySubnormal ? 3 : 4];
    }
    return builtinNode(cx, id, int_type, args, loc);
  }
  default:
    return NodeId::None;
  }
}

NodeId Builtins::overflowBuiltin(const Cx &cx, Builtin id, SmallVector<NodeId> &args, SourceLoc loc) {
  Builtin op = id == Builtin::add_overflow      ? Builtin::AddWithOverflow
               : id == Builtin::sub_overflow    ? Builtin::SubWithOverflow
               : id == Builtin::mul_overflow    ? Builtin::MulWithOverflow
               : id <= Builtin::uaddll_overflow ? Builtin::AddWithOverflow
               : id <= Builtin::usubll_overflow ? Builtin::SubWithOverflow
                                                : Builtin::MulWithOverflow;
  if (args.size() != 3)
    return cx.fail(loc, "wrong number of arguments of a builtin function");
  if (!readAll(cx, u.nodes, args))
    return Bad;
  QualType pointer = cx.typeOf(args[2]);
  if (!cx.typeOf(args[0])->isInteger() || !cx.typeOf(args[1])->isInteger() || !pointer->isPointer() ||
      !pointer.element()->isInteger() || pointer.element().isConst())
    return cx.fail(loc, "invalid operands of an arithmetic builtin with overflow");
  return builtinNode(cx, op, u.types.get(TypeKind::Bool), args, loc);
}

NodeId Builtins::shuffleVector(const Cx &cx, SmallVector<NodeId> &args, SourceLoc loc) {
  if (isAnyBad(args))
    return Bad;
  if (args.size() < 3 || !cx.typeOf(args[0])->isVector() ||
      cx.typeOf(args[0])->canonical != cx.typeOf(args[1])->canonical)
    return cx.unsupported(loc, "this form of __builtin_shufflevector");
  args[0] = u.nodes.rvalue(cx, args[0]), args[1] = u.nodes.rvalue(cx, args[1]);
  if (anyBad(args[0], args[1]))
    return Bad;
  uint64_t count = cx.typeOf(args[0])->count;
  for (size_t i = 2; i != args.size(); ++i) {
    args[i] = u.nodes.rvalue(cx, args[i]);
    if (args[i] == Bad)
      return Bad;
    if (!u.nodes.isIntConst(cx, args[i]) || (__int128)cx.node(args[i]).int_value >= (__int128)(2 * count) ||
        (__int128)cx.node(args[i]).int_value < -1)
      return cx.fail(loc, "index for __builtin_shufflevector is not a constant in range");
  }
  return builtinNode(cx, Builtin::ShuffleVector,
                     u.types.vectorOf(cx.typeOf(args[0]).element(), args.size() - 2, cx.typeOf(args[0])->is_ext), args,
                     loc);
}

// A string that says where the call is.
NodeId Builtins::placeText(const Cx &cx, Builtin id, SourceLoc loc) {
  std::string text(id == Builtin::FUNCTION ? cx.function() ? plainName(*cx.function()) : ""
                                           : u.diags.sources.presumed(cx.default_loc ? cx.default_loc : loc).file);
  if (id == Builtin::FILE_NAME)
    text = text.substr(text.rfind('/') + 1);
  if (id != Builtin::FUNCTION)
    text = remapPath(u.diags.sources.macro_prefixes, text);
  return u.nodes.stringNode(cx, {reinterpret_cast<const uint8_t *>(text.c_str()), text.size() + 1},
                            u.types.charType().with(QualType::Const), loc);
}

// The address of a constant std::source_location::__impl: file, function, line, column.
NodeId Builtins::sourceLocation(const Cx &cx, SourceLoc loc) {
  Decl *d = u.lookup.inStd("source_location");
  if (d && d->kind == DeclKind::Record) {
    Class &outer = as<Class>(*d);
    Lookup::Found found;
    u.decls.complete(outer);
    u.lookup.ownMembers(outer, u.lookup.special("__impl"), found);
    d = found.empty() ? nullptr : found[0];
  }
  if (!d || d->kind != DeclKind::Record || !u.nodes.tryComplete(d->type) || as<Record>(d)->fields.size() != 4)
    return cx.fail(loc, "'std::source_location::__impl' was not found; it must be defined before "
                        "'__builtin_source_location' is called");
  const QualType type = d->type.with(QualType::Const);
  const std::span<Field *const> fields = as<Record>(d)->fields;
  if (cx.is_unevaluated)
    return u.nodes.constant(cx, 0, u.types.pointerTo(type), loc);
  const PresumedLoc place = u.diags.sources.presumed(cx.default_loc ? cx.default_loc : loc);
  const std::string name = cx.function() ? prettyFunction(*cx.function()) : "";
  BodyState globals{u.unit.globals};
  Cx outside = cx;
  outside.state = &globals;
  const NodeId name_node =
      u.nodes.stringNode(outside, {reinterpret_cast<const uint8_t *>(name.c_str()), name.size() + 1},
                         u.types.charType().with(QualType::Const), loc);
  const NodeId values[] = {u.nodes.rvalue(outside, placeText(outside, Builtin::FILE, loc)),
                           u.nodes.rvalue(outside, name_node),
                           u.nodes.constant(outside, place.line, u.types.get(TypeKind::UInt), loc),
                           u.nodes.constant(outside, place.column, u.types.get(TypeKind::UInt), loc)};
  const uint32_t first = u.unit.globals.inits.extend(4);
  for (uint32_t i = 0; i != 4; ++i)
    u.unit.globals.inits[first + i] = {fields[i]->offset, values[i], nullptr};
  Var *v = u.init.createLocal(outside, type, nullptr, loc);
  v->is_local = false, v->is_defined = v->is_temporary = v->is_extended = v->is_constexpr = true;
  v->init = u.nodes.add(outside, NodeKind::InitList, type.unqualified(), loc, NodeId::None, NodeId(first), NodeId(4));
  v->body = &u.unit.globals;
  return u.nodes.add(cx, NodeKind::AddressOf, u.types.pointerTo(type), loc, u.nodes.reference(cx, v, loc));
}

// CFSTR of macOS, the address of a constant CFString: its class, flags, characters and length, a word each.
// The UTF-16 units of `text`, up to the first byte that is not UTF-8, and a zero.
static SmallVector<uint16_t> unitsOf(std::string_view text) {
  SmallVector<uint16_t> units;
  while (!text.empty()) {
    const uint8_t first = text[0];
    const unsigned size = first < 0x80 ? 1 : std::countl_one(first);
    if ((first >= 0x80 && size < 2) || size > 4 || size > text.size())
      break;
    uint32_t c = size == 1 ? first : first & (0x7f >> size);
    bool is_valid = true;
    for (unsigned i = 1; i != size; ++i)
      is_valid &= (text[i] & 0xc0) == 0x80, c = c << 6 | (text[i] & 63);
    static constexpr uint32_t least[] = {0, 0x80, 0x800, 0x10000};
    if (!is_valid || c < least[size - 1] || c > 0x10ffff || (c >= 0xd800 && c < 0xe000))
      break;
    if (c >= 0x10000)
      units.push_back(0xd7c0 + (c >> 10)), c = 0xdc00 | (c & 0x3ff);
    units.push_back(c);
    text.remove_prefix(size);
  }
  units.push_back(0);
  return units;
}

NodeId Builtins::constantCFString(const Cx &cx, NodeId literal, SourceLoc loc) {
  std::string text;
  if (!literalText(cx.body(), literal, text))
    return cx.fail(loc, "CFString literal is not a string constant");
  text.pop_back();
  if (!u.options.target.isMacOS())
    return cx.unsupported(loc, "a CFString that is not for macOS");
  const QualType word = u.types.pointerTo(u.types.voidType().with(QualType::Const));
  if (cx.is_unevaluated)
    return u.nodes.constant(cx, 0, word, loc);
  BodyState globals{u.unit.globals};
  Cx outside = cx;
  outside.state = &globals;
  auto constant = [&](QualType type, std::string_view section, NodeId init) {
    Var *const v = u.init.createLocal(outside, type, nullptr, loc);
    v->is_local = false, v->is_defined = v->is_temporary = v->is_extended = true;
    v->attrs.ownRare(u.arena).section = section;
    v->init = init, v->body = &u.unit.globals;
    return v;
  };
  Var *const cls = u.create<Var>(DeclKind::Variable, loc, &u.identifiers.get("__CFConstantStringClassReference"), word);
  cls->typed = cls->initialized = State::Known, cls->linkage = Linkage::External, cls->is_extern_c = true;
  const bool is_wide = std::ranges::any_of(text, [](char c) { return c <= 0; });
  size_t length = text.size();
  NodeId characters;
  if (is_wide) {
    const SmallVector<uint16_t> units = unitsOf(text);
    length = units.size() - 1;
    const NodeId string =
        u.nodes.stringNode(outside, {reinterpret_cast<const uint8_t *>(units.data()), 2 * units.size()},
                           u.types.get(TypeKind::UShort).with(QualType::Const), loc);
    characters = u.nodes.reference(outside, constant(outside.typeOf(string), "__TEXT,__ustring", string), loc);
  } else {
    characters = u.nodes.stringNode(outside, {reinterpret_cast<const uint8_t *>(text.c_str()), length + 1},
                                    u.types.charType().with(QualType::Const), loc);
  }
  const NodeId values[] = {u.nodes.add(outside, NodeKind::AddressOf, word, loc, u.nodes.reference(outside, cls, loc)),
                           u.nodes.constant(outside, is_wide ? 0x7d0 : 0x7c8, word, loc),
                           u.nodes.rvalue(outside, characters), u.nodes.constant(outside, length, word, loc)};
  const uint32_t first = u.unit.globals.inits.extend(4);
  for (uint32_t i = 0; i != 4; ++i)
    u.unit.globals.inits[first + i] = {i * sizeOf(word), values[i], nullptr};
  const QualType type = u.types.arrayOf(word, 4);
  Var *const v = constant(type, "__DATA,__cfstring",
                          u.nodes.add(outside, NodeKind::InitList, type, loc, NodeId::None, NodeId(first), NodeId(4)));
  return u.nodes.add(cx, NodeKind::AddressOf, word, loc, u.nodes.reference(cx, v, loc));
}

NodeId Builtins::vaListAddress(const Cx &cx, NodeId list, SourceLoc loc) {
  if (list == Bad)
    return Bad;
  if (!u.va_list_type->isArray())
    return cx.node(list).isLValue() && cx.typeOf(list)->canonical == u.va_list_type->canonical
               ? u.nodes.addressOf(cx, list, loc)
               : NodeId::None;
  list = u.nodes.rvalue(cx, list);
  if (list == Bad)
    return Bad;
  const Type *type = cx.typeOf(list)->canonical;
  return type == u.types.pointerTo(u.va_list_type.element())->canonical ||
                 type == u.types.pointerTo(u.va_list_type.element().with(QualType::Const))->canonical
             ? list
             : NodeId::None;
}

bool Builtins::isKnown(const Cx &cx, const Function &f) {
  // glibc's headers have inline definitions of memcpy and others that check sizes and call __memcpy_chk.
  if (f.is_defined && f.attrs.always_inline && u.emission.isInlineOnly(f) && cx.function() != &f)
    return false;
  return f.builtin && (f.attrs.rare->asm_name.empty() || Builtin(f.builtin) == Builtin::strlen);
}

// std::invoke.
NodeId Builtins::invoke(const Cx &cx, std::span<const NodeId> args, SourceLoc loc) {
  // &A::f is a name until something needs its type.
  const NodeId callee = args.empty() ? NodeId::None : u.operators.resolveName(cx, args[0]);
  if (callee == Bad)
    return Bad;
  const QualType type = args.empty() ? QualType() : cx.typeOf(callee);
  const bool is_member = type && type->isMemberPointer();
  const bool is_data = is_member && !type.element()->isFunction();
  if (args.size() < 1 + is_member || (is_data && args.size() > 2))
    return cx.fail(loc, std::string("too ") + (is_data && args.size() > 2 ? "many" : "few") +
                            " arguments to function call, expected " + (is_data ? "" : "at least ") +
                            (is_member ? "2" : "1") + ", have " + std::to_string(args.size()));
  SmallVector<NodeId> rest;
  for (NodeId e : args.subspan(1 + is_member))
    rest.push_back(e);
  if (!is_member)
    return u.operators.callCXX(cx, callee, rest, loc);
  NodeId object = args[1];
  const QualType t = u.types.unqualified(cx.typeOf(object)), owner = type->params[0];
  // Of its own class it can be incomplete.
  const bool is_same = t->canonical == owner->canonical;
  if (!is_same && t->isRecord() && !u.nodes.requireComplete(cx, t, loc))
    return Bad;
  if (!is_same && !(t->isRecord() && u.overloading.isBaseOf(owner, t))) {
    if (t->isRecord() && t->record->instance && t->record->instance->from &&
        t->record->instance->from == targetOf(u.lookup.inStd("reference_wrapper")))
      object = u.operators.callNamed(cx, t, object, "get", {}, loc);
    else
      object = u.operators.unaryCXX(cx, Tok::Star, object, loc);
  }
  const NodeId member = u.operators.binaryOperator(cx, Tok::DotStar, object, callee, loc);
  return member == Bad || is_data ? member : u.operators.callCXX(cx, member, rest, loc);
}

NodeId Builtins::builtinCall(const Cx &cx, uint16_t number, SmallVector<NodeId> &args, SourceLoc loc) {
  if (isAnyBad(args))
    return Bad;
  const Builtin id = Builtin(number);
  const BuiltinInfo &info = builtinInfo(number);
  std::string_view name = info.name;
  QualType int_type = u.types.intType();
  auto need = [&](size_t n) {
    return args.size() == n || cx.failTo(loc, "wrong number of arguments of '" + std::string(name) + "'");
  };
  if (*info.type) {
    QualType type = builtinType(info);
    if (args.size() < type->params.size() || (args.size() > type->params.size() && !type->is_variadic)) {
      // Its declaration has no prototype.
      if (info.is_library)
        return NodeId::None;
      return cx.fail(loc, "wrong number of arguments of '" + std::string(name) + "'");
    }
    QualType result = type.element();
    switch (id) {
    // These become something else than a call.
    case Builtin::memcpy:
    case Builtin::memmove:
    case Builtin::memset:
    case Builtin::memcpy_inline:
    case Builtin::abs:
    case Builtin::labs:
    case Builtin::llabs:
    case Builtin::isdigit:
    case Builtin::ffs:
    case Builtin::ffsl:
    case Builtin::ffsll:
    case Builtin::fabs:
    case Builtin::fabsf:
    case Builtin::fabsl:
    case Builtin::fabsf128:
    case Builtin::copysign:
    case Builtin::copysignf:
    case Builtin::copysignl:
    case Builtin::alloca:
    case Builtin::creal:
    case Builtin::crealf:
    case Builtin::creall:
    case Builtin::cimag:
    case Builtin::cimagf:
    case Builtin::cimagl:
    case Builtin::conj:
    case Builtin::conjf:
    case Builtin::conjl:
      break;
    case Builtin::strlen:
      if (!readAll(cx, u.nodes, args))
        return Bad;
      return foldBuiltin(cx, id, args, result, loc);
    default:
      if (info.is_library)
        return NodeId::None;
      if (name.ends_with("_chk") && id != Builtin::__memcpy_chk && id != Builtin::__memmove_chk &&
          id != Builtin::__memset_chk)
        return NodeId::None;
      break;
    }
    for (size_t i = 0; i != type->params.size(); ++i)
      args[i] = u.nodes.convert(cx, args[i], type->params[i], "passing to a parameter of type");
    for (size_t i = type->params.size(); i < args.size(); ++i)
      args[i] = u.nodes.rvalue(cx, args[i]);
    if (isAnyBad(args))
      return Bad;
    if (NodeId folded = foldBuiltin(cx, id, args, result, loc); folded != NodeId::None)
      return folded;
    if (name.starts_with("__builtin_neon_"))
      return neon(cx, id, args, result, loc);
    if (const std::optional<Immediate> immediate = immediateOf(id);
        immediate && !readImmediate(cx, args[immediate->argument], name, immediate->max, loc))
      return Bad;
    switch (id) {
    case Builtin::expect:
    case Builtin::expect_with_probability:
      if (!cx.node(args[1]).is(NodeKind::IntConst))
        return u.nodes.add(cx, NodeKind::Comma, result, loc, u.nodes.toVoid(cx, args[1]), args[0]);
      break;
    // A hint that only changes the code for a branch or select.
    case Builtin::unpredictable:
      return args[0];
    case Builtin::__atomic_signal_fence:
    case Builtin::__c11_atomic_signal_fence:
      if (!isPure(cx.body(), args[0]))
        return u.nodes.add(cx, NodeKind::Comma, result, loc, u.nodes.toVoid(cx, args[0]),
                           builtinNode(cx, id, result, args, loc));
      break;
    // Here the string is not a literal: the lowering calls nan(), nanf() or nanl().
    case Builtin::nan:
    case Builtin::nanf:
    case Builtin::nanl:
      return builtinNode(cx, id, result, args, loc);
    // Whether to write and the locality are constants: literals for the lowering.
    case Builtin::alloca_with_align: {
      __int128 bits;
      if (args.size() != 2 || args[1] == Bad)
        break;
      if (!u.constants.foldedInteger(cx, args[1], bits))
        return cx.fail(loc, "argument to '__builtin_alloca_with_align' must be a constant integer");
      if (bits < 8 || bits > int64_t(1) << 31 || !std::has_single_bit(uint64_t(bits)))
        return cx.fail(loc, "requested alignment is not a power of 2 between 8 and 2147483648");
      args[1] = u.nodes.constant(cx, bits, u.types.sizeType(), loc);
      break;
    }
    case Builtin::prefetch:
      if (args.size() > 3)
        return cx.fail(loc, "too many arguments to '__builtin_prefetch'");
      for (size_t i = 1; i < args.size(); ++i) {
        args[i] = u.nodes.convert(cx, args[i], int_type, "passing to a parameter of type");
        if (args[i] == Bad || !readImmediate(cx, args[i], "__builtin_prefetch", i == 1 ? 1 : 3, loc))
          return Bad;
      }
      break;
    // Hints: the operands are not evaluated.
    case Builtin::assume:
    case Builtin::assume_dereferenceable:
      return u.nodes.cast(cx, u.nodes.constant(cx, 0, int_type, loc), u.types.voidType());
    case Builtin::object_size:
    case Builtin::dynamic_object_size: {
      if (!u.nodes.isIntConst(cx, args[1]))
        return cx.fail(loc, "the second argument of __builtin_object_size is not constant");
      const unsigned mode = cx.node(args[1]).int_value;
      if (Variable *v = sizeParameter(cx, args[0], mode & 3))
        return u.nodes.rvalue(cx, u.nodes.reference(cx, v, loc));
      const bool is_dynamic = id == Builtin::dynamic_object_size;
      if (const NodeId size = knownObjectSize(cx, args[0], mode & 3, is_dynamic, loc); size != NodeId::None)
        return size;
      // Passes may find it after inlining, but not of which member it is the least size.
      if ((mode & 3) != 3 && isPure(cx.body(), args[0]))
        return builtinNode(cx, id, result, args, loc);
      return u.nodes.constant(cx, mode & 2 ? 0 : ~Int(0), result, loc);
    }
    case Builtin::creal:
    case Builtin::crealf:
    case Builtin::creall:
      return u.nodes.unary(cx, Tok::Real, args[0], loc);
    case Builtin::cimag:
    case Builtin::cimagf:
    case Builtin::cimagl:
      return u.nodes.unary(cx, Tok::Imag, args[0], loc);
    case Builtin::conj:
    case Builtin::conjf:
    case Builtin::conjl:
      return u.nodes.unary(cx, Tok::Tilde, args[0], loc);
    case Builtin::signbitf:
    case Builtin::signbitl:
      return classifyBuiltin(cx, id, args, loc);
    case Builtin::extract_return_addr:
      return args[0];
    case Builtin::__CFStringMakeConstantString:
      return constantCFString(cx, args[0], loc);
    // The strings are for debuggers.
    case Builtin::verbose_trap: {
      bool is_valid = true;
      for (NodeId a : args) {
        const SourceLoc at = cx.node(a).loc;
        const NodeId dollar[] = {a, u.nodes.constant(cx, '$', int_type, at)};
        const NodeId found = builtinNode(cx, Builtin::strchr, cx.typeOf(a), dollar, at);
        ConstantValue v;
        if (!u.constants.foldConst(cx, found, v))
          is_valid = cx.failTo(at, "argument to __builtin_verbose_trap must be a pointer to a constant string");
        else if (v.isBase() || v.object || v.bits)
          is_valid = cx.failTo(at, "argument to __builtin_verbose_trap must not contain $");
      }
      return is_valid ? builtinNode(cx, Builtin::trap, result, {}, loc) : Bad;
    }
    default:
      break;
    }
    if (id >= Builtin::sadd_overflow && id <= Builtin::umulll_overflow)
      return overflowBuiltin(cx, id, args, loc);
    return builtinNode(cx, id, result, args, loc);
  }

  if (name.starts_with("__atomic") || name.starts_with("__sync") || name.starts_with("__c11")) {
    SmallVector<NodeId> unread;
    NodeId r = atomicBuiltin(cx, id, args, unread, loc);
    for (size_t i = unread.size(); r != Bad && i--;)
      if (!isPure(cx.body(), unread[i]))
        r = u.nodes.add(cx, NodeKind::Comma, cx.typeOf(r), loc, u.nodes.toVoid(cx, unread[i]), r);
    return r;
  }
  switch (id) {
  case Builtin::invoke:
    return invoke(cx, args, loc);
  case Builtin::launder: {
    if (!need(1))
      return Bad;
    const NodeId p = u.nodes.rvalue(cx, args[0]);
    if (p != Bad && !cx.typeOf(p)->isPointer())
      return cx.fail(loc, "non-pointer argument to '__builtin_launder' is not allowed");
    return p;
  }
  case Builtin::clear_padding: {
    if (!need(1))
      return Bad;
    const NodeId p = u.nodes.rvalue(cx, args[0]);
    if (p == Bad)
      return Bad;
    if (!cx.typeOf(p)->isPointer())
      return cx.fail(loc, "argument of '__builtin_clear_padding' is no pointer");
    const QualType object = cx.typeOf(p).element();
    if (object.isConst())
      return cx.fail(loc, "read-only variable is not assignable");
    if (!u.nodes.requireComplete(cx, object, loc, "clearing the padding of incomplete type"))
      return Bad;
    // In a variable nothing else can be in the padding at the end.
    const Node *variable = &cx.node(p);
    while (variable->is(NodeKind::Cast))
      variable = &cx.node(variable->a);
    const bool is_variable = variable->is(NodeKind::AddressOf) && cx.node(variable->a).is(NodeKind::DeclRef) &&
                             cx.typeOf(variable->a).unqualified()->canonical == object.unqualified()->canonical;
    const QualType element = elementOf(object);
    if (object->isFunction() || (element->isRecord() && !element->record->is_trivially_copyable && !is_variable))
      return cx.fail(loc, "argument to __builtin_clear_padding must be a pointer to a trivially-copyable type ('" +
                              u.print(cx.typeOf(p)) + "' invalid)");
    if (object->isRecord() && object->record->has_flexible_array)
      return cx.fail(loc, "'" + u.print(object) +
                              "' has flexible array member, which is unsupported by __builtin_clear_padding");
    if (isVariable(object))
      return cx.unsupported(loc, "'__builtin_clear_padding' of a variable array");
    return builtinNode(cx, id, u.types.voidType(), {&p, 1}, loc);
  }
  case Builtin::cpu_is:
  case Builtin::cpu_supports: {
    if (!need(1))
      return Bad;
    if (u.options.target.isAArch64())
      return cx.unsupported(loc, "'" + std::string(name) + "' for AArch64");
    std::string text;
    const NodeId literal = u.nodes.rvalue(cx, args[0]);
    if (literal == Bad)
      return Bad;
    if (!literalText(cx.body(), literal, text))
      return cx.fail(loc, "expression is not a string literal");
    if (id == Builtin::cpu_supports) {
      // No CPU is known to have another feature.
      const std::optional<uint32_t> feature = findCpuFeature(text.c_str());
      if (!feature)
        return u.nodes.constant(cx, 0, int_type, loc);
      const NodeId number = u.nodes.constant(cx, *feature, int_type, loc);
      return builtinNode(cx, id, int_type, {&number, 1}, loc);
    }
    const std::optional<CpuModelField> field = findCpuModel(text.c_str());
    if (!field)
      return cx.fail(loc, "invalid cpu name for builtin");
    const NodeId numbers[] = {u.nodes.constant(cx, field->offset, int_type, loc),
                              u.nodes.constant(cx, field->number, int_type, loc)};
    return builtinNode(cx, id, int_type, numbers, loc);
  }
  case Builtin::FILE:
  case Builtin::FILE_NAME:
  case Builtin::FUNCTION:
    return need(0) ? u.nodes.rvalue(cx, placeText(cx, id, loc)) : Bad;
  case Builtin::source_location:
    return need(0) ? sourceLocation(cx, loc) : Bad;
  case Builtin::constant_p: {
    if (!need(1))
      return Bad;
    NodeId a = u.nodes.rvalue(cx, args[0]);
    ConstantValue v;
    if (a == Bad)
      return Bad;
    auto is_text = [&] { return v.literal != NodeId::None && cx.node(v.literal).is(NodeKind::String) && !v.bits; };
    bool result = cx.typeOf(a)->isScalar() && Evaluator(cx.body()).evaluate(a, v) && (!v.isBase() || is_text());
    if (!result && cx.typeOf(a)->isScalar()) {
      const NodeId call = builtinNode(cx, id, int_type, {&a, 1}, loc);
      // The parameters of a constexpr function may be constants when it is evaluated, and passes find others.
      if (cx.function())
        return call;
      // const int i = 1; int a = __builtin_constant_p(i);
      result = u.constants.foldConst(cx, call, v) && v.bits;
    }
    return u.nodes.constant(cx, result, int_type, loc);
  }
  case Builtin::classify_type: {
    if (!need(1))
      return Bad;
    const NodeId a = u.nodes.rvalue(cx, args[0]);
    if (a == Bad)
      return Bad;
    QualType type = cx.typeOf(a);
    return u.nodes.constant(cx,
                            type->isVoid()                             ? 0
                            : type->isEnum() && u.options.lang.isCXX() ? 3
                            : type->kind == TypeKind::Bool             ? 4
                            : type->kind == TypeKind::NullPtr          ? -1
                            : type->isBitInt()                         ? 18
                            : type->isVector()                         ? 19
                            : type->isInteger()                        ? 1
                            : type->isPointerLike()                    ? 5
                            : type->isMemberPointer()                  ? (type.element()->isFunction() ? 12 : 7)
                            : type->isFloat()                          ? 8
                            : type->isComplex()                        ? 9
                            : type->isRecord()                         ? 12 + type->record->is_union
                                                                       : -1,
                            int_type, loc);
  }
  case Builtin::va_start:
  case Builtin::stdarg_start:
  case Builtin::c23_va_start:
  case Builtin::va_end:
  case Builtin::va_copy: {
    const bool is_start = id != Builtin::va_end && id != Builtin::va_copy;
    if (args.empty() || (id == Builtin::va_copy && args.size() != 2)) {
      need(1);
      return Bad;
    }
    if (is_start && (!cx.function() || !cx.function()->type->is_variadic))
      return cx.fail(loc, "'va_start' used in a function with fixed arguments");
    args.resize(id == Builtin::va_copy ? 2 : 1);
    for (NodeId &a : args) {
      a = vaListAddress(cx, a, loc);
      if (a == Bad)
        return Bad;
      if (a == NodeId::None)
        return cx.fail(loc, "the argument of '" + std::string(name) + "' is not a va_list");
    }
    return builtinNode(cx, is_start ? Builtin::va_start : id, u.types.voidType(), args, loc);
  }
  case Builtin::addressof:
    if (!need(1))
      return Bad;
    return cx.node(args[0]).is(NodeKind::OverloadSet) ? u.operators.unaryCXX(cx, Tok::Amp, args[0], loc)
                                                      : u.nodes.addressOf(cx, args[0], loc);
  case Builtin::assume_aligned:
    if (args.size() != 2 && args.size() != 3)
      return need(2), Bad;
    args[0] = u.nodes.convert(cx, args[0], u.types.pointerTo(u.types.voidType().with(QualType::Const)),
                              "passing to a parameter of type");
    return u.nodes.cast(cx, args[0], u.types.pointerTo(u.types.voidType()));
  case Builtin::add_overflow:
  case Builtin::sub_overflow:
  case Builtin::mul_overflow:
    return overflowBuiltin(cx, id, args, loc);
  case Builtin::complex: {
    if (!need(2))
      return Bad;
    args[0] = u.nodes.rvalue(cx, args[0]), args[1] = u.nodes.rvalue(cx, args[1]);
    if (anyBad(args[0], args[1]))
      return Bad;
    if (cx.typeOf(args[0])->canonical != cx.typeOf(args[1])->canonical || !cx.typeOf(args[0])->isFloat())
      return cx.fail(loc, "invalid operands of __builtin_complex");
    return u.nodes.add(cx, NodeKind::MakeComplex, u.types.complexOf(cx.typeOf(args[0])), loc, args[0], args[1]);
  }
  case Builtin::nontemporal_load:
    // The hint has no meaning beside speed.
    return need(1) ? u.nodes.rvalue(cx, u.nodes.dereference(cx, u.nodes.rvalue(cx, args[0]), loc)) : Bad;
  case Builtin::nontemporal_store:
    if (!need(2))
      return Bad;
    return u.nodes.toVoid(cx, u.nodes.assign(cx, u.nodes.dereference(cx, u.nodes.rvalue(cx, args[1]), loc),
                                             u.nodes.rvalue(cx, args[0]), loc));
  case Builtin::elementwise_abs:
  case Builtin::elementwise_max:
  case Builtin::elementwise_min:
  case Builtin::elementwise_add_sat:
  case Builtin::elementwise_sub_sat:
  case Builtin::elementwise_sqrt:
  case Builtin::elementwise_fma: {
    if (!need(id == Builtin::elementwise_abs || id == Builtin::elementwise_sqrt ? 1
              : id == Builtin::elementwise_fma                                  ? 3
                                                                                : 2))
      return Bad;
    if (!readAll(cx, u.nodes, args))
      return Bad;
    const QualType type = cx.typeOf(args[0]).unqualified(), element = type->isVector() ? type.element() : type;
    const bool is_valid = id == Builtin::elementwise_sqrt || id == Builtin::elementwise_fma ? element->isFloat()
                          : id == Builtin::elementwise_add_sat || id == Builtin::elementwise_sub_sat
                              ? element->isInteger()
                              : element->isInteger() || element->isFloat();
    if (!is_valid || std::ranges::any_of(args, [&](NodeId a) { return cx.typeOf(a)->canonical != type->canonical; }))
      return cx.fail(loc, "invalid operands of an elementwise builtin");
    return builtinNode(cx, id, type, args, loc);
  }
  case Builtin::reduce_add:
  case Builtin::reduce_mul:
  case Builtin::reduce_and:
  case Builtin::reduce_or:
  case Builtin::reduce_xor: {
    if (!need(1))
      return Bad;
    if (!readAll(cx, u.nodes, args))
      return Bad;
    const QualType type = cx.typeOf(args[0]);
    if (!type->isVector() || !type.element()->isInteger())
      return cx.fail(loc, "invalid operand of a reduction");
    return builtinNode(cx, id, type.element(), args, loc);
  }
  case Builtin::shufflevector:
    return shuffleVector(cx, args, loc);
  case Builtin::__builtin_ia32_lzcnt_u16:
  case Builtin::__builtin_ia32_lzcnt_u32:
  case Builtin::__builtin_ia32_lzcnt_u64:
  case Builtin::__builtin_ia32_tzcnt_u16:
  case Builtin::__builtin_ia32_tzcnt_u32:
  case Builtin::__builtin_ia32_tzcnt_u64: {
    if (!need(1))
      return Bad;
    const unsigned width = name.ends_with("16") ? 16 : name.ends_with("32") ? 32 : 64;
    const QualType type = u.types.integer(width / 8, false);
    NodeId count[] = {u.nodes.convert(cx, u.nodes.rvalue(cx, args[0]), type, "passing to a parameter of type"),
                      u.nodes.constant(cx, width, int_type, loc)};
    return u.nodes.cast(
        cx, builtinNode(cx, name.find("lzcnt") != name.npos ? Builtin::clzg : Builtin::ctzg, int_type, count, loc),
        type);
  }
  case Builtin::bswapg:
  case Builtin::bitreverseg: {
    if (!need(1) || !readAll(cx, u.nodes, args))
      return Bad;
    const QualType type = cx.typeOf(args[0]);
    if (!type->isInteger())
      return cx.fail(loc, "1st argument must be a scalar integer type (was '" + u.print(type) + "')");
    const uint64_t size = sizeOf(type);
    if (size == 16 || type->isBitInt())
      return cx.unsupported(loc, "'" + std::string(name) + "' of '" + u.print(type) + "'");
    const bool swaps = id == Builtin::bswapg;
    if (type->isBool() || (swaps && size == 1))
      return args[0];
    const Builtin sized = size == 1   ? Builtin::bitreverse8
                          : size == 2 ? (swaps ? Builtin::bswap16 : Builtin::bitreverse16)
                          : size == 4 ? (swaps ? Builtin::bswap32 : Builtin::bitreverse32)
                                      : (swaps ? Builtin::bswap64 : Builtin::bitreverse64);
    args[0] = u.nodes.cast(cx, args[0], u.types.integer(size, false));
    return u.nodes.cast(cx, builtinNode(cx, sized, cx.typeOf(args[0]), args, loc), type);
  }
  case Builtin::popcountg:
  case Builtin::clzg:
  case Builtin::ctzg: {
    if (!readAll(cx, u.nodes, args))
      return Bad;
    if (args.size() == 2 && id != Builtin::popcountg)
      args[1] = u.nodes.convert(cx, args[1], int_type, "passing to a parameter of type");
    else if (!need(1))
      return Bad;
    if (isAnyBad(args))
      return Bad;
    if (!cx.typeOf(args[0])->isInteger())
      return cx.unsupported(loc, "this form of '" + std::string(name) + "'");
    if (isSigned(cx.typeOf(args[0])))
      return cx.fail(loc,
                     "1st argument must be a scalar unsigned integer type (was '" + u.print(cx.typeOf(args[0])) + "')");
    if (args.size() == 2)
      return builtinNode(cx, id, int_type, args, loc);
    return builtinNode(cx,
                       id == Builtin::popcountg ? Builtin::popcount
                       : id == Builtin::clzg    ? Builtin::clz
                                                : Builtin::ctz,
                       int_type, args, loc);
  }
  default:
    break;
  }
  if (NodeId r = classifyBuiltin(cx, id, args, loc); r != NodeId::None)
    return r;
  return cx.unsupported(loc, "'" + std::string(name) + "'");
}

//===----------------------------------------------------------------------===//
// Atomic operations
//===----------------------------------------------------------------------===//

NodeId Builtins::atomicBuiltin(const Cx &cx, Builtin id, SmallVector<NodeId> &args, SmallVector<NodeId> &unread,
                               SourceLoc loc) {
  const std::string name = builtinInfo(uint16_t(id)).name;
  QualType int_type = u.types.intType(), bool_type = u.types.get(TypeKind::Bool);
  constexpr int relaxed = 0, sequential = 5, acquire = 2, release = 3;
  auto invalid = [&] { return cx.fail(loc, "invalid arguments of '" + name + "'"); };
  if (!readAll(cx, u.nodes, args))
    return Bad;
  auto need = [&](size_t n) { return name.starts_with("__sync") ? args.size() >= n : args.size() == n; };
  auto number = [&](int v) { return u.nodes.constant(cx, v, int_type, loc); };
  // An order that is not constant: the strongest.
  auto order = [&](size_t i) {
    if (u.nodes.isIntConst(cx, args[i]))
      return args[i];
    unread.push_back(args[i]);
    return number(sequential);
  };
  // Only a store and a fence can be cheaper with an order that turns out to be weaker.
  auto any_order = [&](size_t i) { return u.nodes.cast(cx, args[i], u.types.get(TypeKind::Int)); };

  if (id == Builtin::__atomic_always_lock_free || id == Builtin::__atomic_is_lock_free ||
      id == Builtin::__c11_atomic_is_lock_free) {
    if (args.empty() || !u.nodes.isIntConst(cx, args[0]))
      return invalid();
    Int size = cx.node(args[0]).int_value;
    return u.nodes.constant(cx, size && size <= u.options.max_atomic_size && std::has_single_bit(uint64_t(size)),
                            bool_type, loc);
  }
  if (args.empty() || !cx.typeOf(args[0])->isPointer())
    return invalid();
  NodeId pointer = args[0];
  QualType object = cx.typeOf(pointer).element(), type = object->kind == TypeKind::Atomic ? object.element() : object;
  type = type.unqualified();
  const bool is_c11 = name.starts_with("__c11");
  if (id == Builtin::__atomic_test_and_set || id == Builtin::__atomic_clear)
    type = u.types.get(TypeKind::UChar);
  if (!u.nodes.tryComplete(type))
    return invalid();
  const uint64_t size = sizeOf(type);
  if (size > u.options.max_atomic_size || !std::has_single_bit(size) || (size > 8 && alignOf(type) < size)) {
    static constexpr std::pair<Builtin, size_t> functions[] = {{Builtin::__atomic_load, 3},
                                                               {Builtin::__atomic_store, 3},
                                                               {Builtin::__atomic_exchange, 4},
                                                               {Builtin::__atomic_compare_exchange, 6}};
    for (auto [function, num_args] : functions) {
      if (id != function)
        continue;
      if (!need(num_args))
        return invalid();
      if (id == Builtin::__atomic_compare_exchange) {
        unread.push_back(args[3]); // Whether it may fail without a reason.
        args.erase(args.begin() + 3);
      }
      for (NodeId &a : args)
        a = cx.typeOf(a)->isPointer() ? u.nodes.cast(cx, a, u.types.pointerTo(u.types.voidType()))
                                      : u.nodes.convert(cx, a, int_type, "passing to a parameter of type");
      const NodeId first[] = {number(int(id)), u.nodes.constant(cx, size, u.types.get(TypeKind::ULong), loc)};
      args.insert(args.begin(), std::begin(first), std::end(first));
      return builtinNode(cx, Builtin::AtomicLibraryCall,
                         id == Builtin::__atomic_compare_exchange ? bool_type : u.types.voidType(), args, loc);
    }
  }
  if (name.ends_with("_n") && !type->isInteger() && !type->isPointer() && !type->isFloat())
    return invalid();
  auto node_of = [&](Builtin kind, QualType result, std::initializer_list<NodeId> list) {
    return builtinNode(cx, kind, result, {list.begin(), list.size()}, loc);
  };
  // Operations on an object of any type go through an integer.
  QualType integer = u.types.integer(size, false);
  auto as_integer = [&](NodeId p) {
    return u.nodes.cast(cx, p, u.types.pointerTo(u.types.qualified(integer, cx.typeOf(p).element().quals())));
  };
  auto rmw = [&](AtomicOperation op, NodeId operand, NodeId memory_order, bool returns_new) {
    const bool is_float_operation = op == AtomicOperation::Add || op == AtomicOperation::Sub;
    if (!type->isInteger() && !type->isPointer() && !(is_c11 && op == AtomicOperation::Exchange) &&
        !(type->isFloat() && is_float_operation))
      return invalid();
    if (size > (type->isInteger() ? 16 : 8) && op != AtomicOperation::Exchange)
      return cx.unsupported(loc, "atomic arithmetic on " + std::to_string(size) + " bytes");
    if (type->isPointer() && op != AtomicOperation::Exchange) {
      operand = u.nodes.cast(cx, operand, u.types.get(TypeKind::Long));
      if (operand == Bad)
        return Bad;
      if (is_c11)
        operand = u.nodes.arithmetic(cx, NodeKind::Mul, operand,
                                     u.nodes.cast(cx, u.nodes.sizeOfNode(cx, type.element(), loc), cx.typeOf(operand)),
                                     cx.typeOf(operand), loc);
    } else {
      operand = u.nodes.convert(cx, operand, type, "passing to a parameter of type");
    }
    return node_of(Builtin::AtomicRMW, type, {pointer, memory_order, number(int(op)), number(returns_new), operand});
  };

  switch (id) {
  case Builtin::__atomic_load_n:
  case Builtin::__c11_atomic_load:
    if (!need(2))
      return invalid();
    return node_of(Builtin::AtomicLoad, type, {pointer, order(1)});
  case Builtin::__atomic_load: {
    if (!need(3) || !cx.typeOf(args[1])->isPointer())
      return invalid();
    NodeId value = node_of(Builtin::AtomicLoad, integer, {as_integer(pointer), order(2)});
    return u.nodes.toVoid(cx, u.nodes.assign(cx, u.nodes.dereference(cx, as_integer(args[1]), loc), value, loc));
  }
  case Builtin::__atomic_store_n:
  case Builtin::__c11_atomic_store:
    if (!need(3))
      return invalid();
    return node_of(Builtin::AtomicStore, u.types.voidType(),
                   {pointer, any_order(2), u.nodes.convert(cx, args[1], type, "passing to a parameter of type")});
  case Builtin::__atomic_store:
    if (!need(3) || !cx.typeOf(args[1])->isPointer())
      return invalid();
    return node_of(
        Builtin::AtomicStore, u.types.voidType(),
        {as_integer(pointer), any_order(2), u.nodes.rvalue(cx, u.nodes.dereference(cx, as_integer(args[1]), loc))});
  case Builtin::__c11_atomic_init:
    if (!need(2))
      return invalid();
    return node_of(Builtin::AtomicStore, u.types.voidType(),
                   {pointer, number(relaxed), u.nodes.convert(cx, args[1], type, "initializing")});
  case Builtin::__atomic_exchange_n:
  case Builtin::__c11_atomic_exchange:
    if (!need(3))
      return invalid();
    return rmw(AtomicOperation::Exchange, args[1], order(2), false);
  case Builtin::__atomic_exchange: {
    if (!need(4) || !cx.typeOf(args[1])->isPointer() || !cx.typeOf(args[2])->isPointer())
      return invalid();
    pointer = as_integer(pointer), type = integer;
    const NodeId value = rmw(AtomicOperation::Exchange,
                             u.nodes.rvalue(cx, u.nodes.dereference(cx, as_integer(args[1]), loc)), order(3), false);
    return u.nodes.toVoid(cx, u.nodes.assign(cx, u.nodes.dereference(cx, as_integer(args[2]), loc), value, loc));
  }
  case Builtin::__atomic_compare_exchange_n:
  case Builtin::__atomic_compare_exchange:
  case Builtin::__c11_atomic_compare_exchange_strong:
  case Builtin::__c11_atomic_compare_exchange_weak: {
    if (!need(is_c11 ? 5 : 6) || !cx.typeOf(args[1])->isPointer())
      return invalid();
    // The order on failure, and before it whether it may fail without a reason.
    if (!is_c11)
      unread.push_back(args[3]);
    unread.push_back(args.back());
    if (id == Builtin::__atomic_compare_exchange)
      return node_of(Builtin::AtomicCompareExchange, bool_type,
                     {as_integer(pointer), order(4), as_integer(args[1]),
                      u.nodes.rvalue(cx, u.nodes.dereference(cx, as_integer(args[2]), loc))});
    return node_of(Builtin::AtomicCompareExchange, bool_type,
                   {pointer, order(is_c11 ? 3 : 4), args[1],
                    u.nodes.convert(cx, args[2], type, "passing to a parameter of type")});
  }
  case Builtin::__atomic_test_and_set: {
    if (!need(2))
      return invalid();
    pointer = u.nodes.cast(cx, pointer, u.types.pointerTo(type));
    NodeId old = rmw(AtomicOperation::Exchange, number(1), order(1), false);
    return u.nodes.cast(cx, old, bool_type);
  }
  case Builtin::__atomic_clear:
    if (!need(2))
      return invalid();
    return node_of(
        Builtin::AtomicStore, u.types.voidType(),
        {u.nodes.cast(cx, pointer, u.types.pointerTo(type)), any_order(1), u.nodes.constant(cx, 0, type, loc)});
  case Builtin::__sync_bool_compare_and_swap:
  case Builtin::__sync_val_compare_and_swap: {
    if (!need(3) || (!type->isInteger() && !type->isPointer()))
      return invalid();
    if (size > 16)
      return cx.unsupported(loc, "atomic compare and exchange of " + std::to_string(size) + " bytes");
    NodeId expected = u.nodes.explicitCast(cx, args[1], type, loc),
           desired = u.nodes.explicitCast(cx, args[2], type, loc);
    bool is_bool = id == Builtin::__sync_bool_compare_and_swap;
    return node_of(is_bool ? Builtin::SyncCompareAndSwap : Builtin::SyncValueCompareAndSwap, is_bool ? bool_type : type,
                   {pointer, number(sequential), expected, desired});
  }
  case Builtin::__sync_lock_test_and_set:
    if (!need(2))
      return invalid();
    return rmw(AtomicOperation::Exchange, u.nodes.explicitCast(cx, args[1], type, loc), number(acquire), false);
  case Builtin::__sync_lock_release:
    return node_of(
        Builtin::AtomicStore, u.types.voidType(),
        {pointer, number(release), u.nodes.explicitCast(cx, u.nodes.constant(cx, 0, int_type, loc), type, loc)});
  default:
    break;
  }

  // What is left reads, changes and writes.
  static constexpr std::pair<const char *, AtomicOperation> operations[] = {{"nand", AtomicOperation::Nand},
                                                                            {"add", AtomicOperation::Add},
                                                                            {"sub", AtomicOperation::Sub},
                                                                            {"xor", AtomicOperation::Xor},
                                                                            {"_and_and_fetch", AtomicOperation::And},
                                                                            {"fetch_and_and", AtomicOperation::And},
                                                                            {"_or", AtomicOperation::Or},
                                                                            {"_and", AtomicOperation::And}};
  for (auto [text, op] : operations) {
    if (name.find(text) == name.npos)
      continue;
    const bool is_sync = name.starts_with("__sync");
    if (!need(is_sync ? 2 : 3))
      return invalid();
    NodeId operand = is_sync && !type->isPointer() ? u.nodes.explicitCast(cx, args[1], type, loc) : args[1];
    return rmw(op, operand, is_sync ? number(sequential) : order(2), name.ends_with("_fetch"));
  }
  return invalid();
}
} // namespace lamvil::front
