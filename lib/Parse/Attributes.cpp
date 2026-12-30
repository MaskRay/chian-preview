//===- Attributes.cpp - __attribute__ and [[ ]] ---------------------------===//
#include "Parse/Parser.h"

using namespace lamvil;
using namespace lamvil::hir;

namespace {
enum class Attr : uint8_t {
  Unknown,
  // Says nothing that matters here.
  Ignored,
  // Changes the meaning of the program in a way that is not implemented.
  Unsupported,
  Aligned,
  Packed,
  MayAlias,
  TransparentUnion,
  VectorSize,
  ExtVectorType,
  Mode,
  Section,
  Alias,
  Optimize,
  IFunc,
  Weak,
  Used,
  Retain,
  Unused,
  Common,
  NoCommon,
  AlwaysInline,
  NoInline,
  GNUInline,
  NoReturn,
  Cold,
  Const,
  Pure,
  Malloc,
  ReturnsTwice,
  NoThrow,
  Constructor,
  Destructor,
  Visibility,
  TLSModel,
  Cleanup,
  Fallthrough,
  ABITag,
  NoUniqueAddress,
  TrivialABI,
  ExcludeInstantiation,
  InitPriority,
  NoDestroy,
  Target,
  EnableIf,
};
} // namespace

static Attr attributeNamed(std::string_view name) {
  static constexpr std::pair<std::string_view, Attr> names[] = {
      {"aligned", Attr::Aligned},
      {"packed", Attr::Packed},
      {"may_alias", Attr::MayAlias},
      {"transparent_union", Attr::TransparentUnion},
      {"vector_size", Attr::VectorSize},
      {"ext_vector_type", Attr::ExtVectorType},
      {"mode", Attr::Mode},
      {"section", Attr::Section},
      {"abi_tag", Attr::ABITag},
      {"alias", Attr::Alias},
      {"weak", Attr::Weak},
      {"used", Attr::Used},
      {"retain", Attr::Retain},
      {"unused", Attr::Unused},
      {"maybe_unused", Attr::Unused},
      {"common", Attr::Common},
      {"nocommon", Attr::NoCommon},
      {"always_inline", Attr::AlwaysInline},
      {"noinline", Attr::NoInline},
      {"optnone", Attr::NoInline},
      {"noipa", Attr::Ignored},
      {"gnu_inline", Attr::GNUInline},
      {"noreturn", Attr::NoReturn},
      {"_Noreturn", Attr::NoReturn},
      {"cold", Attr::Cold},
      {"const", Attr::Const},
      {"pure", Attr::Pure},
      {"malloc", Attr::Malloc},
      {"returns_twice", Attr::ReturnsTwice},
      {"nothrow", Attr::NoThrow},
      {"constructor", Attr::Constructor},
      {"destructor", Attr::Destructor},
      {"visibility", Attr::Visibility},
      {"tls_model", Attr::TLSModel},
      {"cleanup", Attr::Cleanup},
      {"fallthrough", Attr::Fallthrough},
      {"no_unique_address", Attr::NoUniqueAddress},
      {"trivial_abi", Attr::TrivialABI},
      {"exclude_from_explicit_instantiation", Attr::ExcludeInstantiation},
      {"init_priority", Attr::InitPriority},
      {"no_destroy", Attr::NoDestroy},
      {"target", Attr::Target},
      {"address_space", Attr::Unsupported},
      {"cpu_dispatch", Attr::Unsupported},
      {"cpu_specific", Attr::Unsupported},
      {"enable_if", Attr::EnableIf},
      {"ext_vector_type", Attr::Unsupported},
      {"force_align_arg_pointer", Attr::Unsupported},
      {"ifunc", Attr::IFunc},
      {"optimize", Attr::Optimize},
      {"interrupt", Attr::Unsupported},
      {"loader_uninitialized", Attr::Unsupported},
      {"matrix_type", Attr::Unsupported},
      {"ms_abi", Attr::Unsupported},
      {"ms_struct", Attr::Unsupported},
      {"musttail", Attr::Unsupported},
      {"naked", Attr::Unsupported},
      {"no_caller_saved_registers", Attr::Unsupported},
      {"overloadable", Attr::Unsupported},
      {"overflow_behavior", Attr::Unsupported},
      {"pass_dynamic_object_size", Attr::Unsupported},
      {"pass_object_size", Attr::Unsupported},
      {"patchable_function_entry", Attr::Unsupported},
      {"personality", Attr::Unsupported},
      {"preserve_all", Attr::Unsupported},
      {"preserve_most", Attr::Unsupported},
      {"preserve_none", Attr::Unsupported},
      {"regcall", Attr::Unsupported},
      {"selectany", Attr::Unsupported},
      {"strict_flex_arrays", Attr::Unsupported},
      {"swiftasynccall", Attr::Unsupported},
      {"swiftcall", Attr::Unsupported},
      {"target_clones", Attr::Unsupported},
      {"target_version", Attr::Unsupported},
      {"trivial_auto_var_init", Attr::Unsupported},
      {"type_visibility", Attr::Unsupported},
      {"using_if_exists", Attr::Unsupported},
      {"vectorcall", Attr::Unsupported},
      {"weakref", Attr::Unsupported},
      {"zero_call_used_regs", Attr::Unsupported},
  };
  for (auto [text, attr] : names)
    if (name == text)
      return attr;
  // The others of clang's Attr.td only serve warnings, optimization or other targets.
  return Attr::Ignored;
}

