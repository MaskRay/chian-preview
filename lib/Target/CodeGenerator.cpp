//===- CodeGenerator.cpp - The code generators of each target -------------===//
#include "Target/CodeGenerator.h"
#include "CodeGen/IfConversion.h"
#include "CodeGen/StackColoring.h"
#include "Target/AArch64/AArch64.h"
#include "Target/AArch64/AArch64DirectCodeGen.h"
#include "Target/AArch64/Select.h"
#include "Target/X86/Select.h"
#include "Target/X86/X86.h"
#include "Target/X86/X86DirectCodeGen.h"

namespace lamvil {
namespace {
template <class Selector, class Generator, class Direct> class TargetCodeGenerator final : public CodeGenerator {
  ModuleInfo &m;
  StackColoring stack_coloring;
  IfConversion if_conversion;
  Selector selector;
  const Generator generator;
  Direct direct;
  MFunction selected;

public:
  explicit TargetCodeGenerator(ModuleInfo &m) : m(m), stack_coloring(m), if_conversion(m), selector(m), direct(m) {}
  std::string optimize(Func &f, uint32_t i, bool verify, FunctionCode &out) override {
    stack_coloring.run(f);
    if (m.target.isAArch64())
      if_conversion.run(f);
    if (std::string error = verify ? lamvil::verify(f, m) : ""; !error.empty())
      return "encode: verifier: before selection: " + error;
    std::string reason = selector.select(f, i, selected);
    if (!reason.empty())
      return "select: " + reason;
    reason = generator.generate(selected, m.functions[i], verify, out);
    return reason.empty() ? "" : "encode: " + reason;
  }
  std::string compile(const Func &f, uint32_t i, FunctionCode &out) override { return direct.compile(f, i, out); }
};
} // namespace

std::unique_ptr<CodeGenerator> CodeGenerator::create(ModuleInfo &m) {
  if (m.target.isAArch64())
    return std::make_unique<
        TargetCodeGenerator<AArch64InstructionSelector, mir::AArch64Generator, AArch64DirectCodeGen>>(m);
  return std::make_unique<TargetCodeGenerator<X86InstructionSelector, mir::X86Generator, X86DirectCodeGen>>(m);
}
} // namespace lamvil
