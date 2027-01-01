//===- EncodedFunctions.cpp - lamvil's code to LLVM's AsmPrinter ----------===//
#include "EncodedFunctions.h"

#include "MCTargetDesc/X86FixupKinds.h"
#include "MCTargetDesc/X86MCAsmInfo.h"
#include "llvm/CodeGen/AsmPrinter.h"
#include "llvm/CodeGen/EncodedCode.h"
#include "llvm/CodeGen/MachineConstantPool.h"
#include "llvm/CodeGen/MachineFrameInfo.h"
#include "llvm/CodeGen/MachineFunctionPass.h"
#include "llvm/CodeGen/MachineInstrBuilder.h"
#include "llvm/CodeGen/MachineJumpTableInfo.h"
#include "llvm/CodeGen/TargetInstrInfo.h"
#include "llvm/CodeGen/TargetSubtargetInfo.h"
#include "llvm/IR/DebugInfoMetadata.h"
#include "llvm/IR/LegacyPassManagers.h"
#include "llvm/MC/MCContext.h"
#include "llvm/MC/MCDwarf.h"
#include "llvm/MC/MCExpr.h"
#include <map>

using namespace llvm;
using lamvil::Bridge;
using lamvil::CodeEvent;

namespace {
class EncodedFunctionsPass : public MachineFunctionPass {
public:
  static char ID;
  EncodedFunctionsPass(Bridge &bridge, const EncodedFunctions &functions)
      : MachineFunctionPass(ID), bridge(bridge), functions(functions) {}
  void getAnalysisUsage(AnalysisUsage &usage) const override {
    usage.setPreservesAll();
    MachineFunctionPass::getAnalysisUsage(usage);
  }
  bool runOnMachineFunction(MachineFunction &mf) override;

private:
  MCFixup convert(const lamvil::Fixup &x, MachineFunction &mf, AsmPrinter &printer);

  Bridge &bridge;
  const EncodedFunctions &functions;
  // Of the current function.
  EncodedCode encoded;
  std::vector<unsigned> constants;
};
} // namespace

char EncodedFunctionsPass::ID = 0;

MachineFunctionPass *createEncodedFunctionsPass(Bridge &bridge, const EncodedFunctions &functions) {
  return new EncodedFunctionsPass(bridge, functions);
}

unsigned getConstantPoolIndex(MachineFunction &mf, const lamvil::MConstant &c) {
  LLVMContext &context = mf.getFunction().getContext();
  Constant *value;
  if (c.size == 4)
    value = ConstantFP::get(context, APFloat(APFloat::IEEEsingle(), APInt(32, c.lo)));
  else if (c.size == 8)
    value = ConstantFP::get(context, APFloat(APFloat::IEEEdouble(), APInt(64, c.lo)));
  else
    value = ConstantDataVector::get(context, ArrayRef<uint64_t>{c.lo, c.hi});
  return mf.getConstantPool()->getConstantPoolIndex(value, Align(c.size));
}

