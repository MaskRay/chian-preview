//===- Driver.cpp - The lamvil command ------------------------------------===//
// Takes the options of GCC and Clang and compiles in this process. For what
// lamvil cannot compile yet, clang is the front end, and lamvil-bridge turns its
// bitcode into lamvil's IR or, at -O2, into an object file. Clang also links.
#include "Backend.h"
#include "Frontend.h"
#include "Support/Report.h"
#include "Support/TreeMap.h"
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <optional>
#include <span>
#include <spawn.h>
#include <sstream>
#include <string>
#include <string_view>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

extern char **environ;

using Args = std::vector<std::string>;
using lamvil::isOneOf, lamvil::startsWithOneOf;

// Of lamvil-bridge for a file that it cannot compile.
static constexpr int exit_unsupported = 3;

namespace {
// A directory that is removed with its files.
struct TempDir {
  std::string path;
  Args files;
  ~TempDir() {
    for (const std::string &file : files)
      unlink(file.c_str());
    if (!path.empty())
      rmdir(path.c_str());
  }
  std::string add(std::string_view name) { return files.emplace_back(path + "/" + std::string(name)); }
};

class Driver {
  // clang++ as lamvil++, for the libraries. It would compile .c files as C++.
  std::string linker = LAMVIL_CLANG;
  std::string bridge;
  // All arguments but those that only lamvil has.
  Args clang_args;
  // The name of the command and the arguments that only lamvil has.
  Args own_args;
  // For lamvil-bridge.
  Args bridge_args;
  // Leave the functions after the first N to LLVM's code generator.
  bool has_codegen_limit = false;
  lamvil::BackendOptions backend;
  std::string report_file;
  Args sources;
  // The indices of sources in clang_args.
  std::vector<size_t> source_indices;
  std::string output;
  // The first argument that only clang can do.
  std::string clang_only;
#if defined(__APPLE__) && defined(__aarch64__)
  lamvil::Triple target{lamvil::Arch::AArch64, lamvil::OS::MacOS};
#else
  lamvil::Triple target;
#endif
  // Options after which clang is no compiler, such as -E and --version.
  bool is_other_action = false;
  // Whether an input is a module interface unit, which only clang compiles.
  bool has_module_interface = false;
  // -E and -count-tokens.
  bool is_preprocessing = false, only_counts_tokens = false;
  bool only_checks = false;
  // An error instead of anything that clang would do.
  bool no_clang = false;
  // Clang is the front end for all files.
  bool uses_clang = false;
  bool compile_only = false, emit_ir = false, verbose = false, stats = false, time = false;
  // -###: the commands are printed, but not run.
  bool only_prints = false;
  // FILE:LINE:COLUMN
  std::string completion_at;
  std::vector<std::pair<std::string, std::string>> remapped_files;
  bool skips_unused = false, prints_references = false, prints_system_references = false,
       describes_declarations = false, lazy_declarations = true;
  std::string known_headers;
  bool has_dep_output = false, has_dep_file = false, has_dep_target = false;
  char opt_level = '0';
  bool is_small = false, vectorize = true;
  // False at the second attempt, for a function that the direct generator has to compile.
  bool uses_vectors = true;
  TempDir temp;
  // Where standard input begins if a source is read from it.
  off_t input_start = -1;

  int fail(const std::string &message) const {
    fprintf(stderr, "lamvil: error: %s\n", message.c_str());
    return 1;
  }
  // Makes standard input a file, which each attempt and clang can read from the start.
  int keepInput();
  void rewindInput() const {
    if (input_start >= 0)
      lseek(STDIN_FILENO, input_start, SEEK_SET);
  }
  // Prints what this process does for source `i` as a command, and where it looks for headers.
  void printOwnCommand(size_t i, const std::string &object, const lamvil::FrontendOptions &options) const;
  // Appends the arguments of clang for source `i` alone, without the output.
  void addArgsFor(size_t i, Args &args) const;
  // `messages`: a file for its stderr.
  int runProcess(const Args &args, double *ms = nullptr, const char *messages = nullptr) const;
  // Has clang do what the whole command says.
  int runClang() const;
  bool parseOwnOption(std::string_view arg);
  void parseOption(std::string_view arg, std::string_view value);
  // The output of the source, also if it is only a part of the link.
  std::string outputOf(size_t i, std::string_view extension) const;
  int preprocess();
  int compile(size_t i, const std::string &object);
  // Compiles in this process. Returns exit_unsupported if that is not possible.
  int compileSource(size_t n, const std::string &object);
  // The common end of both ways.
  int generateCode(lamvil::Arena &arena, lamvil::ModuleInfo &m, std::vector<lamvil::Func> &functions,
                   const std::string &object, lamvil::Report &report);
  // Compiles without LLVM. Returns exit_unsupported if that is not possible.
  int compileDirectly(const std::string &source, const std::string &bitcode, const std::string &object);
  void reportFallbacks(const std::string &source, const std::string &messages) const;

public:
  Driver(std::span<char *> argv);
  int run();
};
} // namespace

