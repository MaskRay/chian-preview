//===- lamvil-bridge.cpp - Compile bitcode with lamvil's passes -----------===//
// Bitcode in; passes on lamvil's IR; an object file, LLVM IR or bitcode out. Or,
// for what needs LLVM only as the front end, a file of lamvil's IR.
#include "Bridge.h"
#include "EncodedFunctions.h"
#include "IR/ModuleFile.h"
#include "MachineExport.h"
#include "Passes/Pipeline.h"
#include "Support/Report.h"
#include "Target/X86/X86DirectCodeGen.h"
#include "Target/X86/Select.h"
#include "Target/X86/X86.h"

#include "llvm/Analysis/RuntimeLibcallInfo.h"
#include "llvm/Analysis/TargetLibraryInfo.h"
#include "llvm/Bitcode/BitcodeWriter.h"
#include "llvm/CodeGen/CommandFlags.h"
#include "llvm/CodeGen/MachineFunctionPass.h"
#include "llvm/CodeGen/TargetPassConfig.h"
#include "llvm/IR/DebugInfoMetadata.h"
#include "llvm/IR/LLVMContext.h"
#include "llvm/IR/LegacyPassManager.h"
#include "llvm/IR/Module.h"
#include "llvm/IR/Verifier.h"
#include "llvm/IRReader/IRReader.h"
#include "llvm/InitializePasses.h"
#include "llvm/MC/TargetRegistry.h"
#include "llvm/Option/LibraryOptions.h"
#include "llvm/PassRegistry.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/InitLLVM.h"
#include "llvm/Support/LibraryOptionsContext.h"
#include "llvm/Support/SourceMgr.h"
#include "llvm/Support/TargetSelect.h"
#include "llvm/Support/ToolOutputFile.h"
#include "llvm/Target/RegisterTargetPassConfigCallback.h"
#include "llvm/Target/TargetMachine.h"
#include "llvm/Transforms/IPO/AlwaysInliner.h"
#include "llvm/Transforms/Utils/BuildLibCalls.h"
#include <map>

using namespace llvm;
using lamvil::Bridge;
using lamvil::LocationMap;

enum class OutputKind { Object, IR, Bitcode, Module };

#define OPTIONS_STRUCT_DECL
#define OPTIONS_STRUCT_DEFS
#include "BridgeOptions.inc"

// The driver then compiles the file with clang.
constexpr int exit_unsupported = 3;

static int fail(const Twine &message) {
  errs() << "lamvil: error: " << message << '\n';
  return 1;
}

static const char *unsupportedReason(const Module &m, const BridgeOptions &options) {
  const Triple &t = m.getTargetTriple();
  bool is_code = options.emit == OutputKind::Object || options.emit == OutputKind::Module;
  if (is_code && (!t.isX86_64() || t.isX32() || !t.isOSLinux() || !t.isOSBinFormatELF()))
    return "target";
  for (const Function &f : m)
    if (f.isPresplitCoroutine())
      return "coroutine";
  return nullptr;
}

namespace {
class Compiler {
  const BridgeOptions &options;
  StringRef input;
  LLVMContext &context;
  lamvil::Report &report;
  std::unique_ptr<Module> m;
  std::unique_ptr<TargetMachine> tm;
  std::unique_ptr<Bridge> bridge;
  EncodedFunctions encoded;
  SelectedFunctions selected;
  // The functions that lamvil's passes compile.
  std::vector<Function *> functions;
  lamvil::Arena arena;
  std::vector<lamvil::Func> funcs;
  // Whether each function of functions calls setjmp or the like.
  // Functions that go around the passes or the code generator, by reason.
  std::map<std::string, unsigned> unsupported;
  double last_time = 0;

  // Reports the time since the last call.
  void endPhase(StringRef name) {
    double now = lamvil::cpuTimeMs();
    if (options.report_time)
      report.addTime(name, now - last_time);
    last_time = now;
  }
  std::string createTargetMachine();
  // Fills functions and funcs.
  void import();
  std::string optimize();
  // Imports the module and writes it to `out`. Returns why that is not possible.
  std::string writeModule(lamvil::ByteWriter &out);
  void generateDirectCode(const lamvil::PipelineResult &result);
  std::string selectInstructions(const lamvil::PipelineResult &result);
  void addEncoded(Function *f, EncodedFunction &&e, LocationMap &locations);
  std::string generateCode(SmallVectorImpl<char> &object);

public:
  Compiler(const BridgeOptions &options, StringRef input, LLVMContext &context, lamvil::Report &report)
      : options(options), input(input), context(context), report(report) {}
  int run();
};
} // namespace