MCFixup EncodedFunctionsPass::convert(const lamvil::Fixup &x, MachineFunction &mf, AsmPrinter &printer) {
  MCContext &c = printer.OutContext;
  uint16_t spec = X86::S_None;
  unsigned kind = X86::reloc_riprel_4byte;
  switch (x.type) {
  case lamvil::Reloc::PC32:
    break;
  case lamvil::Reloc::PLT32:
    kind = X86::reloc_branch_4byte_pcrel;
    break;
  case lamvil::Reloc::GOTPCREL:
    spec = X86::S_GOTPCREL;
    break;
  case lamvil::Reloc::GOTPCRELX:
    spec = X86::S_GOTPCREL, kind = X86::reloc_riprel_4byte_relax;
    break;
  case lamvil::Reloc::REX_GOTPCRELX:
    spec = X86::S_GOTPCREL, kind = X86::reloc_riprel_4byte_relax_rex;
    break;
  case lamvil::Reloc::TLSGD:
    spec = X86::S_TLSGD;
    break;
  case lamvil::Reloc::GOTTPOFF:
    spec = X86::S_GOTTPOFF;
    break;
  case lamvil::Reloc::TPOFF32:
    spec = X86::S_TPOFF, kind = X86::reloc_signed_4byte;
    break;
  default:
    llvm_unreachable("relocation of code");
  }
  MCSymbol *sym;
  if (x.symbol >= lamvil::first_table_symbol) {
    sym = mf.getJTISymbol(x.symbol - lamvil::first_table_symbol, c);
  } else if (x.symbol >= lamvil::first_constant_symbol) {
    sym = c.getOrCreateSymbol(".LCPI" + Twine(mf.getFunctionNumber()) + "_" +
                              Twine(constants[x.symbol - lamvil::first_constant_symbol]));
  } else {
    const GlobalValue &gv = *bridge.symbolValue(x.symbol);
    bool is_direct = spec == X86::S_None && bridge.info.symbols[x.symbol].is_dso_local;
    sym = is_direct ? printer.getSymbolPreferLocal(gv) : printer.getSymbol(&gv);
  }
  const MCExpr *e = MCSymbolRefExpr::create(sym, spec, c);
  // LLVM counts from the end of the field, ELF from its beginning.
  bool is_pc_relative = x.type != lamvil::Reloc::TPOFF32;
  if (int64_t offset = x.addend + 4 * is_pc_relative)
    e = MCBinaryExpr::createAdd(e, MCConstantExpr::create(offset, c), c);
  return MCFixup::create(x.offset, e, kind, is_pc_relative);
}

static MCCFIInstruction toCFI(const CodeEvent &x) {
  switch (x.kind) {
  case CodeEvent::DefCfa:
    return MCCFIInstruction::cfiDefCfa(nullptr, x.reg, x.value);
  case CodeEvent::DefCfaRegister:
    return MCCFIInstruction::createDefCfaRegister(nullptr, x.reg);
  case CodeEvent::DefCfaOffset:
    return MCCFIInstruction::cfiDefCfaOffset(nullptr, x.value);
  default:
    return MCCFIInstruction::createOffset(nullptr, x.reg, x.value);
  }
}

