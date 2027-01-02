//===- Frontend.h - From a source file to tokens ----------------*- C++ -*-===//
#pragma once

#include "HIR/Client.h"
#include "Lex/Preprocessor.h"
#include "Lower/Lower.h"
#include "Support/KeyTable.h"
#include "Support/Report.h"
#include "Warn/Warnings.h"
#include <algorithm>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace lamvil {
namespace front {
class Unit;
}

inline bool isOneOf(std::string_view s, std::initializer_list<std::string_view> list) {
  return std::find(list.begin(), list.end(), s) != list.end();
}

inline bool startsWithOneOf(std::string_view s, std::initializer_list<std::string_view> list) {
  return std::any_of(list.begin(), list.end(), [&](std::string_view prefix) { return s.starts_with(prefix); });
}

// Sets `target` and returns true if lamvil has code for `triple`, which is also a name for -arch.
bool parseTriple(std::string_view triple, Triple &target);
void setMacOSVersion(std::string_view version, Triple &target);

// The options for the front end, for one source file.
struct FrontendOptions {
  Triple target;
  PreprocessorOptions preprocessor;
  hir::ParserOptions parser;
  // The first option that the front end cannot do, or empty.
  std::string unsupported;
  // With `for_index`: the options that an index does without.
  std::vector<std::string> skipped;
  hir::WarningOptions warnings;
  // Masks of the warnings that options have named: to be shown, as an error, as no error with -Werror.
  unsigned shown = 0, errors = 0, never_errors = 0;
  bool warnings_are_errors = false;
  // IgnorableErrors.
  uint32_t ignored_errors = 0;
  PrefixMap macro_prefixes;
  // The directory in the debug information; empty: the current one.
  std::string compilation_dir;
  hir::LowerOptions lowering;
  bool has_debug_info = false;
  // -code-completion-at=FILE:LINE:COLUMN, the numbers from 1.
  std::string completion_at;
  // -remap-file=FROM;TO: FROM has the contents of TO.
  std::vector<std::pair<std::string, std::string>> remapped_files;
  // -print-references=all.
  bool prints_system_references = false;
  // -print-references=text: declarations with their types.
  bool describes_declarations = false;
  // How many errors are shown; 0: all, the default for an index.
  unsigned error_limit = 1;
  // -P: no line markers in the output of -E.
  bool is_plain = false;
  // -dM: the macros instead of the output of -E.
  bool prints_macros = false;
  // -MD and -MMD.
  bool has_dep_output = false, omits_system_deps = false, has_phony_deps = false;
  std::string dep_file, dep_targets;
  // Used if there is no -MT or -MQ.
  std::string default_dep_target;
  // A hash of what a known header depends on beyond its tokens: the predefined macros and the options. -D, -U and -I
  // are left out, as the tokens show what they do.
  uint64_t option_hash = 0;
  // Headers that an earlier compilation has checked, or null.
  const KeyTable *known_headers = nullptr;

  // `args`: those of the command, without the name. `has_fallback`: see PredefineOptions.
  FrontendOptions(std::span<const std::string> args, std::string_view source, Triple target, bool has_fallback,
                  bool for_index = false);

private:
  // "all", "no-all", "error=all" or "no-error=all".
  void warningOption(std::string_view option);
};

// The analysis of a source file without code for it, e.g. for a language server:
//   Analysis a(options);
//   a.sources.remap("unsaved.h", text);
//   if (a.preprocess("main.cpp"))
//     a.parse(client);
// Then diags.errors has the errors, whose places `sources` knows, like those that the client gets.
class Analysis {
  // Tokens, types and declarations.
  Arena arena;
  const FrontendOptions &options;

public:
  SourceManager sources;
  Diagnostics diags;
  Preprocessor pp;
  // For an index.
  PreprocessingRecord preprocessing;
  // What is in front of the cursor in the identifier there.
  std::string completion_prefix;
  hir::TranslationUnit unit;
  // Set by parse().
  std::unique_ptr<front::Unit> front;

  // `options` has to live as long as the Analysis.
  explicit Analysis(const FrontendOptions &options);
  explicit Analysis(FrontendOptions &&) = delete;
  ~Analysis();
  // Returns false after an error, which has no place if a file cannot be read or has no such cursor.
  bool preprocess(const std::string &source);
  // `client` is called until the end.
  void parse(hir::Client &client);
};

struct FrontendResult {
  // The program is wrong.
  bool has_errors = false;
  // What lamvil cannot do yet, or empty.
  std::string unsupported;
  // To be printed unless unsupported is set.
  std::string messages;
  uint32_t num_tokens = 0;
  // The keys of the headers that this compilation has checked and that are not in the table.
  std::vector<uint64_t> checked_headers = {};
};

// Writes `source` after preprocessing to `output`; "" and "-" are the
// standard output. Without `has_output` the tokens are only counted.
FrontendResult preprocess(const std::string &source, const std::string &output, bool has_output,
                          const FrontendOptions &options);

// Fills `m` and `functions`, which refer to `arena`, from `source`.
FrontendResult parseSource(Arena &arena, const std::string &source, const FrontendOptions &options, ModuleInfo &m,
                           std::vector<Func> &functions, Report *times);
} // namespace lamvil