// Options whose value is the next argument.
static bool takesValue(std::string_view arg) {
  return isOneOf(arg, {"-o",
                       "-I",
                       "-B",
                       "-L",
                       "-l",
                       "-D",
                       "-U",
                       "-x",
                       "-T",
                       "-u",
                       "-z",
                       "-e",
                       "-h",
                       "-MF",
                       "-MT",
                       "-MQ",
                       "-MJ",
                       "-include",
                       "-imacros",
                       "-isystem",
                       "-iframework",
                       "-F",
                       "-framework",
                       "-iquote",
                       "-idirafter",
                       "-isysroot",
                       "-iprefix",
                       "-iwithprefix",
                       "-iwithprefixbefore",
                       "-include-pch",
                       "-Xclang",
                       "-Xlinker",
                       "-Xassembler",
                       "-Xpreprocessor",
                       "-mllvm",
                       "-target",
                       "-arch",
                       "-rpath",
                       "-soname",
                       "--param",
                       "-aux-info",
                       "--sysroot",
                       "-gcc-toolchain",
                       "-dumpdir"});
}

// Tells one build of lamvil from another, as ccache tells compilers apart; 0 if the executable is not found.
static uint64_t buildIdentity() {
  struct stat st;
#ifdef __APPLE__
  char path[4096];
  uint32_t size = sizeof(path);
  if (_NSGetExecutablePath(path, &size) || stat(path, &st))
    return 0;
#else
  if (stat("/proc/self/exe", &st))
    return 0;
#endif
  return lamvil::denseMix(lamvil::denseMix(uint64_t(st.st_size)) ^ uint64_t(st.st_mtime));
}

static bool isSource(std::string_view file) {
  size_t dot = file.rfind('.');
  return dot != std::string_view::npos &&
         isOneOf(file.substr(dot), {".c", ".i", ".cc", ".cp", ".cpp", ".cxx", ".CPP", ".c++", ".C", ".ii"});
}

static bool isModuleInterface(std::string_view file) {
  const size_t dot = file.rfind('.');
  return dot != std::string_view::npos && isOneOf(file.substr(dot), {".cppm", ".ccm", ".cxxm", ".c++m", ".ixx"});
}

// Whether the chain would drop or ignore what `arg` asks for.
static bool isClangOnly(std::string_view arg) {
  // The objects from C say so without it, and clang assembles the other sources.
  if (isOneOf(arg, {"-Wa,--noexecstack", "-Wa,-mrelax-relocations=no", "-Wa,-mrelax-relocations=yes", "-mcmodel=small",
                    "-mcmodel=kernel", "-gz=none"}))
    return false;
  return startsWithOneOf(arg, {"-fsanitize",
                               "-flto",
                               "-fprofile",
                               "-fcoverage",
                               "-ftest-coverage",
                               "--coverage",
                               "-fcs-profile",
                               "-gsplit-dwarf",
                               "-gz",
                               "-mcmodel=",
                               "-Wa,",
                               "-Wp,",
                               "-MJ",
                               "-Xassembler",
                               "-save-temps",
                               "--save-temps",
                               "-fxray",
                               "-fsplit-machine-functions",
                               "-fbasic-block",
                               "-femulated-tls",
                               "-fno-integrated-as",
                               "-fplugin",
                               "-fpass-plugin",
                               "-fopenmp-targets",
                               "-fmodule",
                               "-foffload",
                               "-fveclib",
                               "-ftrap-function",
                               "-fenable-matrix"}) ||
         isOneOf(arg, {"-m32", "-mllvm", "-mx32", "-m16", "-fno-use-init-array", "-fdebug-types-section"});
}