void Compiler::import() {
  // clang leaves what library functions do with memory to a pass.
  if (none_of(*m, [](const Function &f) { return f.hasFnAttribute("no-builtins"); })) {
    TargetLibraryInfoImpl library(Triple(m->getTargetTriple()));
    TargetLibraryInfo tli(library);
    for (Function &f : *m)
      if (f.isDeclaration())
        inferNonMandatoryLibFuncAttrs(f, tli);
  }
  bridge = std::make_unique<Bridge>(*m, tm.get());
  Bridge &b = *bridge;
  std::vector<StringRef> reasons;
  auto classify = [&] {
    functions.clear();
    reasons.clear();
    for (Function &f : *m)
      if (const char *reason = f.isDeclaration() ? nullptr : b.unsupportedReason(f))
        reasons.push_back(reason);
      else if (!f.isDeclaration())
        functions.push_back(&f);
  };
  classify();
  if (!reasons.empty()) {
    // libstdc++ does not link unless always_inline functions are inlined.
    legacy::PassManager pm;
    pm.add(createAlwaysInlinerLegacyPass());
    pm.run(*m);
    classify();
  }
  for (StringRef reason : reasons)
    ++unsupported[("passes: " + reason).str()];

  b.declare(functions);
  funcs.resize(functions.size());
  for (auto [i, f] : enumerate(functions)) {
    funcs[i].setArena(arena);
    b.import(*f, funcs[i]);
  }
  endPhase("import");
}

std::string Compiler::writeModule(lamvil::ByteWriter &out) {
  import();
  if (!unsupported.empty())
    return unsupported.begin()->first;
  if (const char *reason = bridge->addDefinitions(functions))
    return reason;
  lamvil::writeModule(bridge->info, funcs, out);
  return "";
}

// Returns an error message, or an empty string.
std::string Compiler::optimize() {
  import();
  Bridge &b = *bridge;
  std::vector<std::string_view> names;
  for (Function *f : functions)
    names.push_back(f->getName());

  lamvil::PipelineOptions pipeline;
  if (options.passes)
    for (StringRef pass : split(*options.passes, ','))
      pipeline.passes.push_back(pass.str());
  else
    pipeline.passes = lamvil::getDefaultPasses(options.opt_level);
  pipeline.bisect_limit = options.bisect_limit;
  pipeline.print_bisect = options.print_bisect;
  pipeline.verify = options.verify;
  lamvil::PipelineResult result = lamvil::runPasses(arena, b.info, funcs, names, pipeline);
  if (!result.error.empty())
    return result.error;
  endPhase("passes");

  if (tm && options.opt_level < 2) {
    generateDirectCode(result);
    endPhase("direct code generation");
  } else if (tm && options.select) {
    if (std::string error = selectInstructions(result); !error.empty())
      return error;
    endPhase("instruction selection");
  }
  for (auto [i, f] : enumerate(functions)) {
    if (encoded.contains(f) || selected.contains(f))
      new UnreachableInst(context, BasicBlock::Create(context, "", f));
    else if (!result.is_dead[i])
      b.exportTo(funcs[i], *f);
    funcs[i].release();
  }
  for (auto [caller, callee] : result.inlined)
    b.mergeAttributes(*functions[caller], *functions[callee]);
  for (auto [i, f] : enumerate(functions))
    if (result.is_dead[i])
      f->eraseFromParent();
  for (GlobalVariable &v : make_early_inc_range(m->globals()))
    if (b.isDead(v)) {
      v.replaceAllUsesWith(PoisonValue::get(v.getType()));
      v.eraseFromParent();
    }
  std::string error;
  if (raw_string_ostream os(error); options.verify && verifyModule(*m, &os))
    return error;
  endPhase("export");
  return "";
}

void Compiler::addEncoded(Function *f, EncodedFunction &&e, LocationMap &locations) {
  for (lamvil::CodeEvent &x : e.code.events)
    if (x.kind == lamvil::CodeEvent::Loc) {
      e.locations.push_back(locations.get(x.value));
      x.value = e.locations.size() - 1;
    } else if (x.kind == lamvil::CodeEvent::OtherLoc) {
      e.locations.back() = DILocation::getMergedLocation(e.locations.back(), locations.get(x.value));
    }
  encoded.try_emplace(f, std::move(e));
}