void Parser::parseAttributes(Attributes &a, uint32_t place) {
  for (;;) {
    if (at(Tok::Attribute))
      parseGNUAttribute(a, place);
    else if (at(Tok::LBracket) && peek().is(Tok::LBracket))
      parseBracketAttributes(a, place);
    else if (is_cxx && at(Tok::Alignas))
      parseAlignas(a);
    else
      return;
  }
}

void Parser::parseGNUAttribute(Attributes &a, uint32_t place) {
  next();
  expect(Tok::LParen);
  expect(Tok::LParen);
  while (!failed() && !at(Tok::RParen)) {
    if (accept(Tok::Comma))
      continue;
    if (!at(Tok::Identifier) && !isKeyword(t->kind))
      return fail(t->loc, "expected the name of an attribute");
    const Token &name = *t;
    next();
    parseAttribute(nullptr, name, a, place, /*in_brackets=*/false);
  }
  expect(Tok::RParen);
  expect(Tok::RParen);
}

void Parser::parseBracketAttributes(Attributes &a, uint32_t place) {
  const Token *end = &tokens[t->match];
  next(), next();
  // [[using gnu: a, b]]
  const Token *common = nullptr;
  if (accept(Tok::Using)) {
    common = t;
    if (!accept(Tok::Identifier))
      return fail(t->loc, "expected identifier");
    expect(Tok::Colon);
  }
  while (!failed() && !at(Tok::RBracket)) {
    if (accept(Tok::Comma))
      continue;
    if (!at(Tok::Identifier) && !isKeyword(t->kind))
      return fail(t->loc, "expected the name of an attribute");
    const Token *name = t, *scope = common;
    next();
    if (common && at(Tok::ColonColon) &&
        !complain(t->loc, "attribute with scope specifier cannot follow default scope specifier"))
      return;
    if (accept(Tok::ColonColon)) {
      scope = std::exchange(name, t);
      next();
    }
    parseAttribute(scope, *name, a, place, /*in_brackets=*/true);
  }
  t = end + 1;
}

std::string_view Parser::attributeString() {
  expect(Tok::LParen);
  std::string_view s = parseStringText();
  expect(Tok::RParen);
  return s;
}