int Driver::keepInput() {
  input_start = lseek(STDIN_FILENO, 0, SEEK_CUR);
  if (input_start >= 0)
    return 0;
  FILE *const f = tmpfile();
  if (!f)
    return fail(std::string("cannot create a temporary file: ") + strerror(errno));
  char buffer[1 << 14];
  ssize_t n;
  while ((n = read(STDIN_FILENO, buffer, sizeof buffer)) > 0)
    fwrite(buffer, 1, n, f);
  if (n < 0 || fflush(f) || ferror(f) || dup2(fileno(f), STDIN_FILENO) < 0)
    return fail(std::string("cannot read standard input: ") + strerror(errno));
  fclose(f);
  input_start = 0;
  rewindInput();
  return 0;
}

static void printCommand(const Args &args) {
  for (const std::string &arg : args) {
    fputs(" \"", stderr);
    for (const char c : arg) {
      if (c == '"' || c == '\\' || c == '$')
        fputc('\\', stderr);
      fputc(c, stderr);
    }
    fputc('"', stderr);
  }
  fputc('\n', stderr);
}

// Returns the exit code; a signal gives 128 + its number.
int Driver::runProcess(const Args &args, double *ms, const char *messages) const {
  // clang prints its own commands if it gets -###.
  const bool clang_prints = only_prints && std::ranges::find(args, "-###") != args.end();
  if (verbose && !clang_prints)
    printCommand(args);
  if (only_prints && !clang_prints)
    return 0;
  rewindInput();
  std::vector<char *> argv;
  for (const std::string &arg : args)
    argv.push_back(const_cast<char *>(arg.c_str()));
  argv.push_back(nullptr);
  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  if (messages)
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, messages, O_WRONLY | O_CREAT | O_TRUNC, 0600);
  pid_t pid;
  int error = posix_spawnp(&pid, argv[0], &actions, nullptr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&actions);
  if (error)
    return fail("cannot run " + args[0] + ": " + strerror(error));
  int status;
  rusage usage;
  while (wait4(pid, &status, 0, &usage) < 0)
    if (errno != EINTR)
      return fail(std::string("wait4: ") + strerror(errno));
  if (ms) {
    auto to_ms = [](timeval t) { return t.tv_sec * 1e3 + t.tv_usec / 1e3; };
    *ms = to_ms(usage.ru_utime) + to_ms(usage.ru_stime);
  }
  if (WIFSIGNALED(status)) {
    fail(args[0] + ": " + strsignal(WTERMSIG(status)));
    return 128 + WTERMSIG(status);
  }
  return WEXITSTATUS(status);
}

// Options that clang does not get.
bool Driver::parseOwnOption(std::string_view arg) {
  if (arg == "-stats") {
    stats = true;
    bridge_args.push_back("-report-stats");
  } else if (arg == "-count-tokens") {
    is_preprocessing = only_counts_tokens = true;
  } else if (arg == "-fno-clang" || arg == "-fclang") {
    no_clang = arg == "-fno-clang";
    uses_clang = !no_clang;
  } else if (arg == "-time") {
    time = true;
    bridge_args.push_back("-report-time");
  } else if (arg.starts_with("-report=")) {
    report_file = arg.substr(strlen("-report="));
    bridge_args.emplace_back(arg);
  } else if (arg == "-fskip-unused-declarations") {
    skips_unused = true;
  } else if (arg.starts_with("-fknown-headers=")) {
    known_headers = arg.substr(strlen("-fknown-headers="));
  } else if (isOneOf(arg, {"-print-references", "-print-references=all", "-print-references=text"})) {
    prints_references = true;
    prints_system_references |= arg.ends_with("=all");
    describes_declarations |= arg.ends_with("=text");
  } else if (arg.starts_with("-code-completion-at=")) {
    completion_at = arg.substr(strlen("-code-completion-at="));
  } else if (arg.starts_with("-remap-file=") && arg.find(';') != arg.npos) {
    const std::string_view files = arg.substr(strlen("-remap-file="));
    remapped_files.emplace_back(files.substr(0, files.find(';')), files.substr(files.find(';') + 1));
    no_clang = true;
  } else if (arg == "-fno-lazy-declarations") {
    lazy_declarations = false;
  } else if (arg == "-emit-llvm") {
    emit_ir = backend.emits_ir = true;
    bridge_args.push_back("-emit=ll");
  } else if (startsWithOneOf(arg, {"-bisect-limit=", "-codegen-limit=", "-passes="}) || arg == "-print-bisect" ||
             arg == "-verify") {
    bridge_args.emplace_back(arg);
    std::string value(arg.substr(std::min(arg.find('=') + 1, arg.size())));
    if (arg.starts_with("-bisect-limit=")) {
      backend.pipeline.bisect_limit = strtoul(value.c_str(), nullptr, 10);
    } else if (arg.starts_with("-passes=")) {
      backend.has_passes = true;
      std::stringstream list(value);
      for (std::string pass; std::getline(list, pass, ',');)
        backend.pipeline.passes.push_back(pass);
    } else if (arg == "-print-bisect") {
      backend.pipeline.print_bisect = true;
    } else if (arg == "-verify") {
      backend.pipeline.verify = true;
    } else {
      has_codegen_limit = true;
    }
  } else {
    return false;
  }
  return true;
}

