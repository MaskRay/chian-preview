//===- BuiltinCalls.cpp - Calls of functions that the compiler knows ------===//
#include "Parse/Parser.h"

using namespace lamvil;
using namespace lamvil::hir;

using Int = unsigned __int128;

QualType Parser::typeOfSignature(const char *&s) {
  auto unsigned_of = [&](QualType t) { return types.corresponding(t, false); };
  switch (*s++) {
  case 'v':
    return types.voidType();
  case 'b':
    return types.get(TypeKind::Bool);
  case 'c':
    return types.charType();
  case 'a':
    return types.get(TypeKind::SChar);
  case 's':
    return types.get(TypeKind::Short);
  case 'i':
    return types.intType();
  case 'l':
    return types.get(TypeKind::Long);
  case 'q':
    return types.get(TypeKind::LongLong);
  case 'n':
    return types.get(TypeKind::Int128);
  case 'f':
    return types.get(TypeKind::Float);
  case 'd':
    return types.get(TypeKind::Double);
  case 'e':
    return types.get(TypeKind::LongDouble);
  case 'z':
    return types.sizeType();
  case 'A':
    return va_list_type->isArray() ? types.pointerTo(va_list_type.element()) : va_list_type;
  case 'X':
    return types.complexOf(typeOfSignature(s));
  case 'P':
    return types.pointerTo(typeOfSignature(s));
  case 'K':
    return typeOfSignature(s).with(QualType::Const);
  case 'V': {
    uint64_t count = 0;
    while (*s >= '0' && *s <= '9')
      count = 10 * count + (*s++ - '0');
    return types.vectorOf(typeOfSignature(s), count);
  }
  case 'U':
    return unsigned_of(typeOfSignature(s));
  default:
    return types.intType();
  }
}

QualType Parser::builtinType(const BuiltinInfo &info) {
  const char *s = info.type;
  if (!*s)
    return types.function(types.intType(), {}, false, false);
  QualType result = typeOfSignature(s);
  std::vector<QualType> params;
  while (*s && *s != '.')
    params.push_back(typeOfSignature(s));
  std::string_view name = info.name;
  bool is_noreturn = name == "abort" || name == "exit" || name == "_exit" || name == "_Exit";
  return types.function(result, params, true, *s == '.', is_noreturn);
}

