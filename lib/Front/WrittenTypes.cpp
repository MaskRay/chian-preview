//===- WrittenTypes.cpp - Where declarations name typedefs ----------------===//
#include "HIR/WrittenTypes.h"
#include "Front/Unit.h"

namespace lamvil::front {
// `type` is what `t` means there. With attributes or as a parameter it can be another one than the tree says.
const WrittenType *Types::written(const Cx &cx, const TypeTree &t, QualType type) {
  auto with = [&](const WrittenType *element, std::span<const WrittenType *const> params = {}) {
    return element || !params.empty() ? u.arena.create<WrittenType>(nullptr, element, params) : nullptr;
  };
  switch (t.kind) {
  case TypeTreeKind::Name: {
    const NameTree &n = *t.name;
    // The argument for a template parameter is known only as a type.
    if (!n.id || n.has_args || (n.symbol && n.symbol->kind == SymbolKind::TypeParam))
      return nullptr;
    const Decl *const d = u.lookup.findType(cx, n);
    return d && d->kind == DeclKind::Typedef && d->type && d->type->canonical == type->canonical
               ? u.arena.create<WrittenType>(d)
               : nullptr;
  }
  case TypeTreeKind::Qualified:
    // const A, where A is an array: the elements are const.
    return type->isArray() && t.element->kind == TypeTreeKind::Name ? nullptr : written(cx, *t.element, type);
  case TypeTreeKind::Pointer:
    return type->isPointer() ? with(written(cx, *t.element, type.element())) : nullptr;
  case TypeTreeKind::MemberPointer:
    return type->isMemberPointer() ? with(written(cx, *t.element, type.element())) : nullptr;
  case TypeTreeKind::LValueReference:
  case TypeTreeKind::RValueReference:
    return type->isReference() ? with(written(cx, *t.element, type.element())) : nullptr;
  case TypeTreeKind::Array:
    return type->isArray() || type->isPointer() ? with(written(cx, *t.element, type.element())) : nullptr;
  case TypeTreeKind::Function: {
    const FunctionTypeTree &f = *t.function;
    if (!type->isFunction() || f.named)
      return nullptr;
    std::vector<const WrittenType *> params;
    if (f.params.size() == type->params.size())
      for (size_t i = 0; i != f.params.size(); ++i)
        params.push_back(f.params[i]->is_pack ? nullptr : written(cx, *f.params[i]->type, type->params[i]));
    if (std::ranges::none_of(params, std::identity()))
      params.clear();
    return with(t.element ? written(cx, *t.element, type.element()) : nullptr,
                u.arena.copy(std::span<const WrittenType *const>(params)));
  }
  default:
    return nullptr;
  }
}

void Types::noteWritten(const Cx &cx, const Decl &d, const TypeTree &t, QualType type) {
  const Record *const member_of = d.scope && d.scope->kind == DeclScope::Class ? as<Record>(d.scope->owner) : nullptr;
  if (type->is_dependent || (member_of && member_of->type->is_dependent))
    return;
  Scratch scratch;
  Errors quiet(u);
  Cx own = cx;
  own.errors = &quiet, own.ignores_access = true;
  if (!own.state)
    own.state = &scratch.state;
  // In a class D, "typedef typename D::N N;" can find itself, as N is a member of D by now.
  if (const WrittenType *const w = written(own, t, type); w && w->alias != &d)
    u.unit.written->types[&d] = w;
  if (d.kind == DeclKind::Typedef && member_of)
    u.unit.written->members[member_of].push_back(&d);
}
} // namespace lamvil::front