// `value`: that of an option for which takesValue() is true.
void Driver::parseOption(std::string_view arg, std::string_view value) {
  if (arg.starts_with("-o") && !startsWithOneOf(arg, {"-object"})) {
    output = arg == "-o" ? value : arg.substr(2);
  } else if (isOneOf(arg, {"-c", "-S"})) {
    compile_only = true;
    backend.object.is_text |= arg == "-S";
  } else if (isOneOf(arg, {"-v", "-###"})) {
    verbose = true;
    only_prints |= arg == "-###";
  } else if (arg.starts_with("-O")) {
    char level = arg.size() == 2 ? '1' : arg[2];
    opt_level = level == '0' ? '0' : level == '1' || level == 'g' ? '1' : '2';
    is_small = level == 's' || level == 'z';
  } else if (isOneOf(arg, {"-fvectorize", "-fno-vectorize", "-ftree-vectorize", "-fno-tree-vectorize"})) {
    vectorize = !arg.starts_with("-fno-");
  } else if (isOneOf(arg, {"-ffunction-sections", "-fno-function-sections"})) {
    backend.object.function_sections = arg == "-ffunction-sections";
  } else if (isOneOf(arg, {"-fdata-sections", "-fno-data-sections"})) {
    backend.object.data_sections = arg == "-fdata-sections";
  } else if (isOneOf(arg, {"-fzero-initialized-in-bss", "-fno-zero-initialized-in-bss"})) {
    backend.object.zeros_in_bss = arg == "-fzero-initialized-in-bss";
  } else if (arg.starts_with("-Wa,-mrelax-relocations=")) {
    backend.object.relaxes_got_loads = arg.ends_with("=yes");
  } else if (isOneOf(arg, {"-MD", "-MMD"})) {
    has_dep_output = true;
  } else if (arg.starts_with("-MF")) {
    has_dep_file = true;
  } else if (startsWithOneOf(arg, {"-MT", "-MQ"})) {
    has_dep_target = true;
  } else if (arg == "-E") {
    is_preprocessing = true;
  } else if (arg == "-fsyntax-only") {
    only_checks = true;
  } else if (isOneOf(arg, {"-C", "-CC", "-dD", "-dI", "-dN", "-dU"}) ||
             startsWithOneOf(arg, {"-dump", "-print-", "--print-", "--help", "-working-directory"}) ||
             isOneOf(arg, {"-M", "-MM", "--version", "--precompile"})) {
    is_other_action = true;
  } else if (arg.starts_with("-x")) {
    std::string_view language = arg == "-x" ? value : arg.substr(2);
    if (!isOneOf(language, {"c", "c++", "cpp-output", "c++-cpp-output", "none"}))
      is_other_action = true;
    has_module_interface |= language == "c++-module";
  }
}

// The arguments with -Wp,-MD,FILE as -MD -MF FILE and the macros of -Wp, on their own, as clang rewrites them.
// Behind "--" are only files.
static Args expandArgs(std::span<char *> argv) {
  Args args;
  bool has_only_files = false;
  for (const std::string_view arg : argv) {
    if (has_only_files) {
      args.push_back((arg.starts_with('-') && arg != "-" ? "./" : "") + std::string(arg));
      continue;
    }
    if (arg == "--") {
      has_only_files = true;
      continue;
    }
    if (!arg.starts_with("-Wp,")) {
      args.emplace_back(arg);
      continue;
    }
    Args parts;
    std::stringstream list(std::string(arg.substr(strlen("-Wp,"))));
    for (std::string part; std::getline(list, part, ',');)
      parts.push_back(part);
    if (parts.size() == 2 && isOneOf(parts[0], {"-MD", "-MMD"}))
      args.insert(args.end(), {parts[0], "-MF", parts[1]});
    else if (std::ranges::all_of(parts, [](const std::string &p) { return startsWithOneOf(p, {"-D", "-U"}); }))
      args.insert(args.end(), parts.begin(), parts.end());
    else
      args.emplace_back(arg);
  }
  return args;
}