// Compiles what lamvil's direct generator supports into encoded.
void Compiler::generateDirectCode(const lamvil::PipelineResult &result) {
  lamvil::X86DirectCodeGen generator(bridge->info);
  for (auto [i, f] : enumerate(functions)) {
    if (result.is_dead[i] || f->hasAvailableExternallyLinkage())
      continue;
    if (encoded.size() >= options.codegen_limit)
      break;
    EncodedFunction e;
    std::string reason = generator.compile(funcs[i], i, e.code);
    if (!reason.empty()) {
      ++unsupported["direct: " + reason];
      if (options.print_bisect)
        errs() << "direct: " << f->getName() << ": " << reason << '\n';
      continue;
    }
    LocationMap locations(*bridge, funcs[i]);
    addEncoded(f, std::move(e), locations);
  }
}

// Returns what a verifier found, or an empty string.
std::string Compiler::selectInstructions(const lamvil::PipelineResult &result) {
  lamvil::X86InstructionSelector selector(bridge->info);
  for (auto [i, f] : enumerate(functions)) {
    if (result.is_dead[i] || f->hasAvailableExternallyLinkage())
      continue;
    if (selected.size() + encoded.size() >= options.codegen_limit)
      break;
    SelectedFunction s;
    std::string reason = selector.select(funcs[i], i, s.code);
    if (!reason.empty()) {
      ++unsupported["select: " + reason];
      if (options.print_bisect)
        errs() << "select: " << f->getName() << ": " << reason << '\n';
      continue;
    }
    LocationMap locations(*bridge, funcs[i]);
    if (options.encode) {
      EncodedFunction e;
      reason = lamvil::mir::X86Generator().generate(s.code, bridge->info.functions[i], options.verify, e.code);
      if (StringRef(reason).starts_with("verifier"))
        return reason;
      if (reason.empty()) {
        addEncoded(f, std::move(e), locations);
        continue;
      }
      ++unsupported["encode: " + reason];
      if (options.print_bisect)
        errs() << "encode: " << f->getName() << ": " << reason << '\n';
    }
    s.locations.push_back(nullptr);
    DenseMap<uint32_t, uint32_t> numbers{{0, 0}};
    for (lamvil::MInst &x : s.code.insts) {
      auto [it, is_new] = numbers.try_emplace(x.loc, s.locations.size());
      if (is_new)
        s.locations.push_back(locations.get(x.loc));
      x.loc = it->second;
    }
    selected.try_emplace(f, std::move(s));
  }
  return "";
}

std::string Compiler::createTargetMachine() {
  const cl::LibraryOptionsContext &library_options = context.getLibraryOptions();
  const Triple &triple = m->getTargetTriple();
  std::string error;
  const Target *target = TargetRegistry::lookupTarget(triple, error);
  if (!target)
    return error;
  TargetOptions target_options = codegen::getTargetOptions(library_options, triple);
  target_options.FunctionSections = options.function_sections;
  target_options.DataSections = options.data_sections;
  tm.reset(target->createTargetMachine(triple, /*CPU=*/"", /*Features=*/"", target_options, Reloc::PIC_,
                                       m->getCodeModel(),
                                       options.opt_level < 2 ? CodeGenOptLevel::None : CodeGenOptLevel::Default));
  return "";
}

// Runs the code generator of llc on the functions without code.
std::string Compiler::generateCode(SmallVectorImpl<char> &object) {
  const Triple &triple = m->getTargetTriple();
  RegisterTargetPassConfigCallback callback([&](TargetMachine &, PassManagerBase &, TargetPassConfig *config) {
    // The last pass on modules before the passes on functions.
    PassRegistry &registry = *PassRegistry::getPassRegistry();
    initializePreISelIntrinsicLoweringLegacyPassPass(registry);
    const PassInfo *before = registry.getPassInfo(StringRef("pre-isel-intrinsic-lowering"));
    if (!encoded.empty())
      config->insertPass(before->getTypeInfo(), createEncodedFunctionsPass(*bridge, encoded));
    if (!selected.empty())
      insertMachineExportPass(*config, before->getTypeInfo(), *bridge, selected);
  });

  raw_svector_ostream os(object);
  legacy::PassManager pm;
  pm.add(new TargetLibraryInfoWrapperPass(TargetLibraryInfoImpl(triple, tm->Options.VecLib)));
  pm.add(new RuntimeLibraryInfoWrapper(tm->Options.MCOptions.ABIName, tm->Options.VecLib));
  if (tm->addPassesToEmitFile(pm, os, nullptr, CodeGenFileType::ObjectFile, /*DisableVerify=*/!options.verify))
    return "cannot generate an object file";
  pm.run(*m);
  return "";
}

