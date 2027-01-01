//===- Exceptions.cpp - Cleanups, handlers and throw ----------------------===//
// A call that may throw is an Invoke if a cleanup or handler is around it. Its landing pad stores the exception to two
// slots and goes to the dispatch block of the innermost cleanup; those blocks form a chain that ends with Resume. They
// are made when the cleanup is removed, and only if something refers to them.
#include "Lower/FunctionLowering.h"

using namespace lamvil;
using namespace lamvil::hir;

//===----------------------------------------------------------------------===//
// Calls that may throw
//===----------------------------------------------------------------------===//

// The number of the innermost cleanup for exceptions among the first `count`, + 1; or 0.
size_t FunctionLowering::innermostUnwinding(size_t count) const {
  count = std::min(count, cleanups.size());
  while (count && !cleanups[count - 1].is_unwinding)
    --count;
  return count;
}

// Where a call goes that throws, or None.
FunctionLowering::LabelId FunctionLowering::unwindLabel() {
  if (!l.options.exceptions)
    return LabelId::None;
  if (is_unwinding) {
    if (terminate_label == LabelId::None)
      terminate_label = newLabel();
    return terminate_label;
  }
  const size_t count = innermostUnwinding(unwind_limit);
  if (!count)
    return LabelId::None;
  if (cleanups[count - 1].pad == LabelId::None)
    cleanups[count - 1].pad = newLabel();
  return cleanups[count - 1].pad;
}

OpId FunctionLowering::callOrInvoke(TypeId type, std::span<const OpId> operands, CallInfo info) {
  if (const Op &callee = f[operands.back()]; callee.opc == Opcode::ConstSymbol)
    info.callee = callee.extra;
  const LabelId pad = info.may_unwind && !info.is_intrinsic ? unwindLabel() : LabelId::None;
  if (pad == LabelId::None)
    return append(Opcode::Call, type, 0, operands, l.callId(info));
  const LabelId next = newLabel();
  OpId v = append(Opcode::Invoke, type, 0, operands, l.callId(info));
  setSuccessors(std::array{next, pad});
  place(next);
  return v;
}

OpId FunctionLowering::simpleCall(OpId callee, TypeId result, std::initializer_list<OpId> args, bool may_unwind) {
  std::vector<Param> params;
  std::vector<OpId> operands(args);
  for (OpId a : args)
    params.push_back({f[a].type, Extension::None, false, 0, 0});
  CallInfo info;
  info.abi = info.signature = l.signatureId(params, {result, Extension::None, false, 0, 0}, false);
  info.may_unwind = may_unwind && l.options.exceptions;
  operands.push_back(callee);
  return callOrInvoke(result, operands, info);
}

//===----------------------------------------------------------------------===//
// Landing pads
//===----------------------------------------------------------------------===//

// The block where an exception continues that the cleanups from `count` on have seen.
FunctionLowering::LabelId FunctionLowering::dispatchOf(size_t count) {
  count = innermostUnwinding(count);
  LabelId &label = count ? cleanups[count - 1].dispatch : resume_label;
  if (label == LabelId::None)
    label = newLabel();
  return label;
}