Driver::Driver(std::span<char *> argv_of_main) {
  const Args argv = expandArgs(argv_of_main);
  std::string_view name = argv[0];
  if (name.ends_with("++"))
    linker += "++";
  clang_args.push_back(LAMVIL_CLANG);
  own_args.push_back(argv[0]);
#ifdef __linux__
  char exe[4096];
  ssize_t size = readlink("/proc/self/exe", exe, sizeof(exe));
  std::string_view path(exe, std::max<ssize_t>(size, 0));
  bridge = std::string(path.substr(0, path.rfind('/') + 1)) + "lamvil-bridge";
#endif

  bool has_language = false;
  for (size_t i = 1; i != argv.size(); ++i) {
    std::string_view arg = argv[i];
    if (parseOwnOption(arg)) {
      own_args.emplace_back(arg);
      continue;
    }
    bool is_input = arg == "-" || !arg.starts_with('-');
    if (is_input && (has_language || isSource(arg))) {
      sources.emplace_back(arg);
      source_indices.push_back(clang_args.size());
    }
    has_module_interface |= is_input && isModuleInterface(arg);
    clang_args.emplace_back(arg);
    if (is_input)
      continue;
    std::string_view value;
    if (takesValue(arg) && i + 1 != argv.size())
      value = clang_args.emplace_back(argv[++i]);
    else if (takesValue(arg))
      clang_only = std::string(arg) + " without a value";
    if (arg.starts_with("-x"))
      has_language = value != "none" && arg != "-xnone";
    if (arg.starts_with("--target="))
      value = arg.substr(strlen("--target="));
    const bool has_target = arg.starts_with("--target=") || arg == "-target" || arg == "-arch";
    if (clang_only.empty() && (isClangOnly(arg) || (has_target && !lamvil::parseTriple(value, target))))
      clang_only = arg.substr(0, arg.find('='));
    if (startsWithOneOf(arg, {"-mmacosx-version-min=", "-mmacos-version-min="}))
      lamvil::setMacOSVersion(std::string_view(arg).substr(arg.find('=') + 1), target);
    parseOption(arg, value);
  }
  // An index or completion comes from lamvil alone, and no code with it, so what only changes the code does not matter.
  if (prints_references || !completion_at.empty()) {
    no_clang = only_checks = true;
    uses_clang = false;
    clang_only.clear();
  }
}

static std::string replaceExtension(std::string_view file, std::string_view extension) {
  size_t dot = file.rfind('.'), slash = file.rfind('/');
  if (dot != std::string_view::npos && (slash == std::string_view::npos || dot > slash))
    file = file.substr(0, dot);
  return std::string(file) + std::string(extension);
}

// For -MD without -MF and -MT.
static void setDefaultDeps(lamvil::FrontendOptions &options, const std::string &output) {
  options.default_dep_target = output;
  if (options.dep_file.empty())
    options.dep_file = replaceExtension(output, ".d");
}

std::string Driver::outputOf(size_t i, std::string_view extension) const {
  return output.empty() ? replaceExtension(sources[i].substr(sources[i].rfind('/') + 1), extension) : output;
}

void Driver::addArgsFor(size_t i, Args &args) const {
  for (size_t j = 1; j != clang_args.size(); ++j) {
    if (clang_args[j] == "-o") {
      ++j;
      continue;
    }
    // The other inputs. Those that are no sources are for the linker.
    bool is_option = clang_args[j].starts_with("-") && clang_args[j] != "-";
    if (!is_option && j != source_indices[i])
      continue;
    if (clang_args[j].starts_with("-o") && !clang_args[j].starts_with("-object"))
      continue;
    args.push_back(clang_args[j]);
    if (is_option && takesValue(clang_args[j]) && j + 1 != clang_args.size())
      args.push_back(clang_args[++j]);
  }
}

void Driver::printOwnCommand(size_t i, const std::string &object, const lamvil::FrontendOptions &options) const {
  Args args = own_args;
  addArgsFor(i, args);
  std::erase_if(args, [](const std::string &arg) { return isOneOf(arg, {"-v", "-###"}); });
  if (!compile_only && !emit_ir && !is_preprocessing && !only_checks)
    args.push_back("-c");
  if (!object.empty())
    args.insert(args.end(), {"-o", object});
  fputs(" (in-process)\n", stderr);
  printCommand(args);
  if (only_prints)
    return;
  // CMake and others read the list in this form.
  fputs("#include \"...\" search starts here:\n", stderr);
  for (const std::string &d : options.preprocessor.quote_directories)
    fprintf(stderr, " %s\n", d.c_str());
  fputs("#include <...> search starts here:\n", stderr);
  for (const lamvil::IncludeDirectory &d : options.preprocessor.directories)
    if (!access(d.path.c_str(), X_OK))
      fprintf(stderr, " %s%s\n", d.path.c_str(), d.is_framework ? " (framework directory)" : "");
  fputs("End of search list.\n", stderr);
}

