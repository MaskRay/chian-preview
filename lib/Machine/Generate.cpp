//===- Generate.cpp - Code from selected instructions ---------------------===//
#include "Machine/Generate.h"

namespace lamvil::mir {
// Limit of the total number of live-ins and live-outs of all blocks of a
// function. Register allocation takes about 130 bytes for each of them. The
// largest function in LLVM and SQLite has 360,000.
constexpr size_t max_live_values = 1 << 22;

std::string MachineGenerator::schedule(MIFunction &f, const CFGInfo &cfg) const {
  // One value of a reserved register lives at a time, as of the flags.
  const SmallVector<PhysReg, 3> reserved = reservedIn(f);
  RegUnits units;
  for (PhysReg reg : reserved)
    units |= getUnits(reg);
  const SmallVector<PressureBank, 2> banks = {{getClassUnits(traits.moves.general_class) & ~units},
                                              {getClassUnits(traits.moves.vector_class)}};
  auto recompute = [&](Operation &op, Operation &before) { return recomputeFlags(op, before); };
  auto prepare = [&](Value &flags) { return prepareFlags(flags); };
  ScheduleOptions options;
  options.unspillable = traits.flags;
  options.single_registers = reserved;
  options.recompute = recompute;
  options.prepare = prepare;
  if (std::string problem = scheduleFunction(f, cfg.dominators, options); !problem.empty())
    return problem;

  SmallVector<PhysReg, 4> single(reserved.begin(), reserved.end());
  single.push_back(traits.flags);
  auto is_fused = [&](const Operation &a, const Operation &b) { return fuses(a, b); };
  auto commute = [&](const Operation &op, SmallVectorImpl<std::pair<unsigned, unsigned>> &swaps) {
    getCommutations(op, swaps);
  };
  auto is_separate = [&](const Operation &op) { return hasSeparateResult(op); };
  Liveness live(f, max_live_values);
  if (!live.isComplete())
    return "too many values live across blocks";
  schedulePressure(f, live, banks, single, is_fused, commute, is_separate);
  hoistCallReaders(f, live, banks);
  hoistFlagProducers(f, traits.flags, is_fused);
  finishSchedule(f, live);
  return std::string();
}

// Gives every register value a register, weighing what it costs to use one of
// those that the function has to keep.
std::string MachineGenerator::allocate(const MFunction &in, MIFunction &f, const CFGInfo &cfg, bool verify) const {
  std::unique_ptr<TargetRegAlloc> before;
  std::optional<ValueFlowCheck> flow;
  if (verify) {
    before = makeRegAlloc(f);
    flow.emplace(f, *before);
  }
  const SmallVector<PhysReg, 3> reserved = reservedIn(f);
  SmallVector<PhysReg, 18> registers;
  RegUnits callee_saved;
  // A function that calls one of preserve_none saves all the same, so that using them costs nothing.
  const bool saves_all = !in.preserve_none_calls.empty();
  for (PhysReg reg : traits.callee_saved) {
    const bool is_kept = in.convention != CallConv::PreserveNone || reg == traits.frame_pointer;
    if (is_kept)
      callee_saved |= getUnits(reg);
    if (is_kept && !is_contained(reserved, reg) && (!saves_all || reg == traits.frame_pointer))
      registers.push_back(reg);
  }
  std::unique_ptr<TargetRegAlloc> target = makeRegAlloc(f);
  target->prepare();
  allocateRegisters(f, cfg, *target, registers);
  f.properties |= FunctionProperty::RegistersAssigned;
  const RegisterMoves &moves = traits.moves;
  auto copy = [&](Operation &before, Value &v, unsigned reg) -> Value & { return copyInto(f, moves, before, v, reg); };
  if (verify)
    if (std::string problem = verifyFunction(f); !problem.empty())
      return "verifier: after allocation: " + problem;

  auto is_fused = [&](const Operation &a, const Operation &b) { return fuses(a, b); };
  auto is_copy = [&](const Operation &op) { return isRegisterCopy(moves, op); };
  auto is_reload = [&](const Operation &op) {
    return any_of(moves.accesses, [&](const RegisterMoves::Access &x) { return x.load == op.name->opcode; }) &&
           isFrameReady(op.operands[0]->get()) && !op.results[0]->hasUses() && getSpillSlot(op);
  };
  hoistEdgeMoves(f, cfg, is_fused, callee_saved, {is_copy, copy, is_reload});
  shareSpillSlots(f, [&](const Operation &op) { return getStoredBytes(moves, op); });
  if (!flow)
    return std::string();
  if (std::string problem = verifyFunction(f); !problem.empty())
    return "verifier: after the moves on edges: " + problem;
  std::vector<std::string> problems = flow->check();
  return problems.empty() ? std::string() : "verifier: allocation changed the flow of values: " + problems.front();
}

std::string MachineGenerator::generate(const MFunction &in, const FunctionInfo &info, bool verify,
                                       FunctionCode &out) const {
  MIFunction f(traits.register_names);
  // Instructions read the slots of spilled vectors as operands, which have to be aligned.
  const bool is_aligned =
      std::any_of(in.frame.begin(), in.frame.end(),
                  [&](auto &x) { return !x.is_fixed && 1u << x.align > in.module->stack_align; }) ||
      (in.module->stack_align < 16 && std::ranges::find(in.vregs, RegClass::VR128) != in.vregs.end());
  // It takes one register to find the arguments and another for the objects.
  if (in.has_dynamic_stack && is_aligned)
    return "aligned object besides allocas";
  const bool keeps_frame_pointer =
      info.frame_pointer == FramePointer::All || (info.frame_pointer == FramePointer::NonLeaf && in.has_calls);
  if (in.has_dynamic_stack || in.has_frame_record || is_aligned || (keeps_frame_pointer && traits.frame_pointer))
    f.properties |= FunctionProperty::FramePointer;
  if (info.optimizes_size)
    f.properties |= FunctionProperty::OptimizesSize;
  if (in.recursive_symbol != ~0u)
    f.properties |= FunctionProperty::CallsItself;
  if (std::string reason = build(in, f); !reason.empty())
    return reason;
  std::string problem;
  auto is_wrong = [&](const char *stage) {
    if (verify)
      problem = verifyFunction(f);
    if (!problem.empty())
      problem = std::string("verifier: after ") + stage + ": " + problem;
    return !problem.empty();
  };
  if (is_wrong("selection"))
    return problem;
  splitCriticalEdges(f, getOperation(MOpcode::JMP_1));
  CFGInfo cfg(f);
  place(f, cfg);
  if (is_wrong("placement"))
    return problem;
  removeDeadCode(f);
  if (std::string reason = schedule(f, cfg); !reason.empty())
    return reason;
  if (is_wrong("scheduling"))
    return problem;
  if (std::string reason = allocate(in, f, cfg, verify); !reason.empty())
    return reason;
  return emit(in, f, cfg, info, out);
}
} // namespace lamvil::mir