uint64_t Parser::attributeNumber() {
  // The instances have the number.
  if (at(Tok::LParen) && isDependent(t + 1, afterBracket(t) - 1)) {
    t = afterBracket(t);
    return 1;
  }
  __int128 value = 0;
  expect(Tok::LParen);
  parseConstant(value, "the argument of an attribute");
  expect(Tok::RParen);
  return value;
}

// Whether code for the processor that is compiled for does the same as with all instructions of attribute target.
static bool isPlainTarget(std::string_view features) {
  // Not fma: expressions would be contracted. Not avx: vectors would be passed in other registers.
  static constexpr std::string_view plain_ones[] = {"mmx",   "sse",    "sse2",   "sse3",  "ssse3",  "sse4.1", "sse4.2",
                                                    "crc32", "popcnt", "bmi",    "bmi2",  "lzcnt",  "adx",    "aes",
                                                    "movbe", "pclmul", "prfchw", "rdrnd", "rdseed", "sha",    "cx16"};
  while (!features.empty()) {
    const size_t end = std::min(features.find(','), features.size());
    if (std::find(std::begin(plain_ones), std::end(plain_ones), features.substr(0, end)) == std::end(plain_ones))
      return false;
    features.remove_prefix(std::min(end + 1, features.size()));
  }
  return true;
}

// Whether the attribute can have these arguments and stand here. It is dropped after an error.
bool Parser::checkAttribute(const WrittenAttribute &w, SourceLoc loc, Attributes &a, uint32_t place) {
  const AttributeRule *const r = w.rule(is_cxx);
  if (!r)
    return w.spelling() && w.spelling() != AttributeRule::S;
  std::string error = w.checkArguments(*r, at(Tok::LParen) ? std::span(t, afterBracket(t)) : std::span<const Token>());
  if (error.empty())
    error = w.checkPlace(*r, place);
  if (error.empty())
    error = w.addTo(a.exclusive, *r);
  if (!error.empty())
    return complain(loc, error), false;
  if (r->number >= 0)
    exclusive_loc = loc;
  if (r->is_error && !place) {
    noted_attributes.push_back({a.noted, loc, r, w});
    a.noted = noted_attributes.size();
  }
  return w.spelling();
}

// Whether all attributes can belong to a declaration of the kind `place`.
bool Parser::checkPlace(const Attributes &a, uint32_t place) {
  for (uint32_t i = a.noted; i; i = noted_attributes[i - 1].next) {
    const NotedAttribute &n = noted_attributes[i - 1];
    if (const std::string error = n.written.checkPlace(*n.rule, place); !error.empty() && !complain(n.loc, error))
      return false;
  }
  return true;
}

bool Parser::checkAttributesOf(Entity &e, const Attributes &a) {
  if (a.noted && !checkPlace(a, placeOf(e)))
    return false;
  const std::string error = hir::checkAttributesOf(e, a);
  return error.empty() || complain(exclusive_loc, error);
}