// The landing pad for calls inside of the first `count` cleanups. The block stays open. `catches_all`: nothing gets
// further.
void FunctionLowering::landingPad(LabelId label, size_t count, bool catches_all) {
  if (exception_slot == OpId::None) {
    exception_slot = newStackSlot(l.ptr, 8);
    selector_slot = newStackSlot(l.i32, 4);
  }
  info.personality = l.librarySymbol(l.options.is_cxx ? "__gxx_personality_v0" : "__gcc_personality_v0") + 1;
  place(label);
  std::vector<OpId> clauses;
  bool has_cleanup = false;
  for (size_t i = count; i-- && !catches_all;) {
    const Cleanup &c = cleanups[i];
    if (!c.is_unwinding)
      continue;
    if (c.kind == Cleanup::Terminate) {
      catches_all = true;
    } else if (c.kind == Cleanup::Filter) {
      clauses.push_back(filterClause());
    } else if (c.kind == Cleanup::Try && c.node == NodeId::None) {
      catches_all = true;
    } else if (c.kind == Cleanup::Try) {
      for (NodeId h : body.list(body[c.node])) {
        const QualType type = body[h].type;
        if (type->isVoid()) {
          catches_all = true;
          break;
        }
        OpId clause = symbolAddress(l.typeInfoSymbol(type));
        if (std::find(clauses.begin(), clauses.end(), clause) == clauses.end())
          clauses.push_back(clause);
      }
    } else {
      has_cleanup = true;
    }
  }
  if (catches_all)
    clauses.push_back(f.getConst(Opcode::ConstNull, l.ptr, 0));
  const TypeId type = l.pairType(l.ptr, l.i32);
  OpId v = append(Opcode::LandingPad, type, has_cleanup || !catches_all ? unsigned(lamvil::Cleanup) : 0, clauses);
  storeValue(extract(v, 0, l.ptr), exception_slot, 8);
  storeValue(extract(v, 1, l.i32), selector_slot, 4);
}

OpId FunctionLowering::filterClause() {
  const uint32_t num_types = body.thrown.size();
  TypeInfo type{lamvil::TypeKind::Array, 0, 8 * num_types};
  type.num_fields = num_types, type.element = l.ptr;
  return f.getConst(Opcode::ConstOpaque, l.m.types.push(type),
                    uint64_t(l.typeInfoList({body.thrown.begin(), num_types})) << 32);
}

// `c` was the last cleanup: makes its blocks for exceptions.
void FunctionLowering::emitUnwinding(Cleanup c) {
  if (c.pad == LabelId::None && c.dispatch == LabelId::None)
    return;
  const BlockId outer_block = std::exchange(block, BlockId::None);
  const bool was_dead = std::exchange(is_dead_block, false);
  const size_t count = cleanups.size();
  if (c.dispatch == LabelId::None)
    c.dispatch = newLabel();
  if (c.pad != LabelId::None) {
    cleanups.push_back(c);
    landingPad(c.pad, count + 1);
    cleanups.pop_back();
    branch(c.dispatch);
  }
  place(c.dispatch);
  if (c.kind == Cleanup::Terminate) {
    terminate();
  } else if (c.kind == Cleanup::Filter) {
    // Its exceptions have a negative number.
    const LabelId unexpected = newLabel();
    const OpId selector = loadValue(l.i32, selector_slot, 4);
    branch(compare(unsigned(Pred::SLT), selector, integer(l.i32, 0)), unexpected, dispatchOf(count));
    place(unexpected);
    runtimeCall("__cxa_call_unexpected", l.void_type, {loadValue(l.ptr, exception_slot, 8)}, true);
    unreachable();
  } else {
    const bool outer_unwinding = std::exchange(is_unwinding, true);
    runCleanup(c);
    is_unwinding = outer_unwinding;
    // Those that nothing destroys end on the way to the next cleanup.
    for (size_t i = count; i-- && !cleanups[i].is_unwinding && block != BlockId::None;)
      if (cleanups[i].kind == Cleanup::EndLifetime)
        runCleanup(cleanups[i]);
    branch(dispatchOf(count));
  }
  block = outer_block, is_dead_block = was_dead;
}

// The exception in the slot ends the program.
void FunctionLowering::terminate() {
  if (l.options.is_cxx)
    runtimeCall("__cxa_begin_catch", l.ptr, {loadValue(l.ptr, exception_slot, 8)});
  runtimeCall(l.options.is_cxx ? "_ZSt9terminatev" : "abort", l.void_type, {});
  unreachable();
}

//===----------------------------------------------------------------------===//
// Cleanups
//===----------------------------------------------------------------------===//

