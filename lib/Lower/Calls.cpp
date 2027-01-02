//===- Calls.cpp - Arguments, results and va_arg --------------------------===//
#include "Lower/FunctionLowering.h"

using namespace lamvil;
using namespace lamvil::hir;
using IK = lamvil::TypeKind;
using HK = hir::TypeKind;

// The type of part `i` in an object of `size` bytes. The register can be wider.
TypeId FunctionLowering::partInMemory(const PassInfo &pass, unsigned i, uint64_t size) {
  const uint64_t rest = size - pass.offsetOf(i);
  const bool is_shorter = (pass.parts[i] == l.i64 && rest < 8) || (pass.parts[i] == l.i128 && rest <= 8);
  return is_shorter ? l.integerType(8 * rest) : pass.parts[i];
}

// Whether a part has more bytes than are left of an object of `size` bytes. Parts behind the object do not count.
bool FunctionLowering::isLargerThan(const PassInfo &pass, uint64_t size) {
  for (unsigned i = 0; i != pass.num_parts && pass.offsetOf(i) < size; ++i)
    if (m.types[partInMemory(pass, i, size)].accessSize() > size - pass.offsetOf(i))
      return true;
  return false;
}

OpId FunctionLowering::loadPart(const Place &from, const PassInfo &pass, unsigned i) {
  const Place p = part(from, from.type, pass.offsetOf(i));
  const TypeId type = partInMemory(pass, i, sizeOf(from.type));
  const OpId v = loadValue(type, materialize(p.address), p.align, p.is_volatile);
  return type == pass.parts[i] ? v : append(Opcode::ZExt, pass.parts[i], 0, {v});
}

void FunctionLowering::storePart(OpId v, const PassInfo &pass, unsigned i, const Place &to) {
  // The part is padding: alignas(16) int i;
  if (pass.offsetOf(i) >= writableSizeOf(to))
    return;
  const Place p = part(to, to.type, pass.offsetOf(i));
  const TypeId type = partInMemory(pass, i, writableSizeOf(to));
  if (type != pass.parts[i])
    v = append(Opcode::Trunc, type, 0, {v});
  storeValue(v, materialize(p.address), p.align, p.is_volatile);
}

void FunctionLowering::passParts(const Place &from, const PassInfo &pass, PassedArgs &out) {
  Place p = from;
  if (isLargerThan(pass, sizeOf(from.type))) {
    p = temporary(from.type);
    copyObject(p, from);
  }
  for (unsigned i = 0; i != pass.num_parts; ++i) {
    out.values.push_back(loadPart(p, pass, i));
    out.params.push_back({pass.parts[i], pass.ext, false, 0, 0, l.groupedParts(pass, i)});
  }
}

// Does not write to the tail padding of `to`, which can have other members if `to` is a part of an object.
void FunctionLowering::storeParts(OpId v, const PassInfo &pass, const Place &to) {
  Place p = to;
  const bool is_large = isLargerThan(pass, writableSizeOf(to));
  if (is_large)
    p = temporary(to.type);
  for (unsigned i = 0; i != pass.num_parts; ++i)
    storePart(pass.num_parts == 1 ? v : extract(v, i, pass.parts[i]), pass, i, p);
  if (is_large)
    copyObject(to, p);
}

// The callee destroys the object, unless an exception or a jump comes before the call.
void FunctionLowering::pushUntilCall(QualType type, const Address &address, PassedArgs &out) {
  if (canLeaveExpressions())
    out.cleanups.push_back(cleanups.size());
  pushDestroy(type, address, /*is_normal=*/false);
}