// Reads the arguments of an attribute.
void Parser::parseAttribute(const Token *scope, const Token &word, Attributes &a, uint32_t place, bool in_brackets) {
  const SourceLoc loc = scope ? scope->loc : word.loc;
  if (!checkAttribute({scope ? textOf(*scope) : "", textOf(word), in_brackets}, loc, a, place)) {
    if (at(Tok::LParen))
      t = afterBracket(t);
    return;
  }
  const std::string_view name = plainAttribute(textOf(word));
  const bool has_arguments = at(Tok::LParen);
  switch (attributeNamed(name)) {
  case Attr::Unknown:
  case Attr::Ignored:
    if (has_arguments)
      t = afterBracket(t);
    return;
  case Attr::Unsupported:
    return unsupported(loc, "attribute '" + std::string(name) + "'");
  case Attr::Target:
    a.is_target = true;
    if (const std::string_view target = attributeString(); is_cxx && target == "default")
      unsupported(loc, "several versions of a function");
    else
      a.needs_extension |= !isPlainTarget(target);
    return;
  case Attr::EnableIf: {
    if (!is_cxx || !has_arguments || a.enable_if_token)
      return unsupported(loc, "attribute 'enable_if'");
    const Token *const end = afterBracket(t);
    a.enable_if_token = indexOf(t) + 1;
    a.enable_if_hash = 2166136261;
    for (const char c : textWithNumbers(t, end, {}))
      a.enable_if_hash = (a.enable_if_hash ^ uint8_t(c)) * 16777619;
    t = end;
    return;
  }
  case Attr::Aligned: {
    uint64_t align = has_arguments ? attributeNumber() : 16;
    if (!std::has_single_bit(align) || align > 1u << 28)
      return fail(loc, "the alignment is not a power of 2");
    a.align = std::max<uint32_t>(a.align, align);
    return;
  }
  case Attr::Packed:
    a.packed = true;
    return;
  case Attr::MayAlias:
    a.may_alias = true;
    return;
  case Attr::TransparentUnion:
    a.transparent_union = true;
    return;
  case Attr::VectorSize:
  case Attr::ExtVectorType: {
    const TemplateArg *&size = attributeNamed(name) == Attr::VectorSize ? a.vector_size : a.vector_count;
    const Token *const close = at(Tok::LParen) ? afterBracket(t) - 1 : t;
    if (at(Tok::LParen) && isDependent(t + 1, close)) {
      size = arena.create<TemplateArg>(dependentValue(t + 1, close));
      t = close + 1;
    } else if (const uint64_t value = attributeNumber()) {
      size = arena.create<TemplateArg>(TemplateArg::ofInteger(types.intType(), value));
    } else {
      fail(loc, "zero vector size");
    }
    return;
  }
  case Attr::Mode:
    expect(Tok::LParen);
    a.mode = plainAttribute(textOf(*t));
    next();
    expect(Tok::RParen);
    return;
  case Attr::Section:
    a.section = attributeString();
    return;
  case Attr::ABITag: {
    std::vector<std::string_view> tags(a.abi_tags.begin(), a.abi_tags.end());
    if (!has_arguments) {
      a.is_abi_tag = true;
      return;
    }
    do {
      next();
      tags.push_back(parseStringText());
    } while (!failed() && at(Tok::Comma));
    expect(Tok::RParen);
    a.abi_tags = arena.copy(std::span<const std::string_view>(tags));
    return;
  }
  case Attr::Optimize: {
    const Token *const end = afterBracket(t);
    a.no_strict_aliasing |= textWithNumbers(t, end, {}).find("no-strict-aliasing") != std::string::npos;
    t = end;
    return;
  }
  case Attr::IFunc:
    a.is_ifunc = true;
    [[fallthrough]];
  case Attr::Alias:
    a.alias = attributeString();
    return;
  case Attr::Weak:
    a.weak = true;
    return;
  case Attr::Used:
    a.used = true;
    return;
  case Attr::Retain:
    a.retain = true;
    return;
  case Attr::Unused:
    a.unused = true;
    return;
  case Attr::Common:
    if (is_cxx && !complain(loc, "'" + std::string(textOf(word)) + "' attribute is not supported in C++"))
      return;
    a.common = true;
    return;
  case Attr::NoCommon:
    a.no_common = true;
    return;
  case Attr::AlwaysInline:
    a.always_inline = true;
    return;
  case Attr::NoInline:
    a.no_inline = true;
    return;
  case Attr::GNUInline:
    a.gnu_inline = true;
    return;
  case Attr::NoReturn:
    a.is_noreturn = true;
    return;
  case Attr::Cold:
    a.cold = true;
    return;
  case Attr::Const:
    a.is_const = true;
    return;
  case Attr::Pure:
    a.is_pure = true;
    return;
  case Attr::Malloc:
    // With arguments it only names the function that frees.
    if (has_arguments)
      t = afterBracket(t);
    else
      a.is_malloc = true;
    return;
  case Attr::ReturnsTwice:
    a.returns_twice = true;
    return;
  case Attr::NoThrow:
    a.nothrow = true;
    return;
  case Attr::Constructor:
    a.is_constructor = true;
    if (has_arguments)
      a.constructor_priority = attributeNumber();
    return;
  case Attr::Destructor:
    a.is_destructor = true;
    if (has_arguments)
      a.destructor_priority = attributeNumber();
    return;
  case Attr::Visibility: {
    std::string_view v = attributeString();
    exclusive_loc = loc;
    a.visibility = v == "default" ? 1 : v == "internal" || v == "hidden" ? 3 : v == "protected" ? 4 : 0;
    a.own_visibility = a.visibility;
    if (!a.visibility)
      fail(loc, "unknown visibility");
    return;
  }
  case Attr::TLSModel: {
    std::string_view v = attributeString();
    a.tls_model = v == "global-dynamic"  ? TLSKind::GeneralDynamic
                  : v == "local-dynamic" ? TLSKind::LocalDynamic
                  : v == "initial-exec"  ? TLSKind::InitialExec
                  : v == "local-exec"    ? TLSKind::LocalExec
                                         : TLSKind::None;
    if (a.tls_model == TLSKind::None)
      fail(loc, "unknown tls_model");
    return;
  }
  case Attr::Cleanup: {
    expect(Tok::LParen);
    Decl *d = nullptr;
    if (is_cxx) {
      const UnevaluatedGuard guard(*this);
      const NodeId e = parseConditionalExpression();
      if (failed())
        return;
      d = node(e).is(NodeKind::OverloadSet) ? onlyFunction(e) : const_cast<Decl *>(node(e).decl);
      --t;
    } else if (at(Tok::Identifier)) {
      d = lookup(t->ident);
    }
    if (!d || d->kind != DeclKind::Function)
      return fail(t->loc, "the argument of 'cleanup' is not a function");
    a.cleanup = static_cast<Function *>(d);
    next();
    expect(Tok::RParen);
    return;
  }
  case Attr::Fallthrough:
    a.fallthrough = true;
    return;
  case Attr::NoUniqueAddress:
    a.no_unique_address = true;
    return;
  case Attr::ExcludeInstantiation:
    a.is_not_instantiated = true;
    return;
  case Attr::TrivialABI:
    a.trivial_abi = true;
    return;
  case Attr::InitPriority:
    a.init_priority = attributeNumber();
    if (a.init_priority > 65535)
      fail(loc, "the priority is not between 0 and 65535");
    return;
  case Attr::NoDestroy:
    a.no_destroy = true;
    return;
  }
}

