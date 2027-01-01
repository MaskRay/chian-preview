//===- MachineExport.cpp - lamvil's instructions to LLVM's MIR ------------===//
#include "MachineExport.h"
#include "EncodedFunctions.h"
#include "Target/X86/X86Encoder.h"

#include "X86InstrInfo.h"
#include "X86MachineFunctionInfo.h"
#include "X86Subtarget.h"
#include "llvm/Analysis/AliasAnalysis.h"
#include "llvm/CodeGen/MachineConstantPool.h"
#include "llvm/CodeGen/MachineFrameInfo.h"
#include "llvm/CodeGen/MachineFunctionPass.h"
#include "llvm/CodeGen/MachineInstrBuilder.h"
#include "llvm/CodeGen/MachineJumpTableInfo.h"
#include "llvm/CodeGen/Passes.h"
#include "llvm/CodeGen/TargetPassConfig.h"
#include "llvm/IR/Constants.h"
#include "llvm/IR/DebugInfoMetadata.h"
#include "llvm/IR/LegacyPassManagers.h"
#include "llvm/MC/MCContext.h"

using namespace llvm;
using lamvil::Bridge;
using lamvil::MOpcode;
using lamvil::MOperand;

namespace {
// Fills a MachineFunction.
class MachineExporter {
public:
  MachineExporter(Bridge &bridge, const SelectedFunction &in, MachineFunction &mf)
      : bridge(bridge), in(in), f(in.code), mf(mf), mri(mf.getRegInfo()), subtarget(mf.getSubtarget<X86Subtarget>()),
        tii(*subtarget.getInstrInfo()), tri(*subtarget.getRegisterInfo()) {}
  void run();

private:
  Register physReg(lamvil::MReg r, lamvil::SubReg sub);
  // The class of a physical register is that of the other operand of the copy.
  Register reg(const MOperand &x, const TargetRegisterClass *other);
  Register subReg(Register r, unsigned index);
  void addMem(MachineInstrBuilder &mi, const lamvil::MMem &a);
  // `n` is the number of the operand in LLVM's instruction.
  void addOperand(MachineInstrBuilder &mi, const MOperand &x, unsigned n);
  void exportInst(const lamvil::MInst &i, uint32_t block);
  void exportCopy(const lamvil::MInst &i, uint32_t block);
  void createFrame();
  void createPads();
  // Marks the definitions of physical registers that nothing uses.
  void markDeadDefs(MachineBasicBlock &b);

  Bridge &bridge;
  const SelectedFunction &in;
  const lamvil::MFunction &f;
  MachineFunction &mf;
  MachineRegisterInfo &mri;
  const X86Subtarget &subtarget;
  const X86InstrInfo &tii;
  const X86RegisterInfo &tri;
  MachineBasicBlock *mbb = nullptr;
  MachineBasicBlock *next_block = nullptr;
  DebugLoc loc;
  std::vector<Register> regs;
  std::vector<MachineBasicBlock *> blocks, pads;
  std::vector<int> frame;
  std::vector<unsigned> jump_tables;
  uint32_t num_live_ins = 0;
  MCSymbol *invoke_begin = nullptr;
  // Copies of low parts of registers in this block.
  SmallDenseMap<std::pair<Register, unsigned>, Register> parts;
};

// Comes after FinalizeISel. MachineExportPass skips the passes up to it but
// those that it requires, which are what the passes after it need.
class ResumePass : public MachineFunctionPass {
public:
  static char ID;
  ResumePass() : MachineFunctionPass(ID) {}
  void getAnalysisUsage(AnalysisUsage &usage) const override {
    usage.addRequiredID(FinalizeISelID);
    usage.addRequired<AAResultsWrapperPass>();
    usage.setPreservesAll();
    MachineFunctionPass::getAnalysisUsage(usage);
  }
  bool runOnMachineFunction(MachineFunction &) override { return false; }
};

class MachineExportPass : public MachineFunctionPass {
public:
  static char ID;
  MachineExportPass(Bridge &bridge, SelectedFunctions &functions)
      : MachineFunctionPass(ID), bridge(bridge), functions(functions) {}
  void getAnalysisUsage(AnalysisUsage &usage) const override {
    usage.setPreservesAll();
    MachineFunctionPass::getAnalysisUsage(usage);
  }
  bool runOnMachineFunction(MachineFunction &mf) override {
    auto it = functions.find(&mf.getFunction());
    if (it == functions.end())
      return false;
    MachineExporter(bridge, it->second, mf).run();
    functions.erase(it);
    static_cast<FPPassManager &>(getResolver()->getPMDataManager()).skipPassesUntil(&ResumePass::ID);
    return true;
  }

private:
  Bridge &bridge;
  SelectedFunctions &functions;
};
} // namespace