void FunctionLowering::passArgument(NodeId id, bool is_variable, ArgRegs &regs, PassedArgs &out) {
  const QualType type = body[id].type;
  PassInfo pass = l.classifyArgument(type, regs);
  // va_arg expects a packed struct of vectors at the alignment of the struct, not at that of its parts.
  if (is_variable && m.target.isMacOS() && pass.kind == PassInfo::Parts && pass.stride == 16 &&
      alignOf(type->canonical) < 16)
    pass.kind = PassInfo::Memory;
  if (pass.kind == PassInfo::Reference && body[id].is(NodeKind::Load) && body[id].extra) {
    // Whoever made it destroys it.
    out.values.push_back(materialize(lvalue(body[id].a).address));
    out.params.push_back({l.ptr, Extension::None, false, 0, 0});
    return;
  }
  if (pass.kind == PassInfo::Reference) {
    const Place p = temporary(type);
    out.has_object = true;
    initialize(p, id);
    requireBlock();
    if (type->isRecord() && type->record->isDestroyedByCallee())
      pushUntilCall(type, p.address, out);
    else if (needsDestructor(type))
      pushDestroy(type, p.address, true);
    out.values.push_back(materialize(p.address));
    out.params.push_back({l.ptr, Extension::None, false, 0, 0});
    return;
  }
  if (isInMemory(type) || type->isComplex() || type->isVector()) {
    Place p;
    if (type->isRecord() && type->record->isDestroyedByCallee() && !body[id].is(NodeKind::Load)) {
      p = temporary(type);
      initialize(p, id);
      requireBlock();
      pushUntilCall(type, p.address, out);
    } else if (isInMemory(type)) {
      p = aggregate(id);
    } else if (type->isVector()) {
      p = vectorPlace(scalar(id), type);
      if (pass.kind == PassInfo::Direct) {
        out.values.push_back(loadValue(pass.parts[0], p.address.base, p.align));
        out.params.push_back({pass.parts[0], Extension::None, false, 0, 0});
        return;
      }
    } else {
      ComplexValue v = value(id);
      if (pass.kind == PassInfo::Direct) {
        OpId x = append(Opcode::InsertElement, pass.parts[0], 0, {poison(pass.parts[0]), v.real, longInteger(0)});
        out.values.push_back(append(Opcode::InsertElement, pass.parts[0], 0, {x, v.imaginary, longInteger(1)}));
        out.params.push_back({pass.parts[0], Extension::None, false, 0, 0});
        return;
      }
      p = temporary(type);
      storeComplex(p, v);
    }
    if (pass.kind == PassInfo::Parts)
      return passParts(p, pass, out);
    if (pass.kind == PassInfo::Memory) {
      // The alignment of a typedef does not count: `typedef struct S T __attribute__((aligned(32)))`.
      const uint8_t align = std::countr_zero(std::max(8u, alignOf(type->canonical)));
      out.has_object = true;
      out.values.push_back(materialize(p.address));
      out.params.push_back({l.ptr, Extension::None, false, uint32_t(sizeOf(type)), align});
    }
    return;
  }
  OpId v = scalar(id);
  if (type->isBitInt() && f[v].type != pass.parts[0])
    v = append(isSigned(type) ? Opcode::SExt : Opcode::ZExt, pass.parts[0], 0, {v});
  out.values.push_back(v);
  out.params.push_back({pass.parts[0], pass.ext, false, 0, 0});
}

static bool returnsTwice(std::string_view name) {
  return name == "setjmp" || name == "_setjmp" || name == "sigsetjmp" || name == "__sigsetjmp" || name == "vfork" ||
         name == "getcontext";
}

// The object that a member function is called on, and the function if that depends on it.
void FunctionLowering::setObject(const Node &call, Callee &callee) {
  const Node &pointer = body[call.a];
  callee.object = scalar(body.list(call)[0]);
  if (pointer.is(NodeKind::VirtualCallee))
    callee.address = loadValue(l.ptr, pointerOffset(tablePointer(callee.object), l.tableOffset(*callee.function)), 8);
  else if (pointer.is(NodeKind::MemberCallee))
    callee.address = methodAddress(pointer.a, callee.object);
}

