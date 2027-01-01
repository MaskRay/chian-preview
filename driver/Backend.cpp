//===- Backend.cpp - From lamvil's IR to an object file -------------------===//
#include "Backend.h"
#include "IR/ModuleFile.h"
#include "IR/PrintLLVM.h"
#include "Target/CodeGenerator.h"
#include <cerrno>
#include <cstdio>

namespace lamvil {
static bool readFile(const std::string &path, std::vector<uint8_t> &out) {
  FILE *f = fopen(path.c_str(), "rb");
  if (!f)
    return false;
  fseek(f, 0, SEEK_END);
  out.resize(std::max(ftell(f), 0L));
  rewind(f);
  bool ok = fread(out.data(), 1, out.size(), f) == out.size();
  fclose(f);
  return ok;
}

static bool writeFile(const std::string &path, std::string_view content) {
  bool is_stdout = path == "-";
  FILE *f = is_stdout ? stdout : fopen(path.c_str(), "wb");
  if (!f)
    return false;
  bool ok = fwrite(content.data(), 1, content.size(), f) == content.size();
  return !(is_stdout ? fflush(f) : fclose(f)) && ok;
}

std::string readModuleFile(const std::string &path, std::vector<uint8_t> &bytes, Arena &arena, ModuleInfo &m,
                           std::vector<Func> &functions) {
  if (!readFile(path, bytes))
    return path + ": " + strerror(errno);
  return readModule(bytes, arena, m, functions) ? "" : "lamvil and lamvil-bridge are of different builds";
}

BackendResult compileModule(Arena &arena, ModuleInfo &m, std::vector<Func> &functions, const std::string &output,
                            const BackendOptions &options, Report *times) {
  double last_time = cpuTimeMs();
  auto end_phase = [&](std::string_view name) {
    double now = cpuTimeMs();
    if (times)
      times->addTime(name, now - last_time);
    last_time = now;
  };
  BackendResult result;
  std::vector<std::string_view> names(functions.size());
  for (const Definition &d : m.definitions)
    if (d.kind == Definition::Function)
      names[d.function] = m.symbols[d.symbol].name;
  PipelineOptions pipeline = options.pipeline;
  if (!options.has_passes)
    pipeline.passes = getDefaultPasses(options.opt_level);
  PipelineResult passes = runPasses(arena, m, functions, names, pipeline);
  if (!passes.error.empty()) {
    result.error = passes.error;
    return result;
  }
  uint32_t num_definitions = 0;
  for (const Definition &d : m.definitions)
    if (d.kind == Definition::Function || !m.symbols[d.symbol].is_dead)
      m.definitions[num_definitions++] = d;
  m.definitions.shrink(num_definitions);
  end_phase("passes");

  if (options.emits_ir) {
    for (uint32_t i = 0; i != m.calls.size(); ++i)
      if (m.calls[i].kind == Intrinsic::NeonInstruction) {
        result.error = "LLVM IR for the instructions behind arm_neon.h is not supported";
        return result;
      }
    if (!writeFile(output, printLLVM(m, functions, passes.is_dead)))
      result.error = output + ": " + strerror(errno);
    return result;
  }
  const std::unique_ptr<CodeGenerator> generator = CodeGenerator::create(m);
  const std::unique_ptr<ObjectWriter> object = ObjectWriter::create(m, options.object);
  FunctionCode code;
  for (const Definition &d : m.definitions) {
    if (d.kind != Definition::Function || passes.is_dead[d.function])
      continue;
    std::string reason =
        options.opt_level < 2 ? "" : generator->optimize(functions[d.function], d.function, pipeline.verify, code);
    if (reason.starts_with("encode: verifier")) {
      result.error = std::string(names[d.function]) + ": " + reason;
      return result;
    }
    if (!reason.empty())
      ++result.not_optimized[reason];
    if (options.opt_level < 2 || !reason.empty())
      result.unsupported = generator->compile(functions[d.function], d.function, code);
    if (!result.unsupported.empty()) {
      result.has_vectors = passes.num_vectorized_loops || m.has_vector_operators;
      return result;
    }
    object->addFunction(d, functions[d.function], code);
    ++result.num_functions;
  }
  end_phase("code generation");
  ByteWriter bytes = object->finish(result.unsupported);
  if (!result.unsupported.empty())
    return result;
  if (!writeFile(output, {reinterpret_cast<const char *>(bytes.bytes.begin()), bytes.size()}))
    result.error = output + ": " + strerror(errno);
  end_phase("object");
  return result;
}
} // namespace lamvil