// A flag for what only one arm of a conditional operator makes. 0 before that.
OpId FunctionLowering::activeFlag(bool is_active) {
  OpId flag = newSlot(l.i8, 1);
  if (conditional_block != BlockId::None) {
    OpId store = f.create(Opcode::Store, l.void_type, 0, std::array{integer(l.i8, 0), flag});
    f.insertBefore(f.last(conditional_block), store);
  }
  if (is_active)
    storeValue(integer(l.i8, 1), flag, 1);
  return flag;
}

FunctionLowering::Cleanup &FunctionLowering::pushCleanup(Cleanup c) {
  c.is_unwinding &= l.options.exceptions;
  c.scope = scope;
  if (conditional_block != BlockId::None && c.kind != Cleanup::Try && c.kind != Cleanup::Terminate) {
    // Values of the arm do not reach the end of the full-expression.
    auto spill = [&](OpId &v) {
      const TypeId type = f[v].type;
      const uint32_t align = std::min<uint64_t>(16, m.types[type].size);
      OpId slot = newSlot(type, align);
      storeValue(v, slot, align);
      v = slot;
    };
    if (c.kind == Cleanup::Free || c.kind == Cleanup::FreeException) {
      c.is_spilled = true;
      spill(c.value);
      for (OpId &v : c.args)
        spill(v);
    } else if (c.kind == Cleanup::Destroy || c.kind == Cleanup::DestroyElements) {
      const Op &base = f[c.address.base];
      c.is_spilled =
          base.opc != Opcode::Alloca && base.opc != Opcode::Arg && !isConstant(base.opc) && base.block != BlockId(0);
      if (c.is_spilled)
        spill(c.address.base);
    }
    c.active = activeFlag(true);
  }
  c.added_in = block;
  c.added_after = block == BlockId::None ? OpId::None : f.last(block);
  cleanups.push_back(std::move(c));
  return cleanups.back();
}

// `call`: Lowering::lifetime_start or lifetime_end.
void FunctionLowering::markLifetime(OpId slot, uint32_t call) {
  append(Opcode::Call, l.void_type, 0, {slot, f.getConst(Opcode::ConstPoison, l.ptr, 0)}, call);
}

void FunctionLowering::beginLifetime(OpId slot) {
  if (l.lifetime_start == ~0u || block == BlockId::None || f[slot].opc != Opcode::Alloca)
    return;
  markLifetime(slot, l.lifetime_start);
  // Without a flag in one arm of a conditional operator: the end does no harm to what has not begun.
  Cleanup c{.kind = Cleanup::EndLifetime, .scope = scope};
  c.value = slot;
  cleanups.push_back(std::move(c));
}

// `is_normal`: not only for exceptions and jumps.
void FunctionLowering::pushDestroy(QualType type, Address address, bool is_normal, const Variable *variable) {
  Cleanup c{.kind = Cleanup::Destroy, .scope = scope};
  c.is_normal = is_normal, c.is_unwinding = true, c.is_jumping = !is_normal;
  c.type = type, c.address = address, c.variable = variable;
  if (is_normal || canLeaveExpressions())
    pushCleanup(std::move(c));
}

// For exceptions and jumps until the array belongs to someone. Returns the slot for how many innermost elements exist.
OpId FunctionLowering::pushDestroyElements(QualType element, OpId begin, OpId count) {
  const OpId done = newSlot(l.i64, 8);
  storeValue(count, done, 8);
  Cleanup c{.kind = Cleanup::DestroyElements, .scope = scope};
  c.is_normal = false, c.is_unwinding = true, c.is_jumping = true;
  c.type = elementOf(element), c.address = {begin, 0}, c.value = done;
  pushCleanup(std::move(c));
  return done;
}

// The temporaries that the full-expression leaves belong to the scope now.
void FunctionLowering::keepExtended() {
  for (Cleanup &c : extended) {
    c.is_normal = true, c.is_jumping = false;
    c.added_in = block, c.added_after = f.last(block);
    cleanups.push_back(std::move(c));
  }
}

