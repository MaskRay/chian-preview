//===- ObjectWriter.h - The object file of a module -------------*- C++ -*-===//
#pragma once

#include "CodeGen/MachineCode.h"
#include "IR/IR.h"
#include "Object/DebugWriter.h"
#include "Support/ByteWriter.h"
#include "Support/TreeMap.h"
#include <functional>
#include <memory>

namespace lamvil {
struct ObjectOptions {
  // -ffunction-sections, -fdata-sections.
  bool function_sections = false, data_sections = false;
  // -fno-zero-initialized-in-bss turns it off: variables of zeros have their bytes in the file.
  bool zeros_in_bss = true;
  // -S. Only for ELF.
  bool is_text = false;
  // The linker may replace loads from the GOT: R_X86_64_GOTPCRELX and R_X86_64_REX_GOTPCRELX.
  bool relaxes_got_loads = true;
};

// Encodings of pointers in unwind tables.
enum : uint8_t {
  uleb128 = 0x01,
  sdata4 = 0x0b,
  pcrel = 0x10,
  indirect = 0x80,
  omit = 0xff,
};

// Functions are added in the order of ModuleInfo::definitions, before finish().
class ObjectWriter {
public:
  // The code generator may still append symbols to `m`.
  static std::unique_ptr<ObjectWriter> create(ModuleInfo &m, const ObjectOptions &options);
  virtual ~ObjectWriter() = default;
  // `f`: what `code` was made from. Takes `code.extras`.
  virtual void addFunction(const Definition &d, const Func &f, FunctionCode &code) = 0;
  // Adds everything that is no function, and returns the file. What cannot be written is described in `error`.
  virtual ByteWriter finish(std::string &error) = 0;

protected:
  ObjectWriter(ModuleInfo &m, const ObjectOptions &options) : m(m), options(options), debug(m) {}
  // Whether the variable `d` has only zeros, which take no space in the file.
  bool isBSS(const Definition &d) const { return options.zeros_in_bss && !d.data && !d.num_relocs; }
  // The symbol of a constant that the code generator made.
  uint32_t constantSymbol(const MConstant &c);
  // Appends what the personality function reads. `relocate`: the 4 bytes at `at` become the distance to a pointer to
  // catch type `i`.
  static void writeExceptionTable(const FunctionCode &code, ByteWriter &out,
                                  const std::function<void(uint32_t at, uint32_t i)> &relocate);

  ModuleInfo &m;
  const ObjectOptions options;
  DebugWriter debug;

private:
  // ModuleInfo::symbols refers to the keys.
  TreeMap<MConstant, uint32_t> constants;
};
} // namespace lamvil