char ResumePass::ID = 0;
char MachineExportPass::ID = 0;

void insertMachineExportPass(TargetPassConfig &config, AnalysisID after, Bridge &bridge, SelectedFunctions &functions) {
  config.insertPass(after, new MachineExportPass(bridge, functions));
  config.insertPass(&FinalizeISelID, new ResumePass);
}

constexpr unsigned g_opcodes[] = {
#define X86OP(Name) X86::Name,
#define LAMVILOP(Name) ~0u,
#include "Target/X86/X86Opcodes.def"
};

static const TargetRegisterClass *regClass(lamvil::RegClass c) {
  static const TargetRegisterClass *const classes[] = {&X86::GR8RegClass,  &X86::GR16RegClass, &X86::GR32RegClass,
                                                       &X86::GR64RegClass, &X86::FR32RegClass, &X86::FR64RegClass,
                                                       &X86::VR128RegClass};
  return classes[unsigned(c)];
}

static unsigned subRegIndex(lamvil::SubReg sub) {
  static constexpr unsigned indices[] = {0, X86::sub_8bit, X86::sub_16bit, X86::sub_32bit};
  return indices[unsigned(sub)];
}

Register MachineExporter::physReg(lamvil::MReg r, lamvil::SubReg sub) {
  static constexpr MCPhysReg gp[] = {X86::RAX, X86::RCX, X86::RDX, X86::RBX, X86::RSP, X86::RBP, X86::RSI, X86::RDI,
                                     X86::R8,  X86::R9,  X86::R10, X86::R11, X86::R12, X86::R13, X86::R14, X86::R15};
  if (lamvil::isXMM(lamvil::Reg(r)))
    return X86::XMM0 + (r - lamvil::XMM0);
  return sub == lamvil::SubReg::None ? MCRegister(gp[r]) : tri.getSubReg(gp[r], subRegIndex(sub));
}

Register MachineExporter::reg(const MOperand &x, const TargetRegisterClass *other) {
  if (x.index >= lamvil::first_virtual)
    return regs[x.index - lamvil::first_virtual];
  unsigned bits = other ? tri.getRegSizeInBits(*other) : 64;
  return physReg(x.index, bits == 8    ? lamvil::SubReg::Low8
                          : bits == 16 ? lamvil::SubReg::Low16
                          : bits == 32 ? lamvil::SubReg::Low32
                                       : lamvil::SubReg::None);
}

Register MachineExporter::subReg(Register r, unsigned index) {
  Register &part = parts[{r, index}];
  if (!part) {
    part = mri.createVirtualRegister(tri.getSubRegisterClass(mri.getRegClass(r), index));
    BuildMI(mbb, loc, tii.get(X86::COPY), part).addReg(r, {}, index);
  }
  return part;
}