void FunctionLowering::deactivate(size_t index) {
  if (std::all_of(cleanups.begin() + index + 1, cleanups.end(),
                  [](const Cleanup &c) { return c.kind == Cleanup::EndLifetime; })) {
    const Cleanup c = std::move(cleanups[index]);
    cleanups.erase(cleanups.begin() + index);
    return emitUnwinding(c);
  }
  Cleanup &c = cleanups[index];
  if (c.active == OpId::None) {
    // It was active from its beginning.
    c.active = newSlot(l.i8, 1);
    OpId store = f.create(Opcode::Store, l.void_type, 0, std::array{integer(l.i8, 1), c.active});
    const OpId next = c.added_after == OpId::None ? f.first(c.added_in) : f.next(c.added_after);
    if (next == OpId::None)
      f.append(c.added_in, store);
    else
      f.insertBefore(next, store);
  }
  if (block != BlockId::None)
    storeValue(integer(l.i8, 0), c.active, 1);
}

// Does what the cleanup is for, on the way that the block is on.
void FunctionLowering::runCleanup(const Cleanup &c) {
  LabelId end = LabelId::None;
  if (c.active != OpId::None && c.kind != Cleanup::Try) {
    const LabelId start = newLabel();
    end = newLabel();
    branch(compare(1, loadValue(l.i8, c.active, 1), integer(l.i8, 0)), start, end);
    place(start);
  }
  auto reload = [&](OpId v, TypeId type) {
    return c.is_spilled ? loadValue(type, v, std::min<uint64_t>(16, m.types[type].size)) : v;
  };
  Address address = c.address;
  if (c.kind == Cleanup::Destroy || c.kind == Cleanup::DestroyElements)
    address.base = reload(address.base, l.ptr);
  switch (c.kind) {
  case Cleanup::RestoreStack:
    intrinsic(Intrinsic::StackRestore, l.void_type, {c.value}, true);
    break;
  case Cleanup::CallFunction: {
    const Function &function = *c.variable->attrs.rare->cleanup;
    CallInfo call;
    const Param param{l.ptr, Extension::None, false, 0, 0};
    const PassInfo pass = l.classifyResult(function.type.element(), function.type->convention);
    if (pass.kind != PassInfo::Ignore && pass.kind != PassInfo::Direct)
      l.fail("result of a cleanup function");
    const TypeId type = pass.kind == PassInfo::Direct ? pass.parts[0] : l.void_type;
    call.abi = call.signature =
        l.signatureId({&param, 1}, {type, pass.ext, false, 0, 0}, false, function.type->convention);
    call.may_unwind = l.options.exceptions;
    callOrInvoke(type, std::array{slotOf(*c.variable), entityAddress(function)}, call);
    break;
  }
  case Cleanup::Destroy:
    destroy(c.type, address, c.variant, c.part);
    break;
  case Cleanup::DestroyElements:
    destroyElements(c.type, materialize(address), loadValue(l.i64, c.value, 8));
    break;
  case Cleanup::Free: {
    std::vector<OpId> operands{reload(c.value, l.ptr)};
    for (size_t i = 0; i != c.args.size(); ++i)
      operands.push_back(reload(c.args[i], c.params[i].type));
    std::vector<Param> params{{l.ptr, Extension::None, false, 0, 0}};
    params.insert(params.end(), c.params.begin(), c.params.end());
    CallInfo call;
    call.abi = call.signature =
        l.signatureId(params, {l.void_type, Extension::None, false, 0, 0}, false, c.function->type->convention);
    call.may_unwind = c.may_unwind;
    operands.push_back(entityAddress(*c.function));
    callOrInvoke(l.void_type, operands, call);
    break;
  }
  case Cleanup::FreeException:
    runtimeCall("__cxa_free_exception", l.void_type, {reload(c.value, l.ptr)});
    break;
  case Cleanup::EndCatch:
    runtimeCall("__cxa_end_catch", l.void_type, {}, c.may_unwind);
    break;
  case Cleanup::AbortGuard:
    runtimeCall("__cxa_guard_abort", l.void_type, {c.value});
    break;
  case Cleanup::EndLifetime:
    markLifetime(c.value, l.lifetime_end);
    break;
  case Cleanup::LeaveCoroutine: {
    const LabelId done = newLabel();
    returnToOwner(done);
    storeValue(f.getConst(Opcode::ConstNull, l.ptr, 0), frame_pointer, 8);
    storeValue(integer(l.i32, 0), pointerOffset(frame_pointer, frame->number.offset), 4);
    branch(done);
    place(done);
    break;
  }
  case Cleanup::Try:
  case Cleanup::Terminate:
  case Cleanup::Filter:
    break;
  }
  if (end != LabelId::None)
    place(end);
}

