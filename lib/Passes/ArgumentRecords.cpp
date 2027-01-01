//===- ArgumentRecords.cpp - Parameters before they are in memory ---------===//
// A parameter whose address is taken has one debug record for the whole function: it is in its slot. The scheduler may
// put other code in front of the store of the argument, and a breakpoint on the function can stop there:
//   int f(long a) { return use(&a); } => lea (%rsp),%rax; mov %rdi,(%rsp); mov %rax,%rdi; call use
// recordArguments() adds a record with the argument, and MemoryRecords then says that only the store writes the slot.
#include "Passes/OwnPasses.h"

namespace lamvil {
void recordArguments(Func &f, const ModuleInfo &m) {
  if (!f.hasRecords())
    return;
  // By record: whether the code so far has passed it.
  OwnedVec<bool> is_passed;
  is_passed.assign(f.allRecords().size(), false);
  auto pass = [&](uint32_t list) {
    f.forEachRecord(list, [&](const DebugRecord &r) {
      if (const uint32_t i = &r - f.allRecords().data(); i < is_passed.size())
        is_passed[i] = true;
    });
  };
  constexpr BlockId entry{0};
  pass(f.recordsAt(entry));
  for (OpId op = f.first(entry), last = OpId::None; op != OpId::None; last = op, op = f.next(op)) {
    if (last != OpId::None)
      pass(f.recordsAfter(last));
    if (f[op].opc != Opcode::Store || f[f.operand(op, 0)].opc != Opcode::Arg)
      continue;
    const OpId argument = f.operand(op, 0);
    OpId slot = f.operand(op, 1);
    uint64_t begin = 0;
    for (; f[slot].opc == Opcode::GEP && f[f.operand(slot, 1)].opc == Opcode::ConstInt; slot = f.operand(slot, 0))
      begin += f.constBits(f.operand(slot, 1)) * f[slot].extra;
    if (f[slot].opc != Opcode::Alloca)
      continue;
    f.forEachRecordOf(slot, [&](uint32_t i) {
      DebugRecord r = f.record(i);
      const VariableInstance &variable = f.instance(r.instance);
      if (r.is_erased || !r.is_address || r.is_indirect || variable.loc >= Func::first_inlined_loc ||
          variable.variable >= m.debug_entries.size() ||
          m.debug_entries[variable.variable].kind != DebugEntry::Parameter)
        return;
      r.is_address = false;
      if (!r.limitTo(begin, begin + m.types[f[argument].type].accessSize()) || r.offset != begin)
        return;
      r.value = argument;
      r.offset = r.pointee_offset = 0;
      // Another record with a value is that of the store before this one, which is gone or comes first.
      if (std::ranges::any_of(f.allRecords(), [&](const DebugRecord &x) {
            return !x.is_erased && !x.is_address && !x.is_indirect && x.overlaps(r);
          }))
        return;
      // The last record of a variable counts.
      if (is_passed[i])
        f.insertRecord(r, i);
      else
        f.prependRecord(r, OpId::None, entry);
    });
  }
}
} // namespace lamvil
