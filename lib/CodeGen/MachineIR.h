//===- MachineIR.h - Machine instructions in SSA form -----------*- C++ -*-===//
// What instruction selection makes. An instruction has LLVM's opcode and its
// explicit operands: the definitions, then the uses, in LLVM's order, but with
// one operand for an address. Those that an opcode always has, such as eflags,
// are left out; those that depend on the call are there.
#pragma once

#include "CodeGen/MachineCode.h"

namespace lamvil {
enum class MOpcode : uint16_t {
#define X86OP(Name) Name,
#include "Target/X86/X86Opcodes.def"
#define A64OP(Name, Form, Word, Fields) Name,
#include "Target/AArch64/AArch64Operations.def"
};

enum class RegClass : uint8_t { GR8, GR16, GR32, GR64, FR32, FR64, VR128 };
// The low part of a register.
enum class SubReg : uint8_t { None, Low8, Low16, Low32 };

// A virtual register, or below first_virtual the number of a physical one.
using MReg = uint32_t;
constexpr MReg first_virtual = 256, no_mreg = NoReg;

struct MOperand {
  enum KindTy : uint8_t {
    Def,
    Use,
    // Of a physical register that the opcode does not name.
    ImplicitDef,
    ImplicitUse,
    // A number, or the number of a landing pad.
    Imm,
    // Index in MFunction::mems.
    Mem,
    // The callee of a call or jump, or the address of a symbol + imm as an immediate.
    Symbol,
    FrameObject,
    Block,
  } kind;
  SubReg sub = SubReg::None;
  uint32_t index = 0;
  int64_t imm = 0;
};

// base + index * scale + disp, or symbol + disp.
struct MMem {
  enum BaseTy : uint8_t { None, Reg, Frame, Symbol, Constant, JumpTable } base_kind = None;
  uint8_t scale = 1;
  // How the target extends an index of 32 bits, or 0.
  uint8_t extension = 0;
  Segment segment = Segment::None;
  Reloc reloc = Reloc::None;
  // A register, or the number of the frame object, symbol, constant or table.
  uint32_t base = 0;
  MReg index = no_mreg;
  int32_t disp = 0;
  // Of the access; no size if there is none, as in lea.
  uint8_t align = 0;
  bool is_volatile = false;
  // Always has the same value and can always be read.
  bool is_invariant = false;
  uint32_t size = 0;
};

struct MInst {
  MOpcode opc;
  uint16_t num_operands;
  uint32_t first_operand;
  // Attachment::loc.
  uint32_t loc;
};

struct MFrameObject {
  uint64_t size;
  // Log2.
  uint8_t align;
  // At this offset from the arguments on the stack.
  bool is_fixed = false;
  bool is_immutable = false;
  int64_t offset = 0;
  // rankOfSlot()
  uint8_t rank = 0;
};

struct MSucc {
  uint32_t block;
  // Relative to the others of the block.
  uint32_t weight;
};

struct MBlock {
  // Slices of MFunction::order and MFunction::succs.
  uint32_t first = 0, num_insts = 0, first_succ = 0, num_succs = 0;
  // Index in MFunction::pads, or ~0.
  uint32_t pad = ~0u;
};

struct MFunction : EHTables {
  OwnedVec<MInst> insts;
  OwnedVec<MOperand> operands;
  OwnedVec<MMem> mems;
  // By number minus first_virtual.
  OwnedVec<RegClass> vregs;
  // Block 0 is the entry.
  OwnedVec<MBlock> blocks;
  OwnedVec<uint32_t> order;
  // The blocks in the order of the function.
  OwnedVec<uint32_t> layout;
  OwnedVec<MSucc> succs;
  OwnedVec<MFrameObject> frame;
  OwnedVec<MConstant> constants;
  // The constant operands of each INLINE_ASM, whose immediate operand is the index in ModuleInfo::assembly plus the
  // index of its first constant << 32.
  OwnedVec<AsmConstant> asm_constants;
  OwnedVec<MJumpTable> jump_tables;
  OwnedVec<uint32_t> table_blocks;
  // Physical registers with arguments.
  OwnedVec<Reg> live_ins;
  const ModuleInfo *module = nullptr;
  // Null if there are no debug records, and no calls that debug information describes.
  const Func *source = nullptr;
  // Whether debug records of `source` name values. Only then there are DBG_VALUEs.
  bool has_value_records = false;
  // Whether debug information describes the calls.
  bool describes_calls = false;
  // By op of `source`: index in `frame` of the allocas of fixed size and byval arguments, or ~0.
  OwnedVec<uint32_t, OpId> frame_index;
  // The symbol of __tls_get_addr, if there is a TLS_addr64.
  uint32_t tls_get_addr = 0;
  // The symbol of the function if it calls itself, or ~0.
  uint32_t recursive_symbol = ~0u;
  // ABIInfo::convention, and the calls of functions with CallConv::PreserveNone: numbers in `insts`, in increasing
  // order.
  CallConv convention = CallConv::Default;
  OwnedVec<uint32_t> preserve_none_calls;
  bool has_calls = false, has_dynamic_stack = false, has_tail_calls = false, is_vararg = false;
  // The code reads the saved frame pointer and what is next to it: __builtin_frame_address.
  bool has_frame_record = false;
  // Calls a function of <fenv.h>, or has inline assembly that names the register of the rounding mode.
  bool accesses_float_environment = false;

  std::span<const MOperand> operandsOf(const MInst &i) const { return operands.slice(i.first_operand, i.num_operands); }
  std::span<const uint32_t> instsOf(const MBlock &b) const { return order.slice(b.first, b.num_insts); }
  std::span<const MSucc> succsOf(const MBlock &b) const { return succs.slice(b.first_succ, b.num_succs); }
  void clear();
};

const char *getName(MOpcode opc);
} // namespace lamvil
