//===- MachineCode.cpp - Exception tables ---------------------------------===//
#include "CodeGen/MachineCode.h"

using namespace lamvil;

int32_t EHTables::catchType(const Func &f, OpId v, const char *&error) {
  const Op &def = f[v];
  uint32_t symbol = def.extra;
  if (def.opc == Opcode::ConstNull)
    symbol = ~0u;
  else if (def.opc != Opcode::ConstSymbol)
    error = "catch clause";
  uint32_t n = 0;
  while (n != catch_types.size() && catch_types[n] != symbol)
    ++n;
  if (n == catch_types.size())
    catch_types.push(symbol);
  return n + 1;
}

uint32_t EHTables::addLandingPad(const Func &f, const ModuleInfo &m, OpId lp, const char *&error) {
  uint32_t first = actions.size();
  OperandRange clauses = f.operands(lp);
  if (f[lp].flags & Cleanup && !clauses.empty())
    actions.push(0);
  for (uint32_t i = clauses.size(); i--;) {
    const Op &clause = f[clauses[i]];
    const TypeInfo &type = m.types[clause.type];
    if (type.kind == TypeKind::Ptr) {
      actions.push(catchType(f, clauses[i], error));
      continue;
    }
    // An array of type infos.
    OwnedVec<uint32_t> filter;
    if (clause.opc != Opcode::ConstOpaque && type.size)
      error = "exception specification";
    for (uint32_t j = 0; j != type.size / 8 && !error; ++j) {
      const SymbolInfo &s = m.symbols[clause.extra];
      uint32_t symbol = ~0u, id = 0;
      for (const DataReloc &r : m.data_relocs.slice(s.first_reloc, s.num_relocs))
        if (r.offset == 8 * j)
          symbol = r.symbol;
      while (id != catch_types.size() && catch_types[id] != symbol)
        ++id;
      if (id == catch_types.size())
        catch_types.push(symbol);
      filter.push(id + 1);
    }
    actions.push(-1 - int32_t(filters.size()));
    for (uint32_t id : filter)
      filters.push(id);
    filters.push(0);
  }
  pads.push({first, actions.size() - first});
  return pads.size() - 1;
}
