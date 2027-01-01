//===- DeadGlobals.cpp - Functions and variables without a reference ------===//
#include "Passes/OwnPasses.h"

namespace lamvil {
OwnedVec<uint32_t> findDeadGlobals(const ModuleInfo &m, std::span<const Func> funcs, OwnedVec<bool> &is_dead) {
  OwnedVec<uint32_t> definition_of, live, dead;
  definition_of.assign(m.symbols.size(), ~0u);
  OwnedVec<bool> is_live;
  is_live.assign(m.symbols.size(), false);
  OwnedVec<bool> is_scanned;
  is_scanned.assign(funcs.size(), false);
  auto visit = [&](uint32_t symbol) {
    if (!std::exchange(is_live[symbol], true))
      live.push(symbol);
  };
  for (uint32_t i = 0; i != m.definitions.size(); ++i) {
    const Definition &d = m.definitions[i];
    definition_of[d.symbol] = i;
    if (!m.symbols[d.symbol].is_discardable)
      visit(d.symbol);
  }
  for (const Structor &x : m.structors)
    visit(x.symbol);
  while (!live.empty()) {
    const uint32_t symbol = live.pop();
    const SymbolInfo &s = m.symbols[symbol];
    for (const DataReloc &r : m.data_relocs.slice(s.first_reloc, s.num_relocs))
      visit(r.symbol);
    if (const uint32_t i = definition_of[symbol]; i != ~0u)
      for (const DataReloc &r : m.data_relocs.slice(m.definitions[i].first_reloc, m.definitions[i].num_relocs))
        visit(r.symbol);
    // An alias has the function of its target.
    if (s.function == ~0u || std::exchange(is_scanned[s.function], true))
      continue;
    const Func &f = funcs[s.function];
    for (uint32_t b = 0; b != f.numBlocks(); ++b)
      for (OpId op : f.ops(BlockId(b)))
        for (OpId v : f.operands(op))
          if (const Op &def = f[v]; def.opc == Opcode::ConstSymbol || def.opc == Opcode::ConstOpaque)
            visit(def.extra);
  }
  for (const Definition &d : m.definitions) {
    if (is_live[d.symbol])
      continue;
    if (d.kind == Definition::Function)
      is_dead[d.function] = true;
    else
      dead.push(d.symbol);
  }
  return dead;
}
} // namespace lamvil
