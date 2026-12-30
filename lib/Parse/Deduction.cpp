//===- Deduction.cpp - Arguments of templates from types and expressions --===//
#include "Parse/Templates.h"

using namespace lamvil;
using namespace lamvil::hir;

// What is known of the parameters of a template.
struct Parser::Deduction {
  struct Slot {
    // None: not known. A pack has its elements in the other one.
    TemplateArg arg;
    std::vector<TemplateArg> pack;
    // How many elements of a pack are known because they are written; other parameters: 1 if so.
    size_t num_explicit = 0;
    bool is_pack_known = false;
  };
  TemplateParams params;
  std::vector<Slot> slots;
  // The element that the pattern of an expansion is compared with, or -1.
  int64_t element = -1;
  // The first parameters are those of the class of a constructor: T && of them only takes rvalues.
  size_t num_class_params = 0;
  // Two patterns are compared.
  bool is_ordering = false;
  // Values need not have the type of the parameter: bounds of arrays, arguments of partial specializations.
  bool converts_values = false;
  // Of the type of an explicit specialization or a function whose address is taken.
  bool is_specialization = false;
  // The pattern is what a conversion function gives: a function that is noexcept converts to one that is not.
  bool is_conversion = false;

  explicit Deduction(TemplateParams params) : params(params), slots(params.size()) {}
};

//===----------------------------------------------------------------------===//
// Patterns
//===----------------------------------------------------------------------===//

// Deduction finds out everything that the argument says.
bool Parser::isPattern(const TemplateArg &a) {
  switch (a.kind) {
  case TemplateArg::Type:
    return isPattern(a.type);
  case TemplateArg::Pack:
    return std::all_of(a.pack, a.pack + a.count, [&](const TemplateArg &e) { return isPattern(e); });
  case TemplateArg::Tokens:
    return a.param;
  default:
    return true;
  }
}

bool Parser::isPattern(QualType t) {
  if (!t->is_dependent)
    return true;
  if (t->kind == TypeKind::DependentName || t->kind == TypeKind::DependentTokens ||
      (t->kind == TypeKind::TemplateId && static_cast<const Template *>(t->decl)->template_kind == Template::Alias))
    return false;
  return (!t.element() || isPattern(t.element())) &&
         std::all_of(t->params.begin(), t->params.end(), [&](QualType p) { return isPattern(p); }) &&
         std::all_of(t->args.begin(), t->args.end(), [&](const TemplateArg &a) { return isPattern(a); });
}

static void findParamPacks(QualType t, std::vector<unsigned> &out);

// The numbers of the packs that an expansion goes through.
static void findParamPacks(const TemplateArg &a, TemplateParams params, std::vector<unsigned> &out) {
  if (a.kind == TemplateArg::Type) {
    findParamPacks(a.type->kind == TypeKind::PackExpansion ? a.type.element() : a.type, out);
  } else if (a.kind == TemplateArg::Tokens) {
    if (a.param && a.param <= params.size() && params[a.param - 1].is_pack)
      out.push_back(a.param - 1);
  } else if (a.kind == TemplateArg::Template && a.value) {
    const auto index = static_cast<const Template *>(a.decl)->index;
    if (index < params.size() && params[index].is_pack)
      out.push_back(index);
  }
}

static void findParamPacks(QualType t, std::vector<unsigned> &out) {
  if (!t->is_dependent || t->kind == TypeKind::PackExpansion)
    return;
  if (t->kind == TypeKind::TemplateParam && t->is_variadic)
    out.push_back(uint32_t(t->count));
  if (t->kind == TypeKind::DependentName)
    return;
  if (t.element())
    findParamPacks(t.element(), out);
  for (QualType p : t->params)
    findParamPacks(p, out);
}

static void flatten(std::span<const TemplateArg> args, std::vector<TemplateArg> &out) {
  for (const TemplateArg &a : args)
    if (a.kind == TemplateArg::Pack)
      flatten(a.elements(), out);
    else
      out.push_back(a);
}

// The arguments with those in packs, in `storage` if there are packs.
static std::span<const TemplateArg> flattened(std::span<const TemplateArg> args, std::vector<TemplateArg> &storage) {
  if (std::none_of(args.begin(), args.end(), [](const TemplateArg &a) { return a.kind == TemplateArg::Pack; }))
    return args;
  flatten(args, storage);
  return storage;
}

// Whether some parameter in `t` is not among the explicit arguments.
bool Parser::hasDeducible(const Deduction &d, QualType t, bool is_in_expansion) {
  if (!t->is_dependent || t->kind == TypeKind::DependentName)
    return false;
  auto is_given = [&](uint64_t index) {
    return index < d.params.size() && (d.params[index].is_pack ? !is_in_expansion && d.element >= 0 &&
                                                                     size_t(d.element) < d.slots[index].num_explicit
                                                               : d.slots[index].num_explicit != 0);
  };
  if (t->kind == TypeKind::TemplateParam)
    return !is_given(t->count);
  // F<int> for a parameter F.
  if (const auto *tmpl = t->kind == TypeKind::TemplateId ? static_cast<const Template *>(t->decl) : nullptr;
      tmpl && tmpl->template_kind == Template::Param && !(tmpl->index >> 32) && !is_given(tmpl->index))
    return true;
  if (t.element() && hasDeducible(d, t.element(), is_in_expansion))
    return true;
  if (std::any_of(t->params.begin(), t->params.end(), [&](QualType p) { return hasDeducible(d, p, is_in_expansion); }))
    return true;
  std::vector<TemplateArg> storage;
  const std::span<const TemplateArg> args = flattened(t->args, storage);
  return std::any_of(args.begin(), args.end(), [&](const TemplateArg &a) {
    return a.kind == TemplateArg::Type                  ? hasDeducible(d, a.type, is_in_expansion || a.is_expansion)
           : a.kind == TemplateArg::Tokens              ? a.param && (a.is_expansion || !is_given(a.param - 1))
           : a.kind == TemplateArg::Template && a.value ? !static_cast<const Template *>(a.decl)->dependent &&
                                                              !is_given(static_cast<const Template *>(a.decl)->index)
                                                        : false;
  });
}

