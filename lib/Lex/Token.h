//===- Token.h - Tokens and identifiers -------------------------*- C++ -*-===//
#pragma once

#include "Support/Arena.h"
#include "Support/Vec.h"
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lamvil {
// A place in the text of the translation unit, 0 if unknown: SourceManager.
using SourceLoc = uint32_t;

// clang-format off
#define LAMVIL_PUNCTUATORS(X)                                                                                          \
  X(LParen, "(") X(LBracket, "[") X(LBrace, "{") X(RParen, ")") X(RBracket, "]") X(RBrace, "}")                       \
  X(Semi, ";") X(Comma, ",") X(Colon, ":") X(ColonColon, "::") X(Question, "?") X(Tilde, "~")                         \
  X(Dot, ".") X(Ellipsis, "...") X(DotStar, ".*") X(Arrow, "->") X(ArrowStar, "->*")                                  \
  X(Plus, "+") X(PlusPlus, "++") X(PlusEqual, "+=") X(Minus, "-") X(MinusMinus, "--") X(MinusEqual, "-=")             \
  X(Star, "*") X(StarEqual, "*=") X(Slash, "/") X(SlashEqual, "/=") X(Percent, "%") X(PercentEqual, "%=")             \
  X(Amp, "&") X(AmpAmp, "&&") X(AmpEqual, "&=") X(Pipe, "|") X(PipePipe, "||") X(PipeEqual, "|=")                     \
  X(Caret, "^") X(CaretEqual, "^=") X(Exclaim, "!") X(ExclaimEqual, "!=") X(Equal, "=") X(EqualEqual, "==")           \
  X(Less, "<") X(LessEqual, "<=") X(LessLess, "<<") X(LessLessEqual, "<<=") X(Spaceship, "<=>")                       \
  X(Greater, ">") X(GreaterEqual, ">=") X(GreaterGreater, ">>") X(GreaterGreaterEqual, ">>=")                         \
  X(Hash, "#") X(HashHash, "##")

// The masks say in which languages a word is one: the bits of LangMask.
#define LAMVIL_KEYWORDS(X)                                                                                             \
  X(Auto, "auto", All) X(Break, "break", All) X(Case, "case", All) X(CharType, "char", All)                           \
  X(Const, "const", All) X(Continue, "continue", All) X(Default, "default", All) X(Do, "do", All)                     \
  X(Double, "double", All) X(Else, "else", All) X(Enum, "enum", All) X(Extern, "extern", All)                         \
  X(Float, "float", All) X(For, "for", All) X(Goto, "goto", All) X(If, "if", All) X(Int, "int", All)                  \
  X(Long, "long", All) X(Register, "register", All) X(Return, "return", All) X(Short, "short", All)                   \
  X(Signed, "signed", All) X(Sizeof, "sizeof", All) X(Static, "static", All) X(Struct, "struct", All)                 \
  X(Switch, "switch", All) X(Typedef, "typedef", All) X(Union, "union", All) X(Unsigned, "unsigned", All)             \
  X(Void, "void", All) X(Volatile, "volatile", All) X(While, "while", All)                                            \
  X(Inline, "inline", Inline) X(Restrict, "restrict", C) X(Asm, "asm", GnuOrCXX) X(Typeof, "typeof", GnuOrC23)      \
  X(TypeofUnqual, "typeof_unqual", C23)                                                                               \
  X(Alignas, "_Alignas", All) X(Alignof, "_Alignof", All) X(Atomic, "_Atomic", All) X(Bool, "_Bool", C)               \
  X(Countof, "_Countof", C)                                                                                           \
  X(Complex, "_Complex", All) X(Imaginary, "_Imaginary", All) X(Generic, "_Generic", All)                             \
  X(Noreturn, "_Noreturn", All) X(StaticAssert, "_Static_assert", All) X(ThreadLocal, "_Thread_local", All)           \
  X(BitInt, "_BitInt", All) X(Float16, "_Float16", All) X(BFloat16, "__bf16", All) X(Float128, "__float128", All) X(Int128, "__int128", All)     \
  X(Attribute, "__attribute__", All) X(Extension, "__extension__", All) X(Thread, "__thread", All)                    \
  X(AutoType, "__auto_type", All) X(Real, "__real__", All) X(Imag, "__imag__", All) X(Label, "__label__", All)        \
  X(Nullability, "_Nonnull", All) X(FuncName, "__func__", All) X(FunctionName, "__FUNCTION__", All) X(PrettyFunction, "__PRETTY_FUNCTION__", All)     \
  X(BuiltinVaArg, "__builtin_va_arg", All) X(BuiltinOffsetof, "__builtin_offsetof", All)                              \
  X(BuiltinTypesCompatible, "__builtin_types_compatible_p", C) X(BuiltinChooseExpr, "__builtin_choose_expr", All)     \
  X(BuiltinConvertVector, "__builtin_convertvector", All) X(BuiltinBitCast, "__builtin_bit_cast", All)                \
  X(BuiltinAvailable, "__builtin_available", All)                                                                     \
  X(True, "true", CXXOrC23) X(False, "false", CXXOrC23) X(Nullptr, "nullptr", CXXOrC23)                             \
  X(Constexpr, "constexpr", CXXOrC23) X(BoolCXX, "bool", CXXOrC23)                                                    \
  X(WChar, "wchar_t", CXX) X(Char8, "char8_t", CXXChar8) X(Char16, "char16_t", CXX) X(Char32, "char32_t", CXX)       \
  X(Catch, "catch", CXX) X(Class, "class", CXX) X(ConstCast, "const_cast", CXX) X(Delete, "delete", CXX)              \
  X(DynamicCast, "dynamic_cast", CXX) X(Explicit, "explicit", CXX) X(Export, "export", CXX) X(Friend, "friend", CXX)  \
  X(Mutable, "mutable", CXX) X(Namespace, "namespace", CXX) X(New, "new", CXX) X(Operator, "operator", CXX)           \
  X(Private, "private", CXX) X(Protected, "protected", CXX) X(Public, "public", CXX)                                  \
  X(ReinterpretCast, "reinterpret_cast", CXX) X(StaticCast, "static_cast", CXX) X(Template, "template", CXX)          \
  X(This, "this", CXX) X(Throw, "throw", CXX) X(Try, "try", CXX) X(Typeid, "typeid", CXX)                             \
  X(Typename, "typename", CXX) X(Using, "using", CXX) X(Virtual, "virtual", CXX) X(Decltype, "decltype", CXX)       \
  X(Noexcept, "noexcept", CXX) X(Concept, "concept", CXX20) X(Requires, "requires", CXX20)                          \
  X(Consteval, "consteval", CXX20) X(Constinit, "constinit", CXX20) X(CoAwait, "co_await", CXX20)                     \
  X(CoReturn, "co_return", CXX20) X(CoYield, "co_yield", CXX20)

// Other spellings of keywords and punctuators.
#define LAMVIL_KEYWORD_ALIASES(X)                                                                                      \
  X(Const, "__const", All) X(Const, "__const__", All) X(Volatile, "__volatile", All)                                  \
  X(Volatile, "__volatile__", All) X(Signed, "__signed", All) X(Signed, "__signed__", All)                            \
  X(Inline, "__inline", All) X(Inline, "__inline__", All) X(Restrict, "__restrict", All)                              \
  X(Restrict, "__restrict__", All) X(Asm, "__asm", All) X(Asm, "__asm__", All) X(Typeof, "__typeof", All)             \
  X(Typeof, "__typeof__", All) X(TypeofUnqual, "__typeof_unqual", All) X(TypeofUnqual, "__typeof_unqual__", All)      \
  X(Attribute, "__attribute", All) X(Alignof, "__alignof", All) X(Alignof, "__alignof__", All)                        \
  X(Alignof, "alignof", CXXOrC23) X(Alignas, "alignas", CXXOrC23) X(StaticAssert, "static_assert", CXXOrC23)    \
  X(ThreadLocal, "thread_local", CXXOrC23) X(Complex, "__complex", All) X(Complex, "__complex__", All)              \
  X(Nullability, "_Nullable", All) X(Nullability, "_Null_unspecified", All) X(Nullability, "_Nullable_result", All)      \
  X(Nullability, "__ob_wrap", All) X(Nullability, "__ob_trap", All) X(Extern, "__private_extern__", All)              \
  X(Real, "__real", All) X(Imag, "__imag", All)                                                                      \
  X(Decltype, "__decltype", CXX) X(Nullptr, "__nullptr", CXX)                                                         \
  X(Char16, "__char16_t", CXX) X(Char32, "__char32_t", CXX)                                                           \
  X(AmpAmp, "and", Names) X(AmpEqual, "and_eq", Names) X(Amp, "bitand", Names) X(Pipe, "bitor", Names)                \
  X(Tilde, "compl", Names) X(Exclaim, "not", Names) X(ExclaimEqual, "not_eq", Names) X(PipePipe, "or", Names)         \
  X(PipeEqual, "or_eq", Names) X(Caret, "xor", Names) X(CaretEqual, "xor_eq", Names)
// clang-format on

enum class Tok : uint8_t {
  Eof,
  Identifier,
  Number,
  Char,
  String,
  // A character that starts no other token.
  Unknown,
  // In the body of a macro: the parameter with the number Token::length.
  Param,
  // In the body of a macro: __VA_OPT__ of the Token::match tokens that follow.
  VAOpt,
  // In the output: the tokens of a pragma that concerns the parser are between these.
  PragmaBegin,
  PragmaEnd,
#define X(name, text) name,
  LAMVIL_PUNCTUATORS(X)
#undef X
#define X(name, text, mask) name,
      LAMVIL_KEYWORDS(X)
#undef X
};

struct Macro;

struct Identifier {
  std::string_view name;
  // Null if it names no macro.
  Macro *macro;
  // Identifier, a keyword, or in C++ a punctuator.
  Tok kind;
  // Of the name of a builtin function or trait; 0 if none.
  uint16_t builtin;
  // Some parameter of a template has the name.
  mutable bool names_parameter;
  // How many declarations of namespaces with the name were not read yet, for the parser.
  mutable uint32_t num_waiting;
  // C: the name "struct X" of X. The text of an expression that depends on template parameters: its hir::EncodedText.
  void *tag;
};

struct Token {
  enum : uint8_t {
    LeadingSpace = 1,
    StartOfLine = 2,
    // The name of a macro that is not expanded any more.
    NoExpand = 4,
    // In the body of a macro: the argument becomes a string.
    Stringify = 8,
    // In the body of a macro: ## is after this token.
    PasteNext = 16,
    // With a PreprocessingRecord: of the body of a macro, and has its place there.
    FromBody = 32,
  };
  Tok kind;
  uint8_t flags;
  // Of a literal: long_text if it does not fit; see Lexer.h, textOf().
  uint16_t length;
  SourceLoc loc;
  union {
    Identifier *ident;
    const char *text;
    // Of a bracket in the output: the index of the other one.
    uint32_t match;
  };

  static constexpr uint16_t long_text = 0xffff;
  bool is(Tok k) const { return kind == k; }
  bool has(uint8_t flag) const { return flags & flag; }
  bool isQualifier() const { return is(Tok::Const) || is(Tok::Volatile) || is(Tok::Restrict) || is(Tok::Nullability); }
};
static_assert(sizeof(Token) == 16);

constexpr bool isKeyword(Tok k) { return k >= Tok::Auto; }
constexpr bool isPunctuator(Tok k) { return k >= Tok::LParen && k < Tok::Auto; }
// The text of a punctuator or keyword.
const char *spelling(Tok k);

// Finds identifiers by name. Entries keep their address.
class IdentifierTable {
  struct Slot {
    uint32_t hash;
    // Of the name; 0 if the slot is free.
    uint32_t size;
    Identifier *id;
  };
  OwnedVec<Slot> slots;
  uint32_t count = 0;
  Arena &arena;

  static uint64_t word(const char *p) {
    uint64_t w;
    memcpy(&w, p, 8);
    return w;
  }
  // The bytes of the last word that belong to a name of `size` characters.
  static uint64_t lastMask(size_t size) { return ~0ull >> (-(size * 8) & 63); }
  void grow();
  Identifier &add(std::string_view name, uint32_t hash, uint32_t slot);

public:
  explicit IdentifierTable(Arena &arena);
  // Of a name of `size` characters. 8 bytes must be readable at each of them. Little-endian hosts only.
  static uint64_t hashName(const char *p, size_t size) {
    constexpr uint64_t factor = 0x9e3779b97f4a7c15;
    const size_t last = (size - 1) & ~size_t(7);
    uint64_t h = size;
    for (size_t i = 0; i != last; i += 8)
      h = std::rotl((h ^ word(p + i)) * factor, 29);
    return (h ^ (word(p + last) & lastMask(size))) * factor;
  }
  // 8 bytes must be readable at each character of `p`.
  Identifier &getPadded(const char *p, size_t size) {
    const uint64_t last_mask = lastMask(size);
    const size_t last = (size - 1) & ~size_t(7);
    const uint32_t hash = hashName(p, size) >> 32, mask = slots.size() - 1;
    for (uint32_t i = hash & mask;; i = (i + 1) & mask) {
      const Slot &slot = slots[i];
      if (!slot.size)
        return add({p, size}, hash, i);
      if (slot.hash != hash || slot.size != size)
        continue;
      // The name is behind the entry.
      const char *name = slot.id->name.data();
      uint64_t difference = (word(name + last) ^ word(p + last)) & last_mask;
      for (size_t j = 0; j != last; j += 8)
        difference |= word(name + j) ^ word(p + j);
      if (!difference)
        return *slot.id;
    }
  }
  template <class Fn> void forEach(Fn fn) const {
    for (const Slot &slot : slots)
      if (slot.size)
        fn(*slot.id);
  }
  Identifier &get(std::string_view name) {
    char buffer[40] = {};
    std::string padded;
    if (name.size() + 8 > sizeof(buffer))
      padded.append(name).append(8, 0);
    else
      std::ranges::copy(name, buffer);
    return getPadded(padded.empty() ? buffer : padded.data(), name.size());
  }
};

struct LangOptions {
  enum Standard : uint8_t { C99, C11, C17, C23, CXX11, CXX14, CXX17, CXX20, CXX23, CXX26 };
  Standard standard = C17;
  bool gnu = true;
  // -f[no-]char8_t and -f[no-]aligned-new. Without them the standard decides.
  std::optional<bool> char8, aligned_new;
  // `and`, `or` and the like are operators in C++.
  bool operator_names = true;
  // -fms-extensions: struct B { struct A; }; has the members of A. Only in C.
  bool ms_members = false;
  // wchar_t is `unsigned short`, for EFI. Only in C.
  bool short_wchar = false;
  // -fshort-enums: all enumerations without a fixed type are as with attribute packed.
  bool short_enums = false;
  bool isCXX() const { return standard >= CXX11; }
  // char8_t is a type, which u8 literals have.
  bool hasChar8() const { return isCXX() && char8.value_or(standard >= CXX20); }
  // `new` and `delete` pass a std::align_val_t for types with an alignment of more than 16.
  bool hasAlignedNew() const { return isCXX() && aligned_new.value_or(standard >= CXX17); }
  bool hasRawStrings() const { return gnu || isCXX(); }
};

// Gives the keywords of the language their kinds.
void addKeywords(IdentifierTable &table, const LangOptions &lang);
} // namespace lamvil