int Driver::compileSource(size_t n, const std::string &object) {
  rewindInput();
  lamvil::Report report(sources[n], report_file);
  auto give_up = [&](const std::string &reason) {
    if (no_clang)
      return fail(sources[n] + ": " + reason + " is not supported yet");
    if (stats)
      report.add("stats", "front end: " + reason, "1");
    return exit_unsupported;
  };
  lamvil::FrontendOptions options(std::span{clang_args}.subspan(1), sources[n], target, !no_clang,
                                  prints_references || !completion_at.empty());
  for (const std::string &option : options.skipped)
    fprintf(stderr, "lamvil: warning: %s: %s is not supported yet and is left out of the index\n", sources[n].c_str(),
            option.c_str());
  uses_vectors &= !options.lowering.no_sse;
  options.lowering.whole_vectors &= uses_vectors;
  if (!options.unsupported.empty())
    return give_up(options.unsupported);
  if (verbose)
    printOwnCommand(n, object, options);
  if (only_prints)
    return 0;
  options.parser.reads_all = !skips_unused;
  options.parser.has_references = prints_references;
  options.prints_system_references = prints_system_references;
  options.describes_declarations = describes_declarations;
  options.completion_at = completion_at;
  options.remapped_files = remapped_files;
  // What nothing uses in a system header is only read, and so indexed, without lazy declarations.
  options.parser.lazy_declarations = lazy_declarations && !prints_system_references;
  // Without the check of what is not used no header is checked.
  std::optional<lamvil::KeyTable> table;
  if (!known_headers.empty() && !skips_unused)
    if (const uint64_t build = buildIdentity()) {
      options.option_hash = lamvil::denseMix(options.option_hash ^ build);
      options.known_headers = &table.emplace(known_headers);
    }
  // Only after a compilation that did not leave the file to clang.
  auto remember = [&](const lamvil::FrontendResult &result) {
    for (uint64_t key : result.checked_headers)
      table->add(key);
  };
  setDefaultDeps(options, outputOf(n, ".o"));
  lamvil::Arena arena;
  lamvil::ModuleInfo m;
  std::vector<lamvil::Func> functions;
  lamvil::FrontendResult result =
      lamvil::parseSource(arena, sources[n], options, m, functions, time ? &report : nullptr);
  if (!result.unsupported.empty())
    return give_up(result.unsupported);
  if (result.has_errors && !no_clang) {
    // Clang explains it better, or knows more.
    if (verbose)
      fputs(result.messages.c_str(), stderr);
    return give_up("error");
  }
  fputs(result.messages.c_str(), stderr);
  if (result.has_errors || only_checks) {
    remember(result);
    return result.has_errors;
  }
  const bool had_vectors = uses_vectors;
  int code = generateCode(arena, m, functions, object, report);
  if (code == exit_unsupported && uses_vectors != had_vectors) {
    code = compileSource(n, object);
    uses_vectors = had_vectors;
    return code;
  }
  if (!code)
    remember(result);
  return code == exit_unsupported && no_clang ? 1 : code;
}

int Driver::generateCode(lamvil::Arena &arena, lamvil::ModuleInfo &m, std::vector<lamvil::Func> &functions,
                         const std::string &object, lamvil::Report &report) {
  backend.opt_level = opt_level - '0';
  backend.pipeline.vectorize = vectorize && uses_vectors && !is_small;
  backend.pipeline.has_vectors = uses_vectors;
  lamvil::BackendResult result = lamvil::compileModule(arena, m, functions, object, backend, time ? &report : nullptr);
  if (!result.error.empty())
    return fail(result.error);
  if (result.unsupported.empty()) {
    if (stats) {
      report.add("stats", "functions", std::to_string(result.num_functions));
      for (auto &[reason, count] : result.not_optimized)
        report.add("stats", reason, std::to_string(count));
    }
    return 0;
  }
  if (result.has_vectors && uses_vectors)
    uses_vectors = false;
  else if (no_clang)
    fail(result.unsupported + " is not supported yet");
  else if (stats)
    report.add("stats", "object: " + result.unsupported, "1");
  return exit_unsupported;
}