//===----------------------------------------------------------------------===//
// Types
//===----------------------------------------------------------------------===//

// The parameter is `a`. Returns false if it is something else already.
bool Parser::deduceParam(Deduction &d, unsigned index, const TemplateArg &a) {
  if (index >= d.params.size())
    return false;
  TemplateArg *slot = &d.slots[index].arg;
  if (d.params[index].is_pack) {
    if (d.element < 0)
      return false;
    std::vector<TemplateArg> &pack_args = d.slots[index].pack;
    if (pack_args.size() <= size_t(d.element))
      pack_args.resize(d.element + 1);
    slot = &pack_args[d.element];
  }
  if (slot->kind == TemplateArg::None) {
    *slot = a;
    slot->is_expansion = false;
    return true;
  }
  if (slot->kind == TemplateArg::Integer && a.kind == TemplateArg::Integer)
    return slot->value == a.value;
  return *slot == a;
}

// Calls `fn` for `count` elements of the expansion of `pattern`.
template <class Fn> bool Parser::deduceExpansion(Deduction &d, const TemplateArg &pattern, size_t count, Fn fn) {
  std::vector<unsigned> found;
  findParamPacks(pattern, d.params, found);
  if (pattern.kind == TemplateArg::Type && found.empty()) {
    // Only what does not take part in deduction names the packs, or it is in arguments of a template.
    auto visit = [&](auto &self, QualType t) -> void {
      if (!t->is_dependent)
        return;
      if (t->kind == TypeKind::TemplateId)
        for (const TemplateArg &a : t->args) {
          std::vector<TemplateArg> flat;
          for (const TemplateArg &e : flattened({&a, 1}, flat)) {
            if (e.is_expansion)
              continue;
            findParamPacks(e, d.params, found);
            if (e.kind == TemplateArg::Type)
              self(self, e.type);
          }
        }
      if (t->kind == TypeKind::PackExpansion || t->kind == TypeKind::DependentName)
        return;
      if (t.element())
        self(self, t.element());
      for (QualType p : t->params)
        self(self, p);
      for (const TemplateArg &a : t->args)
        if (t->isArray() || t->isFunction())
          findParamPacks(a, d.params, found);
    };
    visit(visit, pattern.type->kind == TypeKind::PackExpansion ? pattern.type.element() : pattern.type);
  }
  for (unsigned i : found)
    if ((d.slots[i].is_pack_known && d.slots[i].pack.size() != count) || d.slots[i].num_explicit > count)
      return false;
  const int64_t outer = d.element;
  bool is_valid = true;
  for (size_t i = 0; i != count && is_valid; ++i) {
    d.element = i;
    is_valid = fn(i);
  }
  d.element = outer;
  for (unsigned i : found) {
    d.slots[i].is_pack_known = true;
    d.slots[i].pack.resize(count);
  }
  return is_valid;
}

// [temp.deduct.type]/19: a value that another template has as argument also has the type that the parameter says.
bool Parser::hasTypeOfParam(const Deduction &d, unsigned index, const TemplateArg &a) {
  if (index >= d.params.size() || a.kind != TemplateArg::Integer || d.slots[index].num_explicit || d.converts_values)
    return true;
  QualType type = d.params[index].type;
  if (type && type->kind == TypeKind::TemplateParam && uint32_t(type->count) < d.slots.size() &&
      d.slots[uint32_t(type->count)].num_explicit && !d.params[uint32_t(type->count)].is_pack)
    type = d.slots[uint32_t(type->count)].arg.type;
  return !type || type->is_dependent || containsAuto(type) || !type->isInteger() ||
         isSame(type.unqualified(), a.type.unqualified());
}

// [temp.deduct.type]/13: the type of a value says what the type of its parameter depends on.
bool Parser::deduceFromValue(Deduction &d, unsigned index, const TemplateArg &a) {
  const TemplateParam &p = d.params[index];
  if (!p.type || p.is_pack || !a.type || d.slots[index].num_explicit)
    return true;
  if (a.kind == TemplateArg::Tokens)
    return !d.is_ordering || !containsAuto(a.type) || containsAuto(p.type);
  if (!p.type->is_dependent)
    return true;
  return deduceType(d, p.type.unqualified(), a.type.unqualified());
}

bool Parser::deduceArg(Deduction &d, const TemplateArg &p, const TemplateArg &a) {
  auto type_of = [](const TemplateArg &x) {
    return x.type->kind == TypeKind::PackExpansion ? x.type.element() : x.type;
  };
  switch (p.kind) {
  case TemplateArg::Type:
    return a.kind == TemplateArg::Type && deduceType(d, type_of(p), type_of(a));
  case TemplateArg::Template:
    // T::template U is not deduced.
    if (static_cast<const Template *>(p.decl)->dependent && !d.is_ordering)
      return a.kind == TemplateArg::Template;
    if (p.value)
      return a.kind == TemplateArg::Template && deduceParam(d, static_cast<const Template *>(p.decl)->index, a);
    return a.kind == TemplateArg::Template && a.decl == p.decl;
  case TemplateArg::Tokens:
    if (!p.param)
      return true;
    return (a.kind == TemplateArg::Integer || a.kind == TemplateArg::Address || a.kind == TemplateArg::Object ||
            a.kind == TemplateArg::Tokens) &&
           hasTypeOfParam(d, p.param - 1, a) && deduceParam(d, p.param - 1, a) && deduceFromValue(d, p.param - 1, a);
  default:
    return p == a;
  }
}

