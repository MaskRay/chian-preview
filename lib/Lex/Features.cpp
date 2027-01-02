//===- Features.cpp - The answers of __has_feature and its like -----------===//
#include "Lex/Preprocessor.h"
#include <algorithm>

namespace lamvil {
namespace {
struct NameList {
  // A bit for each LangOptions::Standard.
  uint32_t standards, value;
  // With a space before and after each.
  std::string_view names;
};
} // namespace

// The values are those of the LLVM snapshot.
// clang-format off
// What __has_feature knows.
constexpr NameList features[] = {
    {0x3ff, 1,
     " attribute_cf_consumed attribute_cf_returns_not_retained attribute_cf_returns_on_parameters "
     "attribute_cf_returns_retained attribute_deprecated_with_message attribute_deprecated_with_replacement "
     "attribute_ext_vector_type attribute_ns_consumed attribute_ns_consumes_self "
     "attribute_ns_returns_not_retained attribute_ns_returns_retained attribute_overloadable "
     "attribute_unavailable_with_message attribute_unused_on_fields c_thread_safety_attributes nullability "
     "clang_atomic_attributes enumerator_attributes ext_vector_type_boolean tls "},
    {0x3f0, 1,
     " cxx_access_control_sfinae cxx_alias_templates cxx_alignas cxx_alignof cxx_atomic cxx_attributes "
     "cxx_auto_type cxx_constexpr cxx_constexpr_string_builtins cxx_decltype "
     "cxx_decltype_incomplete_return_types cxx_default_function_template_args cxx_defaulted_functions "
     "cxx_delegating_constructors cxx_deleted_functions cxx_explicit_conversions cxx_generalized_initializers "
     "cxx_implicit_moves cxx_inheriting_constructors cxx_inline_namespaces cxx_lambdas "
     "cxx_local_type_template_args cxx_noexcept cxx_nonstatic_member_init cxx_nullptr cxx_override_control "
     "cxx_range_for cxx_raw_string_literals cxx_reference_qualified_functions cxx_rvalue_references "
     "cxx_static_assert cxx_strong_enums cxx_thread_local cxx_trailing_return cxx_unicode_literals "
     "cxx_unrestricted_unions cxx_user_literals cxx_variadic_templates "
     "cxx_exceptions cxx_rtti has_nothrow_assign has_nothrow_constructor has_nothrow_copy has_trivial_assign "
     "has_trivial_constructor has_trivial_copy has_trivial_destructor has_virtual_destructor is_abstract "
     "is_base_of is_class is_constructible is_convertible_to is_empty is_enum is_final is_literal is_pod "
     "is_polymorphic is_standard_layout is_trivial is_trivially_assignable is_trivially_constructible "
     "is_trivially_copyable is_union underlying_type "},
    {0x3e0, 1,
     " cxx_aggregate_nsdmi cxx_binary_literals cxx_contextual_conversions cxx_decltype_auto "
     "cxx_generic_lambdas cxx_init_captures cxx_relaxed_constexpr cxx_return_type_deduction "
     "cxx_variable_templates "},
    {0xe, 1,
     " c_alignas c_alignof c_atomic c_generic_selections c_static_assert c_thread_local "},
    {0x8, 1,
     " c_fixed_enum "},
};
// What __has_extension knows besides.
constexpr NameList extensions[] = {
    {0x3ff, 1,
     " attribute_cf_consumed attribute_cf_returns_not_retained attribute_cf_returns_on_parameters "
     "attribute_cf_returns_retained attribute_deprecated_with_message attribute_deprecated_with_replacement "
     "attribute_ext_vector_type attribute_ns_consumed attribute_ns_consumes_self "
     "attribute_ns_returns_not_retained attribute_ns_returns_retained attribute_overloadable "
     "attribute_unavailable_with_message attribute_unused_on_fields c_alignas c_alignof c_atomic c_attributes "
     "c_fixed_enum c_generic_selection_with_controlling_type c_generic_selections c_static_assert "
     "c_thread_local c_thread_safety_attributes clang_atomic_attributes cxx_binary_literals cxx_fixed_enum "
     "cxx_type_aware_allocators ext_vector_type_boolean gnu_asm gnu_asm_goto_with_outputs "
     "gnu_asm_goto_with_outputs_full overloadable_unmarked statement_attributes_with_gnu_syntax "},
    {0x3f0, 1,
     " cxx_atomic cxx_default_function_template_args cxx_defaulted_functions cxx_deleted_functions "
     "cxx_exceptions cxx_explicit_conversions cxx_inline_namespaces cxx_lambdas cxx_local_type_template_args "
     "cxx_nonstatic_member_init cxx_override_control cxx_range_for cxx_reference_qualified_functions cxx_rtti "
     "cxx_rvalue_references cxx_variable_templates cxx_variadic_templates datasizeof has_nothrow_assign "
     "has_nothrow_constructor has_nothrow_copy has_trivial_assign has_trivial_constructor has_trivial_copy "
     "has_trivial_destructor has_virtual_destructor is_abstract is_base_of is_class is_constructible "
     "is_convertible_to is_empty is_enum is_final is_literal is_pod is_polymorphic is_standard_layout "
     "is_trivial is_trivially_assignable is_trivially_constructible is_trivially_copyable is_union "
     "cxx_access_control_sfinae cxx_alias_templates cxx_alignas cxx_alignof cxx_attributes "
     "cxx_attributes_on_using_declarations cxx_auto_type cxx_constexpr cxx_constexpr_string_builtins "
     "cxx_decltype cxx_decltype_incomplete_return_types cxx_delegating_constructors "
     "cxx_generalized_initializers cxx_implicit_moves cxx_inheriting_constructors cxx_init_captures "
     "cxx_noexcept cxx_nullptr cxx_raw_string_literals cxx_static_assert cxx_strong_enums cxx_thread_local "
     "cxx_trailing_return cxx_unicode_literals cxx_unrestricted_unions cxx_user_literals "
     "gnu_asm_constexpr_strings "},
    {0x3e0, 1,
     " cxx_aggregate_nsdmi cxx_contextual_conversions cxx_decltype_auto cxx_generic_lambdas "
     "cxx_relaxed_constexpr cxx_return_type_deduction "},
    {0xf, 1,
     " c_countof "},
    {0x300, 1,
     " cxx_explicit_this_parameter "},
    {0x380, 1,
     " cxx_generalized_nttp "},
};
// Traits, builtins that are keywords, and those with another value than 1. Identifier::builtin knows the others.
constexpr NameList builtins[] = {
    // <os/log.h> refuses compilers without the first one. A use goes to clang.
    {0x3ff, 1, " __builtin_os_log_format __builtin_os_log_format_buffer_size "},
    {0x3ff, 1,
     " __builtin_available __builtin_bit_cast __builtin_choose_expr __builtin_convertvector __builtin_offsetof __builtin_va_arg "
     "__is_bitwise_cloneable __is_destructible __is_nothrow_destructible "},
    {0x3f0, 1,
     " __add_lvalue_reference __add_pointer __add_rvalue_reference __array_extent __array_rank "
     "__builtin_common_type __builtin_is_cpp_trivially_relocatable __builtin_is_implicit_lifetime "
     "__builtin_is_virtual_base_of __builtin_structured_binding_size __builtin_type_order "
     "__builtin_lt_synthesizes_from_spaceship __builtin_le_synthesizes_from_spaceship "
     "__builtin_gt_synthesizes_from_spaceship __builtin_ge_synthesizes_from_spaceship "
     "__can_pass_in_regs __decay __has_nothrow_assign "
     "__has_nothrow_constructor __has_nothrow_copy __has_nothrow_move_assign __has_trivial_assign "
     "__has_trivial_constructor __has_trivial_copy __has_trivial_destructor __has_trivial_move_assign "
     "__has_trivial_move_constructor __has_unique_object_representations __has_virtual_destructor "
     "__is_abstract __is_aggregate __is_arithmetic __is_array __is_assignable __is_base_of __is_bounded_array "
     "__is_class __is_complete_type __is_compound __is_const __is_constructible __is_convertible "
     "__is_convertible_to __is_empty __is_enum __is_final __is_floating_point __is_function __is_fundamental "
     "__is_integral __is_layout_compatible __is_literal __is_literal_type __is_lvalue_reference "
     "__is_member_function_pointer __is_member_object_pointer __is_member_pointer __is_nothrow_assignable "
     "__is_nothrow_constructible __is_nothrow_convertible __is_object __is_pod __is_pointer "
     "__is_pointer_interconvertible_base_of __is_polymorphic __is_reference __is_rvalue_reference __is_same "
     "__is_same_as __is_scalar __is_scoped_enum __is_signed __is_standard_layout __is_trivial "
     "__is_trivially_assignable __is_trivially_constructible __is_trivially_copyable "
     "__is_trivially_destructible __is_trivially_equality_comparable __is_trivially_relocatable "
     "__is_unbounded_array __is_union __is_unsigned __is_void __is_volatile __make_integer_seq __make_signed "
     "__make_unsigned __reference_binds_to_temporary __reference_constructs_from_temporary "
     "__reference_converts_from_temporary __remove_all_extents __remove_const __remove_cv __remove_cvref "
     "__remove_extent __remove_pointer __remove_reference_t __remove_volatile __type_pack_element "
     "__underlying_type "},
    {0x3ff, 201802,
     " __builtin_operator_delete __builtin_operator_new "},
    {0xf, 1,
     " __builtin_types_compatible_p "},
};
// GNU attributes. Without those that programs only use to be faster and that are not supported.
constexpr NameList attributes[] = {
    {0x3ff, 1,
     " abi_tag alias aligned alloc_align alloc_size always_inline artificial assume assume_aligned cdecl "
     "cleanup cold common const constructor convergent counted_by deprecated destructor diagnose_if "
     "disable_tail_calls enable_if error exclude_from_explicit_instantiation fallthrough "
     "fastcall flatten format format_arg gnu_inline hot ifunc init_priority internal_linkage leaf lifetimebound malloc "
     "may_alias minsize mode ms_abi musttail naked no_builtin no_caller_saved_registers no_destroy "
     "no_instrument_function no_profile_instrument_function no_sanitize no_sanitize_address no_sanitize_thread "
     "no_specializations no_split_stack no_stack_protector nocf_check nocommon nodebug noderef noduplicate noescape "
     "noinline nomerge nonnull nonstring noreturn not_tail_called nothrow optnone overloadable packed pass_dynamic_object_size "
     "pass_object_size patchable_function_entry preserve_none pure randomize_layout regparm "
     "require_constant_initialization retain returns_nonnull returns_twice section "
     "sentinel standalone_debug stdcall sysv_abi target target_clones tls_model transparent_union trivial_abi "
     "type_visibility unavailable uninitialized unused used using_if_exists vector_size visibility warn_unused_result warning weak "
     "weak_import weakref zero_call_used_regs "},
};
// [[name]] in C++.
constexpr NameList cxx_attributes[] = {
    {0x3f0, 201803,
     " likely no_unique_address unlikely "},
    {0x3f0, 201603,
     " fallthrough maybe_unused "},
    {0x3f0, 200809,
     " noreturn "},
    {0x3f0, 201309,
     " deprecated "},
    {0x3f0, 201907,
     " nodiscard "},
    {0x3f0, 202207,
     " assume "},
};
// [[name]] in C.
constexpr NameList c_attributes[] = {
    {0xf, 202202,
     " _Noreturn noreturn "},
    {0xf, 201904,
     " deprecated "},
    {0xf, 201910,
     " fallthrough "},
    {0xf, 202003,
     " nodiscard "},
    {0xf, 202106,
     " maybe_unused "},
};

// clang-format on

// Builtins that some target or constant expressions do not support, so that a header had better take its other path.
static bool isPartlySupported(std::string_view name, Triple target) {
  if (target.isAArch64() && name.starts_with("__builtin_cpu_"))
    return true;
  static constexpr std::string_view prefixes[] = {"__builtin_ia32_", "_mm_", "__rdtsc", "__builtin_elementwise_",
                                                  "__builtin_reduce_"};
  static constexpr std::string_view names[] = {"__builtin_char_memchr", "__builtin_eh_return", "__builtin_issignaling",
                                               "__builtin_longjmp",     "__builtin_setjmp",    "__builtin_unwind_init"};
  return std::ranges::any_of(prefixes, [&](std::string_view p) { return name.starts_with(p); }) ||
         std::ranges::find(names, name) != std::end(names);
}

std::string_view withoutUnderscores(std::string_view name) {
  return name.size() > 4 && name.starts_with("__") && name.ends_with("__") ? name.substr(2, name.size() - 4) : name;
}

uint32_t hasFeature(const PreprocessorOptions &options, BuiltinMacro kind, std::string_view scope,
                    std::string_view name, bool is_builtin) {
  name = withoutUnderscores(name);
  std::string word = " " + std::string(name) + " ";
  auto find = [&](std::span<const NameList> lists) {
    for (const NameList &l : lists)
      if (l.standards >> options.lang.standard & 1 && memmem(l.names.data(), l.names.size(), word.data(), word.size()))
        return l.value;
    return 0u;
  };
  using enum BuiltinMacro;
  if (kind == HasFeature || kind == HasExtension) {
    if (name.ends_with("exceptions") && !options.exceptions)
      return 0;
    if (name.ends_with("rtti") && !options.rtti)
      return 0;
    uint32_t value = find(features);
    return value || kind == HasFeature ? value : find(extensions);
  }
  if (kind == HasBuiltin) {
    const uint32_t value = find(builtins);
    if (name.starts_with("__builtin_neon_"))
      return is_builtin && options.target.isAArch64();
    return value ? value : is_builtin && !isPartlySupported(name, options.target);
  }
  if (kind == HasAttribute)
    return find(attributes);
  if (kind != HasCppAttribute && kind != HasCAttribute)
    return 0;
  if (scope == "gnu" || scope == "__gnu__" || scope == "clang" || scope == "_Clang")
    return find(attributes);
  if (!scope.empty())
    return 0;
  return kind == HasCppAttribute ? find(cxx_attributes) : find(c_attributes);
}
} // namespace lamvil