void FunctionLowering::popCleanups(size_t num_kept) {
  while (cleanups.size() > num_kept) {
    const size_t index = cleanups.size() - 1;
    if (block != BlockId::None && cleanups[index].is_normal) {
      const size_t outer_limit = std::exchange(unwind_limit, std::min(unwind_limit, index));
      const Cleanup c = cleanups[index];
      runCleanup(c);
      unwind_limit = outer_limit;
    }
    const Cleanup c = std::move(cleanups[index]);
    cleanups.pop_back();
    emitUnwinding(c);
  }
}

//===----------------------------------------------------------------------===//
// Handlers
//===----------------------------------------------------------------------===//

// Goes to the handlers of `c`, which was the last cleanup. False if no exception gets there.
bool FunctionLowering::enterHandlers(Cleanup c) {
  if (c.pad == LabelId::None && c.dispatch == LabelId::None)
    return false;
  if (c.dispatch == LabelId::None)
    c.dispatch = newLabel();
  if (c.pad != LabelId::None) {
    cleanups.push_back(c);
    landingPad(c.pad, cleanups.size());
    cleanups.pop_back();
  }
  place(c.dispatch);
  return true;
}

void FunctionLowering::tryBlock(NodeId id) {
  const Node &n = body[id];
  Cleanup c{.kind = Cleanup::Try, .scope = scope};
  c.is_normal = false, c.is_unwinding = true;
  c.node = id;
  pushCleanup(std::move(c));
  const size_t count = cleanups.size() - 1;
  statement(n.a);
  const LabelId end = newLabel();
  branch(end);
  c = std::move(cleanups.back());
  cleanups.pop_back();
  if (enterHandlers(c)) {
    OpId selector = loadValue(l.i32, selector_slot, 4);
    bool catches_all = false;
    std::vector<LabelId> handlers;
    for (NodeId h : body.list(n)) {
      const LabelId handler = newLabel();
      handlers.push_back(handler);
      if (catches_all)
        continue;
      if (body[h].type->isVoid()) {
        branch(handler);
        catches_all = true;
        continue;
      }
      const LabelId next = newLabel();
      OpId number = intrinsic(Intrinsic::TypeIdFor, l.i32, {symbolAddress(l.typeInfoSymbol(body[h].type))});
      branch(compare(0, selector, number), handler, next);
      place(next);
    }
    if (!catches_all)
      branch(dispatchOf(count));
    size_t i = 0;
    for (NodeId h : body.list(n)) {
      place(handlers[i++]);
      if (block == BlockId::None)
        continue;
      const size_t outer = cleanups.size();
      const uint32_t outer_scope = scope;
      const HandlerInfo &handler = body.handlers[uint32_t(body[h].a)];
      scope = uint32_t(body[handler.block].a);
      beginHandler(body[h]);
      statement(handler.block);
      // The exception goes on after the handler of a constructor or destructor.
      if (n.extra && block != BlockId::None) {
        runtimeCall("__cxa_rethrow", l.void_type, {}, true);
        unreachable();
      }
      popCleanups(outer);
      scope = outer_scope;
      branch(end);
    }
  }
  place(end);
}