bool Parser::deduceBound(Deduction &d, const TemplateArg &p, const TemplateArg &a) {
  // The type of a bound says nothing about a parameter that something else gives.
  if (p.kind == TemplateArg::Tokens && p.param && a.kind == TemplateArg::Integer && p.param <= d.params.size())
    if (const QualType type = d.params[p.param - 1].type; type && type->kind == TypeKind::TemplateParam &&
                                                          uint32_t(type->count) < d.slots.size() &&
                                                          d.slots[uint32_t(type->count)].arg.kind != TemplateArg::None)
      return deduceParam(d, p.param - 1, a);
  const bool outer = std::exchange(d.converts_values, true);
  const bool result = deduceArg(d, p, a);
  d.converts_values = outer;
  return result;
}

bool Parser::deduceList(Deduction &d, std::span<const TemplateArg> pattern, std::span<const TemplateArg> args) {
  std::vector<TemplateArg> own, other;
  const std::span<const TemplateArg> p = flattened(pattern, own), a = flattened(args, other);
  for (size_t i = 0; i + 1 < p.size(); ++i)
    if (p[i].is_expansion)
      return true;
  size_t num_done = 0;
  for (const TemplateArg &x : p) {
    if (x.is_expansion)
      return deduceExpansion(d, x, a.size() - num_done, [&](size_t i) { return deduceArg(d, x, a[num_done + i]); });
    if (num_done == a.size() || a[num_done].is_expansion || !deduceArg(d, x, a[num_done]))
      return false;
    ++num_done;
  }
  return num_done == a.size();
}

// The parameters of functions.
bool Parser::deduceTypes(Deduction &d, std::span<const QualType> p, std::span<const QualType> a) {
  size_t num_done = 0;
  // The parameter T && of a specialization can be an lvalue reference.
  auto deduce_one = [&](QualType x, QualType y) {
    if (d.is_specialization && x->kind == TypeKind::RValueReference && y->isLValueReference() &&
        x.element()->kind == TypeKind::TemplateParam && !x.element().quals() &&
        uint32_t(x.element()->count) >= d.num_class_params)
      x = x.element();
    return deduceType(d, x, y);
  };
  for (size_t j = 0; j != p.size(); ++j) {
    if (p[j]->kind == TypeKind::PackExpansion) {
      if (j + 1 != p.size())
        return true;
      return deduceExpansion(d, TemplateArg::ofType(p[j]), a.size() - num_done, [&](size_t i) {
        const QualType x = a[num_done + i];
        return deduce_one(p[j].element(), x->kind == TypeKind::PackExpansion ? x.element() : x);
      });
    }
    if (num_done == a.size() || a[num_done]->kind == TypeKind::PackExpansion || !deduce_one(p[j], a[num_done]))
      return false;
    ++num_done;
  }
  return num_done == a.size();
}