OpId FunctionLowering::call(const Node &n, const Place *to, bool must_tail) {
  const Node &pointer = body[n.a];
  std::span<const NodeId> args = body.list(n);
  Callee callee{.type = pointer.type.element(), .must_tail = must_tail};
  if (pointer.is(NodeKind::Decay) && body[pointer.a].is(NodeKind::DeclRef))
    callee.function = as<Function>(body[pointer.a].decl);
  else if (pointer.is(NodeKind::VirtualCallee))
    callee.function = as<Function>(pointer.decl);
  if (pointer.is(NodeKind::MemberCallee) || (callee.function && isMethod(*callee.function))) {
    if (n.extra)
      callee.object = poison(l.ptr);
    else
      setObject(n, callee);
    args = args.subspan(1);
  }
  if (n.extra)
    callee.assignment = &n;
  if (callee.address == OpId::None && !pointer.is(NodeKind::VirtualCallee))
    callee.address = scalar(n.a);
  return call(callee, args, n.type, to);
}

#define FLOATS(name)                                                                                                   \
  case Builtin::name:                                                                                                  \
  case Builtin::name##f:                                                                                               \
  case Builtin::name##l

// What a call of a function of the library does, if it is less than what it could do.
static void setLibraryEffects(Builtin id, bool has_errno, CallInfo &info) {
  auto set = [&](bool is_removable, bool reads, bool writes) {
    info.writes_hidden = !is_removable, info.reads = reads, info.writes = writes;
    info.may_unwind = info.may_not_return = false;
  };
  switch (id) {
  case Builtin::malloc:
  case Builtin::calloc:
  case Builtin::strdup:
  case Builtin::strndup:
    set(false, true, false);
    info.returns_no_alias = true;
    return;
  case Builtin::memcmp:
  case Builtin::bcmp:
  case Builtin::strlen:
  case Builtin::strcmp:
  case Builtin::strncmp:
  case Builtin::strcasecmp:
  case Builtin::strncasecmp:
  case Builtin::strspn:
  case Builtin::strcspn:
    set(true, true, false);
    info.may_free = false;
    info.no_capture = 3;
    return;
  case Builtin::memchr:
  case Builtin::strchr:
  case Builtin::strrchr:
  case Builtin::index:
  case Builtin::rindex:
  case Builtin::strstr:
  case Builtin::strpbrk:
  case Builtin::isalnum:
  case Builtin::isalpha:
  case Builtin::iscntrl:
  case Builtin::isdigit:
  case Builtin::isgraph:
  case Builtin::islower:
  case Builtin::isprint:
  case Builtin::ispunct:
  case Builtin::isspace:
  case Builtin::isupper:
  case Builtin::isxdigit:
  case Builtin::tolower:
  case Builtin::toupper:
    return set(true, true, false);
    FLOATS(floor)
        : FLOATS(ceil)
        : FLOATS(trunc)
        : FLOATS(rint)
        : FLOATS(nearbyint)
        : FLOATS(round)
        : FLOATS(roundeven) : FLOATS(fmin) : FLOATS(fmax) : FLOATS(cbrt) : return set(true, false, false);
    FLOATS(sqrt)
        : FLOATS(sin)
        : FLOATS(cos)
        : FLOATS(tan)
        : FLOATS(asin)
        : FLOATS(acos)
        : FLOATS(atan)
        : FLOATS(atan2)
        : FLOATS(sinh)
        : FLOATS(cosh)
        : FLOATS(tanh)
        : FLOATS(asinh)
        : FLOATS(acosh)
        : FLOATS(atanh)
        : FLOATS(exp)
        : FLOATS(exp2)
        : FLOATS(exp10)
        : FLOATS(expm1)
        : FLOATS(log)
        : FLOATS(log2)
        : FLOATS(log10)
        : FLOATS(log1p)
        : FLOATS(logb)
        : FLOATS(pow)
        : FLOATS(fmod)
        : FLOATS(remainder)
        : FLOATS(hypot)
        : FLOATS(fdim)
        : FLOATS(fma)
        : FLOATS(ldexp)
        : FLOATS(scalbn)
        : FLOATS(ilogb)
        : FLOATS(lrint)
        : FLOATS(llrint)
        : FLOATS(lround)
        : FLOATS(llround)
        : FLOATS(nextafter)
        : FLOATS(erf) : FLOATS(erfc) : FLOATS(tgamma) : if (!has_errno) return set(true, false, false);
    set(!info.writes_hidden, false, info.writes);
    info.writes_only_errno = true;
    return;
  default:
    return;
  }
}

