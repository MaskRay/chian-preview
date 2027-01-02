//===- Frontend.cpp - From a source file to tokens ------------------------===//
#include "Frontend.h"
#include "Front/Unit.h"
#include "Lex/HeaderKeys.h"
#include "X86Processors.h"
#include <algorithm>
#include <charconv>
#include <cstdio>
#include <optional>
#include <unistd.h>

namespace lamvil {
// Returns whether `name` is a standard.
static bool parseStandard(std::string_view name, LangOptions &lang) {
  static constexpr struct {
    std::string_view name;
    LangOptions::Standard standard;
  } names[] = {
      {"c99", LangOptions::C99},     {"c9x", LangOptions::C99},     {"c11", LangOptions::C11},
      {"c1x", LangOptions::C11},     {"c17", LangOptions::C17},     {"c18", LangOptions::C17},
      {"c23", LangOptions::C23},     {"c2x", LangOptions::C23},     {"c++11", LangOptions::CXX11},
      {"c++0x", LangOptions::CXX11}, {"c++14", LangOptions::CXX14}, {"c++1y", LangOptions::CXX14},
      {"c++17", LangOptions::CXX17}, {"c++1z", LangOptions::CXX17}, {"c++20", LangOptions::CXX20},
      {"c++2a", LangOptions::CXX20}, {"c++23", LangOptions::CXX23}, {"c++2b", LangOptions::CXX23},
      {"c++26", LangOptions::CXX26}, {"c++2c", LangOptions::CXX26},
  };
  static constexpr std::pair<std::string_view, std::string_view> of_iso[] = {{"iso9899:1999", "c99"},
                                                                             {"iso9899:2011", "c11"},
                                                                             {"iso9899:2017", "c17"},
                                                                             {"iso9899:2018", "c17"},
                                                                             {"iso9899:2024", "c23"}};
  for (const auto &[iso, own] : of_iso)
    if (name == iso)
      name = own;
  lang.gnu = name.starts_with("gnu");
  std::string plain = lang.gnu ? "c" + std::string(name.substr(3)) : std::string(name);
  for (auto [n, standard] : names)
    if (n == plain) {
      lang.standard = standard;
      return true;
    }
  return false;
}

// Without a number they mean DWARF 5.
static constexpr std::string_view debug_options[] = {
    "-g", "-g1", "-g2", "-g3", "-ggdb", "-ggdb3", "-gdwarf", "-gdwarf-4", "-gdwarf-5", "-gline-tables-only"};

// Only for the linker. The value of one may be the next argument.
static bool isLinkerOption(std::string_view arg) {
  return startsWithOneOf(arg, {"-l", "-L", "-B", "-T",
                               "--ld-path=", "-fuse-ld=", "-rtlib=", "--rtlib=", "-unwindlib=", "--unwindlib="}) ||
         isOneOf(arg, {"-Xlinker",
                       "-z",
                       "-u",
                       "-e",
                       "-rpath",
                       "-framework",
                       "-r",
                       "-s",
                       "-static",
                       "-shared",
                       "-rdynamic",
                       "-pie",
                       "-no-pie",
                       "-nopie",
                       "-static-pie",
                       "-static-libgcc",
                       "-shared-libgcc",
                       "-static-libstdc++",
                       "-nostdlib",
                       "-nostdlib++",
                       "-nodefaultlibs",
                       "-nostartfiles",
                       "-nolibc",
                       "-stdlib=libstdc++",
                       "-fuse-linker-plugin",
                       "-fno-use-linker-plugin"});
}

// Returns the extension of x86-64 that `arg` turns on, or off with `is_off`, or null.
static const X86Extension *x86Option(std::string_view arg, bool &is_off) {
  if (!arg.starts_with("-m"))
    return nullptr;
  is_off = arg.starts_with("-mno-");
  const std::string_view name = arg.substr(is_off ? 5 : 2);
  // -msse4 is -msse4.2, and -mno-sse4 is -mno-sse4.1.
  return findX86Extension(name != "sse4" ? name : is_off ? "sse4.1" : "sse4.2");
}

// Returns the index of the intrinsic extension that `arg` turns on, or off with `is_off`, or -1.
static int x86IntrinsicOption(std::string_view arg, bool &is_off) {
  is_off = arg.starts_with("-mno-");
  const uint64_t set = arg.starts_with("-m") ? x86IntrinsicExtensions(arg.substr(is_off ? 5 : 2)) : 0;
  return set ? std::countr_zero(set) : -1;
}

// Changes nothing that the front end does.
static bool isIgnored(std::string_view arg) {
  // It implies -ffast-math.
  if (arg == "-Ofast")
    return false;
  if (startsWithOneOf(arg, {"-W",
                            "-g",
                            "-R",
                            "-Qunused",
                            "-fdiagnostics",
                            "-fno-diagnostics",
                            "-fcolor",
                            "-fno-color",
                            "-mtune=",
                            "-mprefer-vector-width=",
                            "--target=",
                            "-mmacosx-version-min=",
                            "-mmacos-version-min=",
                            "-pedantic",
                            "-O",
                            "-M",
                            "-fno-sanitize",
                            "-fexcess-precision=",
                            "-ftemplate-backtrace-limit=",
                            "-ftemplate-depth",
                            "-fmacro-backtrace-limit=",
                            "-fconstexpr-backtrace-limit=",
                            "-fcaret-diagnostics-max-lines=",
                            "-fspell-checking-limit=",
                            "-finline-limit=",
                            "-fmax-errors=",
                            "-fmessage-length=",
                            "-frandom-seed=",
                            "-fbracket-depth=",
                            "-fconstexpr-depth="}))
    return true;
  static constexpr std::string_view names[] = {
      "-c",
      "-S",
      "-fsyntax-only",
      "-E",
      "-P",
      "-dM",
      "-v",
      "-###",
      "-w",
      "-m64",
      "-march=x86-64",
      "-pipe",
      "-fPIC",
      "-fpic",
      "-fPIE",
      "-fpie",
      "-fno-PIC",
      "-fno-pic",
      "-fno-PIE",
      "-fno-pie",
      "-fexceptions",
      "-fno-exceptions",
      "-frtti",
      "-fno-rtti",
      "-fsized-deallocation",
      "-fno-sized-deallocation",
      "-fchar8_t",
      "-fno-char8_t",
      "-faligned-new",
      "-fno-aligned-new",
      "-faligned-new=16",
      "-fnew-alignment=16",
      "-faligned-allocation",
      "-fno-aligned-allocation",
      "-funsigned-char",
      "-fsigned-char",
      "-pthread",
      "-ffunction-sections",
      "-fno-function-sections",
      "-fdata-sections",
      "-fno-data-sections",
      "-fomit-frame-pointer",
      "-fno-omit-frame-pointer",
      "-momit-leaf-frame-pointer",
      "-mno-omit-leaf-frame-pointer",
      "-fno-strict-aliasing",
      "-fstrict-aliasing",
      "-fdefine-target-os-macros",
      "-fno-define-target-os-macros",
      "-fno-builtin",
      "-fbuiltin",
      "-fcommon",
      "-fno-common",
      "-fdeclspec",
      "-fno-declspec",
      "-fno-stack-protector",
      "-fstack-protector",
      "-fstack-protector-strong",
      "-fstack-protector-all",
      "-fstack-clash-protection",
      "-fno-stack-clash-protection",
      "-fcf-protection",
      "-fcf-protection=full",
      "-fcf-protection=branch",
      "-fcf-protection=return",
      "-fcf-protection=none",
      "-fno-ident",
      "-fno-ipa-cp",
      "-fno-trapping-math",
      "-fno-math-errno",
      "-ftrapv",
      "-fwrapv",
      "-fno-wrapv",
      "-fmath-errno",
      "-fvisibility-inlines-hidden",
      "-fno-visibility-inlines-hidden",
      "-foptimize-sibling-calls",
      "-fno-optimize-sibling-calls",
      "-fno-semantic-interposition",
      // What clang does without them.
      "-fdelete-null-pointer-checks",
      "-fno-delete-null-pointer-checks",
      "-felide-constructors",
      "-felide-type",
      "-fno-elide-type",
      "-fextended-identifiers",
      "-finput-charset=UTF-8",
      "-finput-charset=utf-8",
      "-fexec-charset=UTF-8",
      "-fexec-charset=utf-8",
      "-finline",
      "-fno-fast-math",
      "-fno-finite-math-only",
      "-fno-rounding-math",
      "-fshort-enums",
      "-fno-short-enums",
      "-fno-stack-check",
      "-fno-unsafe-math-optimizations",
      "-faccess-control",
      "-fno-access-control",
      "-falign-functions",
      "-fassume-sane-operator-new",
      "-fdollars-in-identifiers",
      "-ffor-scope",
      "-fhosted",
      "-fident",
      "-fjump-tables",
      "-fno-jump-tables",
      "-fno-check-new",
      "-fno-delayed-template-parsing",
      "-fno-gnu89-inline",
      "-fno-implicit-modules",
      "-fno-modules",
      "-fms-extensions",
      "-fno-ms-extensions",
      "-fno-profile-generate",
      "-fno-profile-use",
      "-fno-split-stack",
      "-fno-unsigned-char",
      "-foperator-names",
      "-fshort-wchar",
      "-fno-short-wchar",
      "-fno-operator-names",
      "-fsigned-bitfields",
      "-fuse-cxa-atexit",
      "-integrated-as",
      "-no-canonical-prefixes",
      "-funique-section-names",
      "-fno-debug-types-section",
      "-fno-split-machine-functions",
      "-fno-whole-program-vtables",
      "-mcmodel=small",
      "-mcmodel=kernel",
      "-mfpmath=sse",
      "-mno-retpoline",
      "-mtls-dialect=gnu",
      "-mtls-dialect=gnu2",
      "-fstrict-overflow",
      "-fno-strict-overflow",
      "-fthreadsafe-statics",
      "-fno-threadsafe-statics",
      "-fzero-initialized-in-bss",
      "-fno-zero-initialized-in-bss",
      "-mcx16",
      "-mno-cx16",
      "-mfxsr",
      "-mmmx",
      "-mno-mmx",
      "-mno-3dnow",
      "-mred-zone",
      "-mno-red-zone",
      "-msse",
      "-mno-sse",
      "-msse2",
      "-mno-sse2",
      "-mshstk",
      "-mno-shstk",
      "-fdirect-access-external-data",
      "-fno-direct-access-external-data",
      "-m80387",
      "-mno-80387",
      "-mno-fp-ret-in-387",
      // What it leaves out does no harm.
      "-mskip-rax-setup",
      "-mstack-alignment=8",
      "-mstack-alignment=16",
      "-fno-lto",
      "-fno-unroll-loops",
      "-funroll-loops",
      "-fno-inline",
      "-fno-vectorize",
      "-fvectorize",
      "-fintegrated-as",
      "-fgnu89-inline",
      "-ffp-contract=off",
      "-ffp-contract=on",
      "-ffp-contract=fast",
      "-nostdinc",
      "-nostdinc++",
  };
  bool is_off;
  if (std::ranges::find(names, arg) != std::end(names) || x86Option(arg, is_off) ||
      x86IntrinsicOption(arg, is_off) >= 0)
    return true;
  // -fNAME and -fno-NAME, which clang ignores, too, or which only permit something.
  static constexpr std::string_view flags =
      " addrsig align-jumps align-labels align-loops ansi-escape-codes approx-func associative-math autolink "
      "branch-count-reg caller-saves caret-diagnostics coroutines defer-pop discard-value-names "
      "eliminate-unused-debug-types expensive-optimizations fat-lto-objects file-reproducible gcse gcse-after-reload "
      "gcse-las gcse-sm "
      "implicit-templates "
      "inline-functions ivopts limit-debug-info merge-all-constants merge-constants modulo-sched peel-loops "
      "permissive plt prefetch-loop-arrays reciprocal-math rename-registers reorder-blocks schedule-insns "
      "schedule-insns2 show-column signed-zeros slp-vectorize spell-checking standalone-debug strength-reduce "
      "strict-enums strict-vtable-pointers temp-file tracer tree-dce tree-slp-vectorize tree-ter tree-vectorize "
      "tree-vrp unit-at-a-time unroll-all-loops unswitch-loops var-tracking vect-cost-model verbose-asm web "
      "whole-program ";
  // -mno-NAME for extensions that the code of lamvil never needs.
  static constexpr std::string_view extensions = " avx512f fma4 sahf tbm xop ";
  auto is_in = [](std::string_view name, std::string_view list) {
    return name.find(' ') == name.npos && list.find(" " + std::string(name) + " ") != list.npos;
  };
  if (arg.starts_with("-mno-"))
    return is_in(arg.substr(5), extensions);
  if (!arg.starts_with("-f"))
    return false;
  arg.remove_prefix(arg.starts_with("-fno-") ? 5 : 2);
  return is_in(arg, flags);
}

static void addDirectories(const char *list, std::vector<IncludeDirectory> &dirs, bool is_system = true) {
  std::string_view s = list;
  while (!s.empty()) {
    size_t n = std::min(s.find(':'), s.size());
    dirs.push_back({n ? std::string(s.substr(0, n)) : ".", is_system});
    s.remove_prefix(std::min(n + 1, s.size()));
  }
}

void setMacOSVersion(std::string_view version, Triple &target) {
  unsigned numbers[2] = {};
  const char *p = version.data(), *const end = p + version.size();
  for (unsigned &n : numbers)
    if (p = std::from_chars(p, end, n).ptr; p == end || *p++ != '.')
      break;
  if (numbers[0])
    target.macos_version = numbers[0] << 8 | (numbers[1] & 255);
}

bool parseTriple(std::string_view triple, Triple &target) {
  const std::string_view arch = triple.substr(0, triple.find('-'));
  if (triple == "arm64" || ((arch == "arm64" || arch == "aarch64") && triple.find("-apple-") != triple.npos &&
                            (triple.find("macos") != triple.npos || triple.find("darwin") != triple.npos))) {
    target.arch = Arch::AArch64, target.os = OS::MacOS;
    if (const size_t version = triple.find("macosx"); version != triple.npos)
      setMacOSVersion(triple.substr(version + strlen("macosx")), target);
    return true;
  }
  if (arch == "x86_64" && triple.find("linux") != triple.npos) {
    target = {};
    return true;
  }
  return false;
}

// Where the headers of macOS are: those of the SDK, and those of clang between them.
static std::vector<IncludeDirectory> macOSDirectories(std::string sdk, bool has_cxx_dirs, bool is_cxx) {
  if (const char *root = getenv("SDKROOT"); sdk.empty() && root)
    sdk = root;
  if (sdk.empty())
    sdk = "/Library/Developer/CommandLineTools/SDKs/MacOSX.sdk";
  std::vector<IncludeDirectory> dirs, clang;
  if (is_cxx && has_cxx_dirs)
    dirs.push_back({sdk + "/usr/include/c++/v1", true});
  addDirectories(LAMVIL_C_INCLUDE_DIRS, clang);
  for (IncludeDirectory &d : clang)
    if (d.path.find("/clang/") != std::string::npos)
      dirs.push_back(std::move(d));
  dirs.push_back({sdk + "/usr/local/include", true});
  dirs.push_back({sdk + "/usr/include", true});
  dirs.push_back({sdk + "/System/Library/Frameworks", true, true});
  return dirs;
}

enum WarningMask : unsigned { ReturnType = 1, Uninitialized = 2, Fallthrough = 4, HashWarnings = 8 };

// Those that a name stands for, which can be that of a group.
static unsigned warningsNamed(std::string_view name) {
  return name == "return-type"                 ? ReturnType
         : name == "uninitialized"             ? Uninitialized
         : name == "implicit-fallthrough"      ? Fallthrough
         : isOneOf(name, {"cpp", "#warnings"}) ? HashWarnings
         : isOneOf(name, {"all", "most"})      ? ReturnType | Uninitialized
         : name == "everything"                ? ReturnType | Uninitialized | Fallthrough | HashWarnings
                                               : 0;
}

void FrontendOptions::warningOption(std::string_view option) {
  const bool is_on = !option.starts_with("no-");
  option.remove_prefix(is_on ? 0 : 3);
  const bool is_about_error = option.starts_with("error=");
  const std::string_view name = option.substr(is_about_error ? 6 : 0);
  const unsigned mask = warningsNamed(name);
  if (is_about_error && name != "everything") {
    errors = is_on ? errors | mask : errors & ~mask;
    never_errors = is_on ? never_errors & ~mask : never_errors | mask;
  }
  if (const uint32_t named = option == "error=everything" ? 0 : ignorableErrors(name, {}); !is_on)
    ignored_errors |= named;
  else if (is_about_error)
    ignored_errors &= ~named;
  if (is_on && option != "error=everything")
    shown |= mask;
  else if (!is_about_error)
    shown &= ~mask;
}

FrontendOptions::FrontendOptions(std::span<const std::string> args, std::string_view source, Triple target,
                                 bool has_fallback, bool for_index)
    : target(target) {
  auto reject = [&](std::string_view what) {
    if (unsupported.empty())
      unsupported = what;
  };
  // An option that the front end cannot do, but an index can do without.
  auto skip = [&](std::string_view option) {
    if (for_index)
      skipped.emplace_back(option);
    else
      reject(option);
  };
  if (for_index)
    error_limit = 0;
  LangOptions &lang = preprocessor.lang;
  PredefineOptions predefine;
  predefine.has_fallback = has_fallback;
  predefine.pic_level = 2, predefine.is_pie = !target.isMacOS(), predefine.math_errno = !target.isMacOS();
  std::string_view standard, language;
  std::string sdk;
  std::vector<IncludeDirectory> system, after;
  std::vector<std::string_view> precompiled;
  bool has_standard_dirs = true, has_cxx_dirs = true;
  bool omits_frame_pointer = true, omits_leaf_frame_pointer = false;
  // C has none without the option: only those of other languages that pass its functions.
  bool c_exceptions = false;
  bool no_sse2 = false, needs_no_x87 = false;
  // -pg
  bool profiles = false;
  // Without an option: since C++14.
  std::optional<bool> sized_deallocation;
  bool has_target = false, is_behind_source = false, is_silent = false;
  shown = ReturnType | HashWarnings;
  auto add_target = [&](std::string_view target, bool quoted) {
    if (has_target)
      dep_targets += ' ';
    has_target = true;
    for (char ch : target) {
      if (quoted && (ch == ' ' || ch == '#'))
        dep_targets += '\\';
      if (quoted && ch == '$')
        dep_targets += '$';
      dep_targets += ch;
    }
  };
  auto define = [&](std::string_view d) {
    const size_t equal = d.find('=');
    preprocessor.command_line += "#define " + std::string(d.substr(0, equal)) + " " +
                                 (equal == d.npos ? "1" : std::string(d.substr(equal + 1))) + "\n";
  };
  // The last -march= is the base of -mNAME and -mno-NAME, also of those in front of it.
  const auto march = std::find_if(args.rbegin(), args.rend(), [](const auto &a) { return a.starts_with("-march="); });
  if (march != args.rend() && !target.isAArch64())
    if (const std::optional<X86Processor> p = findX86Processor(std::string_view(*march).substr(7))) {
      predefine.is_x86_64_v2 = predefine.cx16 = true;
      predefine.x86_features = p->features;
      predefine.x86_intrinsic_extensions = p->intrinsic_extensions;
      predefine.x86_processor = p->macro;
      predefine.shstk = p->shstk;
    }
  // The bits of -mno-NAME.
  uint32_t x86_off = 0;
  for (size_t i = 0; i < args.size(); ++i) {
    std::string_view arg = args[i];
    if (!arg.starts_with('-') || arg == "-") {
      is_behind_source |= arg == source;
      continue;
    }
    const size_t first = i;
    // The value of an option that has one, joined or as the next argument.
    std::string_view value;
    auto is = [&](std::string_view option) {
      if (!arg.starts_with(option))
        return false;
      value = arg.substr(option.size());
      if (value.empty() && i + 1 != args.size())
        value = args[++i];
      return true;
    };
    auto flag = [&](std::string_view on, bool &variable) {
      if (arg == on)
        variable = true;
      else if (arg.starts_with("-fno-") && arg.substr(5) == on.substr(2))
        variable = false;
    };
    if (arg.starts_with("-ferror-limit=")) {
      error_limit = strtoul(arg.data() + strlen("-ferror-limit="), nullptr, 10);
    } else if (arg.starts_with("-std=")) {
      standard = arg.substr(5);
    } else if (arg == "-MD" || arg == "-MMD") {
      has_dep_output = true;
      omits_system_deps |= arg == "-MMD";
    } else if (arg == "-MP") {
      has_phony_deps = true;
    } else if (is("-MF")) {
      dep_file = value;
    } else if (is("-MT")) {
      add_target(value, false);
    } else if (is("-MQ")) {
      add_target(value, true);
    } else if (is("-D")) {
      define(value);
    } else if (is("-U")) {
      preprocessor.command_line += "#undef " + std::string(value) + "\n";
    } else if (is("-isystem")) {
      system.push_back({std::string(value), true});
    } else if (is("-iframework")) {
      system.push_back({std::string(value), true, true});
    } else if (is("-F")) {
      preprocessor.directories.push_back({std::string(value), false, true});
    } else if (is("-isysroot")) {
      sdk = value;
    } else if (is("-target") || is("-arch")) {
      // The driver has read it.
    } else if (is("-iquote")) {
      preprocessor.quote_directories.push_back(std::string(value));
    } else if (arg.starts_with("--embed-dir=")) {
      preprocessor.embed_directories.push_back(std::string(arg.substr(strlen("--embed-dir="))));
    } else if (is("-idirafter")) {
      after.push_back({std::string(value), true});
    } else if (arg == "-include-pch" && i + 1 != args.size()) {
      precompiled.push_back(args[++i]);
    } else if (arg == "-Xclang" && i + 1 != args.size()) {
      // CMake passes its precompiled header and the header so. The value of an option is behind another -Xclang.
      const std::string_view option = args[++i];
      const bool has_value = i + 2 < args.size() && args[i + 1] == "-Xclang";
      if (option == "-include" && has_value)
        preprocessor.includes.push_back(args[i += 2]);
      else if (option == "-include-pch" && has_value)
        precompiled.push_back(args[i += 2]);
      else if (option != "-fno-pch-timestamp")
        skip(arg);
    } else if (is("-include")) {
      preprocessor.includes.push_back(std::string(value));
    } else if (is("-I")) {
      preprocessor.directories.push_back({std::string(value), false});
    } else if (is("-x")) {
      // It is for the inputs behind it.
      if (!is_behind_source)
        language = value;
    } else if (is("-o")) {
    } else if (is("--param")) {
      // clang knows only ssp-buffer-size, which -fstack-protector-strong does not use.
    } else if (isLinkerOption(arg)) {
      i += arg == "-Xlinker";
    } else if (isIgnored(arg) ||
               (arg.starts_with("-march=") && !target.isAArch64() && findX86Processor(arg.substr(7)))) {
      is_plain |= arg == "-P";
      prints_macros |= arg == "-dM";
      is_silent |= arg == "-w";
      if (arg == "-Werror" || arg == "-Wno-error")
        warnings_are_errors = arg == "-Werror";
      else if (arg.starts_with("-W"))
        warningOption(arg.substr(2));
      has_standard_dirs &= arg != "-nostdinc";
      has_cxx_dirs &= arg != "-nostdinc++";
      if (arg.starts_with("-O")) {
        predefine.optimizes_size = lowering.optimizes_size = isOneOf(arg, {"-Os", "-Oz"});
        lowering.opt_level = predefine.opt_level = arg == "-O0"                     ? 0
                                                   : arg == "-O"                    ? 1
                                                   : arg[2] >= '1' && arg[2] <= '9' ? arg[2] - '0'
                                                                                    : 2;
      }
      predefine.pthread |= arg == "-pthread";
      flag("-fexceptions", preprocessor.exceptions), flag("-fexceptions", c_exceptions);
      flag("-frtti", preprocessor.rtti);
      if (arg.ends_with("sized-deallocation"))
        sized_deallocation = arg == "-fsized-deallocation";
      if (arg.ends_with("char8_t"))
        lang.char8 = arg == "-fchar8_t";
      if (arg.ends_with("aligned-new") || arg == "-faligned-new=16" || arg.ends_with("aligned-allocation"))
        lang.aligned_new = !arg.starts_with("-fno-");
      flag("-fgnu89-inline", parser.gnu89_inline);
      flag("-fcommon", parser.common);
      flag("-fstrict-aliasing", lowering.strict_aliasing);
      lowering.trapv |= arg == "-ftrapv";
      flag("-fwrapv", parser.wrapv);
      parser.wrapv |= arg == "-fno-strict-overflow";
      flag("-fvisibility-inlines-hidden", lowering.hides_inlines);
      flag("-foptimize-sibling-calls", lowering.tail_calls);
      flag("-fomit-frame-pointer", omits_frame_pointer);
      if (arg == "-finline" || arg == "-fno-inline")
        predefine.no_inline = arg == "-fno-inline";
      flag("-fmath-errno", predefine.math_errno);
      if (arg.ends_with("omit-leaf-frame-pointer"))
        omits_leaf_frame_pointer = arg == "-momit-leaf-frame-pointer";
      if (arg == "-fno-stack-protector") {
        predefine.stack_protector = 0, lowering.stack_protector = StackProtector::None;
      } else if (arg.starts_with("-fstack-protector")) {
        // -fstack-protector asks for fewer functions than -strong. They get the same.
        const bool is_all = arg.ends_with("-all");
        predefine.stack_protector = is_all ? 3 : arg.ends_with("-strong") ? 2 : 1;
        lowering.stack_protector = is_all ? StackProtector::All : StackProtector::Strong;
      }
      if (arg == "-fjump-tables" || arg == "-fno-jump-tables")
        lowering.no_jump_tables = arg == "-fno-jump-tables";
      flag("-fstack-clash-protection", lowering.probes_stack);
      if (arg == "-fdelete-null-pointer-checks" || arg == "-fno-delete-null-pointer-checks")
        lowering.is_null_valid = arg == "-fno-delete-null-pointer-checks";
      const bool is_machine_off = arg.starts_with("-mno-");
      if (const std::string_view name = arg.substr(is_machine_off ? 5 : 2); arg.starts_with("-m")) {
        if (name == "sse")
          lowering.no_sse = is_machine_off;
        else if (name == "sse2")
          no_sse2 = is_machine_off;
        else if (name == "mmx")
          predefine.no_mmx = is_machine_off;
        else if (name == "80387")
          lowering.no_x87 = is_machine_off;
        else if (name == "fp-ret-in-387")
          needs_no_x87 = is_machine_off;
        else if (name == "red-zone")
          lowering.no_red_zone = is_machine_off;
        else if (name.starts_with("stack-alignment="))
          lowering.stack_align = name.ends_with("=8") ? 8 : 16;
        else if (name.starts_with("cmodel="))
          predefine.is_kernel_model = name.ends_with("=kernel");
      }
      if (arg.ends_with("cx16"))
        predefine.cx16 = arg == "-mcx16";
      if (arg.starts_with("-fcf-protection"))
        predefine.cf_protection = lowering.cf_protection = arg.ends_with("=none")     ? 0
                                                           : arg.ends_with("=branch") ? 1
                                                           : arg.ends_with("=return") ? 2
                                                                                      : 3;
      if (arg.ends_with("shstk"))
        predefine.shstk = arg == "-mshstk";
      if (bool is_off; const X86Extension *e = x86Option(arg, is_off)) {
        predefine.x86_features =
            is_off ? withoutX86Feature(predefine.x86_features, e->bits) : predefine.x86_features | e->bits;
        x86_off = is_off ? x86_off | e->bits : x86_off & ~e->bits;
        for (size_t n = 0; is_off && n != std::size(x86_intrinsic_extensions); ++n)
          if (x86_intrinsic_extensions[n].implied & std::bit_floor(e->bits))
            predefine.x86_intrinsic_extensions &= ~(1ull << n);
      }
      bool removes;
      if (const int n = x86IntrinsicOption(arg, removes); n >= 0) {
        predefine.x86_intrinsic_extensions &= ~(1ull << n);
        if (!removes) {
          predefine.x86_intrinsic_extensions |= 1ull << n;
          predefine.x86_features |= x86_intrinsic_extensions[n].implied;
        }
      }
      if (arg.ends_with("direct-access-external-data") && !target.isMacOS())
        lowering.accesses_directly = arg == "-fdirect-access-external-data";
      if (arg.starts_with("-ffp-contract="))
        lowering.contracts = arg != "-ffp-contract=off";
      flag("-fbuiltin", parser.builtin);
      flag("-fdeclspec", preprocessor.declspec);
      flag("-faccess-control", parser.access_control);
      flag("-foperator-names", lang.operator_names);
      flag("-fshort-wchar", lang.short_wchar);
      flag("-fshort-enums", lang.short_enums);
      flag("-fms-extensions", lang.ms_members);
      flag("-fthreadsafe-statics", predefine.threadsafe_statics);
      lowering.threadsafe_statics = predefine.threadsafe_statics;
      flag("-fdefine-target-os-macros", predefine.target_os);
      if (arg == "-g0")
        has_debug_info = false;
      else if (std::find(std::begin(debug_options), std::end(debug_options), arg) != std::end(debug_options))
        has_debug_info = true;
      else if (arg.starts_with("-gdwarf") || arg.starts_with("-ggdb"))
        skip(arg);
      if (isOneOf(arg, {"-gdwarf-4", "-gdwarf-5"}))
        lowering.dwarf_version = arg.back() - '0';
      if (arg.ends_with("signed-char"))
        parser.unsigned_char = arg == "-funsigned-char";
      std::string_view f = arg.substr(std::min<size_t>(2, arg.size()));
      bool is_off = f.starts_with("no-");
      f.remove_prefix(is_off ? 3 : 0);
      if (!target.isMacOS() && arg.starts_with("-f") && (f == "PIC" || f == "pic" || f == "PIE" || f == "pie")) {
        uint8_t level = is_off ? 0 : f[0] == 'P' ? 2 : 1;
        predefine.pic_level = level;
        predefine.is_pie = level && (f[2] == 'E' || f[2] == 'e');
      }
    } else if (target.isAArch64() && arg == "-march=armv8.1-a") {
      // Every Mac has more, and the code may use it.
      for (const char *feature :
           {"AES", "COMPLEX", "CRYPTO", "DOTPROD", "FP16_FML", "FP16_SCALAR_ARITHMETIC", "FP16_VECTOR_ARITHMETIC",
            "JCVT", "PAUTH", "RCPC", "SHA2", "SHA3", "SHA512", "ATOMICS"})
        (preprocessor.command_line += "#undef __ARM_FEATURE_").append(feature) += "\n";
      preprocessor.command_line += "#define __ARM_FEATURE_ATOMICS 1\n";
    } else if (!target.isMacOS() && isOneOf(arg, {"-fasynchronous-unwind-tables", "-fno-asynchronous-unwind-tables"})) {
      lowering.unwind_tables = arg == "-fasynchronous-unwind-tables";
    } else if (arg.starts_with("-falign-loops=")) {
      const unsigned align = atoi(std::string(arg.substr(strlen("-falign-loops="))).c_str());
      if (align & (align - 1))
        skip(arg);
      // The layout chooses among the other alignments.
      lowering.aligns_loops = align != 1;
    } else if (arg.starts_with("-falign-functions=")) {
      const unsigned align = atoi(std::string(arg.substr(strlen("-falign-functions="))).c_str());
      if (!std::has_single_bit(align) || align > 4096)
        skip(arg);
      lowering.function_align = align ? std::countr_zero(align) : 0;
    } else if (arg.starts_with("-fpatchable-function-entry=")) {
      unsigned total = 0, before = 0;
      int size = 0;
      const std::string value(arg.substr(strlen("-fpatchable-function-entry=")));
      // Nops behind the entry are not supported yet, and clang reports what is invalid.
      if (sscanf(value.c_str(), "%u,%u%n", &total, &before, &size) != 2 || size_t(size) != value.size() ||
          total != before || total > UINT16_MAX)
        skip(arg);
      lowering.num_entry_nops = total;
    } else if (arg.starts_with("-fzero-call-used-regs=")) {
      const std::string_view kind = arg.substr(arg.find('=') + 1);
      if (target.isAArch64() || (kind != "skip" && kind != "used-gpr" && kind != "used"))
        skip(arg);
      lowering.zeroed_registers = kind == "used"       ? ZeroedRegisters::All
                                  : kind == "used-gpr" ? ZeroedRegisters::General
                                                       : ZeroedRegisters::None;
    } else if (arg == "-mretpoline-external-thunk") {
      lowering.has_indirect_thunks = lowering.no_jump_tables = true;
    } else if (arg == "-mretpoline") {
      lowering.retpoline = lowering.no_jump_tables = true;
    } else if (arg == "-mfunction-return=thunk-extern" || arg == "-mfunction-return=keep") {
      lowering.has_return_thunk = arg.ends_with("extern");
    } else if (arg == "-pg") {
      profiles = true;
    } else if (arg == "-mfentry") {
      lowering.calls_fentry = true;
    } else if (isOneOf(arg,
                       {"-mharden-sls=none", "-mharden-sls=all", "-mharden-sls=return", "-mharden-sls=indirect-jmp"})) {
      const bool is_all = arg.ends_with("=all");
      lowering.hardens_returns = is_all || arg.ends_with("=return");
      lowering.hardens_jumps = is_all || arg.ends_with("=indirect-jmp");
    } else if (arg == "-mindirect-branch-cs-prefix") {
      lowering.pads_thunks = true;
    } else if (arg == "-mstack-protector-guard=global") {
      lowering.guard_segment = Segment::None;
    } else if (arg == "-mstack-protector-guard-reg=fs" || arg == "-mstack-protector-guard-reg=gs") {
      lowering.guard_segment = arg.ends_with("=fs") ? Segment::FS : Segment::GS;
    } else if (arg.starts_with("-mstack-protector-guard-symbol=")) {
      lowering.stack_guard = arg.substr(strlen("-mstack-protector-guard-symbol="));
    } else if (arg == "-funwind-tables") {
      // Every function has them. clang also writes __eh_frame with the second option on macOS.
    } else if (target.isMacOS() && arg == "-stdlib=libc++") {
      // There is no other.
    } else if (arg.starts_with("-fstrict-flex-arrays=") && arg.size() == strlen("-fstrict-flex-arrays=N") &&
               arg.back() >= '0' && arg.back() <= '3') {
      parser.strict_flex_arrays = arg.back() - '0';
    } else if (startsWithOneOf(arg, {"-ffile-prefix-map=", "-fdebug-prefix-map=", "-fmacro-prefix-map="}) &&
               arg.find('=', arg.find('=') + 1) != arg.npos) {
      const size_t from = arg.find('=') + 1, to = arg.find('=', from);
      const std::pair prefix(std::string(arg.substr(from, to - from)), std::string(arg.substr(to + 1)));
      // As in clang: the last option that matches counts for debug information, and the longest prefix for macros.
      if (!arg.starts_with("-fmacro"))
        lowering.debug_prefixes.insert(lowering.debug_prefixes.begin(), prefix);
      if (!arg.starts_with("-fdebug"))
        macro_prefixes.insert(std::ranges::find_if(macro_prefixes, [&](auto &p) { return p.first <= prefix.first; }),
                              prefix);
    } else if (startsWithOneOf(arg, {"-ffile-compilation-dir=", "-fdebug-compilation-dir="})) {
      compilation_dir = arg.substr(arg.find('=') + 1);
    } else if (arg == "-ftrivial-auto-var-init=uninitialized") {
      lowering.initial_byte.reset();
    } else if (arg == "-ftrivial-auto-var-init=zero") {
      lowering.initial_byte = 0;
    } else if (arg == "-ftrivial-auto-var-init=pattern") {
      // A pointer of these bytes points to no memory.
      lowering.initial_byte = 0xaa;
    } else if (arg.starts_with("-fconstexpr-steps=")) {
      uint32_t steps = 0;
      std::from_chars(arg.data() + arg.find('=') + 1, arg.data() + arg.size(), steps);
      // 0 is no limit.
      steps = steps ? steps : ~0u;
      parser.max_constexpr_steps =
          std::max<uint64_t>(parser.max_constexpr_steps, std::min<uint64_t>(4ull * steps, ~0u));
    } else if (arg.starts_with("-fvisibility=")) {
      value = arg.substr(strlen("-fvisibility="));
      lowering.visibility = value == "hidden"      ? Visibility::Hidden
                            : value == "protected" ? Visibility::Protected
                                                   : Visibility::Default;
      if (value == "internal")
        skip(arg);
    } else if (arg.starts_with("-fno-builtin-")) {
      (parser.not_builtin += " ").append(arg.substr(strlen("-fno-builtin-"))) += " ";
    } else if (arg == "-ffreestanding") {
      parser.builtin = predefine.hosted = false;
    } else if (arg.starts_with("-ftls-model=")) {
      lowering.tls_model = hir::tlsKindOf(arg.substr(strlen("-ftls-model=")));
      if (lowering.tls_model == hir::TLSKind::None)
        skip(arg);
    } else {
      skip(arg.substr(0, arg.find('=')));
      // Its value is no option.
      if (arg == "-mllvm" || arg == "-imacros")
        ++i;
    }
    if (!startsWithOneOf(arg, {"-D", "-U", "-I", "-o", "-M"}))
      for (size_t j = first; j <= i && j < args.size(); ++j)
        option_hash = hashText(option_hash, args[j]);
  }
  if (is_silent)
    shown = 0;
  warnings = {bool(shown & ReturnType), bool(shown & Uninitialized), bool(shown & Fallthrough)};
  // The header itself is read instead, if it is known.
  for (const std::string_view file : precompiled)
    if (std::ranges::none_of(preprocessor.includes, [&](std::string_view header) {
          return file.starts_with(header) && isOneOf(file.substr(header.size()), {".pch", ".gch"});
        }))
      reject("-include-pch");
  std::string_view extension = source.substr(std::min(source.rfind('.'), source.size()));
  const bool has_language = !language.empty() && language != "none";
  const bool is_cxx = has_language ? language.starts_with("c++") : extension != ".c" && extension != ".i";
  preprocessor.is_preprocessed =
      has_language ? language.ends_with("cpp-output") : extension == ".i" || extension == ".ii";
  if (getenv(is_cxx ? "CPLUS_INCLUDE_PATH" : "C_INCLUDE_PATH"))
    reject(is_cxx ? "CPLUS_INCLUDE_PATH" : "C_INCLUDE_PATH");
  lang.standard = is_cxx ? LangOptions::CXX17 : LangOptions::C17;
  if (LangOptions with = lang; !standard.empty()) {
    if (parseStandard(standard, with) && with.isCXX() == is_cxx)
      lang = with;
    else
      skip("-std=" + std::string(standard));
  }

  // clang refuses it for arm64.
  if (target.isAArch64() && predefine.cf_protection)
    skip("-fcf-protection");
  if (target.isAArch64() && predefine.cx16)
    skip("-mcx16");
  if ((predefine.x86_features & x86_sse42) == x86_sse42)
    predefine.x86_features |= x86_with_sse42 & ~x86_off;
  if (target.isAArch64() && predefine.x86_features)
    skip("-msse3");
  lowering.x86_features = parser.x86_features = predefine.x86_features;
  if (predefine.cx16)
    parser.max_atomic_size = lowering.max_atomic_size = 16;
  if (predefine.is_kernel_model && (target.isAArch64() || predefine.pic_level))
    skip("-mcmodel=kernel");
  this->target.has_high_addresses = predefine.is_kernel_model;
  if (lowering.no_sse && target.isAArch64())
    skip("-mno-sse");
  // With PIC, the address of the symbol can be in the GOT.
  if (lowering.stack_protector != StackProtector::None && !lowering.stack_guard.empty() && predefine.pic_level)
    skip("-mstack-protector-guard-symbol= with -fPIC");
  if (profiles && !lowering.calls_fentry)
    skip("-pg without -mfentry");
  if (target.isAArch64() && lowering.calls_fentry)
    skip("-mfentry");
  lowering.calls_fentry &= profiles;
  if (target.isAArch64() && (lowering.hardens_returns || lowering.hardens_jumps))
    skip("-mharden-sls=");
  if (target.isAArch64() && lowering.num_entry_nops)
    skip("-fpatchable-function-entry=");
  if (target.isAArch64() && (lowering.has_indirect_thunks || lowering.has_return_thunk || lowering.pads_thunks))
    skip("-mretpoline-external-thunk, -mfunction-return= or -mindirect-branch-cs-prefix");
  if (lowering.retpoline && (target.isAArch64() || lowering.has_indirect_thunks || lowering.hardens_returns))
    skip("-mretpoline");
  if (target.isAArch64()) {
    if (lowering.guard_segment != Segment::FS || !lowering.stack_guard.empty())
      skip("-mstack-protector-guard");
    lowering.guard_segment = Segment::None;
  }
  if (no_sse2 && !lowering.no_sse)
    skip("-mno-sse2");
  if (needs_no_x87 && !lowering.no_x87)
    skip("-mno-fp-ret-in-387");
  predefine.no_sse = lowering.no_sse;
  // Exceptions need the tables.
  lowering.unwind_tables |= is_cxx ? preprocessor.exceptions : c_exceptions;
  lowering.has_debug_frame = !lowering.unwind_tables && has_debug_info;
  if (lowering.has_debug_frame && target.isMacOS())
    skip("-fno-asynchronous-unwind-tables with -g");
  predefine.unwind_tables = lowering.unwind_tables || lowering.has_debug_frame;
  // clang ignores it for macOS.
  lowering.probes_stack &= !target.isMacOS();
  if (lang.ms_members && is_cxx)
    skip("-fms-extensions");
  if (lang.short_wchar && (is_cxx || target.isAArch64()))
    skip("-fshort-wchar");
  predefine.no_inline |= !predefine.opt_level;
  lowering.no_inline = predefine.no_inline, lowering.math_errno = predefine.math_errno;
  predefine.lang = parser.lang = lang;
  parser.hosted = predefine.hosted;
  parser.tracks_branches = lowering.cf_protection & 1;
  preprocessor.target = predefine.target = parser.target = target;
  if (!is_cxx)
    preprocessor.exceptions = c_exceptions;
  predefine.exceptions = parser.exceptions = preprocessor.exceptions;
  predefine.rtti = parser.rtti = preprocessor.rtti;
  predefine.sized_deallocation = parser.sized_deallocation =
      is_cxx && sized_deallocation.value_or(lang.standard >= LangOptions::CXX14);
  predefine.unsigned_char = preprocessor.unsigned_char = parser.unsigned_char;
  predefine.gnu89_inline = parser.gnu89_inline;
  preprocessor.predefines = predefinedMacros(predefine);
  if (is_cxx && !target.isMacOS())
    preprocessor.predefines += "#define _GNU_SOURCE 1\n";
  option_hash = hashText(option_hash, preprocessor.predefines);
  ignored_errors &= ignorableErrors("everything", lang);
  parser.inline_definitions = lowering.opt_level > 0;
  // The generator of -O0 and -O1 always has one.
  if (!omits_frame_pointer)
    lowering.frame_pointer = omits_leaf_frame_pointer ? FramePointer::NonLeaf : FramePointer::All;
  lowering.is_cxx = is_cxx, lowering.finite_loops = lang.standard != LangOptions::C99;
  lowering.whole_vectors = lowering.opt_level >= 2;
  lowering.pic_level = predefine.pic_level, lowering.is_pie = predefine.is_pie || target.isMacOS();
  lowering.common = parser.common, lowering.wrapv = parser.wrapv;
  lowering.exceptions = preprocessor.exceptions, lowering.rtti = preprocessor.rtti;

  std::vector<IncludeDirectory> &dirs = preprocessor.directories;
  // Behind those of -I. Apple's python3 sets it for what it starts.
  if (const char *const list = getenv("CPATH"); list && *list)
    addDirectories(list, dirs, false);
  if (has_standard_dirs && target.isMacOS()) {
    const std::vector<IncludeDirectory> standard_dirs = macOSDirectories(sdk, has_cxx_dirs, is_cxx);
    system.insert(system.end(), standard_dirs.begin(), standard_dirs.end());
  } else if (has_standard_dirs && !(is_cxx && !has_cxx_dirs)) {
    addDirectories(is_cxx ? LAMVIL_CXX_INCLUDE_DIRS : LAMVIL_C_INCLUDE_DIRS, system);
  } else if (has_standard_dirs) {
    addDirectories(LAMVIL_C_INCLUDE_DIRS, system);
  }
  system.insert(system.end(), after.begin(), after.end());
  // A directory that is also a system one is only there.
  std::erase_if(dirs, [&](const auto &d) {
    return std::any_of(system.begin(), system.end(), [&](const auto &s) { return s.path == d.path; });
  });
  dirs.insert(dirs.end(), system.begin(), system.end());
  for (size_t i = 0; i < dirs.size();) {
    auto same = [&](const auto &d) { return d.path == dirs[i].path; };
    if (std::any_of(dirs.begin(), dirs.begin() + i, same))
      dirs.erase(dirs.begin() + i);
    else
      ++i;
  }
}

// The rule for make.
static bool writeDependencies(const SourceManager &sources, const FrontendOptions &options) {
  std::vector<std::string_view> files;
  // What is first read is the main file, although others of the command line are entered before.
  for (const SourceText *file : sources.entered())
    if (!(options.omits_system_deps && file->is_system))
      files.push_back(file->path);
  std::string out = options.dep_targets;
  auto add = [&](std::string_view file) {
    for (char ch : file) {
      if (ch == ' ' || ch == '#')
        out += '\\';
      if (ch == '$')
        out += '$';
      out += ch;
    }
  };
  if (out.empty())
    add(options.default_dep_target);
  out += ':';
  for (std::string_view file : files)
    out += out.back() == ':' ? " " : " \\\n  ", add(file);
  out += '\n';
  if (options.has_phony_deps)
    for (std::string_view file : files)
      if (file != files[0])
        add(file), out += ":\n";
  FILE *f = options.dep_file == "-" ? stdout : fopen(options.dep_file.c_str(), "w");
  bool ok = f && fwrite(out.data(), 1, out.size(), f) == out.size();
  return f && (f == stdout || !fclose(f)) && ok;
}

// Of hir::Declaration::Kind, as clang's index names them.
constexpr std::string_view kind_names[] = {"namespace",
                                           "namespace-alias",
                                           "struct",
                                           "class",
                                           "union",
                                           "enum",
                                           "enumerator",
                                           "field",
                                           "static-property",
                                           "function",
                                           "instance-method",
                                           "static-method",
                                           "constructor",
                                           "destructor",
                                           "conversion-func",
                                           "variable",
                                           "param",
                                           "type-alias",
                                           "concept",
                                           "using",
                                           "macro",
                                           "template-type-param",
                                           "non-type-template-param",
                                           "template-template-param"};

namespace {
// The warnings, and then the lowering.
class BodyClient final : public hir::Client {
  hir::Lowering &lowering;
  const hir::WarningOptions &options;
  const SourceManager &sources;
  bool prints_system;