int Driver::compile(size_t i, const std::string &object) {
  if (!has_codegen_limit && !uses_clang)
    if (int code = compileSource(i, object); code != exit_unsupported)
      return code;
  // The bridge is only for x86-64, writes no assembly, and is built only if LLVM is there.
  if (target.isAArch64() || (backend.object.is_text && !emit_ir) || access(bridge.c_str(), X_OK))
    return exit_unsupported;
  Args args = {clang_args[0]};
  addArgsFor(i, args);
  std::string bitcode = temp.add(std::to_string(i) + ".bc");
  std::erase(args, "-S");
  if (!compile_only || backend.object.is_text)
    args.insert(args.end(), {"-c", "-Qunused-arguments"});
  args.insert(args.end(), {"-emit-llvm", "-Xclang", "-disable-llvm-passes", "-o", bitcode});
  // clang derives these from the output, which is not the one of the user.
  if (has_dep_output && !has_dep_file)
    args.insert(args.end(), {"-MF", replaceExtension(outputOf(i, ".o"), ".d")});
  if (has_dep_output && !has_dep_target)
    args.insert(args.end(), {"-MQ", outputOf(i, ".o")});
  double ms;
  if (int code = runProcess(args, &ms))
    return code;
  if (time)
    lamvil::Report(sources[i], report_file).addTime("front end", ms);

  if (!emit_ir && !has_codegen_limit)
    if (int code = compileDirectly(sources[i], bitcode, object); code != exit_unsupported)
      return code;
  args = {bridge, std::string("-O") + opt_level, bitcode, "-o", object, "-report-name=" + sources[i]};
  args.insert(args.end(), bridge_args.begin(), bridge_args.end());
  if (backend.object.function_sections)
    args.push_back("-function-sections");
  if (backend.object.data_sections)
    args.push_back("-data-sections");
  if (!backend.object.zeros_in_bss)
    args.push_back("-mllvm=-nozero-initialized-in-bss");
  if (!stats)
    return runProcess(args);
  std::string messages = temp.add("messages");
  int code = runProcess(args, nullptr, messages.c_str());
  reportFallbacks(sources[i], messages);
  return code;
}

int Driver::compileDirectly(const std::string &source, const std::string &bitcode, const std::string &object) {
  std::string module = temp.add("module");
  Args args = {bridge, std::string("-O") + opt_level, bitcode, "-emit=lamvil", "-o", module, "-report-name=" + source};
  for (const std::string &arg : bridge_args)
    if (arg.starts_with("-report"))
      args.push_back(arg);
  if (int code = runProcess(args); code || only_prints)
    return code;
  std::vector<uint8_t> bytes;
  lamvil::Arena arena;
  lamvil::ModuleInfo m;
  std::vector<lamvil::Func> functions;
  double start = lamvil::cpuTimeMs();
  if (std::string error = lamvil::readModuleFile(module, bytes, arena, m, functions); !error.empty())
    return fail(error);
  lamvil::Report report(source, report_file);
  if (time)
    report.addTime("read", lamvil::cpuTimeMs() - start);
  return generateCode(arena, m, functions, object, report);
}

// Counts the reports of LLVM's -direct-codegen about functions that it leaves to
// the older path, "direct-codegen: <function>: <reason>", and prints the rest.
void Driver::reportFallbacks(const std::string &source, const std::string &messages) const {
  lamvil::TreeMap<std::string, unsigned> counts;
  std::ifstream in(messages);
  for (std::string line; std::getline(in, line);) {
    size_t function = line.find(": "), reason = line.find(": ", function + 2);
    std::string generator = line.substr(0, function);
    if (generator == "direct-codegen" && reason != std::string::npos)
      ++counts[generator + line.substr(reason)];
    else
      fprintf(stderr, "%s\n", line.c_str());
  }
  lamvil::Report report(source, report_file);
  for (auto &[name, count] : counts)
    report.add("stats", name, std::to_string(count));
}