void MachineExporter::addMem(MachineInstrBuilder &mi, const lamvil::MMem &a) {
  auto add_reg = [&](lamvil::MReg r, const TargetRegisterClass *c) {
    if (r == lamvil::no_mreg) {
      mi.addReg(0);
      return;
    }
    Register x = regs[r - lamvil::first_virtual];
    mri.constrainRegClass(x, c);
    mi.addReg(x);
  };
  using lamvil::MMem;
  using lamvil::Reloc;
  bool is_tpoff = a.reloc == Reloc::TPOFF32;
  MachinePointerInfo info;
  switch (a.base_kind) {
  case MMem::Reg:
    add_reg(a.base, &X86::GR64RegClass);
    break;
  case MMem::None:
    mi.addReg(0);
    break;
  case MMem::Frame:
    mi.addFrameIndex(frame[a.base]);
    info = MachinePointerInfo::getFixedStack(mf, frame[a.base], a.disp);
    break;
  case MMem::Symbol:
    is_tpoff ? add_reg(a.index, &X86::GR64RegClass) : (void)mi.addReg(X86::RIP);
    break;
  case MMem::Constant:
  case MMem::JumpTable:
    mi.addReg(X86::RIP);
    break;
  }
  mi.addImm(a.scale);
  add_reg(is_tpoff ? lamvil::no_mreg : a.index, &X86::GR64_NOSPRegClass);
  switch (a.base_kind) {
  case MMem::Symbol: {
    unsigned flags = X86II::MO_NO_FLAG;
    if (a.reloc == Reloc::REX_GOTPCRELX || a.reloc == Reloc::GOTPCRELX)
      flags = X86II::MO_GOTPCREL;
    else if (a.reloc == Reloc::TLSGD)
      flags = X86II::MO_TLSGD;
    else if (a.reloc == Reloc::GOTTPOFF)
      flags = X86II::MO_GOTTPOFF;
    else if (is_tpoff)
      flags = X86II::MO_TPOFF;
    const GlobalValue *gv = bridge.symbolValue(a.base);
    mi.addGlobalAddress(gv, a.disp, flags);
    if (flags == X86II::MO_NO_FLAG)
      info = MachinePointerInfo(gv, a.disp);
    else
      info = MachinePointerInfo::getGOT(mf);
    break;
  }
  case MMem::Constant:
    mi.addConstantPoolIndex(getConstantPoolIndex(mf, f.constants[a.base]), a.disp);
    info = MachinePointerInfo::getConstantPool(mf);
    break;
  case MMem::JumpTable:
    mi.addJumpTableIndex(jump_tables[a.base]);
    break;
  default:
    mi.addImm(a.disp);
  }
  mi.addReg(a.segment == lamvil::Segment::FS ? X86::FS : a.segment == lamvil::Segment::GS ? X86::GS : 0);
  if (!a.size)
    return;
  const MCInstrDesc &desc = mi->getDesc();
  MachineMemOperand::Flags flags = MachineMemOperand::MONone;
  if (desc.mayLoad())
    flags |= MachineMemOperand::MOLoad;
  if (desc.mayStore())
    flags |= MachineMemOperand::MOStore;
  if (a.is_volatile)
    flags |= MachineMemOperand::MOVolatile;
  if (a.is_invariant)
    flags |= MachineMemOperand::MOInvariant | MachineMemOperand::MODereferenceable;
  mi.addMemOperand(mf.getMachineMemOperand(info, flags, LocationSize::precise(a.size), Align(uint64_t(1) << a.align)));
}