// `is_exact`: false where the argument may be converted by adding qualifiers.
bool Parser::deduceType(Deduction &d, QualType p, QualType a, bool is_exact) {
  p = {p.raw()->canonical, p.quals()}, a = {a.raw()->canonical, a.quals()};
  // void_t<...> is void, but it has something to check.
  const bool is_checked = d.is_ordering && a->kind == TypeKind::TemplateId &&
                          static_cast<const Template *>(a->decl)->template_kind == Template::Alias;
  // No conversion changes a function type but for its exception specification.
  if (!p->is_dependent && !is_exact && p->isFunction() && a->isFunction() && !containsAuto(a.element()))
    return isSame(p, a) ||
           (d.is_conversion ? isSame(types.withoutNoexcept(p), a) : isSame(p, types.withoutNoexcept(a)));
  if (!p->is_dependent)
    return !is_exact || isSame(p, a) || (is_checked && p->isVoid());
  if (a->kind == TypeKind::Overload || a->kind == TypeKind::BracedList || a->kind == TypeKind::Dependent)
    return false;
  if (p->kind == TypeKind::TemplateParam) {
    QualType element = a;
    while (element->isArray())
      element = element.element();
    const unsigned quals = a.quals() | element.quals() * a->isArray();
    if (is_exact && (p.quals() & ~quals))
      return false;
    const QualType type =
        a->isFunction() || a->isReference() ? a : types.qualified(types.unqualified(a), quals & ~p.quals());
    if (p->count >> 32)
      return a->kind == TypeKind::TemplateParam && a->count == p->count;
    return deduceParam(d, uint32_t(p->count), TemplateArg::ofType(type));
  }
  // What depends on parameters in a way that says nothing about them can have qualifiers of its own.
  const bool is_open = !d.is_ordering && (p->kind == TypeKind::DependentName || p->kind == TypeKind::DependentTokens);
  if (is_exact && (is_open ? p.quals() & ~a.quals() : p.quals() != a.quals()) && !p->isArray())
    return false;
  auto deduce_count = [&] {
    if (p->args.empty())
      return a->args.empty() && p->count == a->count;
    TemplateArg count = TemplateArg::ofInteger(types.sizeType(), 0);
    count.value = a->count;
    return deduceBound(d, p->args[0], a->args.empty() ? count : a->args[0]);
  };
  switch (p->kind) {
  case TypeKind::Pointer:
    // No function is const.
    return a->isPointer() && !(p.element().quals() && a.element()->isFunction()) &&
           deduceType(d, p.element(), a.element(), is_exact);
  case TypeKind::LValueReference:
  case TypeKind::RValueReference:
    return a->kind == p->kind && deduceType(d, p.element(), a.element());
  case TypeKind::MemberPointer:
    return a->isMemberPointer() && deduceType(d, p->params[0], a->params[0]) &&
           deduceType(d, p.element(), a.element(), is_exact);
  case TypeKind::Array: {
    if (!a->isArray() || p->is_unbounded != a->is_unbounded)
      return false;
    return deduceType(d, p.element().with(p.quals()), a.element().with(a.quals()), is_exact) && deduce_count();
  }
  case TypeKind::Function: {
    if (!a->isFunction() || p->is_variadic != a->is_variadic || p->method_quals != a->method_quals ||
        p->ref_qualifier != a->ref_qualifier)
      return false;
    if (!p->args.empty()) {
      TemplateArg value = TemplateArg::ofInteger(types.get(TypeKind::Bool), 0);
      value.value = a.isNoexcept();
      if (!a->args.empty())
        value = a->args[0];
      if (!deduceBound(d, p->args[0], value))
        return false;
    } else if (!types.has_noexcept_types) {
      // They are the same type.
    } else if (is_exact          ? p.isNoexcept() != a.isNoexcept() || !a->args.empty()
               : d.is_conversion ? !p.isNoexcept() && a.isNoexcept()
                                 : p.isNoexcept() && !a.isNoexcept()) {
      return false;
    }
    return deduceType(d, p.element(), a.element()) && deduceTypes(d, p->params, a->params);
  }
  case TypeKind::Vector:
    // The argument of vector_size is in bytes. As in clang, it only gives a value to a parameter, which then has to
    // fit.
    return a->isVector() && a->is_ext == p->is_ext &&
           ((!p->is_ext && !p->args.empty() && !p->args[0].isDependent()) || deduce_count()) &&
           deduceType(d, p.element(), a.element());
  case TypeKind::Complex:
    return a->isComplex() && deduceType(d, p.element(), a.element());
  case TypeKind::Atomic:
    return a->kind == TypeKind::Atomic && deduceType(d, p.element(), a.element());
  case TypeKind::TemplateId: {
    const auto &tmpl = static_cast<const Template &>(*p->decl);
    if (tmpl.template_kind == Template::Alias || tmpl.dependent)
      return !d.is_ordering || is_checked;
    const Decl *from = nullptr;
    std::span<const TemplateArg> args;
    if (a->isRecord() && a->record->instance && a->record->instance->from)
      from = a->record->instance->from, args = a->record->instance->args;
    else if (a->kind == TypeKind::TemplateId)
      from = a->decl, args = a->args;
    if (!from)
      return false;
    if (tmpl.template_kind != Template::Param)
      return from == p->decl && deduceList(d, p->args, args);
    TemplateArg t = TemplateArg::ofTemplate(from);
    t.value = static_cast<const Template *>(from)->template_kind == Template::Param;
    if (tmpl.index >> 32 ? from != p->decl : !deduceParam(d, tmpl.index, t))
      return false;
    // Default arguments of the template that are not in the pattern do not matter.
    std::vector<TemplateArg> own_storage, other_storage;
    const std::span<const TemplateArg> own = flattened(p->args, own_storage);
    std::span<const TemplateArg> other = flattened(args, other_storage);
    if (!own.empty() && !own.back().is_expansion && other.size() > own.size() && a->isRecord() &&
        static_cast<const Template *>(from)->params.size() == other.size() &&
        static_cast<const Template *>(from)->params[own.size()].default_token)
      other = other.first(own.size());
    return deduceList(d, own, other);
  }
  default:
    // The rest does not take part.
    return true;
  }
}

//===----------------------------------------------------------------------===//
// Partial specializations
//===----------------------------------------------------------------------===//

// Whether a partial specialization fits `args`. `out`: the arguments of its own parameters.
bool Parser::deducePattern(const Template &partial, std::span<const TemplateArg> args, std::vector<TemplateArg> &out) {
  Deduction d(partial.params);
  d.converts_values = true;
  if (!deduceList(d, partial.pattern, args))
    return false;
  for (size_t i = 0; i != d.params.size(); ++i) {
    const TemplateParam &p = d.params[i];
    if (p.is_pack) {
      if (std::any_of(d.slots[i].pack.begin(), d.slots[i].pack.end(),
                      [](auto &a) { return a.kind == TemplateArg::None; }))
        return false;
      out.push_back(packOf(d.slots[i].pack));
      continue;
    }
    TemplateArg a = d.slots[i].arg;
    if (a.kind == TemplateArg::None)
      return false;
    if (p.kind == TemplateParam::Value && !p.type->is_dependent && !convertArgument(p, p.type, a))
      return false;
    out.push_back(a);
  }
  if (partial.is_simple && !partial.requires_token && !partial.has_constraint)
    return true;
  Trial trial(*this);
  DeclScope *scope = bindArguments(partial.outer, partial.params, out);
  bool is_same = partial.is_simple || givesArguments(partial, scope, args);
  if (!failed() && is_same)
    is_same = satisfiesParams(partial, out, scope);
  return trial.succeed() && is_same;
}

