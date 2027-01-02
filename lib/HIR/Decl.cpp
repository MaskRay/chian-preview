//===- Decl.cpp - Attributes of declarations ------------------------------===//
#include "HIR/Decl.h"

namespace lamvil::hir {
TLSKind tlsKindOf(std::string_view name) {
  return name == "global-dynamic"  ? TLSKind::GeneralDynamic
         : name == "local-dynamic" ? TLSKind::LocalDynamic
         : name == "initial-exec"  ? TLSKind::InitialExec
         : name == "local-exec"    ? TLSKind::LocalExec
                                   : TLSKind::None;
}

void EntityAttributes::assign(const Attributes &a, Arena &arena) {
  *this = {a};
  if (a.hasAny())
    ownRare(arena) = a;
}

void EntityAttributes::merge(const Attributes &a, Arena &arena) {
  align = std::max(align, a.align);
  weak |= a.weak;
  weak_import |= a.weak_import;
  used |= a.used;
  retain |= a.retain;
  unused |= a.unused;
  common |= a.common;
  no_common |= a.no_common;
  always_inline |= a.always_inline;
  no_inline |= a.no_inline;
  gnu_inline |= a.gnu_inline;
  is_noreturn |= a.is_noreturn;
  cold |= a.cold;
  no_stack_protector |= a.no_stack_protector;
  no_instrument_function |= a.no_instrument_function;
  is_const |= a.is_const;
  is_pure |= a.is_pure;
  is_malloc |= a.is_malloc;
  returns_twice |= a.returns_twice;
  nothrow |= a.nothrow;
  is_constructor |= a.is_constructor;
  is_destructor |= a.is_destructor;
  no_destroy |= a.no_destroy;
  is_constinit |= a.is_constinit;
  is_uninitialized |= a.is_uninitialized;
  is_target |= a.is_target;
  needs_extension |= a.needs_extension;
  x86_features |= a.x86_features;
  no_strict_aliasing |= a.no_strict_aliasing;
  is_not_instantiated |= a.is_not_instantiated;
  is_internal |= a.is_internal;
  if (a.visibility)
    visibility = a.visibility;
  if (a.own_visibility)
    own_visibility = a.own_visibility;
  if (a.type_visibility)
    type_visibility = a.type_visibility;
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
    to.alias = a.alias, to.is_ifunc = a.is_ifunc, to.is_weakref = a.is_weakref;
  if (!a.asm_name.empty())
    to.asm_name = a.asm_name;
  if (a.cleanup)
    to.cleanup = a.cleanup;
  to.disable_tail_calls |= a.disable_tail_calls;
  to.not_tail_called |= a.not_tail_called;
  if (a.alloc_size)
    to.alloc_size = a.alloc_size, to.alloc_count = a.alloc_count;
}
} // namespace lamvil::hir