void MachineExporter::addOperand(MachineInstrBuilder &mi, const MOperand &x, unsigned n) {
  switch (x.kind) {
  case MOperand::Def:
  case MOperand::Use: {
    bool is_def = x.kind == MOperand::Def;
    if (x.index < lamvil::first_virtual) {
      mi.addReg(physReg(x.index, x.sub), getDefRegState(is_def));
      return;
    }
    Register r = regs[x.index - lamvil::first_virtual];
    const MCInstrDesc &desc = mi->getDesc();
    if (n < desc.getNumOperands())
      if (const TargetRegisterClass *c = tii.getRegClass(desc, n); c && !mri.constrainRegClass(r, c)) {
        Register copy = mri.createVirtualRegister(c);
        assert(!is_def && "the class of a definition");
        BuildMI(*mbb, MachineBasicBlock::iterator(mi.getInstr()), loc, tii.get(X86::COPY), copy).addReg(r);
        r = copy;
      }
    mi.addReg(r, getDefRegState(is_def));
    return;
  }
  case MOperand::ImplicitDef:
    mi.addReg(physReg(x.index, x.sub), RegState::ImplicitDefine);
    return;
  case MOperand::ImplicitUse:
    mi.addReg(physReg(x.index, x.sub), RegState::Implicit);
    return;
  case MOperand::Imm:
    mi.addImm(x.imm);
    return;
  case MOperand::Mem:
    addMem(mi, f.mems[x.index]);
    return;
  case MOperand::Symbol: {
    const GlobalValue *gv = bridge.symbolValue(x.index);
    mi.addGlobalAddress(gv, 0, subtarget.classifyGlobalFunctionReference(gv));
    return;
  }
  case MOperand::FrameObject:
    mi.addFrameIndex(frame[x.index]);
    return;
  case MOperand::Block:
    mi.addMBB(blocks[x.index]);
    return;
  }
}

void MachineExporter::exportCopy(const lamvil::MInst &i, uint32_t block) {
  const MOperand &to = f.operands[i.first_operand], &from = f.operands[i.first_operand + 1];
  auto class_of = [&](const MOperand &x) -> const TargetRegisterClass * {
    if (x.index < lamvil::first_virtual)
      return nullptr;
    const TargetRegisterClass *c = mri.getRegClass(regs[x.index - lamvil::first_virtual]);
    return x.sub == lamvil::SubReg::None ? c : tri.getSubRegisterClass(c, subRegIndex(x.sub));
  };
  Register to_reg = reg(to, class_of(from)), from_reg = reg(from, class_of(to));
  if (block == 0 && num_live_ins != f.live_ins.size() && from_reg.isPhysical()) {
    ++num_live_ins;
    mri.addLiveIn(from_reg);
    mbb->addLiveIn(from_reg);
  }
  BuildMI(mbb, loc, tii.get(X86::COPY), to_reg).addReg(from_reg, {}, from_reg.isPhysical() ? 0 : subRegIndex(from.sub));
}