// The arguments with the parameters in the scope have to exist, and be the same.
bool Parser::givesArguments(const Template &partial, DeclScope *scope, std::span<const TemplateArg> args,
                            bool has_dependent) {
  InstantiationGuard guard(*this, partial.pattern_token, scope, /*is_immediate=*/true);
  is_signature = has_dependent;
  std::vector<TemplateArg> given, all;
  return !parseTemplateArgs(given, partial.primary) || !completeArgs(*partial.primary, given, all, partial.loc) ||
         std::equal(all.begin(), all.end(), args.begin(), args.end());
}

// Whether `b` fits everything that `a` does.
bool Parser::isMoreSpecializedPattern(const Template &a, const Template &b) {
  Deduction d(b.params), e(a.params);
  d.converts_values = e.converts_values = true;
  d.is_ordering = e.is_ordering = true;
  if (!deduceList(d, b.pattern, a.pattern))
    return false;
  if (!deduceList(e, a.pattern, b.pattern))
    return true;
  // What nothing was deduced from can still differ.
  auto fits = [&](const Deduction &x, const Template &pattern, const Template &other) {
    std::vector<TemplateArg> args;
    for (size_t i = 0; i != x.params.size(); ++i) {
      if (x.params[i].is_pack || x.slots[i].arg.kind == TemplateArg::None)
        return true;
      args.push_back(x.slots[i].arg);
    }
    Trial trial(*this);
    const bool is_same =
        givesArguments(pattern, bindArguments(pattern.outer, pattern.params, args), other.pattern, true);
    return failed() || is_same;
  };
  if (!a.is_simple || !b.is_simple)
    if (const bool ab = fits(d, b, a), ba = fits(e, a, b); ab != ba)
      return ab;
  return compareTemplateConstraints(a, b) >= 0;
}

// Whether some arguments of the template do not fit the partial specialization, or it demands more of them.
bool Parser::isMoreSpecializedThanPrimary(const Template &partial) {
  if (!partial.is_simple)
    return true;
  const Template &primary = *partial.primary;
  std::vector<TemplateArg> own;
  for (size_t i = 0; i != primary.params.size(); ++i) {
    TemplateArg a = dependentArg(primary.params[i], 0, i);
    if (primary.params[i].is_pack) {
      a.is_expansion = true;
      if (a.kind == TemplateArg::Type)
        a.type = types.packExpansion(a.type);
      a = packOf({&a, 1});
    }
    own.push_back(a);
  }
  Deduction d(partial.params);
  d.converts_values = true;
  d.is_ordering = true;
  return !deduceList(d, partial.pattern, own) || compareTemplateConstraints(partial, primary) > 0;
}

//===----------------------------------------------------------------------===//
// Calls
//===----------------------------------------------------------------------===//

bool Parser::addExplicitArgs(Deduction &d, std::span<const TemplateArg> args) {
  size_t index = 0;
  for (TemplateArg a : args) {
    while (index != d.params.size() && d.params[index].is_fixed &&
           d.slots[index].pack.size() == d.params[index].elements.size())
      ++index;
    if (index == d.params.size())
      return false;
    const TemplateParam &own = d.params[index];
    const TemplateParam &p = own.is_fixed ? own.elements[d.slots[index].pack.size()] : own;
    if (p.kind != TemplateParam::Value ? !convertArgument(p, {}, a)
                                       : !p.type->is_dependent && !convertArgument(p, p.type, a))
      return false;
    if (own.is_pack) {
      d.slots[index].pack.push_back(a);
      ++d.slots[index].num_explicit;
    } else {
      d.slots[index].arg = a;
      d.slots[index++].num_explicit = 1;
    }
  }
  return true;
}

// A class can be the argument for a parameter that is one of its bases.
bool Parser::deduceFromBases(Deduction &d, QualType p, const Record &r) {
  completeRecord(const_cast<Record &>(r));
  bool is_found = false;
  Deduction best = d;
  std::vector<const Record *> seen;
  bool is_ambiguous = false;
  auto visit = [&](auto &self, const Record &x) -> void {
    for (const BaseClass &b : x.bases) {
      if (std::find(seen.begin(), seen.end(), b.record) != seen.end())
        continue;
      seen.push_back(b.record);
      Deduction own = d;
      if (deduceType(own, p, b.record->type)) {
        is_ambiguous |= is_found;
        is_found = true;
        best = own;
        continue;
      }
      self(self, *b.record);
    }
  };
  visit(visit, r);
  if (!is_found || is_ambiguous)
    return false;
  d = best;
  return true;
}

