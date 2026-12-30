//===- Decl.cpp - Attributes of declarations ------------------------------===//
#include "HIR/Decl.h"

namespace lamvil::hir {
void EntityAttributes::assign(const Attributes &a, Arena &arena) {
  *this = {a};
  if (a.hasAny())
    ownRare(arena) = a;
}

void EntityAttributes::merge(const Attributes &a, Arena &arena) {
  align = std::max(align, a.align);
  for (bool AttributeFlags::*flag : {&AttributeFlags::weak,
                                     &AttributeFlags::used,
                                     &AttributeFlags::retain,
                                     &AttributeFlags::unused,
                                     &AttributeFlags::common,
                                     &AttributeFlags::no_common,
                                     &AttributeFlags::always_inline,
                                     &AttributeFlags::no_inline,
                                     &AttributeFlags::gnu_inline,
                                     &AttributeFlags::is_noreturn,
                                     &AttributeFlags::cold,
                                     &AttributeFlags::is_const,
                                     &AttributeFlags::is_pure,
                                     &AttributeFlags::is_malloc,
                                     &AttributeFlags::returns_twice,
                                     &AttributeFlags::nothrow,
                                     &AttributeFlags::is_constructor,
                                     &AttributeFlags::is_destructor,
                                     &AttributeFlags::no_destroy,
                                     &AttributeFlags::is_target,
                                     &AttributeFlags::needs_extension,
                                     &AttributeFlags::no_strict_aliasing,
                                     &AttributeFlags::is_not_instantiated})
    this->*flag |= a.*flag;
  if (a.visibility)
    visibility = a.visibility;
  if (a.own_visibility)
    own_visibility = a.own_visibility;
  if (a.tls_model != TLSKind::None)
    tls_model = a.tls_model;
  if (!a.hasAny() && !a.is_constructor && !a.is_destructor)
    return;
  RareAttributes &to = ownRare(arena);
  if (a.enable_if_token)
    to.enable_if_token = a.enable_if_token, to.enable_if_hash = a.enable_if_hash;
  if (a.is_constructor)
    to.constructor_priority = a.constructor_priority;
  if (a.is_destructor)
    to.destructor_priority = a.destructor_priority;
  if (a.init_priority != 65535)
    to.init_priority = a.init_priority;
  if (!a.section.empty())
    to.section = a.section;
  if (!a.abi_tags.empty())
    to.abi_tags = a.abi_tags;
  if (!a.alias.empty())
    to.alias = a.alias, to.is_ifunc = a.is_ifunc;
  if (!a.asm_name.empty())
    to.asm_name = a.asm_name;
  if (a.cleanup)
    to.cleanup = a.cleanup;
}
} // namespace lamvil::hir