void Parser::parseAlignas(Attributes &a) {
  const SourceLoc loc = t->loc;
  if (!a.alignas_token)
    a.alignas_token = indexOf(t) + 1;
  if (const Token *const after = afterBracket(t + 1); isDependent(t, after)) {
    t = failed() ? t : after;
    return;
  }
  next();
  expect(Tok::LParen);
  uint64_t align = 0;
  auto parse_one = [&] {
    if (isTypeName(*t)) {
      const QualType type = parseTypeName();
      if (!failed() && requireComplete(type, loc))
        align = std::max<uint64_t>(align, alignOf(type));
    } else {
      __int128 value = 0;
      parseConstant(value, "the argument of _Alignas");
      align = std::max(align, uint64_t(value));
    }
  };
  if (!num_packs || !forEachExpansion(t, parse_one))
    parse_one();
  expect(Tok::RParen);
  if (!failed() && align && !std::has_single_bit(align))
    return fail(loc, "the alignment is not a power of 2");
  a.align = std::max<uint64_t>(a.align, align);
}

bool Parser::rejectAlignas(const Attributes &a, const char *why) {
  if (!a.alignas_token)
    return true;
  const Token &word = tokens[a.alignas_token - 1];
  return complain(word.loc, "'" + std::string(is_cxx ? "alignas" : textOf(word)) + "' attribute " + why);
}