// The parameter type `p` gets the argument `e`.
bool Parser::deduceArgument(Deduction &d, QualType p, NodeId e) {
  // Without anything to find, the argument may be converted.
  if (!hasDeducible(d, p))
    return true;
  const Node n = node(e);
  const bool is_reference = p->isReference();
  // T && of a parameter of the function template itself: also the type of an lvalue.
  const bool is_forwarding = p->kind == TypeKind::RValueReference && p.element()->kind == TypeKind::TemplateParam &&
                             !p.element().quals() && uint32_t(p.element()->count) >= d.num_class_params;
  const QualType target = is_reference ? p.element() : p.unqualified();
  if (n.is(NodeKind::BracedList)) {
    const std::vector<NodeId> items = listOf(e);
    if (isDependentInitializerList(target)) {
      for (NodeId item : items)
        if (!deduceArgument(d, target->args[0].type, item))
          return false;
      return true;
    }
    // {} says nothing about the bound.
    if (is_reference && target->isArray() && !items.empty()) {
      // A parameter that is an array would be a pointer.
      const QualType element =
          target.element()->isArray() ? types.referenceTo(target.element(), true) : target.element().unqualified();
      for (NodeId item : items)
        if (!deduceArgument(d, element, item))
          return false;
      TemplateArg bound = TemplateArg::ofInteger(types.sizeType(), 0);
      bound.value = items.size();
      return target->args.empty() || deduceBound(d, target->args[0], bound);
    }
    return true;
  }
  auto deduce_from = [&](Deduction &x, QualType a, bool is_lvalue) {
    if (is_reference) {
      if (is_forwarding && is_lvalue)
        a = types.referenceTo(a, false);
      if (deduceType(x, target, a, false))
        return true;
    } else {
      if (a->isArray())
        a = types.pointerTo(types.qualified(a.element(), a.quals()));
      else if (a->isFunction())
        a = types.pointerTo(a);
      a = a.unqualified();
      if (deduceType(x, target, a, false))
        return true;
    }
    return false;
  };
  if (n.is(NodeKind::OverloadSet)) {
    auto type_of = [&](Function &f) {
      if (f.parent && !f.is_static_member)
        return types.memberPointerTo(f.type, f.parent->type);
      return n.extra & AddressTaken ? types.pointerTo(f.type) : f.type;
    };
    if (Function *f = onlyFunction(e)) {
      deduceResult(*f);
      return !failed() && deduce_from(d, type_of(*f), !(n.extra & AddressTaken));
    }
    // One of them may fit.
    std::vector<Decl *> found;
    collectOverloads(const_cast<Decl *>(n.decl), found);
    std::optional<Deduction> best;
    for (Decl *o : found) {
      if (o->kind == DeclKind::Template)
        return true;
      auto &f = static_cast<Function &>(*o);
      Deduction own = d;
      if (!deduce_from(own, type_of(f), !(n.extra & AddressTaken)))
        continue;
      if (best)
        return true;
      best = own;
    }
    if (best)
      d = *best;
    return bool(best);
  }
  if (n.type->isVoid())
    return false;
  const Deduction before = d;
  if (deduce_from(d, n.type, n.isLValue() && !n.isXValue()))
    return true;
  // A base of the class, or a pointer to one.
  QualType from = n.type, to = target;
  if (from->isPointer() && to->isPointer())
    from = from.element(), to = to.element();
  if (!from->isRecord() || to->kind != TypeKind::TemplateId)
    return false;
  d = before;
  return deduceFromBases(d, to.unqualified(), *from->record);
}

// The function with what was deduced and the default arguments, or null.
Function *Parser::finishDeduction(Deduction &d, Template &tmpl) {
  if (failed())
    return nullptr;
  std::vector<TemplateArg> given, all;
  for (size_t i = 0; i != d.params.size(); ++i) {
    if (d.params[i].is_pack) {
      if (std::any_of(d.slots[i].pack.begin(), d.slots[i].pack.end(),
                      [](auto &a) { return a.kind == TemplateArg::None; }))
        return nullptr;
      given.push_back(packOf(d.slots[i].pack));
      continue;
    }
    if (d.slots[i].arg.kind == TemplateArg::None && !d.params[i].default_token)
      return nullptr;
    given.push_back(d.slots[i].arg);
  }
  {
    Trial trial(*this);
    completeArgs(tmpl, given, all, tmpl.loc);
    if (!trial.succeed())
      return nullptr;
  }
  return instantiateFunction(tmpl, all);
}

// Compares the parameters of the function with the arguments of a call.
bool Parser::deduceArguments(Deduction &d, const Function &g, std::span<const NodeId> args) {
  const std::span<const QualType> params = g.type.raw()->params;
  const bool has_pack =
      std::any_of(params.begin(), params.end(), [](QualType p) { return p->kind == TypeKind::PackExpansion; });
  if (args.size() < g.num_required || (args.size() > params.size() && !has_pack && !g.type->is_variadic))
    return false;
  size_t num_done = 0;
  for (size_t i = 0; i != params.size() && !failed(); ++i) {
    const QualType p = params[i];
    if (p->kind != TypeKind::PackExpansion) {
      if (num_done < args.size() && !deduceArgument(d, p, args[num_done++]))
        return false;
      continue;
    }
    if (i + 1 != params.size()) {
      // Such a pack only has the elements that are written.
      std::vector<unsigned> found;
      findParamPacks(p.element(), found);
      num_done += found.empty() ? 0 : d.slots[found[0]].num_explicit;
      continue;
    }
    const TemplateArg pattern = TemplateArg::ofType(p);
    const size_t count = args.size() - std::min(num_done, args.size());
    if (!deduceExpansion(d, pattern, count,
                         [&](size_t k) { return deduceArgument(d, p.element(), args[num_done + k]); }))
      return false;
  }
  return !failed();
}

// The function that a call with the arguments means, or null.
Function *Parser::deduceCall(Template &tmpl, std::span<const TemplateArg> explicit_args, NodeId object,
                             std::span<const NodeId> args) {
  std::vector<NodeId> all;
  if (object != NodeId::None && tmpl.function->hasExplicitObject()) {
    all.push_back(object);
    all.insert(all.end(), args.begin(), args.end());
    args = all;
  }
  Deduction d(tmpl.params);
  if (!addExplicitArgs(d, explicit_args) || !deduceArguments(d, *tmpl.function, args))
    return nullptr;
  return finishDeduction(d, tmpl);
}