// Returns the object. `may_unwind`: its destructor may throw at the end of the handler.
OpId FunctionLowering::beginCatch(OpId exception, bool may_unwind) {
  const OpId object = runtimeCall("__cxa_begin_catch", l.ptr, {exception});
  Cleanup c{.kind = Cleanup::EndCatch, .scope = scope};
  c.is_unwinding = true, c.may_unwind = may_unwind;
  pushCleanup(std::move(c));
  return object;
}

// Gives the variable of the handler its value.
void FunctionLowering::beginHandler(const Node &n) {
  const HandlerInfo &handler = body.handlers[uint32_t(n.a)];
  OpId exception = loadValue(l.ptr, exception_slot, 8);
  const Variable *v = handler.variable;
  const bool copies_bytes = v && v->type->isRecord() && body[handler.init].is(NodeKind::Load);
  if (v && v->type->isRecord() && !copies_bytes) {
    // The copy is made before anything counts as caught; it must not throw.
    OpId object = runtimeCall("__cxa_get_exception_ptr", l.ptr, {exception});
    const size_t count = cleanups.size();
    Cleanup c{.kind = Cleanup::Terminate, .scope = scope};
    c.is_normal = false, c.is_unwinding = true;
    pushCleanup(std::move(c));
    opaque_values.push_back({handler.object, {object, OpId::None}});
    initialize({{slotOf(*v), 0}, v->type.unqualified(), alignOfSlot(*v)}, handler.init);
    opaque_values.pop_back();
    popCleanups(count);
  }
  OpId object = beginCatch(exception, !v || v->type->isRecord() || v->type->isReference());
  if (!v)
    return;
  const Place slot{{slotOf(*v), 0}, v->type, alignOfSlot(*v)};
  if (copies_bytes)
    copyObject(slot, {{object, 0}, v->type, alignOf(v->type)});
  if (v->type->isRecord()) {
    if (needsDestructor(v->type))
      pushDestroy(v->type, slot.address, true);
  } else if (v->type->isReference()) {
    const QualType to = v->type.element();
    if (to->isPointer()) {
      // The runtime gives the pointer itself, converted.
      const Place copy = temporary(to);
      storeValue(object, copy.address.base, 8);
      object = copy.address.base;
    }
    storeValue(object, slot.address.base, slot.align);
  } else if (v->type->isPointer()) {
    storeValue(object, slot.address.base, slot.align);
  } else if (isInMemory(v->type)) {
    copyObject(slot, {{object, 0}, v->type, alignOf(v->type)});
  } else if (v->type->isComplex()) {
    storeComplex(slot, loadComplex({{object, 0}, v->type, alignOf(v->type)}));
  } else {
    store(slot, load({{object, 0}, v->type, alignOf(v->type)}));
  }
  recordVariable(*v);
}

void FunctionLowering::throwException(const Node &n) {
  if (!l.options.exceptions)
    return l.fail("throw without exceptions");
  if (n.a == NodeId::None) {
    runtimeCall("__cxa_rethrow", l.void_type, {}, true);
    return unreachable();
  }
  const QualType type = body[n.a].type;
  OpId object = runtimeCall("__cxa_allocate_exception", l.ptr, {longInteger(sizeOf(type))});
  const size_t index = cleanups.size();
  Cleanup c{.kind = Cleanup::FreeException, .scope = scope};
  c.is_normal = false, c.is_unwinding = true;
  c.value = object;
  pushCleanup(std::move(c));
  initialize({{object, 0}, type, std::max(alignOf(type), 1u)}, n.a);
  if (l.options.is_cxx && index < cleanups.size())
    deactivate(index);
  OpId destructor = f.getConst(Opcode::ConstNull, l.ptr, 0);
  if (needsDestructor(type))
    destructor = symbolAddress(l.symbolOf(*type->record->destructor, Variant::Complete));
  runtimeCall("__cxa_throw", l.void_type, {object, symbolAddress(l.typeInfoSymbol(type)), destructor}, true);
  unreachable();
}