// "alignas" cannot ask for less than the type has. `natural`: the alignment that it has, or 0 for that of its layout.
bool Parser::checkAlignas(const Attributes &a, const Attributes &b, QualType type, uint32_t natural) {
  const uint32_t token = a.alignas_token ? a.alignas_token : b.alignas_token, align = std::max(a.align, b.align);
  if (!token || !align)
    return true;
  if (!natural && isComplete(type) && !containsAuto(type) && type->kind != TypeKind::TemplateId)
    natural = alignOf(type);
  return align >= natural ||
         complain(tokens[token - 1].loc, "requested alignment is less than minimum alignment of " +
                                             std::to_string(natural) + " for type '" + print(type) + "'");
}

QualType Parser::applyTypeAttributes(QualType type, Attributes &a, SourceLoc loc) {
  if (!a.mode.empty()) {
    static constexpr std::pair<std::string_view, unsigned> integers[] = {
        {"QI", 1},  {"byte", 1}, {"HI", 2},      {"SI", 4},         {"DI", 8},
        {"TI", 16}, {"word", 8}, {"pointer", 8}, {"unwind_word", 8}};
    static constexpr std::pair<std::string_view, TypeKind> floats[] = {{"HF", TypeKind::Float16},
                                                                       {"SF", TypeKind::Float},
                                                                       {"DF", TypeKind::Double},
                                                                       {"XF", TypeKind::LongDouble},
                                                                       {"TF", TypeKind::Float128}};
    QualType result;
    std::string_view mode = std::exchange(a.mode, {});
    if (type->isInteger())
      for (auto [name, size] : integers)
        if (mode == name)
          result = types.integer(size, isSigned(type));
    if (type->isFloat())
      for (auto [name, kind] : floats)
        if (mode == name)
          result = types.get(kind);
    if (type->isComplex() && mode.size() == 2 && mode[1] == 'C')
      result = types.complexOf(types.get(mode[0] == 'S'   ? TypeKind::Float
                                         : mode[0] == 'D' ? TypeKind::Double
                                         : mode[0] == 'X' ? TypeKind::LongDouble
                                                          : TypeKind::Float128));
    if (!result) {
      unsupported(loc, "mode '" + std::string(mode) + "'");
      return type;
    }
    type = result.with(type.quals());
  }
  if (const TemplateArg *size = std::exchange(a.vector_size, nullptr)) {
    // It applies to the innermost type.
    if (type->isPointer())
      return types
          .pointerTo([&] {
            a.vector_size = size;
            return applyTypeAttributes(type.element(), a, loc);
          }())
          .with(type.quals());
    if (type->isArray() || type->isFunction()) {
      unsupported(loc, "attribute 'vector_size' on this type");
      return type;
    }
    if (type->is_dependent || (size->isDependent() && type->isReal()))
      return types.dependentVectorOf(type, *size, /*is_ext=*/false).with(type.quals());
    if (!(type->isReal() || type->kind == TypeKind::BFloat16) || type->isBool() || size->value % sizeOf(type)) {
      fail(loc, "invalid vector element type '" + print(type) + "'");
      return type;
    }
    type = types.vectorOf(type, size->value / sizeOf(type)).with(type.quals());
  }
  if (const TemplateArg *count = std::exchange(a.vector_count, nullptr)) {
    if (!type->is_dependent && !type->isReal()) {
      fail(loc, "invalid vector element type '" + print(type) + "'");
      return type;
    }
    // Qualifiers would be those of the elements.
    type = count->isDependent() ? types.dependentVectorOf(type, *count, /*is_ext=*/true)
                                : types.vectorOf(type, count->value, /*is_ext=*/true);
  }
  return type;
}
