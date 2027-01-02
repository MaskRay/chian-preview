//===- Preprocessor.h - The tokens of a translation unit --------*- C++ -*-===//
#pragma once

#include "Lex/Diagnostics.h"
#include "Lex/Lexer.h"
#include "Lex/PreprocessingRecord.h"
#include "Support/DenseMap.h"
#include "Support/Triple.h"
#include "Support/X86Features.h"
#include <memory>
#include <optional>

namespace lamvil {
enum class BuiltinMacro : uint8_t {
  None,
  File,
  FileName,
  BaseFile,
  Line,
  Counter,
  Date,
  Time,
  Timestamp,
  IncludeLevel,
  Pragma,
  HasBuiltin,
  HasConstexprBuiltin,
  HasFeature,
  HasExtension,
  HasAttribute,
  HasCppAttribute,
  HasCAttribute,
  HasDeclspecAttribute,
  // __declspec(...), a macro only with -fdeclspec. Its use is reported as unsupported.
  Declspec,
  // Of #pragma GCC poison: the name is an error, unless it comes from a macro that was defined before.
  Poisoned,
  HasWarning,
  HasInclude,
  HasIncludeNext,
  HasEmbed,
  IsIdentifier,
  // Modules are not supported: 0.
  BuildingModule,
};

struct Macro {
  // After the name; it is lexed when the macro is used for the first time.
  const char *text = nullptr, *text_end = nullptr;
  std::span<Token> body = {};
  std::span<Identifier *> params = {};
  bool is_function = false, is_variadic = false, is_lexed = false;
  // While its replacement is read.
  bool is_disabled = false;
  BuiltinMacro builtin = BuiltinMacro::None;
};

struct PreprocessorOptions {
  Triple target;
  LangOptions lang;
  // Defines and undefines of the command line, as directives.
  std::string predefines, command_line;
  std::vector<std::string> includes, quote_directories, embed_directories;
  std::vector<IncludeDirectory> directories;
  bool exceptions = true, rtti = true, declspec = false, unsigned_char = false;
  // The source is the output of a preprocessor: no name is a macro.
  bool is_preprocessed = false;
};

class Preprocessor {
public:
  // One time that a file is read.
  struct Inclusion {
    // Of its first character.
    SourceLoc begin;
    const SourceText *file;
    // Its tokens, with those of the files that it includes.
    uint32_t first_token, end_token;
    // Those of its #include directives, also if a guard kept one from being read.
    std::vector<const SourceText *> includes;
  };

private:
  // Tokens to read before the text goes on.
  struct Replacement {
    const Token *pos, *end;
    // Of the tokens that come from the body of the macro, whose location is 0.
    SourceLoc loc;
    // Enabled again at the end.
    Macro *macro;
    // What is after it cannot be reached: the end of an argument.
    bool is_barrier;
  };
  struct Conditional {
    SourceLoc loc;
    bool was_taken, has_else;
  };
  struct Frame {
    Lexer lexer;
    SourceText *file;
    uint32_t num_conditionals;
    // To see if one conditional is around everything: what came before it and after.
    Identifier *guard = nullptr;
    uint32_t num_tokens, num_directives;
    bool is_guard_closed = false;
    // In `inclusions`, if they are recorded.
    uint32_t inclusion = 0;
  };
  using Tokens = OwnedVec<Token>;
  // What the expansion of one macro needs. The next one at the same depth takes the memory again.
  struct Arguments {
    std::vector<Tokens> tokens, expanded;
    std::vector<uint8_t> is_expanded;
    uint32_t num = 0;
    // The variable arguments and the comma before them are missing.
    bool lacks_variadic = false;
    Tokens result;

    void clear();
    void add();
  };
  // What follows #embed, and is in the parentheses of __has_embed.
  struct Embed {
    std::string name;
    // Null if it is not found.
    SourceText *file;
    // What offset and limit leave of the file.
    std::string_view data;
    Tokens prefix, suffix, if_empty;
    // The first parameter that is not known.
    std::string unknown;
  };