// The arguments of the class if `guide` is its constructor.
bool Parser::deduceClassArgs(const Template &tmpl, const Template &guide, std::span<const NodeId> args,
                             const AliasPattern &alias, std::vector<TemplateArg> &out) {
  Deduction d(guide.params);
  d.num_class_params = tmpl.params.size();
  presetArgs(d, guide, alias);
  if (!deduceArguments(d, *guide.function, args))
    return false;
  for (size_t i = 0; i != tmpl.params.size(); ++i)
    out.push_back(tmpl.params[i].is_pack ? packOf(d.slots[i].pack) : d.slots[i].arg);
  completeFromAlias(alias, out);
  for (size_t i = 0; i != tmpl.params.size(); ++i)
    if (out[i].kind == TemplateArg::None && !tmpl.params[i].default_token)
      return false;
  return true;
}

// The arguments of the class that the alias knows count as written.
void Parser::presetArgs(Deduction &d, const Template &guide, const AliasPattern &alias) {
  if (!alias.alias)
    return;
  const std::span<const TemplateArg> known = alias.args();
  const QualType result = guide.function->type.element();
  for (size_t i = 0; i != known.size(); ++i) {
    if (known[i].isDependent())
      continue;
    if (!guide.is_implicit_guide) {
      if (result->kind == TypeKind::TemplateId && i < result->args.size())
        deduceArg(d, result->args[i], known[i]);
    } else if (known[i].kind == TemplateArg::Pack) {
      d.slots[i].pack.assign(known[i].pack, known[i].pack + known[i].count);
    } else {
      d.slots[i].arg = known[i];
    }
  }
  for (Deduction::Slot &s : d.slots)
    s.num_explicit = s.arg.kind == TemplateArg::None ? s.pack.size() : 1;
}

Function *Parser::deduceGuide(Template &guide, std::span<const NodeId> args, const AliasPattern &alias) {
  Deduction d(guide.params);
  presetArgs(d, guide, alias);
  return deduceArguments(d, *guide.function, args) ? finishDeduction(d, guide) : nullptr;
}

// Without a type if the alias names no class template.
Parser::AliasPattern Parser::patternOfAlias(Template &alias) {
  std::vector<TemplateArg> args;
  for (const TemplateParam &p : alias.params)
    args.push_back(dependentArg(p, 0, args.size()));
  if (alias.has_type_attributes || alias.builtin)
    return {&alias, {}};
  InstantiationGuard guard(*this, alias.first_token, bindArguments(alias.outer, alias.params, args), true);
  is_signature = true;
  const QualType type = parseTypeName("a type alias template").unqualified();
  const bool is_class = type->isRecord()
                            ? type->record->instance && type->record->instance->from
                            : type->kind == TypeKind::TemplateId &&
                                  static_cast<const Template *>(type->decl)->template_kind == Template::Class;
  return {&alias, is_class ? type : QualType()};
}

// The class for the arguments of the alias that were deduced, or nothing.
QualType Parser::classOfAlias(Deduction &d, const AliasPattern &alias) {
  std::vector<TemplateArg> args;
  for (size_t i = 0; i != d.params.size(); ++i) {
    if (!d.params[i].is_pack && d.slots[i].arg.kind == TemplateArg::None && !d.params[i].default_token)
      return {};
    args.push_back(d.params[i].is_pack ? packOf(d.slots[i].pack) : d.slots[i].arg);
  }
  Trial trial(*this);
  const QualType type = typeOfTemplateId(*alias.alias, args, alias.alias->loc).unqualified();
  return trial.succeed() ? type : QualType();
}

// Whether some arguments of the alias give the class.
bool Parser::isInstanceOf(const AliasPattern &alias, QualType type) {
  if (!alias.alias)
    return true;
  Deduction d(alias.alias->params);
  d.converts_values = true;
  if (!deduceType(d, alias.type, type))
    return false;
  const QualType own = classOfAlias(d, alias);
  return own && isSame(own, type.unqualified());
}

// What the call does not say about the arguments of the class, those of the alias may say.
void Parser::completeFromAlias(const AliasPattern &alias, std::vector<TemplateArg> &args) {
  auto is_open = [](const TemplateArg &a) {
    return a.kind == TemplateArg::None || (a.kind == TemplateArg::Pack && !a.count);
  };
  if (!alias.alias || std::none_of(args.begin(), args.end(), is_open))
    return;
  Deduction d(alias.alias->params);
  d.converts_values = true;
  for (size_t i = 0; i != args.size(); ++i)
    if (!is_open(args[i]) && !deduceList(d, alias.args().subspan(i, 1), {&args[i], 1}))
      return;
  if (const QualType type = classOfAlias(d, alias); type && type->isRecord())
    for (size_t i = 0; i != args.size(); ++i)
      if (is_open(args[i]))
        args[i] = type->record->instance->args[i];
}

// The function of the template with the type.
Function *Parser::deduceFromType(Template &tmpl, std::span<const TemplateArg> explicit_args, QualType type) {
  if (tmpl.template_kind != Template::Function || !type->isFunction())
    return nullptr;
  const QualType own = tmpl.function->type;
  Deduction d(tmpl.params);
  d.is_specialization = true;
  const bool has_result = !containsAuto(own.element()) && !containsAuto(type.element());
  if (own->is_variadic != type->is_variadic || !addExplicitArgs(d, explicit_args))
    return nullptr;
  // With all arguments given nothing is deduced: "const T &" with "const int" for T is "const int &".
  const bool is_complete = explicit_args.size() >= tmpl.params.size() && !tmpl.params.back().is_pack;
  if (!is_complete &&
      (!deduceTypes(d, own->params, type->params) || (has_result && !deduceType(d, own.element(), type.element()))))
    return nullptr;
  Function *f = finishDeduction(d, tmpl);
  if (!f || failed())
    return nullptr;
  if (!has_result && !containsAuto(type.element()))
    deduceResult(*f);
  if (failed() || f->type->params.size() != type->params.size() ||
      !std::equal(type->params.begin(), type->params.end(), f->type->params.begin(),
                  [](QualType a, QualType b) { return a->canonical == b->canonical; }) ||
      (!containsAuto(type.element()) && !isSame(f->type.element(), type.element())) ||
      (f->parent && !f->is_static_member &&
       (f->type->method_quals != type->method_quals || f->type->ref_qualifier != type->ref_qualifier)))
    return nullptr;
  return f;
}