void MachineExporter::exportInst(const lamvil::MInst &i, uint32_t block) {
  loc = DebugLoc(in.locations[i.loc]);
  std::span<const MOperand> operands = f.operandsOf(i);
  switch (i.opc) {
  case MOpcode::COPY:
    return exportCopy(i, block);
  case MOpcode::JMP_1:
    if (blocks[operands[0].index] == next_block)
      return;
    break;
  case MOpcode::SUBREG_TO_REG:
    BuildMI(mbb, loc, tii.get(X86::SUBREG_TO_REG), reg(operands[0], nullptr))
        .addReg(reg(operands[1], nullptr))
        .addImm(X86::sub_32bit);
    return;
  case MOpcode::ANYEXT: {
    Register to = reg(operands[0], nullptr), from = reg(operands[1], nullptr);
    Register undef = mri.createVirtualRegister(mri.getRegClass(to));
    BuildMI(mbb, loc, tii.get(X86::IMPLICIT_DEF), undef);
    unsigned bits = tri.getRegSizeInBits(*mri.getRegClass(from));
    BuildMI(mbb, loc, tii.get(X86::INSERT_SUBREG), to)
        .addReg(undef)
        .addReg(from)
        .addImm(bits == 8    ? X86::sub_8bit
                : bits == 16 ? X86::sub_16bit
                             : X86::sub_32bit);
    return;
  }
  case MOpcode::INVOKE_BEGIN:
    invoke_begin = mf.getContext().createTempSymbol();
    BuildMI(mbb, loc, tii.get(X86::EH_LABEL)).addSym(invoke_begin);
    return;
  case MOpcode::INVOKE_END: {
    MCSymbol *end = mf.getContext().createTempSymbol();
    BuildMI(mbb, loc, tii.get(X86::EH_LABEL)).addSym(end);
    mf.addInvoke(pads[operands[0].imm], invoke_begin, end);
    return;
  }
  default:
    break;
  }
  // Low parts of registers become registers first.
  SmallVector<MOperand, 8> uses;
  for (const MOperand &x : operands) {
    uses.push_back(x);
    if (x.kind == MOperand::Use && x.sub != lamvil::SubReg::None && x.index >= lamvil::first_virtual) {
      regs.push_back(subReg(regs[x.index - lamvil::first_virtual], subRegIndex(x.sub)));
      uses.back() = {.kind = MOperand::Use, .index = uint32_t(lamvil::first_virtual + regs.size() - 1)};
    }
  }
  const MCInstrDesc &desc = tii.get(g_opcodes[unsigned(i.opc)]);
  MachineInstrBuilder mi = BuildMI(mbb, loc, desc);
  bool has_mask = desc.isCall() && i.opc != MOpcode::TLS_addr64, needs_mask = has_mask;
  unsigned n = 0;
  for (const MOperand &x : uses) {
    if (needs_mask && (x.kind == MOperand::ImplicitUse || x.kind == MOperand::ImplicitDef)) {
      mi.addRegMask(tri.getCallPreservedMask(mf, CallingConv::C));
      needs_mask = false;
    }
    addOperand(mi, x, n);
    n += x.kind == MOperand::Mem ? X86::AddrNumOperands : 1;
  }
  if (needs_mask)
    mi.addRegMask(tri.getCallPreservedMask(mf, CallingConv::C));
  if (i.opc == MOpcode::VASTART_SAVE_XMM_REGS) {
    auto *info = mf.getInfo<X86MachineFunctionInfo>();
    info->setHasVAStartSaveXMMRegs(true);
    // The offset is behind %al and the address, and then come the registers.
    constexpr unsigned n = 1 + X86::AddrNumOperands;
    info->setVarArgsFPOffset(mi->getOperand(n).getImm());
    for (const MachineOperand &x : drop_begin(mi->explicit_uses(), n + 1)) {
      mri.addLiveIn(x.getReg());
      mbb->addLiveIn(x.getReg());
    }
  }
  if (has_mask && !desc.isReturn())
    mi.addReg(X86::RSP, RegState::ImplicitDefine).addReg(X86::SSP, RegState::ImplicitDefine);
}

void MachineExporter::markDeadDefs(MachineBasicBlock &b) {
  SmallVector<MCRegister, 8> live;
  for (MachineInstr &mi : reverse(b)) {
    if (mi.isPHI())
      break;
    for (MachineOperand &x : mi.operands()) {
      if (!x.isReg() || !x.isDef() || !x.getReg().isPhysical() || x.getReg() == X86::RSP || x.getReg() == X86::SSP)
        continue;
      MCRegister r = x.getReg().asMCReg();
      auto overlaps = [&](MCRegister l) { return tri.regsOverlap(l, r); };
      if (none_of(live, overlaps))
        x.setIsDead();
      erase_if(live, overlaps);
    }
    for (const MachineOperand &x : mi.operands())
      if (x.isReg() && x.isUse() && x.getReg().isPhysical())
        live.push_back(x.getReg().asMCReg());
  }
}

void MachineExporter::createFrame() {
  MachineFrameInfo &info = mf.getFrameInfo();
  // The pass that merges objects with disjoint lifetimes needs allocas.
  bool has_lifetimes = any_of(f.insts, [](const lamvil::MInst &i) { return i.opc == MOpcode::LIFETIME_START; });
  Instruction *before = mf.getFunction().getEntryBlock().getTerminator();
  Type *byte = Type::getInt8Ty(before->getContext());
  for (const lamvil::MFrameObject &x : f.frame) {
    Align align(uint64_t(1) << x.align);
    if (x.is_fixed) {
      frame.push_back(info.CreateFixedObject(x.size, x.offset, x.is_immutable, /*isAliased=*/!x.is_immutable));
      continue;
    }
    AllocaInst *alloca = nullptr;
    if (has_lifetimes)
      alloca = new AllocaInst(ArrayType::get(byte, x.size), 0, nullptr, align, "", before->getIterator());
    frame.push_back(info.CreateStackObject(x.size, align, /*isSpillSlot=*/false, alloca));
  }
  if (f.has_dynamic_stack)
    info.CreateVariableSizedObject(Align(16), nullptr);
  info.setHasCalls(f.has_calls);
  info.setAdjustsStack(f.has_calls);
  info.setHasTailCall(f.has_tail_calls);
}