bool Parser::isCompatibleBuiltin(QualType type, uint16_t id) {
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
Function *Parser::builtinFunction(uint16_t id, Identifier *name, SourceLoc loc) {
  const BuiltinInfo &info = builtinInfo(id);
  // __builtin___memcpy_chk is __memcpy_chk.
  Identifier *own_name = std::string_view(info.name).starts_with("__builtin_") ? name : &identifiers.get(info.name);
  Decl *d = lookupInFile(own_name);
  if (!d)
    if (auto it = block_externals.find(own_name); it != block_externals.end())
      d = it->second;
  if (d && d->kind == DeclKind::Function && static_cast<Function *>(d)->builtin == id)
    return static_cast<Function *>(d);
  Function *f = create<Function>(DeclKind::Function, loc, own_name, builtinType(info));
  f->linkage = Linkage::External;
  f->is_extern_inline = f->is_extern_c = true;
  f->builtin = id;
  f->attrs.is_noreturn = isNoReturn(Builtin(id));
  if (!d)
    block_externals[own_name] = f;
  return f;
}

NodeId Parser::builtinNode(Builtin id, QualType type, std::span<const NodeId> args, SourceLoc loc) {
  uint32_t first = body->lists.extend(args.size());
  std::copy(args.begin(), args.end(), body->lists.begin() + first);
  NodeId n = add(NodeKind::BuiltinCall, type, loc, NodeId(0), NodeId(first), NodeId(args.size()));
  node(n).extra = uint16_t(id);
  return n;
}

// The bytes from `n` to the end of the object that it points into, or None.
static std::optional<uint64_t> objectSize(const Body &body, NodeId id, bool is_subobject) {
  const Node &n = body[id];
  switch (n.kind) {
  case NodeKind::Cast:
    return body[n.a].type->isPointer() ? objectSize(body, n.a, is_subobject) : std::nullopt;
  case NodeKind::PointerAdd: {
    std::optional<uint64_t> size = objectSize(body, n.a, is_subobject);
    if (!size || !body[n.b].is(NodeKind::IntConst) || !isComplete(n.type.element()))
      return std::nullopt;
    __int128 offset = __int128(body[n.b].int_value) * sizeOf(n.type.element());
    return offset < 0 || offset > *size ? 0 : *size - uint64_t(offset);
  }
  case NodeKind::Decay:
  case NodeKind::AddressOf: {
    const Node &object = body[n.a];
    if (object.type->isFunction() || !isComplete(object.type) || isVariable(object.type))
      return std::nullopt;
    if (object.is(NodeKind::DeclRef) || object.is(NodeKind::String) || object.is(NodeKind::CompoundLiteral) ||
        (is_subobject && object.is(NodeKind::Member)))
      return sizeOf(object.type);
    if (!object.is(NodeKind::Member))
      return std::nullopt;
    uint64_t offset = 0;
    const Node *m = &object;
    for (; m->is(NodeKind::Member); m = &body[m->a])
      offset += static_cast<const Field *>(m->decl)->offset;
    if (m->is(NodeKind::DeclRef))
      return sizeOf(m->type) - offset;
    if (!m->is(NodeKind::Deref))
      return std::nullopt;
    std::optional<uint64_t> size = objectSize(body, m->a, is_subobject);
    return size ? std::optional(*size > offset ? *size - offset : 0) : std::nullopt;
  }
  default:
    return std::nullopt;
  }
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

NodeId Parser::foldBuiltin(Builtin id, std::span<const NodeId> args, QualType type, SourceLoc loc) {
  std::string text;
  switch (id) {
  case Builtin::huge_val:
  case Builtin::huge_valf:
  case Builtin::huge_vall:
  case Builtin::inf:
  case Builtin::inff:
  case Builtin::infl:
    return floatConstant(SoftFloat(formatOf(type)).infinity(), type, loc);
  case Builtin::nan:
  case Builtin::nanf:
  case Builtin::nanl:
  case Builtin::nans:
  case Builtin::nansf:
  case Builtin::nansl:
    if (!literalText(*body, args[0], text))
      return NodeId::None;
    return floatConstant(
        SoftFloat(formatOf(type)).nan(strtoull(text.c_str(), nullptr, 0), id >= Builtin::nans && id <= Builtin::nansl),
        type, loc);
  case Builtin::strlen:
    if (literalText(*body, args[0], text))
      return constant(strlen(text.c_str()), type, loc);
    return NodeId::None;
  case Builtin::flt_rounds:
    return constant(1, type, loc);
  case Builtin::LINE:
    return constant(diags.sources.presumed(default_loc ? default_loc : loc).line, type, loc);
  case Builtin::COLUMN:
    return constant(diags.sources.presumed(default_loc ? default_loc : loc).column, type, loc);
  default:
    break;
  }
  std::vector<ConstantValue> values;
  std::vector<QualType> arg_types;
  for (NodeId a : args) {
    const Node &n = node(a);
    if (!n.is(NodeKind::IntConst) && !n.is(NodeKind::FloatConst))
      return NodeId::None;
    values.push_back(
        {.kind = n.is(NodeKind::IntConst) ? ConstantValue::Int : ConstantValue::Float, .bits = n.int_value});
    arg_types.push_back(n.type);
  }
  ConstantValue v;
  return foldCall(id, values, arg_types, type, v) ? constantNode(v, type, loc) : NodeId::None;
}

NodeId Parser::classifyBuiltin(Builtin id, std::vector<NodeId> &args, SourceLoc loc) {
  QualType int_type = types.intType();
  auto need = [&](size_t n) {
    if (args.size() != n)
      fail(loc, "wrong number of arguments of a builtin function");
    for (NodeId &a : args)
      a = failed() ? a : rvalue(a);
    return !failed();
  };
  auto test = [&](unsigned classes) {
    if (!need(1))
      return errorNode(loc);
    QualType type = typeOf(args[0]);
    if (type->isInteger())
      args[0] = cast(args[0], types.get(TypeKind::Double)), type = typeOf(args[0]);
    if (!type->isFloat()) {
      fail(loc, "floating point classification requires an argument of floating point type");
      return errorNode(loc);
    }
    if (node(args[0]).is(NodeKind::FloatConst) && classes != SignalingNaN)
      return constant((classOf(formatOf(type), node(args[0]).int_value) & classes) != 0, int_type, loc);
    NodeId list[] = {args[0], constant(classes, int_type, loc)};
    return builtinNode(Builtin::IsFPClass, int_type, list, loc);
  };
  auto compare = [&](NodeKind op) {
    if (!need(2))
      return errorNode(loc);
    return comparison(op, args[0], args[1], loc);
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
  case Builtin::isgreater:
    return compare(NodeKind::Greater);
  case Builtin::isgreaterequal:
    return compare(NodeKind::GreaterEqual);
  case Builtin::isless:
    return compare(NodeKind::Less);
  case Builtin::islessequal:
    return compare(NodeKind::LessEqual);
  case Builtin::islessgreater:
  case Builtin::isunordered: {
    if (!need(2))
      return errorNode(loc);
    usualArithmetic(args[0], args[1]);
    if (!typeOf(args[0])->isFloat()) {
      fail(loc, "comparison requires floating point arguments");
      return errorNode(loc);
    }
    if (node(args[0]).is(NodeKind::FloatConst) && node(args[1]).is(NodeKind::FloatConst)) {
      int order = SoftFloat(formatOf(typeOf(args[0]))).compare(node(args[0]).int_value, node(args[1]).int_value);
      return constant(id == Builtin::isunordered ? order == 2 : order == 1 || order == -1, int_type, loc);
    }
    return builtinNode(id, int_type, args, loc);
  }
  case Builtin::signbit:
  case Builtin::signbitf:
  case Builtin::signbitl:
  case Builtin::isinf_sign:
    if (!need(1))
      return errorNode(loc);
    if (typeOf(args[0])->isInteger())
      args[0] = cast(args[0], types.get(TypeKind::Double));
    if (!typeOf(args[0])->isFloat()) {
      fail(loc, "floating point classification requires an argument of floating point type");
      return errorNode(loc);
    }
    if (const Node &n = node(args[0]); n.is(NodeKind::FloatConst)) {
      SoftFloat f(formatOf(n.type));
      bool is_negative = f.isNegative(n.int_value);
      return constant(id != Builtin::isinf_sign    ? is_negative
                      : !f.isInfinite(n.int_value) ? 0
                      : is_negative                ? -1
                                                   : 1,
                      int_type, loc);
    }
    return builtinNode(id == Builtin::isinf_sign ? id : Builtin::signbit, int_type, args, loc);
  case Builtin::fpclassify: {
    if (!need(6))
      return errorNode(loc);
    for (size_t i = 0; i != 5; ++i)
      args[i] = convert(args[i], int_type, "passing to a parameter of type");
    if (failed() || !typeOf(args[5])->isFloat())
      return errorNode(loc);
    if (const Node &n = node(args[5]); n.is(NodeKind::FloatConst)) {
      unsigned c = classOf(formatOf(n.type), n.int_value);
      return args[c == AnyNaN ? 0 : c == AnyInfinity ? 1 : c == AnyNormal ? 2 : c == AnySubnormal ? 3 : 4];
    }
    return builtinNode(id, int_type, args, loc);
  }
  default:
    return NodeId::None;
  }
}

NodeId Parser::overflowBuiltin(Builtin id, std::vector<NodeId> &args, SourceLoc loc) {
  Builtin op = id == Builtin::add_overflow      ? Builtin::AddWithOverflow
               : id == Builtin::sub_overflow    ? Builtin::SubWithOverflow
               : id == Builtin::mul_overflow    ? Builtin::MulWithOverflow
               : id <= Builtin::uaddll_overflow ? Builtin::AddWithOverflow
               : id <= Builtin::usubll_overflow ? Builtin::SubWithOverflow
                                                : Builtin::MulWithOverflow;
  if (args.size() != 3) {
    fail(loc, "wrong number of arguments of a builtin function");
    return errorNode(loc);
  }
  for (NodeId &a : args)
    a = rvalue(a);
  QualType pointer = typeOf(args[2]);
  if (failed() || !typeOf(args[0])->isInteger() || !typeOf(args[1])->isInteger() || !pointer->isPointer() ||
      !pointer.element()->isInteger() || pointer.element().isConst()) {
    fail(loc, "invalid operands of an arithmetic builtin with overflow");
    return errorNode(loc);
  }
  return builtinNode(op, types.get(TypeKind::Bool), args, loc);
}

NodeId Parser::shuffleVector(std::vector<NodeId> &args, SourceLoc loc) {
  if (args.size() < 3 || !typeOf(args[0])->isVector() || typeOf(args[0])->canonical != typeOf(args[1])->canonical) {
    unsupported(loc, "this form of __builtin_shufflevector");
    return errorNode(loc);
  }
  args[0] = rvalue(args[0]), args[1] = rvalue(args[1]);
  uint64_t count = typeOf(args[0])->count;
  for (size_t i = 2; i != args.size(); ++i) {
    args[i] = rvalue(args[i]);
    if (!isIntConst(args[i]) || (__int128)node(args[i]).int_value >= (__int128)(2 * count) ||
        (__int128)node(args[i]).int_value < -1) {
      fail(loc, "index for __builtin_shufflevector is not a constant in range");
      return errorNode(loc);
    }
  }
  return builtinNode(Builtin::ShuffleVector,
                     types.vectorOf(typeOf(args[0]).element(), args.size() - 2, typeOf(args[0])->is_ext), args, loc);
}

// A string that says where the call is.
NodeId Parser::placeText(Builtin id, SourceLoc loc) {
  std::string text(id == Builtin::FUNCTION ? function ? plainName(*function) : ""
                                           : diags.sources.presumed(default_loc ? default_loc : loc).file);
  if (id == Builtin::FILE_NAME)
    text = text.substr(text.rfind('/') + 1);
  return stringNode({reinterpret_cast<const uint8_t *>(text.c_str()), text.size() + 1},
                    types.charType().with(QualType::Const), loc);
}

// The address of a constant std::source_location::__impl: file, function, line, column.
NodeId Parser::sourceLocation(SourceLoc loc) {
  Decl *d = find(global_names, specialName("std"));
  if (d && d->kind == DeclKind::Namespace)
    d = targetOf(lookupInScopeOf(static_cast<NamespaceDecl *>(d)->members, specialName("source_location")));
  if (d && d->kind == DeclKind::Record)
    d = find(static_cast<Record *>(d)->members, specialName("__impl"));
  if (!d || d->kind != DeclKind::Record || static_cast<Record *>(d)->fields.size() != 4) {
    fail(loc, "'std::source_location::__impl' was not found; it must be defined before "
              "'__builtin_source_location' is called");
    return errorNode(loc);
  }
  const QualType type = d->type.with(QualType::Const);
  const std::span<Field *const> fields = static_cast<Record *>(d)->fields;
  if (is_unevaluated)
    return constant(0, types.pointerTo(type), loc);
  const PresumedLoc place = diags.sources.presumed(default_loc ? default_loc : loc);
  const std::string name = function ? prettyFunction(*function) : "";
  Body *const outer = std::exchange(body, &unit.globals);
  const NodeId name_node = stringNode({reinterpret_cast<const uint8_t *>(name.c_str()), name.size() + 1},
                                      types.charType().with(QualType::Const), loc);
  const NodeId values[] = {rvalue(placeText(Builtin::FILE, loc)), rvalue(name_node),
                           constant(place.line, types.get(TypeKind::UInt), loc),
                           constant(place.column, types.get(TypeKind::UInt), loc)};
  const uint32_t first = body->inits.extend(4);
  for (uint32_t i = 0; i != 4; ++i)
    body->inits[first + i] = {fields[i]->offset, values[i], nullptr};
  Variable *v = createLocal(type, nullptr, loc);
  v->is_local = false, v->is_defined = v->is_temporary = v->is_extended = v->is_constexpr = true;
  v->init = add(NodeKind::InitList, type.unqualified(), loc, NodeId::None, NodeId(first), NodeId(4));
  v->body = body;
  body = outer;
  return add(NodeKind::AddressOf, types.pointerTo(type), loc, reference(v, loc));
}

NodeId Parser::builtinCall(uint16_t number, std::vector<NodeId> &args, SourceLoc loc) {
  const Builtin id = Builtin(number);
  const BuiltinInfo &info = builtinInfo(number);
  std::string_view name = info.name;
  QualType int_type = types.intType();
  auto need = [&](size_t n) {
    if (args.size() == n)
      return true;
    fail(loc, "wrong number of arguments of '" + std::string(name) + "'");
    return false;
  };
  if (*info.type) {
    QualType type = builtinType(info);
    if (args.size() < type->params.size() || (args.size() > type->params.size() && !type->is_variadic)) {
      // Its declaration has no prototype.
      if (info.is_library)
        return NodeId::None;
      fail(loc, "wrong number of arguments of '" + std::string(name) + "'");
      return errorNode(loc);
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
    case Builtin::ffs:
    case Builtin::ffsl:
    case Builtin::ffsll:
    case Builtin::fabs:
    case Builtin::fabsf:
    case Builtin::fabsl:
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
    case Builtin::strlen: {
      NodeId folded = foldBuiltin(id, args = {rvalue(args[0])}, result, loc);
      return folded;
    }
    default:
      if (info.is_library)
        return NodeId::None;
      if (name.ends_with("_chk")) {
        // Without a known size of the destination there is nothing to check.
        return NodeId::None;
      }
      break;
    }
    for (size_t i = 0; i != type->params.size() && !failed(); ++i)
      args[i] = convert(args[i], type->params[i], "passing to a parameter of type");
    for (size_t i = type->params.size(); i < args.size() && !failed(); ++i)
      args[i] = rvalue(args[i]);
    if (failed())
      return errorNode(loc);
    if (NodeId folded = foldBuiltin(id, args, result, loc); folded != NodeId::None)
      return folded;
    switch (id) {
    case Builtin::expect:
    case Builtin::expect_with_probability:
      if (!node(args[1]).is(NodeKind::IntConst))
        return add(NodeKind::Comma, result, loc, toVoid(args[1]), args[0]);
      break;
    case Builtin::assume:
      // The condition is not evaluated.
      return cast(constant(0, int_type, loc), types.voidType());
    case Builtin::object_size:
    case Builtin::dynamic_object_size: {
      if (!isIntConst(args[1])) {
        fail(loc, "the second argument of __builtin_object_size is not constant");
        return errorNode(loc);
      }
      const unsigned mode = node(args[1]).int_value;
      if (std::optional<uint64_t> size = objectSize(*body, args[0], mode & 1))
        return constant(*size, result, loc);
      return constant(mode & 2 ? 0 : ~Int(0), result, loc);
    }
    case Builtin::creal:
    case Builtin::crealf:
    case Builtin::creall:
      return unary(Tok::Real, args[0], loc);
    case Builtin::cimag:
    case Builtin::cimagf:
    case Builtin::cimagl:
      return unary(Tok::Imag, args[0], loc);
    case Builtin::conj:
    case Builtin::conjf:
    case Builtin::conjl:
      return unary(Tok::Tilde, args[0], loc);
    case Builtin::signbitf:
    case Builtin::signbitl:
      return classifyBuiltin(id, args, loc);
    case Builtin::extract_return_addr:
      return args[0];
    default:
      break;
    }
    if (id >= Builtin::sadd_overflow && id <= Builtin::umulll_overflow)
      return overflowBuiltin(id, args, loc);
    return builtinNode(id, result, args, loc);
  }

  if (name.starts_with("__atomic") || name.starts_with("__sync") || name.starts_with("__c11"))
    return atomicBuiltin(id, args, loc);
  switch (id) {
  case Builtin::launder: {
    if (!need(1))
      return errorNode(loc);
    const NodeId p = rvalue(args[0]);
    if (!failed() && !typeOf(p)->isPointer())
      fail(loc, "non-pointer argument to '__builtin_launder' is not allowed");
    return p;
  }
  case Builtin::FILE:
  case Builtin::FILE_NAME:
  case Builtin::FUNCTION:
    return need(0) ? rvalue(placeText(id, loc)) : errorNode(loc);
  case Builtin::source_location:
    return need(0) ? sourceLocation(loc) : errorNode(loc);
  case Builtin::constant_p: {
    if (!need(1))
      return errorNode(loc);
    NodeId a = rvalue(args[0]);
    ConstantValue v;
    std::string text;
    bool result = !failed() && typeOf(a)->isScalar() && evaluator().evaluate(a, v) &&
                  (!v.isBase() || (literalText(*body, a, text) && !v.bits));
    // The parameters of a constexpr function may be constants when it is evaluated, and passes find others.
    if (!result && !failed() && typeOf(a)->isScalar() && function)
      return builtinNode(id, int_type, {&a, 1}, loc);
    return constant(result, int_type, loc);
  }
  case Builtin::classify_type: {
    if (!need(1))
      return errorNode(loc);
    QualType type = typeOf(rvalue(args[0]));
    return constant(type->isVoid()          ? 0
                    : type->isInteger()     ? 1
                    : type->isPointerLike() ? 5
                    : type->isFloat()       ? 8
                    : type->isComplex()     ? 9
                    : type->isRecord()      ? 12 + type->record->is_union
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
      return errorNode(loc);
    }
    if (is_start && (!function || !function->type->is_variadic)) {
      fail(loc, "'va_start' used in a function with fixed arguments");
      return errorNode(loc);
    }
    args.resize(id == Builtin::va_copy ? 2 : 1);
    for (NodeId &a : args) {
      a = vaListAddress(a, loc);
      if (a == NodeId::None) {
        fail(loc, "the argument of '" + std::string(name) + "' is not a va_list");
        return errorNode(loc);
      }
    }
    return builtinNode(is_start ? Builtin::va_start : id, types.voidType(), args, loc);
  }
  case Builtin::addressof:
    if (!need(1))
      return errorNode(loc);
    return node(args[0]).is(NodeKind::OverloadSet) ? unaryCXX(Tok::Amp, args[0], loc) : addressOf(args[0], loc);
  case Builtin::assume_aligned:
    if (args.size() != 2 && args.size() != 3)
      need(2);
    if (!failed())
      args[0] =
          convert(args[0], types.pointerTo(types.voidType().with(QualType::Const)), "passing to a parameter of type");
    return failed() ? errorNode(loc) : cast(args[0], types.pointerTo(types.voidType()));
  case Builtin::add_overflow:
  case Builtin::sub_overflow:
  case Builtin::mul_overflow:
    return overflowBuiltin(id, args, loc);
  case Builtin::complex: {
    if (!need(2))
      return errorNode(loc);
    args[0] = rvalue(args[0]), args[1] = rvalue(args[1]);
    if (typeOf(args[0])->canonical != typeOf(args[1])->canonical || !typeOf(args[0])->isFloat()) {
      fail(loc, "invalid operands of __builtin_complex");
      return errorNode(loc);
    }
    return add(NodeKind::MakeComplex, types.complexOf(typeOf(args[0])), loc, args[0], args[1]);
  }
  case Builtin::nontemporal_load:
    // The hint has no meaning beside speed.
    return need(1) ? rvalue(dereference(rvalue(args[0]), loc)) : errorNode(loc);
  case Builtin::nontemporal_store:
    if (!need(2))
      return errorNode(loc);
    return toVoid(assign(dereference(rvalue(args[1]), loc), rvalue(args[0]), loc));
  case Builtin::elementwise_abs:
  case Builtin::elementwise_max:
  case Builtin::elementwise_min:
  case Builtin::elementwise_add_sat:
  case Builtin::elementwise_sub_sat:
  case Builtin::elementwise_sqrt: {
    if (!need(id == Builtin::elementwise_abs || id == Builtin::elementwise_sqrt ? 1 : 2))
      return errorNode(loc);
    for (NodeId &a : args)
      a = rvalue(a);
    if (failed())
      return errorNode(loc);
    const QualType type = typeOf(args[0]).unqualified(), element = type->isVector() ? type.element() : type;
    const bool is_valid = id == Builtin::elementwise_sqrt ? element->isFloat()
                          : id == Builtin::elementwise_add_sat || id == Builtin::elementwise_sub_sat
                              ? element->isInteger()
                              : element->isInteger() || element->isFloat();
    if (!is_valid || typeOf(args.back())->canonical != type->canonical) {
      fail(loc, "invalid operands of an elementwise builtin");
      return errorNode(loc);
    }
    return builtinNode(id, type, args, loc);
  }
  case Builtin::reduce_add:
  case Builtin::reduce_mul:
  case Builtin::reduce_and:
  case Builtin::reduce_or:
  case Builtin::reduce_xor: {
    if (!need(1))
      return errorNode(loc);
    args[0] = rvalue(args[0]);
    const QualType type = typeOf(args[0]);
    if (!failed() && (!type->isVector() || !type.element()->isInteger()))
      fail(loc, "invalid operand of a reduction");
    return failed() ? errorNode(loc) : builtinNode(id, type.element(), args, loc);
  }
  case Builtin::shufflevector:
    return shuffleVector(args, loc);
  case Builtin::__builtin_ia32_lzcnt_u16:
  case Builtin::__builtin_ia32_lzcnt_u32:
  case Builtin::__builtin_ia32_lzcnt_u64:
  case Builtin::__builtin_ia32_tzcnt_u16:
  case Builtin::__builtin_ia32_tzcnt_u32:
  case Builtin::__builtin_ia32_tzcnt_u64: {
    if (!need(1))
      return errorNode(loc);
    const unsigned width = name.ends_with("16") ? 16 : name.ends_with("32") ? 32 : 64;
    const QualType type = types.integer(width / 8, false);
    NodeId count[] = {convert(rvalue(args[0]), type, "passing to a parameter of type"), constant(width, int_type, loc)};
    if (failed())
      return errorNode(loc);
    return cast(builtinNode(name.find("lzcnt") != name.npos ? Builtin::clzg : Builtin::ctzg, int_type, count, loc),
                type);
  }
  case Builtin::popcountg:
  case Builtin::clzg:
  case Builtin::ctzg: {
    for (NodeId &a : args)
      a = rvalue(a);
    if (args.size() == 2 && id != Builtin::popcountg)
      args[1] = convert(args[1], int_type, "passing to a parameter of type");
    else if (!need(1))
      return errorNode(loc);
    if (failed() || !typeOf(args[0])->isInteger()) {
      unsupported(loc, "this form of '" + std::string(name) + "'");
      return errorNode(loc);
    }
    if (args.size() == 2)
      return builtinNode(id, int_type, args, loc);
    return builtinNode(id == Builtin::popcountg ? Builtin::popcount
                       : id == Builtin::clzg    ? Builtin::clz
                                                : Builtin::ctz,
                       int_type, args, loc);
  }
  default:
    break;
  }
  if (NodeId r = classifyBuiltin(id, args, loc); r != NodeId::None)
    return r;
  unsupported(loc, "'" + std::string(name) + "'");
  return errorNode(loc);
}

//===----------------------------------------------------------------------===//
// Atomic operations
//===----------------------------------------------------------------------===//

NodeId Parser::atomicBuiltin(Builtin id, std::vector<NodeId> &args, SourceLoc loc) {
  const std::string name = builtinInfo(uint16_t(id)).name;
  QualType int_type = types.intType(), bool_type = types.get(TypeKind::Bool);
  constexpr int relaxed = 0, sequential = 5, acquire = 2, release = 3;
  auto invalid = [&] {
    fail(loc, "invalid arguments of '" + name + "'");
    return errorNode(loc);
  };
  for (NodeId &a : args)
    if (!failed())
      a = rvalue(a);
  if (failed())
    return errorNode(loc);
  auto need = [&](size_t n) { return name.starts_with("__sync") ? args.size() >= n : args.size() == n; };
  auto number = [&](int v) { return constant(v, int_type, loc); };
  // An order that is not constant: the strongest.
  auto order = [&](size_t i) { return isIntConst(args[i]) ? args[i] : number(sequential); };

  if (id == Builtin::__atomic_always_lock_free || id == Builtin::__atomic_is_lock_free ||
      id == Builtin::__c11_atomic_is_lock_free) {
    if (args.empty() || !isIntConst(args[0]))
      return invalid();
    Int size = node(args[0]).int_value;
    return constant(size && size <= 8 && std::has_single_bit(uint64_t(size)), bool_type, loc);
  }
  if (args.empty() || !typeOf(args[0])->isPointer())
    return invalid();
  NodeId pointer = args[0];
  QualType object = typeOf(pointer).element(), type = object->kind == TypeKind::Atomic ? object.element() : object;
  type = type.unqualified();
  const bool is_c11 = name.starts_with("__c11");
  if (id == Builtin::__atomic_test_and_set || id == Builtin::__atomic_clear)
    type = types.get(TypeKind::UChar);
  if (!tryComplete(type))
    return invalid();
  const uint64_t size = sizeOf(type);
  if (size > 8 || !std::has_single_bit(size)) {
    static constexpr std::pair<Builtin, size_t> functions[] = {{Builtin::__atomic_load, 3},
                                                               {Builtin::__atomic_store, 3},
                                                               {Builtin::__atomic_exchange, 4},
                                                               {Builtin::__atomic_compare_exchange, 6}};
    for (auto [function, num_args] : functions) {
      if (id != function)
        continue;
      if (!need(num_args))
        return invalid();
      if (id == Builtin::__atomic_compare_exchange)
        args.erase(args.begin() + 3); // Whether it may fail without a reason.
      for (NodeId &a : args)
        a = typeOf(a)->isPointer() ? cast(a, types.pointerTo(types.voidType()))
                                   : convert(a, int_type, "passing to a parameter of type");
      args.insert(args.begin(), {number(int(id)), constant(size, types.get(TypeKind::ULong), loc)});
      return failed() ? errorNode(loc)
                      : builtinNode(Builtin::AtomicLibraryCall,
                                    id == Builtin::__atomic_compare_exchange ? bool_type : types.voidType(), args, loc);
    }
    unsupported(loc, "atomic operation on " + std::to_string(size) + " bytes");
    return errorNode(loc);
  }
  auto node_of = [&](Builtin kind, QualType result, std::initializer_list<NodeId> list) {
    return builtinNode(kind, result, {list.begin(), list.size()}, loc);
  };
  // Operations on an object of any type go through an integer.
  QualType integer = types.integer(size, false);
  auto as_integer = [&](NodeId p) {
    return cast(p, types.pointerTo(types.qualified(integer, typeOf(p).element().quals())));
  };
  auto rmw = [&](AtomicOperation op, NodeId operand, NodeId memory_order, bool returns_new) {
    const bool is_float_operation = op == AtomicOperation::Add || op == AtomicOperation::Sub;
    if (!type->isInteger() && !type->isPointer() && !(is_c11 && op == AtomicOperation::Exchange) &&
        !(type->isFloat() && is_float_operation))
      return invalid();
    if (type->isPointer() && op != AtomicOperation::Exchange) {
      operand = cast(operand, types.get(TypeKind::Long));
      if (is_c11)
        operand = arithmetic(NodeKind::Mul, operand, cast(sizeOfNode(type.element(), loc), typeOf(operand)),
                             typeOf(operand), loc);
    } else {
      operand = convert(operand, type, "passing to a parameter of type");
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
    if (!need(3) || !typeOf(args[1])->isPointer())
      return invalid();
    NodeId value = node_of(Builtin::AtomicLoad, integer, {as_integer(pointer), order(2)});
    return toVoid(assign(dereference(as_integer(args[1]), loc), value, loc));
  }
  case Builtin::__atomic_store_n:
  case Builtin::__c11_atomic_store:
    if (!need(3))
      return invalid();
    return node_of(Builtin::AtomicStore, types.voidType(),
                   {pointer, order(2), convert(args[1], type, "passing to a parameter of type")});
  case Builtin::__atomic_store:
    if (!need(3) || !typeOf(args[1])->isPointer())
      return invalid();
    return node_of(Builtin::AtomicStore, types.voidType(),
                   {as_integer(pointer), order(2), rvalue(dereference(as_integer(args[1]), loc))});
  case Builtin::__c11_atomic_init:
    if (!need(2))
      return invalid();
    return node_of(Builtin::AtomicStore, types.voidType(),
                   {pointer, number(relaxed), convert(args[1], type, "initializing")});
  case Builtin::__atomic_exchange_n:
  case Builtin::__c11_atomic_exchange:
    if (!need(3))
      return invalid();
    return rmw(AtomicOperation::Exchange, args[1], order(2), false);
  case Builtin::__atomic_exchange: {
    if (!need(4) || !typeOf(args[1])->isPointer() || !typeOf(args[2])->isPointer())
      return invalid();
    pointer = as_integer(pointer), type = integer;
    NodeId value = rmw(AtomicOperation::Exchange, rvalue(dereference(as_integer(args[1]), loc)), order(3), false);
    return toVoid(assign(dereference(as_integer(args[2]), loc), value, loc));
  }
  case Builtin::__atomic_compare_exchange_n:
  case Builtin::__atomic_compare_exchange:
  case Builtin::__c11_atomic_compare_exchange_strong:
  case Builtin::__c11_atomic_compare_exchange_weak: {
    if (!need(is_c11 ? 5 : 6) || !typeOf(args[1])->isPointer())
      return invalid();
    NodeId desired;
    if (id == Builtin::__atomic_compare_exchange)
      desired = rvalue(dereference(as_integer(args[2]), loc));
    else
      desired = convert(args[2], type, "passing to a parameter of type");
    if (failed())
      return errorNode(loc);
    // Integers and pointers can be used as they are.
    if (id == Builtin::__atomic_compare_exchange || (!type->isInteger() && !type->isPointer())) {
      if (typeOf(desired)->canonical != integer->canonical) {
        unsupported(loc, "atomic compare and exchange of this type");
        return errorNode(loc);
      }
      return node_of(Builtin::AtomicCompareExchange, bool_type,
                     {as_integer(pointer), order(is_c11 ? 3 : 4), as_integer(args[1]), desired});
    }
    return node_of(Builtin::AtomicCompareExchange, bool_type, {pointer, order(is_c11 ? 3 : 4), args[1], desired});
  }
  case Builtin::__atomic_test_and_set: {
    if (!need(2))
      return invalid();
    pointer = cast(pointer, types.pointerTo(type));
    NodeId old = rmw(AtomicOperation::Exchange, number(1), order(1), false);
    return cast(old, bool_type);
  }
  case Builtin::__atomic_clear:
    if (!need(2))
      return invalid();
    return node_of(Builtin::AtomicStore, types.voidType(),
                   {cast(pointer, types.pointerTo(type)), order(1), constant(0, type, loc)});
  case Builtin::__sync_bool_compare_and_swap:
  case Builtin::__sync_val_compare_and_swap: {
    if (!need(3) || (!type->isInteger() && !type->isPointer()))
      return invalid();
    NodeId expected = explicitCast(args[1], type, loc), desired = explicitCast(args[2], type, loc);
    bool is_bool = id == Builtin::__sync_bool_compare_and_swap;
    return node_of(is_bool ? Builtin::SyncCompareAndSwap : Builtin::SyncValueCompareAndSwap, is_bool ? bool_type : type,
                   {pointer, number(sequential), expected, desired});
  }
  case Builtin::__sync_lock_test_and_set:
    if (!need(2))
      return invalid();
    return rmw(AtomicOperation::Exchange, explicitCast(args[1], type, loc), number(acquire), false);
  case Builtin::__sync_lock_release:
    return node_of(Builtin::AtomicStore, types.voidType(),
                   {pointer, number(release), explicitCast(constant(0, int_type, loc), type, loc)});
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
    NodeId operand = is_sync && !type->isPointer() ? explicitCast(args[1], type, loc) : args[1];
    return rmw(op, operand, is_sync ? number(sequential) : order(2), name.ends_with("_fetch"));
  }
  return invalid();
}