  // Whether -print-references leaves out what is there.
  bool omits(SourceLoc loc) const { return !prints_system && sources.isSystem(loc); }

  void takeUses() {
    first_uses.insert(first_uses.end(), lowering.first_uses.begin(), lowering.first_uses.end());
    lowering.first_uses.clear();
  }

public:
  std::vector<hir::Warning> warnings;
  // What is written in front of the cursor.
  std::string_view completion_prefix;
  bool describes_declarations = false;

  BodyClient(hir::Lowering &lowering, const hir::WarningOptions &options, const SourceManager &sources,
             bool prints_system)
      : lowering(lowering), options(options), sources(sources), prints_system(prints_system) {
    lowering.find_definition = [this](const hir::Function &f) { find_definition(f); };
    lowering.define_class = [this](const hir::Record &r) { define_class(r); };
    lowering.prepare_name = [this](const hir::Entity &e) { prepare_name(e); };
  }
  bool isInHeader(SourceLoc loc) const override { return sources.isInHeader(loc); }
  void check(const hir::Function &f, const hir::Body &body) override {
    if (options.any() && !sources.isSystem(f.loc))
      hir::findWarnings(f, body, options, warnings);
  }
  std::string placeOf(SourceLoc loc) const {
    const PresumedLoc p = sources.presumedAsWritten(loc);
    return std::string(p.file) + ':' + std::to_string(p.line) + ':' + std::to_string(p.column);
  }
  void include(SourceLoc first, SourceLoc last, const std::string &path) override {
    if (!omits(first))
      printf("%s: include to %s of %s\n", placeOf(first).c_str(), placeOf(last).c_str(), path.c_str());
  }
  void complete(std::span<const hir::Completion> candidates) override {
    for (const hir::Completion &c : candidates)
      if (c.name->name.starts_with(completion_prefix))
        printf("COMPLETION: %.*s : %s%s%s\n", int(c.name->name.size()), c.name->name.data(),
               c.text.empty() ? kind_names[c.kind].data() : c.text.c_str(), c.is_inherited ? " (inherited)" : "",
               c.is_hidden ? " (hidden)" : "");
  }
  // The parameter of the argument at the cursor is in <>.
  void overloads(std::span<const hir::Signature> functions, uint32_t num_args) override {
    for (const hir::Signature &f : functions) {
      std::string text = f.text;
      if (num_args < f.params.size())
        text.insert(f.params[num_args].second, ">").insert(f.params[num_args].first, "<");
      printf("OVERLOAD: %s\n", text.c_str());
    }
  }
  void skipped(SourceLoc first, SourceLoc last) override {
    if (!omits(first))
      printf("%s: skipped to %s\n", placeOf(first).c_str(), placeOf(last).c_str());
  }
  void declare(const hir::Declaration &d) override {
    if (omits(d.loc))
      return;
    static constexpr std::string_view storage[] = {"", " [extern]", " [static]", " [auto]", " [register]", ""};
    printf("%s: %s: %s%s%s", placeOf(d.loc).c_str(), d.name ? std::string(d.name->name).c_str() : "",
           std::string(kind_names[d.kind]).c_str(), d.is_definition ? " definition" : "",
           std::string(storage[size_t(d.storage)]).c_str());
    if (d.declared != d.loc)
      printf(" -> %s", placeOf(d.declared).c_str());
    printf(" from %s to %s", placeOf(d.first).c_str(), placeOf(d.last).c_str());
    if (d.has_value) {
      printf(" %s ", d.kind == hir::Declaration::Field ? "at" : "=");
      printf(d.is_negative ? "%lld" : "%llu", static_cast<unsigned long long>(d.value));
    }
    if (d.parent)
      printf(" in %s", placeOf(d.parent).c_str());
    if (d.type)
      printf(" of %s", placeOf(d.type).c_str());
    printf(" id %016llx%s", static_cast<unsigned long long>(d.id), describes_declarations ? " " : "\n");
    if (describes_declarations)
      printf("'%s'\n", describe(d).c_str());
  }
  void refer(const hir::Reference &r) override {
    if (omits(r.loc))
      return;
    static constexpr std::string_view names[] = {"call", "read",    "write",    "address",
                                                 "base", "dynamic", "implicit", "override"};
    std::string roles;
    for (size_t i = 0; i != std::size(names); ++i)
      if (r.roles & 1u << i)
        roles += (roles.empty() ? " [" : " ") + std::string(names[i]);
    if (r.is_in_define)
      roles += roles.empty() ? " [define" : " define";
    if (!roles.empty())
      roles += ']';
    printf("%s: %s -> %s%s%s\n", placeOf(r.loc).c_str(), std::string(r.name->name).c_str(), placeOf(r.declared).c_str(),
           roles.c_str(), r.container ? (" in " + placeOf(r.container)).c_str() : "");
  }
  void define(const hir::Function &f, const hir::Body &body) override {
    lowering.define(f, body);
    takeUses();
  }
  void disableContraction() override { lowering.disableContraction(); }
  bool hasRefused() const override { return !lowering.unsupported.empty(); }
  void defineVirtualTable(const hir::Record &r) override { lowering.defineVirtualTable(r); }
  bool defineVariables(hir::TranslationUnit &unit) override {
    const bool has_changed = lowering.defineVariables(unit);
    takeUses();
    return has_changed;
  }
};
} // namespace

static FrontendResult resultOf(Diagnostics &diags) {
  // The program is wrong anyway.
  if (diags.num_earlier && !diags.unsupported_reason.empty())
    diags.errors.pop_back(), diags.unsupported_reason.clear();
  return {diags.num_earlier || (diags.has_failed && diags.unsupported_reason.empty()), diags.unsupported_reason,
          diags.print(), 0};
}

// `warnings`: those of functions, to which those of `pp` come.
static void addWarnings(FrontendResult &result, std::vector<hir::Warning> warnings, const Preprocessor &pp,
                        const SourceManager &sources, const FrontendOptions &options) {
  if (options.shown & HashWarnings)
    for (const auto &[loc, text] : pp.warnings)
      warnings.push_back({loc, text, "#warnings"});
  std::stable_sort(warnings.begin(), warnings.end(),
                   [&](auto &a, auto &b) { return sources.shown(a.loc) < sources.shown(b.loc); });
  for (const hir::Warning &w : warnings) {
    const PresumedLoc p = sources.presumed(w.loc);
    const unsigned mask = warningsNamed(w.name);
    const bool is_error = options.errors & mask || (options.warnings_are_errors && !(options.never_errors & mask));
    result.messages += std::string(p.file) + ":" + std::to_string(p.line) + ":" + std::to_string(p.column) + ": " +
                       (is_error ? "error: " : "warning: ") + w.text + (is_error ? " [-Werror,-W" : " [-W") + w.name +
                       "]\n";
    result.has_errors |= is_error;
  }
}

constexpr std::string_view cursor_name = "__lamvil_cursor";

// The text with `cursor_name` in place of the identifier at `at`, a FILE:LINE:COLUMN of `source`, or an empty one.
// `prefix`: the part of the identifier in front of it.
static std::string withCursor(std::string_view text, std::string_view at, const std::string &source,
                              std::string &prefix) {
  const size_t colon = at.rfind(':'), file_end = colon == at.npos ? at.npos : at.rfind(':', colon - 1);
  if (file_end == at.npos || at.substr(0, file_end) != source)
    return {};
  const unsigned long line = strtoul(at.data() + file_end + 1, nullptr, 10),
                      column = strtoul(at.data() + colon + 1, nullptr, 10);
  size_t begin = 0;
  for (unsigned long i = 1; i < line; ++i)
    if (begin = text.find('\n', begin) + 1; !begin)
      return {};
  const size_t cursor = begin + column - 1;
  if (!line || !column || cursor > std::min(text.find('\n', begin), text.size()))
    return {};
  size_t first = cursor, last = cursor;
  while (first && isIdentifierBody(text[first - 1]))
    --first;
  while (last != text.size() && isIdentifierBody(text[last]))
    ++last;
  prefix = text.substr(first, cursor - first);
  return std::string(text.substr(0, first)) + " " + std::string(cursor_name) + " " + std::string(text.substr(last));
}

Analysis::Analysis(const FrontendOptions &options)
    : options(options), diags(sources), pp(options.preprocessor, diags, sources, arena) {
  sources.ignored_errors = options.ignored_errors;
  sources.macro_prefixes = options.macro_prefixes;
  diags.limit = options.error_limit;
  diags.keeps_going = options.parser.has_references || !options.completion_at.empty();
  hir::addBuiltins(pp.identifiers, options.preprocessor.lang);
  if (options.parser.has_references)
    pp.record = &preprocessing;
}

Analysis::~Analysis() = default;

bool Analysis::preprocess(const std::string &source) {
  auto open = [&](const std::string &path) {
    SourceText *const file = sources.open(path);
    if (!file)
      diags.error(0, "cannot read '" + path + "'");
    return file;
  };
  for (const auto &[from, to] : options.remapped_files) {
    const SourceText *const file = open(to);
    if (!file)
      return false;
    sources.remap(from, {file->begin, size_t(file->end - file->begin)});
  }
  SourceText *file = open(source);
  if (!file)
    return false;
  if (!options.completion_at.empty()) {
    const std::string text =
        withCursor({file->begin, size_t(file->end - file->begin)}, options.completion_at, source, completion_prefix);
    if (text.empty())
      return diags.error(0, "no place '" + options.completion_at + "' in '" + source + "'"), false;
    file = sources.addText(source, text);
    pp.cursor = &pp.identifiers.get(cursor_name);
  }
  pp.run(file);
  if (pp.record)
    sources.setArguments(preprocessing.arguments);
  return !diags.has_failed;
}

void Analysis::parse(hir::Client &client) {
  hir::ParserOptions parser = options.parser;
  if (!options.completion_at.empty())
    parser.cursor = cursor_name, parser.reads_all = false;
  front = std::make_unique<front::Unit>(parser, diags, arena, pp.identifiers, pp.tokens, client, unit);
  front->preprocessing = pp.record;
  front->run();
  // The text around a cursor is seldom valid.
  if (pp.unmatched && !diags.has_failed && !diags.num_earlier && options.completion_at.empty())
    diags.error(pp.unmatched->loc, std::string("no match for '") + spelling(pp.unmatched->kind) + "'");
}

FrontendResult parseSource(Arena &arena, const std::string &source, const FrontendOptions &options, ModuleInfo &m,
                           std::vector<Func> &functions, Report *times) {
  double last_time = cpuTimeMs();
  auto end_phase = [&](std::string_view name) {
    double now = cpuTimeMs();
    if (times)
      times->addTime(name, now - last_time);
    last_time = now;
  };
  // Nothing in `m` refers to it.
  Analysis analysis(options);
  SourceManager &sources = analysis.sources;
  Diagnostics &diags = analysis.diags;
  Preprocessor &pp = analysis.pp;
  pp.records_inclusions = options.known_headers;
  const bool is_read = analysis.preprocess(source);
  end_phase("preprocessor");
  if (!is_read)
    return resultOf(diags);
  std::vector<uint64_t> unknown_headers;
  if (options.known_headers) {
    for (const auto &[begin, key] : headerKeys(pp, sources, options.option_hash))
      if (options.known_headers->contains(key))
        sources.setKnown(begin);
      else
        unknown_headers.push_back(key);
    end_phase("header keys");
  }

  m.target = options.target;
  m.target.has_fixed_addresses = !options.lowering.pic_level;
  hir::Lowering lowering(arena, m, functions, options.lowering, sources);
  // The regions of the pragmas are not known.
  const hir::WarningOptions warning_options =
      pp.has_diagnostic_pragma ? hir::WarningOptions{.return_type = false} : options.warnings;
  BodyClient client(lowering, warning_options, sources, options.prints_system_references);
  client.completion_prefix = analysis.completion_prefix;
  client.describes_declarations = options.describes_declarations;
  hir::TranslationUnit &unit = analysis.unit;
  const std::string name = sources.original_name.empty() ? source : std::string(sources.original_name);
  unit.name = name;
  m.source_name = arena.save(name);
  char current[4096];
  const char *const directory = !options.compilation_dir.empty() ? options.compilation_dir.c_str()
                                : options.has_debug_info         ? getcwd(current, sizeof(current))
                                                                 : nullptr;
  if (options.has_debug_info && directory) {
    unit.written = std::make_unique<hir::WrittenTypes>();
    // As clang, which has no numbers for later standards.
    enum : uint32_t { c99 = 0x0c, cxx11 = 0x1a, c11 = 0x1d, cxx14 = 0x21 };
    const auto standard = options.parser.lang.standard;
    lowering.describeSource(name, directory, *unit.written,
                            standard == LangOptions::C99     ? c99
                            : standard < LangOptions::CXX11  ? c11
                            : standard == LangOptions::CXX11 ? cxx11
                                                             : cxx14);
  }
  analysis.parse(client);
  // The text around the cursor is seldom valid.
  if (!options.completion_at.empty())
    return {false, "", "", 0};
  // What a cache of the index depends on, also the system headers.
  if (pp.record)
    for (const SourceText *file : sources.entered())
      printf("%s: file\n", file->path.c_str());
  const bool has_failed = diags.has_failed || diags.num_earlier;
  if (!has_failed && lowering.unsupported.empty())
    lowering.finish(unit);
  end_phase("parser and lowering");
  FrontendResult result = resultOf(diags);
  // An index is complete without the code.
  if (!has_failed && !options.parser.has_references)
    result.unsupported = lowering.unsupported;
  if (has_failed || !result.unsupported.empty())
    return result;
  addWarnings(result, std::move(client.warnings), pp, sources, options);
  if (!result.has_errors && options.has_dep_output && !writeDependencies(sources, options)) {
    result.messages += "cannot write '" + options.dep_file + "'\n";
    result.has_errors = true;
  }
  // A header with a warning is not checked: it must warn again. A pragma can have turned warnings off. Nor is one
  // recorded if an unused function names a variable to initialize, as the next compilation has to find that again.
  if (!result.has_errors && result.messages.empty() && !(pp.has_diagnostic_pragma && options.warnings.any()) &&
      !analysis.front->initializes_for_unused)
    result.checked_headers = std::move(unknown_headers);
  return result;
}

FrontendResult preprocess(const std::string &source, const std::string &output, bool has_output,
                          const FrontendOptions &options) {
  if (!options.unsupported.empty())
    return {false, options.unsupported, "", 0};
  Analysis analysis(options);
  const SourceManager &sources = analysis.sources;
  Preprocessor &pp = analysis.pp;
  pp.keep_pragmas = has_output;
  const bool is_read = analysis.preprocess(source);
  FrontendResult result = resultOf(analysis.diags);
  result.num_tokens = pp.tokens.size();
  if (!is_read || !has_output)
    return result;
  addWarnings(result, {}, pp, sources, options);
  const std::string text = options.prints_macros ? pp.printMacros() : printTokens(sources, pp.tokens, options.is_plain);
  bool is_stdout = output.empty() || output == "-";
  FILE *f = is_stdout ? stdout : fopen(output.c_str(), "w");
  bool ok = f && fwrite(text.data(), 1, text.size(), f) == text.size();
  if ((f && !is_stdout && fclose(f)) || !ok) {
    result.messages += "lamvil: error: cannot write '" + output + "'\n";
    result.has_errors = true;
  }
  if (options.has_dep_output && !writeDependencies(sources, options)) {
    result.messages += "lamvil: error: cannot write '" + options.dep_file + "'\n";
    result.has_errors = true;
  }
  return result;
}
} // namespace lamvil