  const PreprocessorOptions &options;
  Diagnostics &diags;
  SourceManager &sources;
  Arena &arena;
  Arena replacements_arena;
  LexerState state;
  Macro poisoned{.builtin = BuiltinMacro::Poisoned};
  std::deque<Frame> frames;
  Lexer *lexer = nullptr;
  std::vector<Replacement> replacements;
  std::vector<Conditional> conditionals;
  // By #pragma GCC diagnostic push.
  std::vector<uint32_t> ignored_errors;
  std::unordered_map<std::string, SourceText *> found_files;
  DenseMap<Identifier *, std::vector<Macro *>> pushed_macros;
  OwnedVec<uint32_t> open_brackets;
  std::vector<std::unique_ptr<Arguments>> arguments;
  uint32_t num_arguments = 0;
  uint32_t num_directives = 0, counter = 0, num_preexpansions = 0;
  // Where the name of the outermost macro in expansion is.
  SourceLoc expansion_loc = 0;
  // Of the last token that was read.
  bool is_from_replacement = false;
  bool is_collecting_arguments = false;
  // Not in the parameters of #embed.
  bool allows_defined = true;
  // The parenthesis after the last arguments that were collected.
  SourceLoc arguments_end = 0;
  Identifier *id_defined, *id_va_args, *id_va_opt;
  SourceText *main_file = nullptr;

  // Preprocessor.cpp
  void enterFile(SourceText *file, SourceLoc included_at);
  // Returns false after the last file.
  bool leaveFile();
  void emitToken(Token &t);
  void matchBrackets();
  void emit(Token t);
  void fail(SourceLoc loc, std::string message) { diags.error(loc, std::move(message)); }

  // With `record`: `name` means a macro at `loc`.
  void noteUse(const Identifier &name, SourceLoc loc);
  // With `record`: an invocation of a function-like macro, from its name to the ")".
  void noteInvocation(const Identifier &name, SourceLoc loc, SourceLoc end);
  // With `record`: `t` of the body of a macro, whose tokens get the place `at`.
  void noteBodyToken(const Token &t, SourceLoc at);
  // With `record`: the place in the output of a token of a replacement that has the place `loc`.
  SourceLoc noteArgument(SourceLoc loc);

  // Directives.cpp
  void directive(const Token &hash);
  // Whether to read on: there is no error, or diags.keeps_going.
  bool recover();
  void leaveMacros();
  void define();
  void recordDefinition(const Identifier &name, const Macro &m, SourceLoc loc);
  void lexBody(Identifier &name, Macro &m);
  void include(SourceLoc loc, bool is_next);
  // Returns false if there is no header name. `loc` is for errors.
  bool headerName(std::string &name, bool &is_angled);
  SourceText *findHeader(const std::string &name, bool is_angled, bool is_next);
  SourceText *findEmbedded(SourceLoc loc, const std::string &name, bool is_angled);
  // Reads the name of a file and the parameters up to `end`. Returns false after an error.
  bool embedOperands(SourceLoc loc, Tok end, Embed &e);
  void embed(SourceLoc loc);
  void beginConditional(SourceLoc loc, bool value);
  void endConditional(SourceLoc loc);
  // Skips to the branch that is used or the end. `from`: the directive that starts it.
  void skipGroups(SourceLoc from);
  bool endsAtCursor(const char *p);
  void lineDirective(const Token &first);
  void pragma(SourceLoc loc);
  void emitPragma(SourceLoc loc, std::initializer_list<Token> words, bool expands);
  void finishDirective();
  struct Value {
    uint64_t bits = 0;
    bool is_unsigned = false;
  };
  bool condition();
  Value enclosed(Token &t, bool is_evaluated);
  Value conditional(Token &t, bool is_evaluated);
  Value binary(Token &t, unsigned min_precedence, bool is_evaluated);
  Value unary(Token &t, bool is_evaluated);
  Value number(const Token &t);