int Compiler::run() {
  SMDiagnostic diagnostic;
  m = parseIRFile(input, diagnostic, context);
  if (!m) {
    diagnostic.print("lamvil", errs());
    return 1;
  }
  if (const char *reason = unsupportedReason(*m, options)) {
    if (options.report_stats)
      report.add("stats", (Twine("file: ") + reason).str(), "1");
    return exit_unsupported;
  }
  endPhase("read");

  if (options.emit == OutputKind::Object || options.emit == OutputKind::Module)
    if (std::string error = createTargetMachine(); !error.empty())
      return fail(error);
  SmallVector<char, 0> output;
  if (options.emit == OutputKind::Module) {
    lamvil::ByteWriter bytes;
    if (std::string reason = writeModule(bytes); !reason.empty()) {
      if (options.report_stats)
        report.add("stats", "object: " + reason, "1");
      return exit_unsupported;
    }
    output.assign(bytes.bytes.begin(), bytes.bytes.end());
  } else if (std::string error = optimize(); !error.empty()) {
    return fail(error);
  }

  if (options.emit == OutputKind::Object) {
    unsigned num_functions =
        count_if(*m, [](const Function &f) { return !f.isDeclaration() && !f.hasAvailableExternallyLinkage(); });
    if (std::string error = generateCode(output); !error.empty())
      return fail(error);
    if (options.report_stats)
      report.add("stats", "functions", std::to_string(num_functions));
  } else if (options.emit != OutputKind::Module) {
    raw_svector_ostream os(output);
    if (options.emit == OutputKind::IR)
      m->print(os, nullptr);
    else
      WriteBitcodeToFile(*m, os, /*ShouldPreserveUseListOrder=*/true);
  }
  std::error_code ec;
  ToolOutputFile out(options.o, ec, sys::fs::OF_None);
  if (ec)
    return fail(Twine(options.o) + ": " + ec.message());
  out.os() << StringRef(output.data(), output.size());
  out.os().flush();
  if (out.os().has_error())
    return fail(Twine(options.o) + ": " + out.os().error().message());
  out.keep();
  endPhase(options.emit == OutputKind::Object ? "code generation" : "write");
  if (options.report_stats)
    for (auto [reason, count] : unsupported)
      report.add("stats", reason, std::to_string(count));
  return 0;
}

int main(int argc, char **argv) {
  InitLLVM init(argc, argv);
  LLVMInitializeX86TargetInfo();
  LLVMInitializeX86Target();
  LLVMInitializeX86TargetMC();
  LLVMInitializeX86AsmPrinter();
  LLVMInitializeX86AsmParser();

  BumpPtrAllocator allocator;
  BridgeOptions options;
  SmallVector<StringRef, 1> inputs;
  if (Error e = opt::parseToolArgs(options, argc, argv, allocator, inputs))
    return fail(toString(std::move(e)));
  if (options.help) {
    BridgeOptions::optTable().printHelp(outs(), "lamvil-bridge [options] <bitcode> -o <file>",
                                        "Compile bitcode with lamvil");
    return 0;
  }
  if (inputs.size() != 1 || options.o.empty())
    return fail("one input file and -o are required");
  if (options.opt_level > 2)
    return fail("the optimization level is not 0, 1 or 2");

  SmallVector<const char *> llvm_args{argv[0]};
  std::string generator = options.opt_level < 2 ? "-direct-codegen" : "-x86-lindwurm",
              report_arg = generator + "-report";
  llvm_args.push_back(generator.c_str());
  if (options.report_stats)
    llvm_args.push_back(report_arg.c_str());
  StringSaver saver(allocator);
  for (StringRef arg : options.mllvm)
    llvm_args.push_back(saver.save(arg).data());
  cl::LibraryOptionsContext library_options;
  cl::parseCommandLineOptions(library_options, codegen::getToolOptions(), llvm_args);

  LLVMContext context(&library_options);
  lamvil::Report report(options.report_name.empty() ? inputs[0] : options.report_name, options.report);
  return Compiler(options, inputs[0], context, report).run();
}