bool EncodedFunctionsPass::runOnMachineFunction(MachineFunction &mf) {
  auto it = functions.find(&mf.getFunction());
  if (it == functions.end())
    return false;
  const lamvil::FunctionCode &code = it->second.code;
  // The passes up to the AsmPrinter are skipped. All are in one pass manager.
  auto &passes = static_cast<FPPassManager &>(getResolver()->getPMDataManager());
  AsmPrinter *printer = nullptr;
  for (unsigned i = 0; i != passes.getNumContainedPasses(); ++i)
    if (FunctionPass *p = passes.getContainedPass(i); p->getPassName().ends_with("Assembly Printer"))
      printer = static_cast<AsmPrinter *>(p);
  if (!printer)
    reportFatalInternalError("no AsmPrinter in the pass manager");

  // The blocks that tables refer to, by offset.
  std::map<uint32_t, MachineBasicBlock *> targets;
  for (uint32_t offset : code.table_targets)
    if (MachineBasicBlock *&b = targets[offset]; !b) {
      b = mf.CreateMachineBasicBlock();
      b->setLabelMustBeEmitted();
    }
  for (const lamvil::MJumpTable &t : code.jump_tables) {
    std::vector<MachineBasicBlock *> entries;
    for (uint32_t offset : code.table_targets.slice(t.first, t.num_blocks))
      entries.push_back(targets[offset]);
    mf.getOrCreateJumpTableInfo(MachineJumpTableInfo::EK_LabelDifference32)->createJumpTableIndex(entries);
  }
  constants.clear();
  for (const lamvil::MConstant &c : code.constants)
    constants.push_back(getConstantPoolIndex(mf, c));

  encoded.clear();
  encoded.Code.assign(code.bytes.begin(), code.bytes.end());
  mf.ensureAlignment(Align(code.align));
  for (const lamvil::Fixup &x : code.fixups)
    encoded.Fixups.push_back(convert(x, mf, *printer));

  const TargetInstrInfo &tii = *mf.getSubtarget().getInstrInfo();
  auto type_info = [&](uint32_t s) { return s == ~0u ? nullptr : bridge.symbolValue(s); };
  for (uint32_t s : code.catch_types)
    mf.getTypeIDFor(type_info(s));
  std::vector<MachineBasicBlock *> pads;
  for (const lamvil::LandingPadInfo &pad : code.pads) {
    MachineBasicBlock *b = mf.CreateMachineBasicBlock();
    b->setIsEHPad();
    LandingPadInfo &info = mf.getOrCreateLandingPadInfo(b);
    info.LandingPadLabel = mf.getContext().createTempSymbol();
    for (int32_t action : code.actions.slice(pad.first_action, pad.num_actions)) {
      if (action < 0) {
        const uint32_t *begin = &code.filters[-1 - action], *end = std::find(begin, code.filters.end(), 0);
        action = mf.getFilterIDFor(ArrayRef(begin, end));
      }
      info.TypeIds.push_back(action);
    }
    pads.push_back(b);
  }

  MachineBasicBlock *b = mf.CreateMachineBasicBlock(&mf.getFunction().getEntryBlock());
  mf.push_back(b);
  uint32_t pos = 0;
  bool may_throw = false, has_calls = false;
  DebugLoc loc;
  auto flush = [&](uint32_t end) {
    if (end == pos)
      return;
    BuildMI(b, loc, tii.get(TargetOpcode::ENCODED_CODE)).addImm(pos).addImm(end).addImm(may_throw);
    pos = end;
    may_throw = false;
  };
  auto emit_label = [&](MCSymbol *s) { BuildMI(b, loc, tii.get(TargetOpcode::EH_LABEL)).addSym(s); };
  MCSymbol *invoke_begin = nullptr;
  int32_t invoke_pad = 0;
  auto start_targets = [&](uint32_t end) {
    while (!targets.empty() && targets.begin()->first <= end) {
      flush(targets.begin()->first);
      // A block without predecessors gets no label.
      mf.front().addSuccessor(targets.begin()->second);
      b = targets.begin()->second;
      mf.push_back(b);
      targets.erase(targets.begin());
    }
  };
  for (const CodeEvent &x : code.events) {
    start_targets(x.offset);
    if (x.kind == CodeEvent::Throw) {
      may_throw = has_calls = true;
      continue;
    }
    flush(x.offset);
    switch (x.kind) {
    case CodeEvent::Loc:
      loc = DebugLoc(it->second.locations[x.value]);
      break;
    // Compiler::addEncoded() has merged it with the Loc in front.
    case CodeEvent::OtherLoc:
      break;
    // LLVM writes the ranges of inlined calls itself, in the order of the code.
    case CodeEvent::InlinedCallEntry:
      break;
    case CodeEvent::Invoke:
      invoke_begin = mf.getContext().createTempSymbol();
      invoke_pad = x.value;
      emit_label(invoke_begin);
      may_throw = has_calls = true;
      break;
    case CodeEvent::InvokeEnd: {
      MCSymbol *invoke_end = mf.getContext().createTempSymbol();
      emit_label(invoke_end);
      mf.addInvoke(pads[invoke_pad], invoke_begin, invoke_end);
      break;
    }
    case CodeEvent::LandingPad:
      b = pads[x.value];
      mf.push_back(b);
      emit_label(mf.getOrCreateLandingPadInfo(b).LandingPadLabel);
      break;
    default:
      BuildMI(b, loc, tii.get(TargetOpcode::CFI_INSTRUCTION))
          .addCFIIndex(mf.addFrameInst(toCFI(x)))
          .setMIFlag(MachineInstr::FrameSetup);
    }
  }
  start_targets(code.bytes.size());
  flush(code.bytes.size());

  mf.getFrameInfo().setHasCalls(has_calls);
  mf.getFrameInfo().setAdjustsStack(has_calls);
  mf.getProperties().setNoVRegs().setNoPHIs().resetIsSSA();
  mf.setEncodedCode(&encoded);
  passes.skipPassesUntil(printer->getPassID());
  return true;
}