// The functions of the library that the passes know.
static std::optional<Intrinsic> libraryFunction(Builtin id) {
  switch (id) {
  case Builtin::pow:
    return Intrinsic::Pow;
  case Builtin::bcmp:
  case Builtin::memcmp:
    return Intrinsic::Memcmp;
  case Builtin::strcmp:
    return Intrinsic::Strcmp;
  case Builtin::strcpy:
    return Intrinsic::Strcpy;
  case Builtin::strlen:
    return Intrinsic::Strlen;
  case Builtin::strncmp:
    return Intrinsic::Strncmp;
  case Builtin::strnlen:
    return Intrinsic::Strnlen;
  default:
    return std::nullopt;
  }
}

// An intrinsic that is the same as a function of the library.
static std::optional<Intrinsic> intrinsicOf(Builtin id, bool has_errno, bool has_fma) {
  switch (id) {
  case Builtin::fma:
  case Builtin::fmaf:
    return has_fma ? std::optional(Intrinsic::Fma) : std::nullopt;
  case Builtin::sqrt:
  case Builtin::sqrtf:
    return has_errno ? std::nullopt : std::optional(Intrinsic::Sqrt);
  case Builtin::floor:
  case Builtin::floorf:
    return Intrinsic::Floor;
  case Builtin::ceil:
  case Builtin::ceilf:
    return Intrinsic::Ceil;
  case Builtin::trunc:
  case Builtin::truncf:
    return Intrinsic::FTrunc;
  case Builtin::rint:
  case Builtin::rintf:
    return Intrinsic::Rint;
  case Builtin::nearbyint:
  case Builtin::nearbyintf:
    return Intrinsic::NearbyInt;
  case Builtin::round:
  case Builtin::roundf:
    return Intrinsic::Round;
  case Builtin::roundeven:
  case Builtin::roundevenf:
    return Intrinsic::RoundEven;
  case Builtin::fmin:
  case Builtin::fminf:
    return Intrinsic::MinNum;
  case Builtin::fmax:
  case Builtin::fmaxf:
    return Intrinsic::MaxNum;
  default:
    return {};
  }
}

static Builtin libraryFunction(const Function *f) {
  const bool is_library =
      f && !f->is_defined && f->linkage == hir::Linkage::External && f->attrs.rare->asm_name.empty();
  return Builtin(is_library ? f->builtin : 0);
}

size_t FunctionLowering::passArguments(std::span<const NodeId> source, size_t num_params, ArgRegs &regs,
                                       PassedArgs &out) {
  const size_t num_opaque = opaque_values.size();
  SmallVector<size_t, 8> first_values;
  size_t end = 0;
  for (NodeId a : source) {
    first_values.push_back(out.values.size());
    // For pass_object_size: the size of the object that an earlier argument points to.
    if (body[a].is(NodeKind::BuiltinCall) && (Builtin(body[a].extra) == Builtin::object_size ||
                                              Builtin(body[a].extra) == Builtin::dynamic_object_size))
      if (const NodeId pointer = body.list(body[a])[0]; body[pointer].is(NodeKind::Opaque))
        if (const auto i = std::ranges::find(source, body[pointer].a); i != source.end())
          opaque_values.push_back({pointer, {out.values[first_values[i - source.begin()]], OpId::None}});
    passArgument(a, first_values.size() > num_params, regs, out);
    if (first_values.size() == num_params)
      end = out.params.size();
    requireBlock();
  }
  opaque_values.resize(num_opaque);
  return end;
}

