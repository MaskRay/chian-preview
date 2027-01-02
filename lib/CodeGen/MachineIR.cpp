//===- MachineIR.cpp - Machine instructions in SSA form -------------------===//
#include "CodeGen/MachineIR.h"

namespace lamvil {
void MFunction::clear() {
  pads.clear(), actions.clear(), catch_types.clear(), filters.clear();
  insts.clear(), operands.clear(), mems.clear(), vregs.clear(), blocks.clear(), order.clear(), layout.clear(),
      succs.clear();
  frame.clear(), constants.clear(), asm_constants.clear(), jump_tables.clear(), table_blocks.clear(), live_ins.clear();
  has_calls = has_dynamic_stack = has_tail_calls = is_vararg = has_frame_record = accesses_float_environment = false;
  recursive_symbol = ~0u;
  preserve_none_calls.clear();
  source = nullptr;
}

const char *getName(MOpcode opc) {
  static constexpr const char *names[] = {
#define X86OP(Name) #Name,
#include "Target/X86/X86Opcodes.def"
#define A64OP(Name, Form, Word, Fields) #Name,
#include "Target/AArch64/AArch64Operations.def"
  };
  return names[unsigned(opc)];
}
} // namespace lamvil