  // Macros.cpp
  // The next token without looking for macros; Eof at the end of a text, an argument or a directive.
  void next(Token &t);
  void nextExpanded(Token &t);
  // Drops what was read to its end, so that the text goes on.
  void leaveReplacements();
  // Returns false if `t` stays as it is.
  bool expand(Token &t);
  void checkPoison(const Token &name) {
    if (name.ident->macro == &poisoned) [[unlikely]]
      fail(name.loc, "attempt to use a poisoned identifier");
  }
  // Reports what cannot be the name of a macro and returns false.
  [[gnu::always_inline]] bool checkMacroName(const Token &name) {
    // In C++ "and" and its like are operators.
    if (!name.is(Tok::Identifier) || isPunctuator(name.ident->kind)) [[unlikely]]
      return fail(name.loc, "expected the name of a macro"), false;
    checkPoison(name);
    return true;
  }
  bool collectArguments(Macro &m, const Token &name, Arguments &args);
  void preexpand(const Tokens &arg, Tokens &out);
  bool expandWith(Token &t, Macro &m, Arguments &args);
  bool losesCursor(const Arguments &args) const;
  void keepCall(const Token &name, Arguments &args, bool is_closed);
  void substitute(const Macro &m, std::span<const Token> body, Arguments &args, Tokens &out);
  void paste(Token &left, const Token &right);
  Token stringify(std::span<const Token> tokens, uint8_t flags);
  // A number or string in place of `at`.
  Token literal(Tok kind, std::string_view text, const Token &at);
  bool expandBuiltin(Token &t, BuiltinMacro kind);
  void pragmaOperator(const Token &name);

public:
  IdentifierTable identifiers;
  // The result, which ends with an Eof.
  OwnedVec<Token> tokens;
  // The first bracket without a match: an error, unless the parser finds a better one.
  std::optional<Token> unmatched;
  // The texts of #warning.
  std::vector<std::pair<SourceLoc, std::string>> warnings;
  // A pragma in the user's files is for one of the warnings that lamvil has.
  bool has_diagnostic_pragma = false;
  // All pragmas become tokens, without what macros make of them: for the output as text.
  bool keep_pragmas = false;
  // For the keys of known headers.
  bool records_inclusions = false;
  // Completion: the identifier that stands for the cursor, or null.
  const Identifier *cursor = nullptr;
  // Its place in the text of the main file. A group of an #if that has it is not skipped.
  const char *cursor_at = nullptr;
  // Set for an index, before run().
  PreprocessingRecord *record = nullptr;
  std::vector<Inclusion> inclusions;

  Preprocessor(const PreprocessorOptions &options, Diagnostics &diags, SourceManager &sources, Arena &arena);
  // The tokens are complete only if diags has no error afterwards.
  void run(SourceText *main);
  // The output of -E -dM: the macros at the end, by name, without those that the preprocessor computes.
  std::string printMacros();
};

// The output of -E. `is_plain`: without line markers.
std::string printTokens(const SourceManager &sources, const OwnedVec<Token> &tokens, bool is_plain);

// The definitions that clang has at the start, for x86-64 Linux.
struct PredefineOptions {
  Triple target;
  LangOptions lang;
  unsigned opt_level = 0, pic_level = 2;
  bool is_pie = true, exceptions = true, rtti = true, unsigned_char = false, fast_math = false, gnu89_inline = false;
  bool pthread = false, no_inline = false, optimizes_size = false, math_errno = true, hosted = true;
  bool sized_deallocation = false, threadsafe_statics = true, cx16 = false;
  // The value of __SSP__, __SSP_STRONG__ or __SSP_ALL__, or 0. macOS has __SSP__ without an option.
  int stack_protector = -1;
  // -mno-sse, -mno-mmx, -mcmodel=kernel and -fno-asynchronous-unwind-tables.
  bool no_sse = false, no_mmx = false, is_kernel_model = false, unwind_tables = true;
  // The value of __CET__, or 0.
  unsigned cf_protection = 0;
  // -mshstk
  bool shstk = false;
  // TARGET_OS_MAC and others, for macOS.
  bool target_os = true;
  // Clang compiles the files that lamvil refuses.
  bool has_fallback = true;
  // -march= is x86-64-v2 or newer, not x86-64, which is K8. The features are in `cx16` and `x86_features`.
  bool is_x86_64_v2 = false;
  // Bits of X86Features.h, from -msse3 and the like.
  uint32_t x86_features = 0;
  // A set of x86_intrinsic_extensions.
  uint64_t x86_intrinsic_extensions = 0;
  // X86Processor::macro
  std::string_view x86_processor;
};
std::string predefinedMacros(const PredefineOptions &options);

// Without those at both ends, as in __name__.
std::string_view withoutUnderscores(std::string_view name);

// The value of __has_feature(name) and its like. `scope` is empty without "::". `is_builtin`: the identifier has a
// builtin.
uint32_t hasFeature(const PreprocessorOptions &options, BuiltinMacro kind, std::string_view scope,
                    std::string_view name, bool is_builtin);
} // namespace lamvil