// `to`: where a result in memory goes.
OpId FunctionLowering::call(Callee callee, std::span<const NodeId> source, QualType result_type, const Place *to) {
  const QualType type = callee.type;
  const Function *function = callee.function;
  const Builtin builtin = libraryFunction(function);
  if (const auto same = intrinsicOf(builtin, l.options.math_errno, l.hasFMA());
      same && type->has_prototype && !body.is_strict_fp) {
    std::vector<OpId> operands;
    for (NodeId a : source)
      operands.push_back(scalar(a));
    return intrinsic(*same, l.valueType(result_type), operands);
  }
  const PassInfo pass = l.classifyResult(result_type, type->convention);
  PassedArgs args;
  ArgRegs regs{.convention = type->convention};
  if (pass.kind == PassInfo::Memory) {
    args.values.push_back(materialize(to->address));
    args.params.push_back({l.ptr, Extension::None, true, 0, 0});
    --regs.num_gp;
  }
  for (OpId v : {callee.object, callee.vtt})
    if (v != OpId::None) {
      args.values.push_back(v);
      args.params.push_back({l.ptr, Extension::None, false, 0, 0});
      --regs.num_gp;
    }
  size_t num_fixed = args.params.size();
  PassedArgs last;
  if (callee.assignment && callee.object == OpId::None && source.size() > 1) {
    ArgRegs rest = regs;
    l.classifyArgument(body[source[0]].type, rest);
    passArguments(source.subspan(1), source.size(), rest, last);
    source = source.first(1);
  }
  if (const size_t end = passArguments(source, type->has_prototype ? type->params.size() : source.size(), regs, args))
    num_fixed = end;
  args.values.append(last.values.begin(), last.values.end());
  args.params.append(last.params.begin(), last.params.end());
  // Those of `last` are in front.
  for (SmallVector<size_t, 2> *own : {&args.cleanups, &last.cleanups})
    for (size_t i = own->size(); i--;)
      deactivate((*own)[i]);
  if (callee.assignment && callee.object != OpId::None) {
    setObject(*callee.assignment, callee);
    args.values[pass.kind == PassInfo::Memory] = callee.object;
  }

  Param result{l.void_type, pass.ext, false, 0, 0};
  if (pass.kind == PassInfo::Direct || pass.kind == PassInfo::Parts)
    result.type = l.typeOfParts(pass);
  else if (function && isStructor(*function))
    result.type = l.structorResult(Variant::Complete);
  CallInfo info;
  info.abi = l.signatureId(args.params, result, type->is_variadic || !type->has_prototype, type->convention);
  info.signature = !type->has_prototype ? l.signatureId(args.params, result, false, type->convention)
                   : type->is_variadic  ? l.signatureId(std::span<const Param>(args.params).first(num_fixed), result,
                                                        true, type->convention)
                                        : info.abi;
  for (size_t i = 0; i != args.params.size() && i != 32; ++i)
    info.no_write |= uint32_t(args.params[i].by_val_size != 0) << i;
  info.may_unwind = l.options.exceptions && !type.isNoexcept();
  info.no_cf_check = type->no_cf_check;
  bool is_noreturn = type->is_noreturn;
  if (function) {
    const EntityAttributes &a = function->attrs;
    is_noreturn |= a.is_noreturn;
    info.may_unwind &= !a.nothrow && !function->type.isNoexcept();
    if ((a.is_const || a.is_pure) && !body.is_strict_fp && !is_noreturn) {
      info.writes = info.writes_hidden = info.may_free = info.may_not_return = false;
      info.reads = !a.is_const || pass.kind == PassInfo::Memory;
      if (pass.kind == PassInfo::Memory)
        info.writes = true;
    }
    info.returns_no_alias = a.is_malloc && result.type == l.ptr;
    info.no_tail = a.rare->not_tail_called;
    info.returns_twice = a.returns_twice || (function->name && returnsTwice(function->name->name));
    info.no_inline = info.returns_twice;
    // Inlined, the instructions of the callee would be where the processor may lack them.
    if (function->attrs.x86_features & ~this->info.x86_features) {
      if (a.always_inline)
        fail("a call of an always_inline function that needs a target feature the caller lacks");
      info.no_inline = true;
    }
    info.is_pinned = info.returns_twice;
    if (!body.is_strict_fp)
      setLibraryEffects(builtin, l.options.math_errno, info);
    if (const std::optional<Intrinsic> known = libraryFunction(builtin))
      info.kind = *known;
  }
  args.values.push_back(callee.address);
  // In a function that it is inlined into, it is no tail call.
  info.must_tail = callee.must_tail, info.is_pinned |= callee.must_tail;
  if (callee.must_tail && (args.has_object || last.has_object || (info.may_unwind && unwindLabel() != LabelId::None)))
    l.fail("'musttail' for this call");
  OpId v = callOrInvoke(result.type, args.values, info);
  if (is_noreturn) {
    unreachable();
    requireBlock();
    return poison(result.type);
  }
  return v;
}

