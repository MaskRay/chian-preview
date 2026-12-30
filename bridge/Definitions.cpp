//===- Definitions.cpp - The tables for the object writer -----------------===//
#include "Bridge.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/BinaryFormat/Dwarf.h"
#include "llvm/IR/Constants.h"
#include "llvm/IR/DebugInfoMetadata.h"
#include "llvm/IR/Module.h"
#include "llvm/Transforms/Utils/ModuleUtils.h"

using namespace llvm;

namespace lamvil {
static std::string_view view(StringRef s) { return {s.data(), s.size()}; }

// The symbol of this name, which may be no object of the module.
uint32_t Bridge::namedSymbol(StringRef name) {
  if (GlobalValue *gv = m.getNamedValue(name))
    return symbolId(gv);
  SymbolInfo s{};
  s.name = view(name);
  symbols.push_back(nullptr);
  return info.symbols.push(s);
}

// Only takes directives about symbols, as in libstdc++'s <iostream>.
bool Bridge::addModuleAsm(StringRef text) {
  for (StringRef line : split(text, '\n')) {
    line = line.trim();
    if (line.empty())
      continue;
    auto [directive, name] = line.split(' ');
    name = name.trim();
    if ((directive != ".globl" && directive != ".global") || name.empty() ||
        name.find_first_of(" \t,;#/\"") != StringRef::npos)
      return false;
    info.required_symbols.push(namedSymbol(name));
  }
  return true;
}

uint32_t Bridge::comdatId(const GlobalObject &go) {
  const llvm::Comdat *c = go.getComdat();
  if (!c)
    return ~0u;
  auto [it, is_new] = comdat_ids.try_emplace(c, info.comdats.size());
  if (is_new) {
    info.comdats.push({namedSymbol(c->getName()), c->getSelectionKind() == llvm::Comdat::NoDeduplicate});
  }
  return it->second;
}

const char *Bridge::addVariable(GlobalVariable &gv, bool is_retained) {
  if (gv.hasMetadata(LLVMContext::MD_associated) || gv.hasMetadata(LLVMContext::MD_exclude) ||
      gv.hasMetadata(LLVMContext::MD_metadata_section_kind) || gv.hasMetadata(LLVMContext::MD_elf_section_properties) ||
      gv.hasAttributes() || gv.hasPartition() || gv.hasSanitizerMetadata() || gv.getAddressSpace() || gv.getCodeModel())
    return "variable attribute";
  Type *t = gv.getValueType();
  const Constant *c = gv.getInitializer();
  Definition d{};
  d.kind = Definition::Variable;
  d.symbol = symbolId(&gv);
  d.comdat = comdatId(gv);
  d.section = view(gv.getSection());
  Align align = dl.getPreferredAlign(&gv);
  if (gv.getAlign() && (*gv.getAlign() > align || gv.hasSection()))
    align = *gv.getAlign();
  d.align = Log2(align);
  d.is_constant = gv.isConstant();
  d.is_mergeable = gv.hasGlobalUnnamedAddr();
  d.is_retained = is_retained;
  d.size = dl.getTypeAllocSize(t);
  if (auto *at = dyn_cast<ArrayType>(t)) {
    Type *element = at->getElementType();
    if (uint64_t n = at->getNumElements();
        n && (element->isIntegerTy(8) || element->isIntegerTy(16) || element->isIntegerTy(32))) {
      // One zero, at the end.
      auto *data = dyn_cast<ConstantDataSequential>(c);
      bool is_string = data ? data->isCString() : n == 1 && c->isNullValue();
      if (data && !element->isIntegerTy(8)) {
        is_string = !data->getElementAsInteger(n - 1);
        for (uint64_t i = 0; is_string && i != n - 1; ++i)
          is_string = data->getElementAsInteger(i) != 0;
      }
      if (is_string)
        d.char_size = element->getIntegerBitWidth() / 8;
    }
  }
  if (!c->isNullValue() && !isa<UndefValue>(c)) {
    if (d.size > INT32_MAX)
      return "size of a variable";
    auto *bytes = constant_bytes.Allocate<uint8_t>(d.size);
    memset(bytes, 0, d.size);
    SmallVector<DataReloc> relocs;
    if (!writeConstant(c, 0, {bytes, size_t(d.size)}, relocs))
      return "initializer";
    d.data = bytes;
    d.first_reloc = info.data_relocs.size(), d.num_relocs = relocs.size();
    for (const DataReloc &r : relocs)
      info.data_relocs.push(r);
  }
  info.definitions.push(d);
  return nullptr;
}

const char *Bridge::addIndirectSymbol(GlobalValue &gv, const Constant *target) {
  APInt addend(64, 0);
  const Value *base = target;
  for (;;) {
    base = base->stripAndAccumulateConstantOffsets(dl, addend, /*AllowNonInbounds=*/true);
    auto *alias = dyn_cast<GlobalAlias>(base);
    if (!alias)
      break;
    base = alias->getAliasee();
  }
  auto *object = dyn_cast<GlobalObject>(base);
  if (!object)
    return "alias";
  uint32_t symbol = symbolId(const_cast<GlobalObject *>(object));
  // Functions have no body any more, so LLVM does not know.
  if (info.symbols[symbol].linkage == Linkage::Undefined || object->hasCommonLinkage())
    return "alias";
  Definition d{};
  d.kind = isa<GlobalAlias>(gv) ? Definition::Alias : Definition::IFunc;
  d.symbol = symbolId(&gv);
  if (object->hasPrivateLinkage() && gv.getValueType()->isSized())
    d.size = dl.getTypeAllocSize(gv.getValueType());
  d.first_reloc = info.data_relocs.push({0, symbol, addend.getSExtValue()});
  d.num_relocs = 1;
  info.definitions.push(d);
  return nullptr;
}

void Bridge::addStructors(StringRef list, bool is_destructor) {
  auto *gv = m.getNamedGlobal(list);
  auto *functions = gv && gv->hasInitializer() ? dyn_cast<ConstantArray>(gv->getInitializer()) : nullptr;
  if (!functions)
    return;
  for (const Use &u : functions->operands()) {
    auto *entry = cast<ConstantStruct>(u);
    auto *f = dyn_cast<GlobalValue>(entry->getOperand(1)->stripPointerCasts());
    if (!f)
      continue;
    uint32_t comdat = ~0u;
    // The variable that it initializes.
    if (auto *key = dyn_cast<GlobalObject>(entry->getOperand(2)->stripPointerCasts())) {
      if (info.symbols[symbolId(key)].linkage == Linkage::Undefined)
        continue;
      comdat = comdatId(*key);
    }
    uint32_t priority = cast<ConstantInt>(entry->getOperand(0))->getLimitedValue(65535);
    info.structors.push({symbolId(f), priority, comdat, is_destructor});
  }
}

uint32_t Bridge::fileId(const DIFile *file) {
  auto [it, is_new] = file_ids.try_emplace(file, info.files.size());
  if (is_new) {
    SourceFile f{view(file->getDirectory()), view(file->getFilename()), {}, false};
    if (auto sum = file->getChecksum(); sum && sum->Kind == DIFile::CSK_MD5) {
      std::string bytes = fromHex(sum->Value);
      f.has_md5 = bytes.size() == sizeof(f.md5);
      memcpy(f.md5, bytes.data(), std::min(bytes.size(), sizeof(f.md5)));
    }
    info.files.push(f);
  }
  return it->second;
}

const char *Bridge::addDebugInfo(ArrayRef<Function *> functions) {
  NamedMDNode *units = m.getNamedMetadata("llvm.dbg.cu");
  if (!units || !units->getNumOperands())
    return nullptr;
  auto *unit = cast<DICompileUnit>(units->getOperand(0));
  if (unit->getEmissionKind() == DICompileUnit::NoDebug)
    return nullptr;
  if (units->getNumOperands() != 1 || m.getDwarfVersion() != 5 || m.isDwarf64())
    return "kind of debug info";
  info.unit.producer = view(unit->getProducer());
  info.unit.file = fileId(unit->getFile());
  info.unit.language = unit->getSourceLanguage().getUnversionedName();
  info.unit.dwarf_version = 5;
  for (auto [i, f] : enumerate(functions))
    if (const DISubprogram *p = f->getSubprogram()) {
      info.functions[i].subprogram =
          info.subprograms.push({view(p->getName()), view(p->getLinkageName()), fileId(p->getFile()), p->getLine(),
                                 p->getScopeLine(), !p->isLocalToUnit()});
    }
  for (MDNode *n : nodes) {
    auto *loc = dyn_cast_or_null<DILocation>(n);
    info.locations.push(loc ? SourceLocation{fileId(loc->getFile()), loc->getLine(), loc->getColumn()}
                            : SourceLocation{});
  }
  return nullptr;
}

const char *Bridge::addDefinitions(ArrayRef<Function *> functions) {
  if (unsupported_module)
    return unsupported_module;
  for (const auto &fragment : m.getModuleInlineAsm())
    if (!addModuleAsm(fragment.Asm))
      return "module asm";
  if (m.getNamedMetadata("llvm.raw.sections") || m.getNamedMetadata("llvm.linker.options") ||
      m.getNamedMetadata("llvm.dependent-libraries") || m.getNamedMetadata("llvm.commandline"))
    return "module metadata";
  SmallVector<GlobalValue *> used;
  collectUsedGlobalVariables(m, used, /*CompilerUsed=*/false);
  SmallPtrSet<GlobalValue *, 8> retained(used.begin(), used.end());

  for (auto [i, f] : enumerate(functions)) {
    if (f->hasAvailableExternallyLinkage())
      continue;
    if (f->hasMetadata(LLVMContext::MD_associated) || f->getSectionPrefix() || f->hasPartition())
      return "function metadata";
    Definition d{};
    d.kind = Definition::Function;
    d.symbol = symbolId(f);
    d.function = i;
    d.comdat = comdatId(*f);
    d.section = view(f->getSection());
    d.align = Log2(f->getAlign().valueOrOne());
    d.preferred_align = f->hasOptSize() ? 0 : 4;
    d.is_retained = retained.contains(f);
    info.definitions.push(d);
  }
  for (GlobalVariable &gv : m.globals())
    if (gv.hasInitializer() && !gv.isDeclarationForLinker() && !gv.hasAppendingLinkage() &&
        gv.getSection() != "llvm.metadata")
      if (const char *reason = addVariable(gv, retained.contains(&gv)))
        return reason;
  addStructors("llvm.global_ctors", /*is_destructor=*/false);
  addStructors("llvm.global_dtors", /*is_destructor=*/true);
  for (GlobalAlias &a : m.aliases())
    if (const char *reason = addIndirectSymbol(a, a.getAliasee()))
      return reason;
  for (GlobalIFunc &f : m.ifuncs())
    if (const char *reason = addIndirectSymbol(f, f.getResolver()))
      return reason;

  info.source_name = view(m.getSourceFileName());
  if (NamedMDNode *n = m.getNamedMetadata("llvm.ident"); n && n->getNumOperands())
    info.ident = view(cast<MDString>(n->getOperand(0)->getOperand(0))->getString());
  return addDebugInfo(functions);
}
} // namespace lamvil