// The conversion function of the template that gives `to`.
Function *Parser::deduceConversion(Template &tmpl, QualType to) {
  QualType p = tmpl.function->type.element();
  const bool keeps_quals = p->isReference() && to->isReference();
  p = p->isReference() ? p.element() : p, to = to->isReference() ? to.element() : to;
  if (!keeps_quals)
    p = p.unqualified(), to = to.unqualified();
  Deduction d(tmpl.params);
  d.is_conversion = true;
  if (to->isVoid() || !deduceType(d, p, to, false))
    return nullptr;
  Function *f = finishDeduction(d, tmpl);
  // Nothing says what the parameters are if the type is behind a dependent name: they may be others.
  if (!f || p->kind == TypeKind::TemplateParam || containsAuto(f->type.element()))
    return f;
  QualType result = f->type.element();
  result = result->isReference() ? result.element() : result.unqualified();
  auto without_noexcept = [&](QualType t) {
    if (t->isFunction())
      return types.withoutNoexcept(t);
    if (!(t->isPointer() || t->isMemberPointer()) || !t.element()->isFunction())
      return t;
    const QualType f = types.withoutNoexcept(t.element());
    return t->isPointer() ? types.pointerTo(f) : types.memberPointerTo(f, t->params[0]);
  };
  return isSimilar(result, to) || isSimilar(without_noexcept(result), without_noexcept(to)) || isBaseOf(to, result)
             ? f
             : nullptr;
}

// The function if the arguments, with the default ones, are all.
Function *Parser::specialize(Template &tmpl, std::span<const TemplateArg> args) {
  Deduction d(tmpl.params);
  return addExplicitArgs(d, args) ? finishDeduction(d, tmpl) : nullptr;
}

//===----------------------------------------------------------------------===//
// Which template is more specialized
//===----------------------------------------------------------------------===//

// Whether `b` takes all the arguments that `a` does. `num_args`: of the call.
bool Parser::isMoreSpecialized(const Template &a, const Template &b, bool is_reversed, size_t num_args) {
  auto types_of = [&](const Template &x, const Template &other) {
    const Function &f = *x.function, &g = *other.function;
    std::vector<QualType> list;
    if (f.function_kind == FunctionKind::Conversion) {
      list.push_back(f.type.element());
      return list;
    }
    auto has_object = [](const Function &h) {
      return h.parent && !h.is_static_member && h.function_kind != FunctionKind::Constructor;
    };
    // The object of a member function has no part in the comparison with a static one.
    if (has_object(f) && !has_object(g) && !g.parent)
      list.push_back(types.referenceTo(objectOf(f), f.type->ref_qualifier == 2));
    // Parameters that have no argument in the call do not count.
    for (size_t i = 0; i != f.type->params.size(); ++i)
      if (i < num_args || f.type->params[i]->kind == TypeKind::PackExpansion)
        list.push_back(f.type->params[i]);
    return list;
  };
  std::vector<QualType> from = types_of(a, b), to = types_of(b, a);
  if (is_reversed && from.size() == 2)
    std::swap(from[0], from[1]);
  auto value_of = [](QualType t) { return (t->isReference() ? t.element() : t).unqualified(); };
  // Whether the parameters `p` take arguments of the types `x`.
  auto fits = [&](const Template &tmpl, const std::vector<QualType> &p, const std::vector<QualType> &x) {
    Deduction d(tmpl.params);
    for (size_t i = 0; i != p.size(); ++i) {
      if (p[i]->kind == TypeKind::PackExpansion) {
        if (i + 1 != p.size())
          return true;
        const size_t count = x.size() - std::min(i, x.size());
        return deduceExpansion(d, TemplateArg::ofType(p[i]), count, [&](size_t k) {
          const QualType own = x[i + k]->kind == TypeKind::PackExpansion ? x[i + k].element() : x[i + k];
          return deduceType(d, value_of(p[i].element()), value_of(own));
        });
      }
      if (i >= x.size())
        return true;
      if (x[i]->kind == TypeKind::PackExpansion || !deduceType(d, value_of(p[i]), value_of(x[i])))
        return false;
    }
    return x.size() <= p.size() || x[p.size()]->kind != TypeKind::PackExpansion;
  };
  if (!fits(b, to, from))
    return false;
  if (!fits(a, from, to))
    return true;
  // T & is more special than T &&, and const T & than T &.
  bool is_worse = false;
  for (size_t i = 0; i != std::min(from.size(), to.size()); ++i) {
    const bool are_packs = from[i]->kind == TypeKind::PackExpansion && to[i]->kind == TypeKind::PackExpansion;
    const QualType x = are_packs ? from[i].element() : from[i], y = are_packs ? to[i].element() : to[i];
    if (!x->isReference() || !y->isReference())
      continue;
    if (x->kind != y->kind)
      is_worse |= y->isLValueReference();
    else
      is_worse |= y.element().quals() & ~x.element().quals();
  }
  return !is_worse;
}