PassInfo FunctionLowering::classifyResultOf(const Node &n) const {
  return l.classifyResult(n.type, n.is(NodeKind::Call) ? body[n.a].type.element()->convention : CallConv::Default);
}

// The result is a record or a complex number.
Place FunctionLowering::callForObject(const Node &n, const Place *to) {
  const PassInfo pass = classifyResultOf(n);
  const Place p = to ? *to : temporary(n.type);
  OpId v = call(n, &p);
  if (pass.kind == PassInfo::Direct && writableSizeOf(p) == sizeOf(n.type))
    storeValue(v, materialize(p.address), p.align);
  else if (pass.kind == PassInfo::Direct || pass.kind == PassInfo::Parts)
    storeParts(v, pass, p);
  return p;
}

OpId FunctionLowering::libraryCall(std::string_view name, TypeId result, std::span<const OpId> args, bool is_pure) {
  std::vector<Param> params;
  std::vector<OpId> operands(args.begin(), args.end());
  for (OpId a : args)
    params.push_back({f[a].type, Extension::None, false, 0, 0});
  CallInfo info;
  info.abi = info.signature = l.signatureId(params, {result, Extension::None, false, 0, 0}, false);
  info.reads = info.writes = info.writes_hidden = info.may_free = !is_pure;
  info.may_not_return = info.may_unwind = false;
  operands.push_back(symbolAddress(l.librarySymbol(name)));
  return append(Opcode::Call, result, 0, operands, l.callId(info));
}

// Returns where the next argument is. A va_list of Apple is a pointer to the arguments, which are on the stack.
OpId FunctionLowering::nextArgument(OpId list, QualType type, uint64_t align, const PassInfo &pass) {
  const bool is_reference = pass.kind == PassInfo::Reference;
  const uint64_t size = is_reference ? 8 : sizeOf(type);
  OpId address = loadValue(l.ptr, list, 8);
  // The caller aligns the floats, doubles or vectors of 8 bytes of a class, not the class: alignas(16) has no effect.
  const IK kind = m.types[pass.parts[0]].kind;
  if (!is_reference && align > 8 && kind != IK::Float &&
      !(kind == IK::Vector && pass.kind == PassInfo::Parts && pass.stride == 8))
    address = intrinsic(Intrinsic::PtrMask, l.ptr, {pointerOffset(address, 15), longInteger(-16)});
  storeValue(pointerOffset(address, (size + 7) & -8), list, 8);
  return is_reference ? loadValue(l.ptr, address, 8) : address;
}