void MachineExporter::createPads() {
  auto type_info = [&](uint32_t s) { return s == ~0u ? nullptr : bridge.symbolValue(s); };
  for (uint32_t s : f.catch_types)
    mf.getTypeIDFor(type_info(s));
  pads.resize(f.pads.size());
  for (uint32_t b = 0; b != f.blocks.size(); ++b) {
    uint32_t n = f.blocks[b].pad;
    if (n == ~0u)
      continue;
    pads[n] = blocks[b];
    blocks[b]->setIsEHPad();
    LandingPadInfo &info = mf.getOrCreateLandingPadInfo(blocks[b]);
    info.LandingPadLabel = mf.getContext().createTempSymbol();
    const lamvil::LandingPadInfo &pad = f.pads[n];
    for (int32_t action : f.actions.slice(pad.first_action, pad.num_actions)) {
      if (action < 0) {
        const uint32_t *begin = &f.filters[-1 - action], *end = std::find(begin, f.filters.end(), 0);
        action = mf.getFilterIDFor(ArrayRef(begin, end));
      }
      info.TypeIds.push_back(action);
    }
  }
}

void MachineExporter::run() {
  for (lamvil::RegClass c : f.vregs)
    regs.push_back(mri.createVirtualRegister(regClass(c)));
  for (uint32_t b = 0; b != f.blocks.size(); ++b)
    blocks.push_back(mf.CreateMachineBasicBlock(b ? nullptr : &mf.getFunction().getEntryBlock()));
  for (uint32_t b : f.layout)
    mf.push_back(blocks[b]);
  createFrame();
  createPads();
  for (const lamvil::MJumpTable &t : f.jump_tables) {
    std::vector<MachineBasicBlock *> targets;
    for (uint32_t b : f.table_blocks.slice(t.first, t.num_blocks))
      targets.push_back(blocks[b]);
    const TargetLowering &tli = *subtarget.getTargetLowering();
    jump_tables.push_back(mf.getOrCreateJumpTableInfo(tli.getJumpTableEncoding())->createJumpTableIndex(targets));
  }
  for (uint32_t j = 0; j != f.layout.size(); ++j) {
    uint32_t b = f.layout[j];
    mbb = blocks[b];
    next_block = j + 1 != f.layout.size() ? blocks[f.layout[j + 1]] : nullptr;
    parts.clear();
    bool needs_label = f.blocks[b].pad != ~0u;
    if (needs_label) {
      mbb->addLiveIn(X86::RAX);
      mbb->addLiveIn(X86::RDX);
    }
    auto emit_label = [&] {
      if (needs_label)
        BuildMI(mbb, DebugLoc(), tii.get(X86::EH_LABEL)).addSym(mf.getOrCreateLandingPadInfo(mbb).LandingPadLabel);
      needs_label = false;
    };
    for (uint32_t i : f.instsOf(f.blocks[b])) {
      if (f.insts[i].opc != MOpcode::PHI)
        emit_label();
      exportInst(f.insts[i], b);
    }
    emit_label();
    uint64_t sum = 0;
    for (const lamvil::MSucc &s : f.succsOf(f.blocks[b]))
      sum += s.weight;
    for (const lamvil::MSucc &s : f.succsOf(f.blocks[b]))
      mbb->addSuccessor(blocks[s.block], sum ? BranchProbability::getBranchProbability(s.weight, sum)
                                             : BranchProbability(1, f.blocks[b].num_succs));
    mbb->normalizeSuccProbs();
    markDeadDefs(*mbb);
  }
}
