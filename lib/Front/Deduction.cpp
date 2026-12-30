//===- Deduction.cpp - Template arguments that nobody wrote ---------------===//
#include "Front/Deduction.h"
#include "Front/Walk.h"

namespace lamvil::front {
//===----------------------------------------------------------------------===//
// Patterns
//===----------------------------------------------------------------------===//

static void findParamPacks(QualType t, std::vector<unsigned> &out) {
  if (!t->is_dependent || t->kind == TypeKind::PackExpansion || t->kind == TypeKind::DependentName)
    return;
  if (t->kind == TypeKind::TemplateParam && t->is_variadic)
    out.push_back(uint32_t(t->count));
  if (t.element())
    findParamPacks(t.element(), out);
  for (QualType p : t->params)
    findParamPacks(p, out);
}

// The numbers of the packs that an expansion goes through.
static void findParamPacks(const TemplateArg &a, TemplateParams params, std::vector<unsigned> &out) {
  if (a.kind == TemplateArg::Type) {
    findParamPacks(a.type->kind == TypeKind::PackExpansion ? a.type.element() : a.type, out);
  } else if (a.kind == TemplateArg::Tokens) {
    if (a.param && a.param <= params.size() && params[a.param - 1].is_pack) {
      out.push_back(a.param - 1);
      // Types... in Types... values.
      if (const QualType type = params[a.param - 1].type)
        findParamPacks(type->kind == TypeKind::PackExpansion ? type.element() : type, out);
    }
  } else if (a.kind == TemplateArg::Template && a.value) {
    const auto index = static_cast<const Template *>(a.decl)->index;
    if (index < params.size() && params[index].is_pack)
      out.push_back(index);
  }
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
bool Deducer::hasDeducible(QualType t, bool is_in_expansion) const {
  if (!t->is_dependent || t->kind == TypeKind::DependentName)
    return false;
  auto is_given = [&](uint64_t index) {
    return index < params.size() &&
           (params[index].is_pack ? !is_in_expansion && element >= 0 && size_t(element) < slots[index].num_explicit
                                  : slots[index].num_explicit != 0);
  };
  if (t->kind == TypeKind::TemplateParam)
    return !is_given(t->count);
  // F<int> for a parameter F.
  if (const auto *tmpl = t->kind == TypeKind::TemplateId ? static_cast<const Template *>(t->decl) : nullptr;
      tmpl && tmpl->template_kind == Template::Param && !(tmpl->index >> 32) && !is_given(tmpl->index))
    return true;
  if (t.element() && hasDeducible(t.element(), is_in_expansion))
    return true;
  if (std::any_of(t->params.begin(), t->params.end(), [&](QualType p) { return hasDeducible(p, is_in_expansion); }))
    return true;
  std::vector<TemplateArg> storage;
  const std::span<const TemplateArg> args = flattened(t->args, storage);
  return std::any_of(args.begin(), args.end(), [&](const TemplateArg &a) {
    if (a.kind == TemplateArg::Type)
      return hasDeducible(a.type, is_in_expansion || a.is_expansion);
    if (a.kind == TemplateArg::Tokens)
      return a.param && (a.is_expansion || !is_given(a.param - 1));
    const auto *of = a.kind == TemplateArg::Template && a.value ? static_cast<const Template *>(a.decl) : nullptr;
    return of && !of->dependent && !is_given(of->index);
  });
}

// Whether the type has the parameter somewhere, also where nothing is deduced from it.
static bool mentions(QualType t, unsigned index) {
  if (!t->is_dependent)
    return false;
  if (t->kind == TypeKind::TemplateParam)
    return t->count == index;
  std::vector<TemplateArg> storage;
  return (t.element() && mentions(t.element(), index)) ||
         std::ranges::any_of(t->params, [&](QualType p) { return mentions(p, index); }) ||
         std::ranges::any_of(flattened(t->args, storage), [&](const TemplateArg &a) {
           return a.kind == TemplateArg::Type ? mentions(a.type, index)
                                              : a.kind == TemplateArg::Tokens && a.param == index + 1;
         });
}

//===----------------------------------------------------------------------===//
// Types
//===----------------------------------------------------------------------===//

// The parameter is `a`. Returns false if it is something else already.
bool Deducer::set(unsigned index, const TemplateArg &a) {
  if (index >= params.size())
    return false;
  TemplateArg *slot = &slots[index].arg;
  if (params[index].is_pack) {
    if (element < 0)
      return false;
    std::vector<TemplateArg> &pack = slots[index].pack;
    if (pack.size() <= size_t(element))
      pack.resize(element + 1);
    slot = &pack[element];
  }
  if (slot->kind == TemplateArg::None || std::exchange(slots[index].is_from_bound, false)) {
    *slot = a;
    slot->is_expansion = false;
    return true;
  }
  if (slot->kind == TemplateArg::Integer && a.kind == TemplateArg::Integer)
    return slot->value == a.value;
  return *slot == a;
}

bool Deducer::matchExpansion(const TemplateArg &pattern, size_t count, const std::function<bool(size_t)> &fn) {
  std::vector<unsigned> packs;
  findParamPacks(pattern, params, packs);
  if (pattern.kind == TemplateArg::Type) {
    // The packs in arguments of templates, and in bounds.
    auto visit = [&](auto &self, QualType t) -> void {
      if (!t->is_dependent || t->kind == TypeKind::PackExpansion || t->kind == TypeKind::DependentName)
        return;
      if (t.element())
        self(self, t.element());
      for (QualType p : t->params)
        self(self, p);
      std::vector<TemplateArg> flat;
      for (const TemplateArg &a : flattened(t->args, flat)) {
        if (a.is_expansion)
          continue;
        findParamPacks(a, params, packs);
        if (a.kind == TemplateArg::Type)
          self(self, a.type);
      }
    };
    visit(visit, pattern.type->kind == TypeKind::PackExpansion ? pattern.type.element() : pattern.type);
  }
  std::erase_if(packs, [&](unsigned i) { return i >= params.size(); });
  for (unsigned i : packs)
    if ((slots[i].is_pack_known && slots[i].pack.size() != count) || slots[i].num_explicit > count)
      return false;
  const int64_t outer = element;
  bool is_valid = true;
  for (size_t i = 0; i != count && is_valid; ++i) {
    element = i;
    is_valid = fn(i);
  }
  element = outer;
  for (unsigned i : packs) {
    slots[i].is_pack_known = true;
    slots[i].pack.resize(count);
  }
  return is_valid;
}

// [temp.deduct.type]/19: a value that another template has as argument also has the type that the parameter says.
bool Deducer::hasTypeOfParam(unsigned index, const TemplateArg &a) const {
  if (index >= params.size() || a.kind != TemplateArg::Integer || slots[index].num_explicit || converts_values)
    return true;
  QualType type = params[index].type;
  if (type && type->kind == TypeKind::TemplateParam && type->count < slots.size() && slots[type->count].num_explicit &&
      !params[type->count].is_pack)
    type = slots[type->count].arg.type;
  return !type || type->is_dependent || u->init.containsAuto(type) || !type->isInteger() ||
         u->overloading.isSame(type.unqualified(), a.type.unqualified());
}

// [temp.deduct.type]/13: the type of a value says what the type of its parameter depends on.
bool Deducer::matchTypeOfValue(unsigned index, const TemplateArg &a) {
  if (index >= params.size())
    return false;
  const TemplateParam &p = params[index];
  if (!p.type || !a.type || slots[index].num_explicit > size_t(p.is_pack ? element : 0))
    return true;
  QualType type = p.type->kind == TypeKind::PackExpansion ? p.type.element() : p.type;
  // "auto" is more general than a type, but not than any type T.
  if (a.kind == TemplateArg::Tokens && (!is_ordering || p.is_pack))
    return true;
  if (u->init.containsAuto(type)) {
    type = u->init.typeOfParameter(type, a.type);
    if (!type || !type->is_dependent)
      return bool(type);
  } else if (a.kind == TemplateArg::Tokens && u->init.containsAuto(a.type)) {
    return type->kind == TypeKind::TemplateParam && a.type->kind == TypeKind::Auto &&
           set(type->count, TemplateArg::ofType(a.type));
  }
  // For the name of a class template convertArgument looks whether the class is one of it.
  if (Initialization::isDeducedClass(type))
    return true;
  // Before C++17 the type of a value deduces nothing.
  return !type->is_dependent || !u->since(LangOptions::CXX17) || match(type.unqualified(), a.type.unqualified());
}

bool Deducer::matchArg(const TemplateArg &p, const TemplateArg &a) {
  auto type_of = [](const TemplateArg &x) {
    return x.type->kind == TypeKind::PackExpansion ? x.type.element() : x.type;
  };
  switch (p.kind) {
  case TemplateArg::Type:
    return a.kind == TemplateArg::Type && match(type_of(p), type_of(a));
  case TemplateArg::Template:
    if (a.kind != TemplateArg::Template)
      return false;
    // T::template U is not deduced.
    if (static_cast<const Template *>(p.decl)->dependent && !is_ordering)
      return true;
    return p.value ? set(static_cast<const Template *>(p.decl)->index, a) : a.decl == p.decl;
  case TemplateArg::Tokens:
    if (!p.param)
      return true;
    return (a.kind == TemplateArg::Integer || a.kind == TemplateArg::Address || a.kind == TemplateArg::Object ||
            a.kind == TemplateArg::Tokens) &&
           hasTypeOfParam(p.param - 1, a) && set(p.param - 1, a) && matchTypeOfValue(p.param - 1, a);
  default:
    return p == a;
  }
}

bool Deducer::matchBound(const TemplateArg &p, const TemplateArg &a) {
  // The type of a bound says nothing about a parameter that something else gives.
  Slot *of_type = nullptr;
  if (p.kind == TemplateArg::Tokens && p.param && p.param <= params.size() && a.kind == TemplateArg::Integer)
    if (QualType type = params[p.param - 1].type) {
      type = type->kind == TypeKind::PackExpansion ? type.element() : type;
      if (type->kind == TypeKind::TemplateParam && type->count < slots.size())
        of_type = &slots[type->count];
    }
  if (of_type && (of_type->arg.kind != TemplateArg::None || (element >= 0 && of_type->pack.size() > size_t(element) &&
                                                             of_type->pack[element].kind != TemplateArg::None)))
    return set(p.param - 1, a);
  const bool outer = std::exchange(converts_values, true);
  const bool result = matchArg(p, a);
  converts_values = outer;
  if (of_type)
    of_type->is_from_bound = of_type->arg.kind != TemplateArg::None;
  return result;
}

bool Deducer::matchList(std::span<const TemplateArg> pattern, std::span<const TemplateArg> args, const Template *of) {
  // template <class T, T v = 0> struct A; The value in A<T> has its type only when T is known.
  auto is_same_value = [&](size_t i, const TemplateArg &p, const TemplateArg &a) {
    const QualType type = of && i < of->params.size() ? of->params[i].type : QualType();
    if (!type || !type->is_dependent || of->params[i].is_pack || u->init.containsAuto(type) ||
        p.kind != TemplateArg::Integer)
      return false;
    // The type can be a reference, too.
    has_dropped_args |= a.kind == TemplateArg::Address;
    return a.kind == TemplateArg::Address || (a.kind == TemplateArg::Integer && p.value == a.value);
  };
  std::vector<TemplateArg> own, other;
  const std::span<const TemplateArg> p = flattened(pattern, own), a = flattened(args, other);
  // An expansion that is not the last one: nothing is deduced.
  for (size_t i = 0; i + 1 < p.size(); ++i)
    if (p[i].is_expansion)
      return true;
  size_t num_done = 0;
  for (const TemplateArg &x : p) {
    if (x.is_expansion)
      return matchExpansion(x, a.size() - num_done, [&](size_t i) { return matchArg(x, a[num_done + i]); });
    if (num_done == a.size() || a[num_done].is_expansion ||
        !(is_same_value(num_done, x, a[num_done]) || matchArg(x, a[num_done])))
      return false;
    ++num_done;
  }
  return num_done == a.size();
}

// The parameters of functions.
bool Deducer::matchTypes(std::span<const QualType> p, std::span<const QualType> a) {
  size_t num_done = 0;
  // The parameter T && of a specialization can be an lvalue reference.
  auto match_one = [&](QualType x, QualType y) {
    if (is_specialization && x->kind == TypeKind::RValueReference && y->isLValueReference() &&
        x.element()->kind == TypeKind::TemplateParam && !x.element().quals())
      x = x.element();
    return match(x, y);
  };
  for (size_t i = 0; i != p.size(); ++i) {
    if (p[i]->kind == TypeKind::PackExpansion) {
      if (i + 1 != p.size())
        return true;
      return matchExpansion(TemplateArg::ofType(p[i]), a.size() - num_done, [&](size_t k) {
        const QualType x = a[num_done + k];
        return match_one(p[i].element(), x->kind == TypeKind::PackExpansion ? x.element() : x);
      });
    }
    if (num_done == a.size() || a[num_done]->kind == TypeKind::PackExpansion || !match_one(p[i], a[num_done]))
      return false;
    ++num_done;
  }
  return num_done == a.size();
}

bool Deducer::match(QualType p, QualType a, bool is_exact) {
  TypeTable &types = u->types;
  p = {p.raw()->canonical, p.quals()}, a = {a.raw()->canonical, a.quals()};
  // void_t<...> is void, but it has something to check.
  const bool is_checked = is_ordering && a->kind == TypeKind::TemplateId &&
                          static_cast<const Template *>(a->decl)->template_kind == Template::Alias;
  // No conversion changes a function type but for its exception specification.
  if (!p->is_dependent && !is_exact && p->isFunction() && a->isFunction() && !u->init.containsAuto(a.element()))
    return u->overloading.isSame(p, a) || (is_conversion ? u->overloading.isSame(types.withoutNoexcept(p), a)
                                                         : u->overloading.isSame(p, types.withoutNoexcept(a)));
  if (!p->is_dependent)
    return !is_exact || u->overloading.isSame(p, a) || (is_checked && p->isVoid());
  if (a->kind == TypeKind::Overload || a->kind == TypeKind::BracedList || a->kind == TypeKind::Dependent)
    return false;
  if (p->kind == TypeKind::TemplateParam) {
    const unsigned quals = a.quals() | (a->isArray() ? elementOf(a).quals() : 0);
    if (is_exact && (p.quals() & ~quals))
      return false;
    // That of a template around, which stands for itself.
    if (p->count >> 32)
      return a->kind == TypeKind::TemplateParam && a->count == p->count;
    const QualType type =
        a->isFunction() || a->isReference() ? a : types.qualified(types.unqualified(a), quals & ~p.quals());
    return set(p->count, TemplateArg::ofType(type));
  }
  const bool may_be_deduced = p->kind == TypeKind::TemplateId
                                  ? !static_cast<const Template *>(p->decl)->dependent &&
                                        static_cast<const Template *>(p->decl)->template_kind != Template::Alias
                                  : p->kind != TypeKind::DependentName && p->kind != TypeKind::DependentTokens &&
                                        p->kind != TypeKind::Dependent;
  if (is_exact && p.quals() != a.quals() && !p->isArray() && may_be_deduced)
    return false;
  auto match_count = [&] {
    if (p->args.empty())
      return a->args.empty() && p->count == a->count;
    return matchBound(p->args[0], a->args.empty() ? TemplateArg::ofInteger(types.sizeType(), a->count) : a->args[0]);
  };
  switch (p->kind) {
  case TypeKind::Pointer:
    // No function is const.
    return a->isPointer() && !(p.element().quals() && a.element()->isFunction()) &&
           match(p.element(), a.element(), is_exact);
  case TypeKind::LValueReference:
  case TypeKind::RValueReference:
    return a->kind == p->kind && match(p.element(), a.element());
  case TypeKind::MemberPointer:
    return a->isMemberPointer() && match(p->params[0], a->params[0]) && match(p.element(), a.element(), is_exact);
  case TypeKind::Array:
    return a->isArray() && p->is_unbounded == a->is_unbounded &&
           match(p.element().with(p.quals()), a.element().with(a.quals()), is_exact) && match_count();
  case TypeKind::Function: {
    if (!a->isFunction() || p->is_variadic != a->is_variadic || p->method_quals != a->method_quals ||
        p->ref_qualifier != a->ref_qualifier)
      return false;
    if (!p->args.empty()) {
      if (!matchBound(p->args[0],
                      a->args.empty() ? TemplateArg::ofInteger(types.get(TypeKind::Bool), a.isNoexcept()) : a->args[0]))
        return false;
    } else if (!types.has_noexcept_types) {
      // They are the same type.
    } else if (is_exact        ? p.isNoexcept() != a.isNoexcept() || !a->args.empty()
               : is_conversion ? !p.isNoexcept() && a.isNoexcept()
                               : p.isNoexcept() && !a.isNoexcept()) {
      return false;
    }
    return match(p.element(), a.element()) && matchTypes(p->params, a->params);
  }
  case TypeKind::Vector:
    // The argument of vector_size is in bytes. As in clang, it only gives a value to a parameter, which then has to
    // fit.
    return a->isVector() && a->is_ext == p->is_ext &&
           ((!p->is_ext && !p->args.empty() && !p->args[0].isDependent()) || match_count()) &&
           match(p.element(), a.element());
  case TypeKind::Complex:
    return a->isComplex() && match(p.element(), a.element());
  case TypeKind::Atomic:
    return a->kind == TypeKind::Atomic && match(p.element(), a.element());
  case TypeKind::TemplateId: {
    const auto &tmpl = static_cast<const Template &>(*p->decl);
    if (tmpl.template_kind == Template::Alias || tmpl.dependent)
      return !is_ordering || is_checked;
    const Decl *from = nullptr;
    std::span<const TemplateArg> args;
    if (a->isRecord() && a->record->instance && a->record->instance->from)
      from = a->record->instance->from, args = a->record->instance->args;
    else if (a->kind == TypeKind::TemplateId)
      from = a->decl, args = a->args;
    if (!from)
      return false;
    if (tmpl.template_kind != Template::Param)
      return from == p->decl && matchList(p->args, args, &tmpl);
    Tmpl &other = u->templates.templateOf(*from);
    TemplateArg t = TemplateArg::ofTemplate(from);
    t.value = other.template_kind == Template::Param;
    if (tmpl.index >> 32 ? from != p->decl : !set(tmpl.index, t))
      return false;
    // Default arguments of the template that are not in the pattern do not matter.
    std::vector<TemplateArg> own_storage, other_storage;
    const std::span<const TemplateArg> own = flattened(p->args, own_storage);
    std::span<const TemplateArg> given = flattened(args, other_storage);
    if (!own.empty() && !own.back().is_expansion && given.size() > own.size() &&
        (is_ordering ||
         (a->isRecord() && other.params.size() == given.size() && u->templates.hasDefault(other, own.size()))))
      given = given.first(own.size()), has_dropped_args = true;
    return matchList(own, given);
  }
  default:
    // The rest does not take part.
    return true;
  }
}

//===----------------------------------------------------------------------===//
// Calls
//===----------------------------------------------------------------------===//

bool Deducer::addExplicitArgs(std::span<const TemplateArg> args) {
  size_t index = 0;
  for (TemplateArg a : args) {
    while (index != params.size() && params[index].is_fixed &&
           slots[index].pack.size() == params[index].elements.size())
      ++index;
    if (index == params.size())
      return false;
    const TemplateParam &own = params[index];
    const TemplateParam &p = own.is_fixed ? own.elements[slots[index].pack.size()] : own;
    // One whose type depends on others is converted with all of them.
    const bool is_known = p.kind != TemplateParam::Value || !p.type->is_dependent;
    if (is_known && !u->templates.convertArgument(*cx, p, p.type, a))
      return false;
    if (own.is_pack) {
      slots[index].pack.push_back(a);
      ++slots[index].num_explicit;
    } else {
      slots[index].arg = a;
      slots[index++].num_explicit = 1;
    }
  }
  return true;
}

// A class can be the argument for a parameter that is one of its bases.
bool Deducer::matchBases(QualType p, const Record &r) {
  if (!u->decls.complete(static_cast<Class &>(const_cast<Record &>(r))))
    return false;
  // Null if a base can be an instance of any template.
  const auto *tmpl = static_cast<const Template *>(p->decl);
  if (tmpl->template_kind != Template::Class || tmpl->dependent)
    tmpl = nullptr;
  std::vector<const Record *> seen;
  SmallVector<const Record *> matches;
  auto visit = [&](auto &self, const Record &x) -> void {
    for (const BaseClass &b : x.bases) {
      if (std::find(seen.begin(), seen.end(), b.record) != seen.end())
        continue;
      seen.push_back(b.record);
      if (!tmpl || (b.record->instance && b.record->instance->from == tmpl))
        if (Deducer own = *this; own.match(p, b.record->type)) {
          matches.push_back(b.record);
          continue;
        }
      self(self, *b.record);
    }
  };
  visit(visit, r);
  // One that is a base of another one does not count.
  erase_if(matches, [&](const Record *x) {
    return std::ranges::any_of(matches, [&](const Record *y) { return x != y && isDerivedFrom(*y, *x); });
  });
  return matches.size() == 1 && match(p, matches[0]->type);
}

// The parameter type `p` gets the argument `e`.
bool Deducer::matchOperand(QualType p, NodeId e) {
  TypeTable &types = u->types;
  // Without anything to find, the argument may be converted.
  if (!hasDeducible(p))
    return true;
  const Node n = cx->node(e);
  const bool is_reference = p->isReference();
  // T && of a parameter of the function template itself: also the type of an lvalue.
  const bool is_forwarding = p->kind == TypeKind::RValueReference && p.element()->kind == TypeKind::TemplateParam &&
                             !p.element().quals() && p.element()->count >= num_class_params;
  const QualType target = is_reference ? p.element() : p.unqualified();
  if (n.is(NodeKind::BracedList)) {
    const SmallVector<NodeId> items = u->init.listOf(*cx, e);
    auto match_all = [&](QualType type) {
      return std::all_of(items.begin(), items.end(), [&](NodeId item) { return matchOperand(type, item); });
    };
    if (u->init.isDependentInitializerList(target))
      return match_all(target->args[0].type);
    // {} says nothing about the bound.
    if (is_reference && target->isArray() && !items.empty()) {
      // A parameter that is an array would be a pointer.
      if (!match_all(target.element()->isArray() ? types.referenceTo(target.element(), true)
                                                 : target.element().unqualified()))
        return false;
      return target->args.empty() ||
             matchBound(target->args[0], TemplateArg::ofInteger(types.sizeType(), items.size()));
    }
    return true;
  }
  auto match_from = [&](Deducer &x, QualType a, bool is_lvalue) {
    if (is_reference)
      return x.match(target, is_forwarding && is_lvalue ? types.referenceTo(a, false) : a, false);
    if (a->isArray())
      a = types.pointerTo(types.qualified(a.element(), a.quals()));
    else if (a->isFunction())
      a = types.pointerTo(a);
    return x.match(target, a.unqualified(), false);
  };
  if (n.is(NodeKind::OverloadSet)) {
    const bool is_address = n.extra & AddressTaken;
    auto type_of = [&](const Function &f) {
      if (f.parent && !f.is_static_member)
        return types.memberPointerTo(u->decls.typeOf(f), f.parent->type);
      return is_address ? types.pointerTo(u->decls.typeOf(f)) : u->decls.typeOf(f);
    };
    const Overloads &o = u->overloading.overloadsOf(*cx, e);
    const bool takes_function =
        (target->isPointer() || target->isMemberPointer() ? target.element() : target)->isFunction();
    if (Function *f = o.has_args && takes_function ? nullptr : u->overloading.onlyFunction(*cx, e))
      return u->decls.result(static_cast<Fn &>(*f), *cx, n.loc) && match_from(*this, type_of(*f), !is_address);
    // One of them may fit.
    SmallVector<Decl *> decls;
    u->overloading.collectOverloads(o.decls, decls);
    std::optional<Deducer> best;
    // f<int> may lack arguments.
    bool is_open = false;
    for (Decl *d : decls) {
      const bool is_template = d->kind == DeclKind::Template;
      if (is_template && !o.has_args)
        return true;
      if (is_template != o.has_args)
        continue;
      Fn *f = is_template ? u->deduction.specialize(*cx, u->templates.templateOf(*d), o.args) : static_cast<Fn *>(d);
      is_open |= !f;
      Deducer own = *this;
      if (!f || !u->decls.typed(*f) || (is_template && !u->deduction.satisfiesConstraints(*f)) ||
          !u->decls.result(*f, *cx, n.loc) || !match_from(own, type_of(*f), !is_address))
        continue;
      if (best)
        return true;
      best = std::move(own);
    }
    if (best)
      *this = std::move(*best);
    return best || is_open;
  }
  if (n.type->isVoid())
    return false;
  // A base of the class, or a pointer to one, may match as well.
  QualType from = n.type, to = target;
  if (from->isPointer() && to->isPointer())
    from = from.element(), to = to.element();
  std::optional<Deducer> before;
  if (from->isRecord() && to->kind == TypeKind::TemplateId)
    before = *this;
  if (match_from(*this, n.type, n.isLValue() && !n.isXValue()))
    return true;
  if (!before)
    return false;
  *this = std::move(*before);
  return matchBases(to.unqualified(), *from->record);
}

bool Deducer::matchCall(const Function &f, std::span<const NodeId> args) {
  const std::span<const QualType> types = f.type.raw()->params;
  const bool has_pack =
      std::any_of(types.begin(), types.end(), [](QualType p) { return p->kind == TypeKind::PackExpansion; });
  if (args.size() < f.num_required || (args.size() > types.size() && !has_pack && !f.type->is_variadic))
    return false;
  size_t num_done = 0;
  for (size_t i = 0; i != types.size(); ++i) {
    const QualType p = types[i];
    if (p->kind != TypeKind::PackExpansion) {
      if (num_done < args.size() && !matchOperand(p, args[num_done++]))
        return false;
      continue;
    }
    if (i + 1 != types.size()) {
      // Such a pack only has the elements that are written.
      std::vector<unsigned> packs;
      findParamPacks(p.element(), packs);
      num_done += packs.empty() || packs[0] >= slots.size() ? 0 : slots[packs[0]].num_explicit;
      continue;
    }
    if (!matchExpansion(TemplateArg::ofType(p), args.size() - std::min(num_done, args.size()),
                        [&](size_t k) { return matchOperand(p.element(), args[num_done + k]); }))
      return false;
  }
  return true;
}

bool Deducer::isComplete(size_t param) const {
  return std::none_of(slots[param].pack.begin(), slots[param].pack.end(),
                      [](const TemplateArg &a) { return a.kind == TemplateArg::None; });
}

std::vector<TemplateArg> Deducer::found(size_t first, size_t count) const {
  std::vector<TemplateArg> args;
  for (size_t i = first; i != first + count; ++i)
    args.push_back(params[i].is_pack ? u->templates.packOf(slots[i].pack) : slots[i].arg);
  return args;
}

// The function with what was deduced and the default arguments, or null.
static Fn *finish(Unit &u, const Cx &cx, const Deducer &d, Tmpl &t) {
  for (size_t i = 0; i != d.params.size(); ++i)
    if (!d.isComplete(i) ||
        (!d.params[i].is_pack && d.slots[i].arg.kind == TemplateArg::None && !u.templates.hasDefault(t, i)))
      return nullptr;
  Errors quiet(u);
  Cx own = cx;
  own.errors = &quiet;
  std::vector<TemplateArg> all;
  return u.templates.complete(own, t, d.found(0, d.params.size()), all, t.loc)
             ? u.templates.functionOf(own, t, all, t.loc)
             : nullptr;
}

// It is not known while the signature is read, which can name the template.
static bool hasSignature(Unit &u, Tmpl &t) {
  return t.template_kind == Template::Function && u.decls.typed(t) && t.function;
}

bool Deductions::fitsPlainParams(const Cx &cx, const Function &f, std::span<const NodeId> args) {
  const std::span<const QualType> types = f.type.raw()->params;
  // A conversion of a class may look for these constructors again.
  auto may_ask = [&](size_t i) {
    return f.function_kind != FunctionKind::Constructor || (types[i]->isScalar() && cx.typeOf(args[i])->isScalar());
  };
  Attempt attempt(cx);
  for (size_t i = 0; i != std::min(args.size(), types.size()) && types[i]->kind != TypeKind::PackExpansion; ++i)
    if (!types[i]->is_dependent && may_ask(i) && types[i]->canonical != cx.typeOf(args[i])->canonical &&
        !u.overloading.conversionTo(attempt.cx, args[i], types[i]))
      return false;
  return true;
}

Fn *Deductions::call(const Cx &cx, Tmpl &t, std::span<const TemplateArg> explicit_args, NodeId object,
                     std::span<const NodeId> args) {
  if (!hasSignature(u, t))
    return nullptr;
  SmallVector<NodeId> all;
  if (object != NodeId::None && t.function->hasExplicitObject()) {
    all.push_back(object);
    all.insert(all.end(), args.begin(), args.end());
    args = all;
  }
  Deducer d(u, cx, t.params);
  if (!d.addExplicitArgs(explicit_args) || !d.matchCall(*t.function, args))
    return nullptr;
  if (!fitsPlainParams(cx, *t.function, args))
    return nullptr;
  return finish(u, cx, d, t);
}

Fn *Deductions::specialize(const Cx &cx, Tmpl &t, std::span<const TemplateArg> args) {
  if (!hasSignature(u, t))
    return nullptr;
  Deducer d(u, cx, t.params);
  return d.addExplicitArgs(args) ? finish(u, cx, d, t) : nullptr;
}

// The function of the template with the type.
Fn *Deductions::fromType(const Cx &cx, Tmpl &t, std::span<const TemplateArg> explicit_args, QualType type) {
  if (!type->isFunction() || !hasSignature(u, t))
    return nullptr;
  const QualType own = t.function->type;
  Deducer d(u, cx, t.params);
  d.is_specialization = true;
  const bool has_result = !u.init.containsAuto(own.element()) && !u.init.containsAuto(type.element());
  if (own->is_variadic != type->is_variadic || !d.addExplicitArgs(explicit_args))
    return nullptr;
  // With all arguments given nothing is deduced: "const T &" with "const int" for T is "const int &".
  const bool is_complete = explicit_args.size() >= t.params.size() && !(t.params.size() && t.params.back().is_pack);
  if (!is_complete &&
      (!d.matchTypes(own->params, type->params) || (has_result && !d.match(own.element(), type.element()))))
    return nullptr;
  Fn *f = finish(u, cx, d, t);
  const bool is_deduced = u.init.containsAuto(type.element());
  if (!f || !satisfiesConstraints(*f) || (!has_result && !is_deduced && !u.decls.result(*f, cx, f->loc)))
    return nullptr;
  if (!std::equal(type->params.begin(), type->params.end(), f->type->params.begin(), f->type->params.end(),
                  [](QualType a, QualType b) { return a->canonical == b->canonical; }) ||
      (!is_deduced && !u.overloading.isSame(f->type.element(), type.element())) ||
      (f->parent && !f->is_static_member &&
       (f->type->method_quals != type->method_quals || f->type->ref_qualifier != type->ref_qualifier)))
    return nullptr;
  return f;
}

// The conversion function of the template that gives `to`.
Fn *Deductions::conversion(const Cx &cx, Tmpl &t, NodeId object, QualType to) {
  if (!hasSignature(u, t))
    return nullptr;
  QualType p = t.function->type.element();
  const bool keeps_quals = p->isReference() && to->isReference(), decays = !to->isReference();
  auto referred = [&](QualType x) {
    x = x->isReference() ? x.element() : x;
    return decays && x->isArray()      ? u.types.pointerTo(x.element())
           : decays && x->isFunction() ? u.types.pointerTo(x)
                                       : x;
  };
  p = referred(p), to = to->isReference() ? to.element() : to;
  if (!keeps_quals)
    p = p.unqualified(), to = to.unqualified();
  Deducer d(u, cx, t.params);
  d.is_conversion = true;
  if (to->isVoid() || !d.match(p, to, false))
    return nullptr;
  d.is_conversion = false;
  if (object != NodeId::None && t.function->hasExplicitObject() &&
      !d.matchOperand(t.function->type.raw()->params[0], object))
    return nullptr;
  Fn *f = finish(u, cx, d, t);
  // Nothing says what the parameters are if the type is behind a dependent name: they may be others.
  if (!f || p->kind == TypeKind::TemplateParam || u.init.containsAuto(f->type.element()))
    return f;
  QualType result = f->type.element();
  result = result->isReference() ? referred(result) : result.unqualified();
  auto without_noexcept = [&](QualType x) {
    if (x->isFunction())
      return u.types.withoutNoexcept(x);
    if (!(x->isPointer() || x->isMemberPointer()) || !x.element()->isFunction())
      return x;
    const QualType g = u.types.withoutNoexcept(x.element());
    return x->isPointer() ? u.types.pointerTo(g) : u.types.memberPointerTo(g, x->params[0]);
  };
  return u.overloading.isSimilar(result, to) ||
                 u.overloading.isSimilar(without_noexcept(result), without_noexcept(to)) ||
                 u.overloading.isBaseOf(to, result)
             ? f
             : nullptr;
}

//===----------------------------------------------------------------------===//
// Partial specializations
//===----------------------------------------------------------------------===//

// Whether the arguments behind the name exist with `own` for its parameters, and are `args`.
static bool givesArguments(Unit &u, Tmpl &partial, std::span<const TemplateArg> own, std::span<const TemplateArg> args,
                           uint32_t depth, const Record *self = nullptr) {
  Errors quiet;
  Cx start, cx;
  start.errors = &quiet, start.instance_depth = depth;
  Tmpl &primary = u.templates.templateOf(*partial.primary);
  std::vector<TemplateArg> given, all;
  return u.templates.enter(start, partial, u.templates.bind(partial.env, Templates::depthOf(partial), own), cx) &&
         (cx.access_class = self ? self : cx.access_class, true) &&
         u.templates.argsOf(cx, partial.tree->args, given, &primary) &&
         u.templates.complete(cx, primary, given, all, partial.loc) &&
         std::equal(all.begin(), all.end(), args.begin(), args.end());
}

// `out`: the arguments of its own parameters.
bool Deductions::pattern(Tmpl &partial, std::span<const TemplateArg> args, std::vector<TemplateArg> &out,
                         uint32_t depth, const Record *self) {
  if (!u.decls.typed(partial) || partial.typed != State::Known)
    return false;
  Errors quiet;
  Cx cx;
  cx.errors = &quiet, cx.instance_depth = depth, cx.access_class = self;
  Deducer d(u, cx, partial.params);
  d.converts_values = true;
  if (!d.matchList(partial.pattern, args))
    return false;
  out = d.found(0, d.params.size());
  for (size_t i = 0; i != d.params.size(); ++i) {
    const TemplateParam &p = d.params[i];
    if (!d.isComplete(i) || out[i].kind == TemplateArg::None)
      return false;
    if (!p.is_pack && p.kind == TemplateParam::Value && !p.type->is_dependent &&
        !u.templates.convertArgument(cx, p, p.type, out[i]))
      return false;
  }
  if ((!partial.is_simple || d.has_dropped_args) && !givesArguments(u, partial, out, args, depth, self))
    return false;
  return (!partial.requires_token && !partial.has_constraint) || u.templates.satisfiesParams(cx, partial, out);
}

// Whether `b` fits everything that `a` does.
bool Deductions::isMoreSpecializedPattern(Tmpl &a, Tmpl &b) {
  Errors quiet;
  Cx cx;
  cx.errors = &quiet;
  Deducer d(u, cx, b.params), e(u, cx, a.params);
  d.converts_values = e.converts_values = true;
  d.is_ordering = e.is_ordering = true;
  if (!d.matchList(b.pattern, a.pattern))
    return false;
  if (!e.matchList(a.pattern, b.pattern))
    return true;
  // What nothing was deduced from can still differ.
  auto fits = [&](const Deducer &x, Tmpl &partial, const Tmpl &other) {
    for (size_t i = 0; i != x.params.size(); ++i)
      if (x.params[i].is_pack || x.slots[i].arg.kind == TemplateArg::None)
        return true;
    return givesArguments(u, partial, x.found(0, x.params.size()), other.pattern, 0);
  };
  if (!a.is_simple || !b.is_simple)
    if (const bool ab = fits(d, b, a), ba = fits(e, a, b); ab != ba)
      return ab;
  return compareTemplateConstraints(a, b) >= 0;
}

// Whether some arguments of the template do not fit the partial specialization, or it demands more of them.
bool Deductions::isMoreSpecializedThanPrimary(Tmpl &primary, Tmpl &partial) {
  if (!partial.is_simple)
    return true;
  // Values of another type, or templates with other parameters: nobody has looked at whether they fit.
  for (size_t i = 0; i != std::min(partial.params.size(), primary.params.size()); ++i)
    if (const TemplateParam &p = partial.params[i], &q = primary.params[i];
        (p.is_pack || p.kind == TemplateParam::Template) && q.kind == p.kind && !Templates::isSameParam(p, q))
      return true;
  // template <class... T, T... V>: the types of the values come from them.
  if (std::ranges::any_of(partial.params, [](const TemplateParam &p) {
        return p.is_pack && p.kind == TemplateParam::Value && p.type && p.type->is_dependent;
      }))
    return true;
  Errors quiet;
  Cx cx;
  cx.errors = &quiet;
  Deducer d(u, cx, partial.params);
  d.converts_values = d.is_ordering = true;
  const std::vector<TemplateArg> own = u.templates.ownArgs(primary);
  if (!d.matchList(partial.pattern, own))
    return true;
  for (size_t i = 0; i != d.params.size(); ++i)
    if (!d.params[i].is_pack && d.slots[i].arg.kind == TemplateArg::None)
      return true;
  return std::ranges::equal(partial.pattern, own) && compareTemplateConstraints(partial, primary) > 0;
}

namespace {
// Which parameters of a partial specialization its arguments give, as in clang.
struct DeducibleParams {
  TemplateParams params;
  // The parameters as arguments.
  std::span<const TemplateArg> own;
  bool has_types;
  std::vector<bool> found = std::vector<bool>(params.size());

  // Returns false if it is not known.
  bool find(QualType t) {
    if (!t->is_dependent || t->kind == TypeKind::DependentName || t->kind == TypeKind::DependentTokens)
      return true;
    if (t->kind == TypeKind::PackExpansion)
      return find(t.element());
    for (size_t i = 0; t->kind == TypeKind::TemplateParam && i != own.size(); ++i)
      if (own[i].kind == TemplateArg::Type && own[i].type->count == t->count)
        found[i] = true;
    if (t->kind == TypeKind::TemplateId) {
      const auto &of = *static_cast<const Template *>(t->decl);
      // The arguments of an alias only have to exist if its type does not show them.
      if (of.template_kind == Template::Alias)
        return !of.builtin && std::ranges::none_of(t->args, &TemplateArg::is_expansion);
      if (of.dependent)
        return true;
      markTemplate(of);
    }
    // void(T..., U): only U.
    for (size_t i = 0; i != t->params.size(); ++i)
      if (QualType p = t->params[i]; (p->kind != TypeKind::PackExpansion || i + 1 == t->params.size()) && !find(p))
        return false;
    return (!t.element() || find(t.element())) && find(t->args);
  }

  bool find(std::span<const TemplateArg> args) {
    std::vector<TemplateArg> storage;
    args = flattened(args, storage);
    if (!args.empty() && std::ranges::any_of(args.first(args.size() - 1), &TemplateArg::is_expansion))
      return true;
    return std::ranges::all_of(args, [&](const TemplateArg &a) {
      if (a.kind == TemplateArg::Type)
        return find(a.type);
      if (a.kind == TemplateArg::Template)
        markTemplate(*static_cast<const Template *>(a.decl));
      for (size_t i = 0; a.kind == TemplateArg::Tokens && a.param && i != own.size(); ++i)
        if (own[i].kind == TemplateArg::Tokens && own[i].text == a.text) {
          found[i] = true;
          // Since C++17 the type of the value counts, too.
          return !has_types || !params[i].type || find(params[i].type);
        }
      return true;
    });
  }

  void markTemplate(const Template &t) {
    for (size_t i = 0; i != own.size(); ++i)
      if (own[i].kind == TemplateArg::Template && own[i].decl == &t)
        found[i] = true;
  }
};
} // namespace

// Whether the type of `e` is only known when the list `own` has arguments, as far as its form shows that.
static bool hasOpenType(const ExprTree &e, DepthMask own) {
  switch (e.kind) {
  case ExprKind::Paren:
  case ExprKind::Unary:
    return hasOpenType(*e.a, own);
  case ExprKind::Binary:
    return hasOpenType(*e.a, own) || hasOpenType(*e.b, own);
  case ExprKind::Name:
    return e.mask & own && !e.name->symbol && e.name->scope();
  default:
    return false;
  }
}

// Values that are no names of parameters: the type of each is known, and so is that of the parameter.
bool Deductions::checkValues(Tmpl &primary, Tmpl &partial) {
  const TemplateTree &tree = *partial.tree;
  auto is_open = [&](size_t index) {
    const TemplateParam &p = primary.params[index];
    // The bound of an array can depend on another argument.
    QualType inner = p.type;
    while (inner && (inner->isPointer() || inner->isReference() || inner->isArray()))
      inner = inner.element();
    if (inner && !inner->is_dependent)
      return false;
    // An alias whose arguments only have to exist is no other type for others.
    if (p.kind != TemplateParam::Value || !p.type || !p.type->is_dependent || u.init.containsAuto(p.type) ||
        (p.type->kind == TypeKind::TemplateId &&
         static_cast<const Template *>(p.type->decl)->template_kind == Template::Alias))
      return false;
    if (p.is_pack || index >= partial.pattern.size() || partial.pattern[index].kind == TemplateArg::Tokens)
      return true;
    // The other arguments can say what it is: <int, 0> for <class T, T N>.
    Errors quiet(u);
    Cx cx;
    cx.errors = &quiet;
    const QualType known = u.templates.typeOfValueParam(cx, primary, index, partial.pattern);
    return !known || known->is_dependent;
  };
  auto fail = [&](SourceLoc loc, const TemplateParam &p) {
    // The names of parameters are not part of types.
    const Identifier *name = nullptr;
    for (size_t i = 0; p.type->kind == TypeKind::TemplateParam && i != primary.params.size(); ++i)
      if (const TemplateArg &a = primary.own->args[i]; a.kind == TemplateArg::Type && a.type->count == p.type->count)
        name = primary.params[i].name;
    u.loud.note(loc, "non-type template argument specializes a template parameter with dependent type '" +
                         (name ? std::string(name->name) : u.print(p.type)) + "'");
    return false;
  };
  const auto &params = primary.params;
  for (size_t i = 0; i != tree.args.size() && !params.empty(); ++i) {
    const ExprTree *e = tree.args[i].value;
    while (e && e->kind == ExprKind::Paren)
      e = e->a;
    const size_t index = std::min(i, params.size() - 1);
    if (e && !(e->kind == ExprKind::Name && e->name->symbol && e->name->symbol->kind == SymbolKind::ValueParam)) {
      const Token *const first = &u.tokens[tree.base + e->extent.first], *at = first;
      if (hasOpenType(*e, listAt(tree.params[0]->depth))) {
        while (at != &u.tokens[tree.base + e->extent.last] &&
               !(at->is(Tok::Identifier) && tree.params_scope->findKnown(at->ident)))
          ++at;
        u.loud.note(at->loc, "type of specialized non-type template argument depends on a template parameter of the "
                             "partial specialization");
        return false;
      }
      if (is_open(index))
        return fail(first->loc, params[index]);
    }
    if (tree.args[i].is_expansion)
      return true;
  }
  // Those from default arguments.
  for (size_t i = tree.args.size(); i < std::min(params.size(), partial.pattern.size()); ++i)
    if (const TemplateArg &a = partial.pattern[i];
        !params[i].is_pack && !(a.kind == TemplateArg::Tokens && a.param) && is_open(i))
      return fail(partial.loc, params[i]);
  return true;
}

static bool hasBrokenConstraint(const Unit &u, const TemplateTree &t) {
  bool found = t.requires_clause && t.requires_clause->mask & HasError;
  NameWalker walker;
  walker.name = [&](const NameTree &n) {
    if (n.symbol && n.symbol->kind != SymbolKind::Template)
      return;
    const DeclTree *d = n.symbol ? n.symbol->tree : nullptr;
    found |= u.isBroken(n.id) || (d && as<TemplateTree>(d)->value && as<TemplateTree>(d)->value->mask & HasError);
  };
  walker.walk(t.requires_clause);
  for (const TemplateParamTree *p : t.params)
    walker.walk(p->constraint);
  return found;
}

// What clang demands of a partial specialization, in this order. Returns false if there is none because of an error.
bool Deductions::checkPartial(Tmpl &primary, Tmpl &partial) {
  const TemplateTree &tree = *partial.tree;
  if (tree.is_member_specialization || u.diags.sources.isSystem(partial.loc))
    return true;
  const bool is_open = partial.env && partial.env->open, is_instance = tree.depth && !is_open,
             is_class = primary.template_kind == Template::Class,
             is_constrained = partial.requires_token || partial.has_constraint;
  const std::string kind = is_class ? "class" : "variable", name = "'" + std::string(primary.name->name) + "'";
  if (!is_open && !checkValues(primary, partial))
    return false;
  if (!tree.depth && std::ranges::none_of(partial.pattern, &TemplateArg::isDependent)) {
    u.loud.note(partial.loc, "partial specialization of " + name + " does not use any of its template parameters");
    return false;
  }
  if (!is_instance) {
    bool is_same = !is_constrained && std::ranges::equal(partial.pattern, u.templates.ownArgs(primary));
    for (size_t i = 0; is_same && i != std::min(partial.params.size(), primary.params.size()); ++i)
      is_same = Templates::isSameParam(partial.params[i], primary.params[i]);
    if (is_same) {
      const bool is_definition = !is_class || as<ClassTree>(tree.pattern)->is_definition;
      u.loud.note(partial.loc, kind +
                                   " template partial specialization does not specialize any template argument; to " +
                                   (is_definition ? "define" : "declare") +
                                   " the primary template, remove the template argument list");
      const Token *at = &u.tokens[tree.base + tree.extent.at];
      const std::string difference =
          is_class && !tree.depth ? u.templates.differenceOf(*tree.primary, *partial.tree, at) : "";
      if (!difference.empty())
        u.loud.note(at->loc, difference);
      else if (is_class && is_definition && primary.is_defined)
        u.loud.note(at->loc, "redefinition of " + name);
      return false;
    }
  }
  const bool is_broken =
      is_constrained && u.hasErrors() && (hasBrokenConstraint(u, tree) || hasBrokenConstraint(u, *primary.tree));
  if (!is_open && !is_broken && !isMoreSpecializedThanPrimary(primary, partial))
    u.loud.note(partial.loc,
                kind + " template partial specialization is not more specialized than the primary template");
  DeducibleParams d{partial.params, partial.own->args, u.options.lang.standard >= LangOptions::CXX17};
  // The arguments of an instance show less than those of the template, which was looked at.
  if (is_instance || !d.find(partial.pattern))
    return true;
  if (const auto num = std::ranges::count(d.found, false))
    u.loud.note(partial.loc, kind + " template partial specialization contains " +
                                 (num == 1 ? "a template parameter" : "template parameters") +
                                 " that cannot be deduced; this partial specialization will never be used");
  return true;
}

//===----------------------------------------------------------------------===//
// Which template is more specialized
//===----------------------------------------------------------------------===//

// Whether `b` takes all the arguments that `a` does. `num_args`: of the call.
bool Deductions::isMoreSpecialized(Tmpl &a, Tmpl &b, bool is_reversed, size_t num_args) {
  if (!a.function || !b.function)
    return false;
  auto types_of = [&](const Tmpl &x, const Tmpl &other) {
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
    if (has_object(f) && !g.parent)
      list.push_back(u.types.referenceTo(Classes::objectOf(f), f.type->ref_qualifier == 2));
    // Parameters that have no argument in the call do not count.
    for (size_t i = 0; i != f.type->params.size() && i < num_args; ++i)
      list.push_back(f.type->params[i]);
    return list;
  };
  std::vector<QualType> from = types_of(a, b), to = types_of(b, a);
  if (is_reversed && from.size() == 2)
    std::swap(from[0], from[1]);
  auto value_of = [](QualType t) { return (t->isReference() ? t.element() : t).unqualified(); };
  Errors quiet;
  Cx cx;
  cx.errors = &quiet;
  // Whether the parameters `p` take arguments of the types `x`.
  auto fits = [&](const Tmpl &t, const std::vector<QualType> &p, const std::vector<QualType> &x) {
    Deducer d(u, cx, t.params);
    for (size_t i = 0; i != p.size(); ++i) {
      if (p[i]->kind == TypeKind::PackExpansion) {
        if (i + 1 != p.size())
          return true;
        return d.matchExpansion(TemplateArg::ofType(p[i]), x.size() - std::min(i, x.size()), [&](size_t k) {
          const QualType own = x[i + k]->kind == TypeKind::PackExpansion ? x[i + k].element() : x[i + k];
          return d.match(value_of(p[i].element()), value_of(own));
        });
      }
      if (i >= x.size())
        return true;
      if (x[i]->kind == TypeKind::PackExpansion || !d.match(value_of(p[i]), value_of(x[i])))
        return false;
    }
    // Every parameter that the types have needs a value.
    for (unsigned i = 0; i != t.params.size(); ++i)
      if (!t.params[i].is_pack && d.slots[i].arg.kind == TemplateArg::None &&
          std::ranges::any_of(p, [&](QualType q) { return mentions(q, i); }))
        return false;
    return x.size() <= p.size() || x[p.size()]->kind != TypeKind::PackExpansion;
  };
  if (!fits(b, to, from))
    return false;
  if (!fits(a, from, to))
    return true;
  // T & is more special than T &&, and const T & than T &.
  bool is_better = false, is_worse = false;
  for (size_t i = 0; i != std::min(from.size(), to.size()); ++i) {
    const bool are_packs = from[i]->kind == TypeKind::PackExpansion && to[i]->kind == TypeKind::PackExpansion;
    const QualType x = are_packs ? from[i].element() : from[i], y = are_packs ? to[i].element() : to[i];
    if (!x->isReference() || !y->isReference())
      continue;
    if (x->kind != y->kind) {
      (x->isLValueReference() ? is_better : is_worse) = true;
    } else {
      is_better |= (x.element().quals() & ~y.element().quals()) != 0;
      is_worse |= (y.element().quals() & ~x.element().quals()) != 0;
    }
  }
  // If they say nothing, one parameter pack more at the end is worse.
  auto has_pack = [](const Tmpl &t) {
    const auto &params = t.function->type->params;
    return !params.empty() && params.back()->kind == TypeKind::PackExpansion;
  };
  if (!is_better && has_pack(a) && !has_pack(b))
    is_worse |= a.function->type->params.size() > b.function->type->params.size();
  return !is_worse;
}
} // namespace lamvil::front