// Returns where the next argument is. The fields of a va_list are gp_offset, fp_offset, overflow_arg_area and
// reg_save_area.
OpId FunctionLowering::vaArg(const Node &n) {
  const QualType type = n.type;
  ArgRegs regs;
  const PassInfo pass = l.classifyArgument(type, regs);
  // The caller does not see the alignment of a typedef: `typedef __int128 T __attribute__((aligned(8)))`.
  const uint64_t size = sizeOf(type);
  const uint64_t align = pass.kind == PassInfo::Direct ? size : alignOf(type->canonical);
  const unsigned num_gp = ArgRegs().num_gp - regs.num_gp, num_fp = ArgRegs().num_fp - regs.num_fp;
  OpId list = scalar(n.a);
  if (pass.kind == PassInfo::Ignore)
    return temporary(type).address.base;
  if (m.target.isMacOS())
    return nextArgument(list, type, align, pass);

  OwnedVec<Incoming> places;
  const LabelId on_stack = newLabel(), end = newLabel();
  OpId overflow = pointerOffset(list, 8);
  if (num_gp || num_fp) {
    const LabelId in_registers = newLabel();
    OpId gp_offset{}, fp_offset{}, fits = OpId::None;
    OpId fp_field = pointerOffset(list, 4);
    if (num_gp) {
      gp_offset = loadValue(l.i32, list, 8);
      fits = compare(5, gp_offset, integer(l.i32, 48 - 8 * num_gp));
    }
    if (num_fp) {
      fp_offset = loadValue(l.i32, fp_field, 4);
      OpId c = compare(5, fp_offset, integer(l.i32, 176 - 16 * num_fp));
      fits = num_gp ? append(Opcode::And, l.i1, 0, {fits, c}) : c;
    }
    branch(fits, in_registers, on_stack);
    place(in_registers);
    OpId area = loadValue(l.ptr, pointerOffset(list, 16), 8), address;
    auto place_of = [&](OpId offset) {
      return append(Opcode::GEP, l.ptr, 0, {area, append(Opcode::ZExt, l.i64, 0, {offset})}, 1);
    };
    // Slots of numbers have 8 bytes and that alignment, those of floats 16.
    if (!pass.is_high_only && (num_fp ? num_fp == 1 && !num_gp : align <= 8)) {
      address = place_of(num_fp ? fp_offset : gp_offset);
    } else {
      // Its parts are not where the object has them.
      const Place copy = temporary(type);
      address = copy.address.base;
      OpId gp = num_gp ? place_of(gp_offset) : OpId::None, fp = num_fp ? place_of(fp_offset) : OpId::None;
      int64_t gp_at = 0, fp_at = 0;
      for (unsigned i = 0; i != pass.num_parts; ++i) {
        const TypeId part_type = pass.parts[i];
        const IK kind = m.types[part_type].kind;
        const bool is_gp = kind == IK::Int || kind == IK::Ptr || kind == IK::WideInt;
        OpId from = is_gp ? pointerOffset(gp, gp_at) : pointerOffset(fp, fp_at);
        (is_gp ? gp_at : fp_at) += is_gp ? 8 : 16;
        storeValue(loadValue(part_type, from, 8), pointerOffset(address, pass.offsetOf(i)), 8);
      }
    }
    if (num_gp)
      storeValue(arithmetic(Opcode::Add, gp_offset, integer(l.i32, 8 * num_gp)), list, 8);
    if (num_fp)
      storeValue(arithmetic(Opcode::Add, fp_offset, integer(l.i32, 16 * num_fp)), fp_field, 4);
    places.push({OpId::None, block, address});
    branch(end);
    place(on_stack);
  }
  OpId address = loadValue(l.ptr, overflow, 8);
  if (align > 8)
    address = intrinsic(Intrinsic::PtrMask, l.ptr, {pointerOffset(address, align - 1), longInteger(-int64_t(align))});
  storeValue(pointerOffset(address, (size + 7) & -8), overflow, 8);
  places.push({OpId::None, block, address});
  branch(end);
  place(end);
  return phi(l.ptr, {places.begin(), places.size()});
}