int Driver::preprocess() {
  lamvil::FrontendOptions options(std::span{clang_args}.subspan(1), sources[0], target, !no_clang);
  options.remapped_files = remapped_files;
  setDefaultDeps(options, outputOf(0, ".o"));
  if (verbose && options.unsupported.empty()) {
    printOwnCommand(0, output, options);
    if (only_prints)
      return 0;
  }
  lamvil::FrontendResult result = lamvil::preprocess(sources[0], output, !only_counts_tokens, options);
  if (!result.unsupported.empty()) {
    if (no_clang || only_counts_tokens)
      return fail(result.unsupported + " is not supported yet");
    if (stats)
      lamvil::Report(sources[0], report_file).add("stats", "front end: " + result.unsupported, "1");
    return runClang();
  }
  fputs(result.messages.c_str(), stderr);
  if (only_counts_tokens)
    printf("%u\n", result.num_tokens);
  return result.has_errors;
}

int Driver::runClang() const {
  Args args = clang_args;
  if (!compile_only && !is_preprocessing && !only_checks)
    args[0] = linker;
  return runProcess(args);
}

int Driver::run() {
  if (has_module_interface && no_clang)
    return fail("a module interface unit is not supported yet");
  if (sources.empty() || is_other_action)
    return runClang();
  if (std::ranges::find(sources, "-") != sources.end())
    if (const int code = keepInput())
      return code;
  for (const std::string &source : sources)
    if (source != "-" && access(source.c_str(), R_OK))
      return fail(source + ": " + strerror(errno));
  if (is_preprocessing)
    return sources.size() == 1 ? preprocess() : runClang();
  // Without a fallback there is no output that is silently not lamvil's.
  auto fall_back = [&](const std::string &reason) {
    if (emit_ir || no_clang)
      return fail(reason + " is not supported yet");
    if (stats)
      lamvil::Report(sources[0], report_file).add("stats", "file: " + reason, "1");
    return runClang();
  };
  if (!clang_only.empty())
    return fall_back(clang_only);
  if (backend.object.is_text && !emit_ir && target.isMacOS())
    return fall_back("-S for macOS");
  if (only_checks) {
    if (sources.size() != 1 || (has_dep_output && !prints_references))
      return fall_back("-fsyntax-only with several files or -MD");
    const int code = uses_clang ? exit_unsupported : compileSource(0, "");
    return code == exit_unsupported ? runClang() : code;
  }
  if ((compile_only || emit_ir) && sources.size() > 1 && !output.empty())
    return fail("cannot specify -o when generating multiple output files");

  const char *dir = getenv("TMPDIR");
  temp.path = std::string(dir && *dir ? dir : "/tmp") + "/lamvil-XXXXXX";
  if (!mkdtemp(temp.path.data())) {
    temp.path.clear();
    return fail(std::string("cannot create a temporary directory: ") + strerror(errno));
  }
  Args link_args = clang_args;
  link_args[0] = linker;
  const std::string_view extension = emit_ir ? ".ll" : backend.object.is_text ? ".s" : ".o";
  for (size_t i = 0; i != sources.size(); ++i) {
    const std::string object = !compile_only && !emit_ir ? temp.add(std::to_string(i) + ".o") : outputOf(i, extension);
    int code = compile(i, object);
    // The bridge has counted this file and does not support it.
    if (code == exit_unsupported)
      return emit_ir ? fail("the file needs a feature that is not supported yet") : runClang();
    if (code)
      return code;
    // clang does not print a command with a missing file.
    if (only_prints && !compile_only && !emit_ir)
      std::ofstream{object};
    link_args[source_indices[i]] = object;
  }
  if (compile_only || emit_ir)
    return 0;
  // The inputs have no language of their own any more.
  for (size_t i = 0; i != link_args.size(); ++i)
    if (link_args[i] == "-x")
      link_args[i + 1] = "none";
    else if (link_args[i].starts_with("-x"))
      link_args[i] = "-xnone";
  link_args.push_back("-Qunused-arguments");
  const int code = runProcess(link_args);
  if (code || !target.isMacOS() ||
      !lamvil::FrontendOptions(std::span(clang_args).subspan(1), sources[0], target, !no_clang).has_debug_info)
    return code;
  // Debuggers look into the objects, which are temporary.
  const std::string program = output.empty() ? "a.out" : output;
  return runProcess({"dsymutil", program, "-o", program + ".dSYM"});
}

int main(int argc, char **argv) {
  // The parser recurses for nested code. The kernel looks at the limit when the stack grows.
  rlimit stack;
  constexpr rlim_t wanted = 64 << 20;
  if (!getrlimit(RLIMIT_STACK, &stack) && stack.rlim_cur < wanted) {
    stack.rlim_cur = std::min(wanted, stack.rlim_max);
    setrlimit(RLIMIT_STACK, &stack);
  }
  return Driver({argv, size_t(argc)}).run();
}
