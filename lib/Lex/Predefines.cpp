//===- Predefines.cpp - The macros that are defined at the start ----------===//
#include "Lex/Preprocessor.h"

namespace lamvil {
namespace {
struct Group {
  // A bit for each LangOptions::Standard on x86-64 Linux, and from bit 10 on, on arm64 macOS.
  uint32_t standards;
  // "NAME VALUE" in each line.
  std::string_view macros;
};
} // namespace

// clang-format off
// What "clang -dM -E" of the LLVM snapshot prints: files of one program, some of which may go to clang, take the same
// branches. Those for blocks and for the vectors of NEON are left out.
constexpr Group groups[] = {
{0xfffff, R"(_LP64 1
__ATOMIC_ACQUIRE 2
__ATOMIC_ACQ_REL 4
__ATOMIC_CONSUME 1
__ATOMIC_RELAXED 0
__ATOMIC_RELEASE 3
__ATOMIC_SEQ_CST 5
__BOOL_WIDTH__ 1
__BYTE_ORDER__ __ORDER_LITTLE_ENDIAN__
__CHAR16_TYPE__ unsigned short
__CHAR32_TYPE__ unsigned int
__CHAR_BIT__ 8
__CLANG_ATOMIC_BOOL_LOCK_FREE 2
__CLANG_ATOMIC_CHAR16_T_LOCK_FREE 2
__CLANG_ATOMIC_CHAR32_T_LOCK_FREE 2
__CLANG_ATOMIC_CHAR_LOCK_FREE 2
__CLANG_ATOMIC_INT_LOCK_FREE 2
__CLANG_ATOMIC_LLONG_LOCK_FREE 2
__CLANG_ATOMIC_LONG_LOCK_FREE 2
__CLANG_ATOMIC_POINTER_LOCK_FREE 2
__CLANG_ATOMIC_SHORT_LOCK_FREE 2
__CLANG_ATOMIC_WCHAR_T_LOCK_FREE 2
__CONSTANT_CFSTRINGS__ 1
__DBL_DECIMAL_DIG__ 17
__DBL_DENORM_MIN__ 4.9406564584124654e-324
__DBL_DIG__ 15
__DBL_EPSILON__ 2.2204460492503131e-16
__DBL_HAS_DENORM__ 1
__DBL_HAS_INFINITY__ 1
__DBL_HAS_QUIET_NAN__ 1
__DBL_MANT_DIG__ 53
__DBL_MAX_10_EXP__ 308
__DBL_MAX_EXP__ 1024
__DBL_MAX__ 1.7976931348623157e+308
__DBL_MIN_10_EXP__ (-307)
__DBL_MIN_EXP__ (-1021)
__DBL_MIN__ 2.2250738585072014e-308
__DBL_NORM_MAX__ 1.7976931348623157e+308
__DECIMAL_DIG__ __LDBL_DECIMAL_DIG__
__FLT16_DECIMAL_DIG__ 5
__FLT16_DENORM_MIN__ 5.9604644775390625e-8F16
__FLT16_DIG__ 3
__FLT16_EPSILON__ 9.765625e-4F16
__FLT16_HAS_DENORM__ 1
__FLT16_HAS_INFINITY__ 1
__FLT16_HAS_QUIET_NAN__ 1
__FLT16_MANT_DIG__ 11
__FLT16_MAX_10_EXP__ 4
__FLT16_MAX_EXP__ 16
__FLT16_MAX__ 6.5504e+4F16
__FLT16_MIN_10_EXP__ (-4)
__FLT16_MIN_EXP__ (-13)
__FLT16_MIN__ 6.103515625e-5F16
__FLT16_NORM_MAX__ 6.5504e+4F16
__FLT_DECIMAL_DIG__ 9
__FLT_DENORM_MIN__ 1.40129846e-45F
__FLT_DIG__ 6
__FLT_EPSILON__ 1.19209290e-7F
__FLT_EVAL_METHOD__ 0
__FLT_HAS_DENORM__ 1
__FLT_HAS_INFINITY__ 1
__FLT_HAS_QUIET_NAN__ 1
__FLT_MANT_DIG__ 24
__FLT_MAX_10_EXP__ 38
__FLT_MAX_EXP__ 128
__FLT_MAX__ 3.40282347e+38F
__FLT_MIN_10_EXP__ (-37)
__FLT_MIN_EXP__ (-125)
__FLT_MIN__ 1.17549435e-38F
__FLT_NORM_MAX__ 3.40282347e+38F
__FLT_RADIX__ 2
__FPCLASS_NEGINF 0x0004
__FPCLASS_NEGNORMAL 0x0008
__FPCLASS_NEGSUBNORMAL 0x0010
__FPCLASS_NEGZERO 0x0020
__FPCLASS_POSINF 0x0200
__FPCLASS_POSNORMAL 0x0100
__FPCLASS_POSSUBNORMAL 0x0080
__FPCLASS_POSZERO 0x0040
__FPCLASS_QNAN 0x0002
__FPCLASS_SNAN 0x0001
__GCC_ASM_FLAG_OUTPUTS__ 1
__GCC_ATOMIC_BOOL_LOCK_FREE 2
__GCC_ATOMIC_CHAR16_T_LOCK_FREE 2
__GCC_ATOMIC_CHAR32_T_LOCK_FREE 2
__GCC_ATOMIC_CHAR_LOCK_FREE 2
__GCC_ATOMIC_INT_LOCK_FREE 2
__GCC_ATOMIC_LLONG_LOCK_FREE 2
__GCC_ATOMIC_LONG_LOCK_FREE 2
__GCC_ATOMIC_POINTER_LOCK_FREE 2
__GCC_ATOMIC_SHORT_LOCK_FREE 2
__GCC_ATOMIC_TEST_AND_SET_TRUEVAL 1
__GCC_ATOMIC_WCHAR_T_LOCK_FREE 2
__GCC_CONSTRUCTIVE_SIZE 64
__GCC_HAVE_SYNC_COMPARE_AND_SWAP_1 1
__GCC_HAVE_SYNC_COMPARE_AND_SWAP_2 1
__GCC_HAVE_SYNC_COMPARE_AND_SWAP_4 1
__GCC_HAVE_SYNC_COMPARE_AND_SWAP_8 1
__GNUC_MINOR__ 2
__GNUC_PATCHLEVEL__ 1
__GNUC__ 4
__GXX_ABI_VERSION 1002
__INT16_C(c) c
__INT16_C_SUFFIX__
__INT16_FMTd__ "hd"
__INT16_FMTi__ "hi"
__INT16_MAX__ 32767
__INT16_TYPE__ short
__INT32_C(c) c
__INT32_C_SUFFIX__
__INT32_FMTd__ "d"
__INT32_FMTi__ "i"
__INT32_MAX__ 2147483647
__INT32_TYPE__ int
__INT8_C(c) c
__INT8_C_SUFFIX__
__INT8_FMTd__ "hhd"
__INT8_FMTi__ "hhi"
__INT8_MAX__ 127
__INT8_TYPE__ signed char
__INTMAX_C(c) c##L
__INTMAX_C_SUFFIX__ L
__INTMAX_FMTd__ "ld"
__INTMAX_FMTi__ "li"
__INTMAX_MAX__ 9223372036854775807L
__INTMAX_TYPE__ long int
__INTMAX_WIDTH__ 64
__INTPTR_FMTd__ "ld"
__INTPTR_FMTi__ "li"
__INTPTR_MAX__ 9223372036854775807L
__INTPTR_TYPE__ long int
__INTPTR_WIDTH__ 64
__INT_FAST16_FMTd__ "hd"
__INT_FAST16_FMTi__ "hi"
__INT_FAST16_MAX__ 32767
__INT_FAST16_TYPE__ short
__INT_FAST16_WIDTH__ 16
__INT_FAST32_FMTd__ "d"
__INT_FAST32_FMTi__ "i"
__INT_FAST32_MAX__ 2147483647
__INT_FAST32_TYPE__ int
__INT_FAST32_WIDTH__ 32
__INT_FAST64_WIDTH__ 64
__INT_FAST8_FMTd__ "hhd"
__INT_FAST8_FMTi__ "hhi"
__INT_FAST8_MAX__ 127
__INT_FAST8_TYPE__ signed char
__INT_FAST8_WIDTH__ 8
__INT_LEAST16_FMTd__ "hd"
__INT_LEAST16_FMTi__ "hi"
__INT_LEAST16_MAX__ 32767
__INT_LEAST16_TYPE__ short
__INT_LEAST16_WIDTH__ 16
__INT_LEAST32_FMTd__ "d"
__INT_LEAST32_FMTi__ "i"
__INT_LEAST32_MAX__ 2147483647
__INT_LEAST32_TYPE__ int
__INT_LEAST32_WIDTH__ 32
__INT_LEAST64_WIDTH__ 64
__INT_LEAST8_FMTd__ "hhd"
__INT_LEAST8_FMTi__ "hhi"
__INT_LEAST8_MAX__ 127
__INT_LEAST8_TYPE__ signed char
__INT_LEAST8_WIDTH__ 8
__INT_MAX__ 2147483647
__INT_WIDTH__ 32
__LDBL_HAS_DENORM__ 1
__LDBL_HAS_INFINITY__ 1
__LDBL_HAS_QUIET_NAN__ 1
__LITTLE_ENDIAN__ 1
__LLONG_WIDTH__ 64
__LONG_LONG_MAX__ 9223372036854775807LL
__LONG_MAX__ 9223372036854775807L
__LONG_WIDTH__ 64
__LP64__ 1
__MEMORY_SCOPE_CLUSTR 5
__MEMORY_SCOPE_DEVICE 1
__MEMORY_SCOPE_SINGLE 4
__MEMORY_SCOPE_SYSTEM 0
__MEMORY_SCOPE_WRKGRP 2
__MEMORY_SCOPE_WVFRNT 3
__OPENCL_MEMORY_SCOPE_ALL_SVM_DEVICES 3
__OPENCL_MEMORY_SCOPE_DEVICE 2
__OPENCL_MEMORY_SCOPE_SUB_GROUP 4
__OPENCL_MEMORY_SCOPE_WORK_GROUP 1
__OPENCL_MEMORY_SCOPE_WORK_ITEM 0
__ORDER_BIG_ENDIAN__ 4321
__ORDER_LITTLE_ENDIAN__ 1234
__ORDER_PDP_ENDIAN__ 3412
__POINTER_WIDTH__ 64
__PRAGMA_REDEFINE_EXTNAME 1
__PTRDIFF_FMTd__ "ld"
__PTRDIFF_FMTi__ "li"
__PTRDIFF_MAX__ 9223372036854775807L
__PTRDIFF_TYPE__ long int
__PTRDIFF_WIDTH__ 64
__REGISTER_PREFIX__
__SCHAR_MAX__ 127
__SHRT_MAX__ 32767
__SHRT_WIDTH__ 16
__SIG_ATOMIC_MAX__ 2147483647
__SIG_ATOMIC_MIN__ (-__SIG_ATOMIC_MAX__ - 1)
__SIG_ATOMIC_TYPE__ int
__SIG_ATOMIC_WIDTH__ 32
__SIZEOF_DOUBLE__ 8
__SIZEOF_FLOAT__ 4
__SIZEOF_INT128__ 16
__SIZEOF_INT__ 4
__SIZEOF_LONG_LONG__ 8
__SIZEOF_LONG__ 8
__SIZEOF_POINTER__ 8
__SIZEOF_PTRDIFF_T__ 8
__SIZEOF_SHORT__ 2
__SIZEOF_SIZE_T__ 8
__SIZEOF_WCHAR_T__ 4
__SIZEOF_WINT_T__ 4
__SIZE_FMTX__ "lX"
__SIZE_FMTo__ "lo"
__SIZE_FMTu__ "lu"
__SIZE_FMTx__ "lx"
__SIZE_MAX__ 18446744073709551615UL
__SIZE_TYPE__ long unsigned int
__SIZE_WIDTH__ 64
__STDC_EMBED_EMPTY__ 2
__STDC_EMBED_FOUND__ 1
__STDC_EMBED_NOT_FOUND__ 0
__STDC_UTF_16__ 1
__STDC_UTF_32__ 1
__STDC__ 1
__UINT16_C(c) c
__UINT16_C_SUFFIX__
__UINT16_FMTX__ "hX"
__UINT16_FMTo__ "ho"
__UINT16_FMTu__ "hu"
__UINT16_FMTx__ "hx"
__UINT16_MAX__ 65535
__UINT16_TYPE__ unsigned short
__UINT32_C(c) c##U
__UINT32_C_SUFFIX__ U
__UINT32_FMTX__ "X"
__UINT32_FMTo__ "o"
__UINT32_FMTu__ "u"
__UINT32_FMTx__ "x"
__UINT32_MAX__ 4294967295U
__UINT32_TYPE__ unsigned int
__UINT8_C(c) c
__UINT8_C_SUFFIX__
__UINT8_FMTX__ "hhX"
__UINT8_FMTo__ "hho"
__UINT8_FMTu__ "hhu"
__UINT8_FMTx__ "hhx"
__UINT8_MAX__ 255
__UINT8_TYPE__ unsigned char
__UINTMAX_C(c) c##UL
__UINTMAX_C_SUFFIX__ UL
__UINTMAX_FMTX__ "lX"
__UINTMAX_FMTo__ "lo"
__UINTMAX_FMTu__ "lu"
__UINTMAX_FMTx__ "lx"
__UINTMAX_MAX__ 18446744073709551615UL
__UINTMAX_TYPE__ long unsigned int
__UINTMAX_WIDTH__ 64
__UINTPTR_FMTX__ "lX"
__UINTPTR_FMTo__ "lo"
__UINTPTR_FMTu__ "lu"
__UINTPTR_FMTx__ "lx"
__UINTPTR_MAX__ 18446744073709551615UL
__UINTPTR_TYPE__ long unsigned int
__UINTPTR_WIDTH__ 64
__UINT_FAST16_FMTX__ "hX"
__UINT_FAST16_FMTo__ "ho"
__UINT_FAST16_FMTu__ "hu"
__UINT_FAST16_FMTx__ "hx"
__UINT_FAST16_MAX__ 65535
__UINT_FAST16_TYPE__ unsigned short
__UINT_FAST32_FMTX__ "X"
__UINT_FAST32_FMTo__ "o"
__UINT_FAST32_FMTu__ "u"
__UINT_FAST32_FMTx__ "x"
__UINT_FAST32_MAX__ 4294967295U
__UINT_FAST32_TYPE__ unsigned int
__UINT_FAST8_FMTX__ "hhX"
__UINT_FAST8_FMTo__ "hho"
__UINT_FAST8_FMTu__ "hhu"
__UINT_FAST8_FMTx__ "hhx"
__UINT_FAST8_MAX__ 255
__UINT_FAST8_TYPE__ unsigned char
__UINT_LEAST16_FMTX__ "hX"
__UINT_LEAST16_FMTo__ "ho"
__UINT_LEAST16_FMTu__ "hu"
__UINT_LEAST16_FMTx__ "hx"
__UINT_LEAST16_MAX__ 65535
__UINT_LEAST16_TYPE__ unsigned short
__UINT_LEAST32_FMTX__ "X"
__UINT_LEAST32_FMTo__ "o"
__UINT_LEAST32_FMTu__ "u"
__UINT_LEAST32_FMTx__ "x"
__UINT_LEAST32_MAX__ 4294967295U
__UINT_LEAST32_TYPE__ unsigned int
__UINT_LEAST8_FMTX__ "hhX"
__UINT_LEAST8_FMTo__ "hho"
__UINT_LEAST8_FMTu__ "hhu"
__UINT_LEAST8_FMTx__ "hhx"
__UINT_LEAST8_MAX__ 255
__UINT_LEAST8_TYPE__ unsigned char
__VERSION__ "Clang 24.0.0git"
__WCHAR_MAX__ 2147483647
__WCHAR_MIN__ (-__WCHAR_MAX__ - 1)
__WCHAR_TYPE__ int
__WCHAR_WIDTH__ 32
__WINT_WIDTH__ 32
__clang__ 1
__clang_literal_encoding__ "UTF-8"
__clang_major__ 24
__clang_minor__ 0
__clang_patchlevel__ 0
__clang_version__ "24.0.0git "
__clang_wide_literal_encoding__ "UTF-32"
__llvm__ 1
)"},
{0xffc00, R"(TARGET_IPHONE_SIMULATOR 0
TARGET_OS_DRIVERKIT 0
TARGET_OS_EMBEDDED 0
TARGET_OS_FIRMWARE 0
TARGET_OS_IOS 0
TARGET_OS_IPHONE 0
TARGET_OS_LINUX 0
TARGET_OS_MAC 1
TARGET_OS_MACCATALYST 0
TARGET_OS_NANO 0
TARGET_OS_OSX 1
TARGET_OS_SIMULATOR 0
TARGET_OS_TV 0
TARGET_OS_UEFI 0
TARGET_OS_UIKITFORMAC 0
TARGET_OS_UNIX 0
TARGET_OS_VISION 0
TARGET_OS_WATCH 0
TARGET_OS_WIN32 0
TARGET_OS_WINDOWS 0
__AARCH64EL__ 1
__AARCH64_CMODEL_SMALL__ 1
__APPLE_CC__ 6000
__APPLE__ 1
__ARM64_ARCH_8__ 1
__ARM_64BIT_STATE 1
__ARM_ACLE 202420
__ARM_ACLE_VERSION(year,quarter,patch) (100 * (year) + 10 * (quarter) + (patch))
__ARM_ALIGN_MAX_STACK_PWR 4
__ARM_ARCH 8
__ARM_ARCH_ISA_A64 1
__ARM_ARCH_PROFILE 'A'
__ARM_FEATURE_AES 1
__ARM_FEATURE_ATOMICS 2
__ARM_FEATURE_CLZ 1
__ARM_FEATURE_COMPLEX 1
__ARM_FEATURE_CRC32 1
__ARM_FEATURE_CRYPTO 1
__ARM_FEATURE_DIRECTED_ROUNDING 1
__ARM_FEATURE_DIV 1
__ARM_FEATURE_DOTPROD 1
__ARM_FEATURE_FMA 1
__ARM_FEATURE_FP16_FML 1
__ARM_FEATURE_FP16_SCALAR_ARITHMETIC 1
__ARM_FEATURE_FP16_VECTOR_ARITHMETIC 1
__ARM_FEATURE_IDIV 1
__ARM_FEATURE_JCVT 1
__ARM_FEATURE_LDREX 0xF
__ARM_FEATURE_NUMERIC_MAXMIN 1
__ARM_FEATURE_PAUTH 1
__ARM_FEATURE_QRDMX 1
__ARM_FEATURE_RCPC 1
__ARM_FEATURE_SHA2 1
__ARM_FEATURE_SHA3 1
__ARM_FEATURE_SHA512 1
__ARM_FEATURE_UNALIGNED 1
__ARM_FP 0xE
__ARM_FP16_ARGS 1
__ARM_FP16_FORMAT_IEEE 1
__ARM_PCS_AAPCS64 1
__ARM_PREFETCH_RANGE 1
__ARM_SIZEOF_MINIMAL_ENUM 4
__ARM_SIZEOF_WCHAR_T 4
__ARM_STATE_ZA 1
__ARM_STATE_ZT0 1
__BIGGEST_ALIGNMENT__ 8
__DYNAMIC__ 1
__FP_FAST_FMA 1
__FP_FAST_FMAF 1
__FUNCTION_MULTI_VERSIONING_SUPPORT_LEVEL 202430
__GCC_DESTRUCTIVE_SIZE 128
__GCC_HAVE_SYNC_COMPARE_AND_SWAP_16 1
__HAVE_FUNCTION_MULTI_VERSIONING 1
__INT64_C(c) c##LL
__INT64_C_SUFFIX__ LL
__INT64_FMTd__ "lld"
__INT64_FMTi__ "lli"
__INT64_MAX__ 9223372036854775807LL
__INT64_TYPE__ long long int
__INT_FAST64_FMTd__ "lld"
__INT_FAST64_FMTi__ "lli"
__INT_FAST64_MAX__ 9223372036854775807LL
__INT_FAST64_TYPE__ long long int
__INT_LEAST64_FMTd__ "lld"
__INT_LEAST64_FMTi__ "lli"
__INT_LEAST64_MAX__ 9223372036854775807LL
__INT_LEAST64_TYPE__ long long int
__LDBL_DECIMAL_DIG__ 17
__LDBL_DENORM_MIN__ 4.9406564584124654e-324L
__LDBL_DIG__ 15
__LDBL_EPSILON__ 2.2204460492503131e-16L
__LDBL_MANT_DIG__ 53
__LDBL_MAX_10_EXP__ 308
__LDBL_MAX_EXP__ 1024
__LDBL_MAX__ 1.7976931348623157e+308L
__LDBL_MIN_10_EXP__ (-307)
__LDBL_MIN_EXP__ (-1021)
__LDBL_MIN__ 2.2250738585072014e-308L
__LDBL_NORM_MAX__ 1.7976931348623157e+308L
__MACH__ 1
__OBJC_BOOL_IS_BOOL 1
__SIZEOF_LONG_DOUBLE__ 8
__STDC_NO_THREADS__ 1
__UINT64_C(c) c##ULL
__UINT64_C_SUFFIX__ ULL
__UINT64_FMTX__ "llX"
__UINT64_FMTo__ "llo"
__UINT64_FMTu__ "llu"
__UINT64_FMTx__ "llx"
__UINT64_MAX__ 18446744073709551615ULL
__UINT64_TYPE__ long long unsigned int
__UINT_FAST64_FMTX__ "llX"
__UINT_FAST64_FMTo__ "llo"
__UINT_FAST64_FMTu__ "llu"
__UINT_FAST64_FMTx__ "llx"
__UINT_FAST64_MAX__ 18446744073709551615ULL
__UINT_FAST64_TYPE__ long long unsigned int
__UINT_LEAST64_FMTX__ "llX"
__UINT_LEAST64_FMTo__ "llo"
__UINT_LEAST64_FMTu__ "llu"
__UINT_LEAST64_FMTx__ "llx"
__UINT_LEAST64_MAX__ 18446744073709551615ULL
__UINT_LEAST64_TYPE__ long long unsigned int
__USER_LABEL_PREFIX__ _
__WINT_MAX__ 2147483647
__WINT_MIN__ (-__WINT_MAX__ - 1)
__WINT_TYPE__ int
__aarch64__ 1
__arm64 1
__arm64__ 1
__nonnull _Nonnull
__null_unspecified _Null_unspecified
__nullable _Nullable
__strong
__unsafe_unretained
__weak __attribute__((objc_gc(weak)))
)"},
{0x3ff, R"(__BIGGEST_ALIGNMENT__ 16
__ELF__ 1
__FLOAT128__ 1
__FXSR__ 1
__GCC_DESTRUCTIVE_SIZE 64
__GCC_HAVE_DWARF2_CFI_ASM 1
__INT64_C(c) c##L
__INT64_C_SUFFIX__ L
__INT64_FMTd__ "ld"
__INT64_FMTi__ "li"
__INT64_MAX__ 9223372036854775807L
__INT64_TYPE__ long int
__INT_FAST64_FMTd__ "ld"
__INT_FAST64_FMTi__ "li"
__INT_FAST64_MAX__ 9223372036854775807L
__INT_FAST64_TYPE__ long int
__INT_LEAST64_FMTd__ "ld"
__INT_LEAST64_FMTi__ "li"
__INT_LEAST64_MAX__ 9223372036854775807L
__INT_LEAST64_TYPE__ long int
__LDBL_DECIMAL_DIG__ 21
__LDBL_DENORM_MIN__ 3.64519953188247460253e-4951L
__LDBL_DIG__ 18
__LDBL_EPSILON__ 1.08420217248550443401e-19L
__LDBL_MANT_DIG__ 64
__LDBL_MAX_10_EXP__ 4932
__LDBL_MAX_EXP__ 16384
__LDBL_MAX__ 1.18973149535723176502e+4932L
__LDBL_MIN_10_EXP__ (-4931)
__LDBL_MIN_EXP__ (-16381)
__LDBL_MIN__ 3.36210314311209350626e-4932L
__LDBL_NORM_MAX__ 1.18973149535723176502e+4932L
__MMX__ 1
__NO_MATH_INLINES 1
__OBJC_BOOL_IS_BOOL 0
__SEG_FS 1
__SEG_GS 1
__SIZEOF_FLOAT128__ 16
__SIZEOF_LONG_DOUBLE__ 16
__SSE2_MATH__ 1
__SSE2__ 1
__SSE_MATH__ 1
__SSE__ 1
__UINT64_C(c) c##UL
__UINT64_C_SUFFIX__ UL
__UINT64_FMTX__ "lX"
__UINT64_FMTo__ "lo"
__UINT64_FMTu__ "lu"
__UINT64_FMTx__ "lx"
__UINT64_MAX__ 18446744073709551615UL
__UINT64_TYPE__ long unsigned int
__UINT_FAST64_FMTX__ "lX"
__UINT_FAST64_FMTo__ "lo"
__UINT_FAST64_FMTu__ "lu"
__UINT_FAST64_FMTx__ "lx"
__UINT_FAST64_MAX__ 18446744073709551615UL
__UINT_FAST64_TYPE__ long unsigned int
__UINT_LEAST64_FMTX__ "lX"
__UINT_LEAST64_FMTo__ "lo"
__UINT_LEAST64_FMTu__ "lu"
__UINT_LEAST64_FMTx__ "lx"
__UINT_LEAST64_MAX__ 18446744073709551615UL
__UINT_LEAST64_TYPE__ long unsigned int
__USER_LABEL_PREFIX__
__WINT_MAX__ 4294967295U
__WINT_MIN__ 0U
__WINT_TYPE__ unsigned int
__WINT_UNSIGNED__ 1
__amd64 1
__amd64__ 1
__code_model_small__ 1
__gnu_linux__ 1
__k8 1
__k8__ 1
__linux 1
__linux__ 1
__seg_fs __attribute__((address_space(257)))
__seg_gs __attribute__((address_space(256)))
__tune_k8__ 1
__unix 1
__unix__ 1
__x86_64 1
__x86_64__ 1
)"},
{0xfc3f0, R"(__DEPRECATED 1
__GNUG__ 4
__GXX_EXPERIMENTAL_CXX0X__ 1
__GXX_WEAK__ 1
__STDCPP_DEFAULT_NEW_ALIGNMENT__ 16UL
__STDCPP_THREADS__ 1
__cpp_alias_templates 200704L
__cpp_attributes 200809L
__cpp_auto_cast 202110L
__cpp_constexpr_in_decltype 201711L
__cpp_decltype 200707L
__cpp_delegating_constructors 200604L
__cpp_deleted_function 202403L
__cpp_impl_destroying_delete 201806L
__cpp_inheriting_constructors 201511L
__cpp_initializer_lists 200806L
__cpp_lambdas 200907L
__cpp_named_character_escapes 202606L
__cpp_nsdmi 200809L
__cpp_pack_indexing 202311L
__cpp_placeholder_variables 202306L
__cpp_pp_embed 202502L
__cpp_raw_strings 200710L
__cpp_ref_qualifiers 200710L
__cpp_rvalue_references 200610L
__cpp_static_assert 202306L
__cpp_static_call_operator 202207L
__cpp_template_template_args 201611L
__cpp_unicode_characters 200704L
__cpp_unicode_literals 200710L
__cpp_user_defined_literals 200809L
__cpp_variadic_friend 202403L
__cpp_variadic_templates 200704L
__private_extern__ extern
)"},
{0x2008, R"(__CHAR8_TYPE__ unsigned char
__SIZE_FMTB__ "lB"
__SIZE_FMTb__ "lb"
__STDC_VERSION__ 202311L
__UINT16_FMTB__ "hB"
__UINT16_FMTb__ "hb"
__UINT32_FMTB__ "B"
__UINT32_FMTb__ "b"
__UINT8_FMTB__ "hhB"
__UINT8_FMTb__ "hhb"
__UINTMAX_FMTB__ "lB"
__UINTMAX_FMTb__ "lb"
__UINTPTR_FMTB__ "lB"
__UINTPTR_FMTb__ "lb"
__UINT_FAST16_FMTB__ "hB"
__UINT_FAST16_FMTb__ "hb"
__UINT_FAST32_FMTB__ "B"
__UINT_FAST32_FMTb__ "b"
__UINT_FAST8_FMTB__ "hhB"
__UINT_FAST8_FMTb__ "hhb"
__UINT_LEAST16_FMTB__ "hB"
__UINT_LEAST16_FMTb__ "hb"
__UINT_LEAST32_FMTB__ "B"
__UINT_LEAST32_FMTb__ "b"
__UINT_LEAST8_FMTB__ "hhB"
__UINT_LEAST8_FMTb__ "hhb"
)"},
{0xf03c0, R"(__cpp_aggregate_bases 201603L
__cpp_capture_star_this 201603L
__cpp_deduction_guides 201703L
__cpp_enumerator_attributes 201411L
__cpp_fold_expressions 201603L
__cpp_guaranteed_copy_elision 201606L
__cpp_hex_float 201603L
__cpp_if_constexpr 201606L
__cpp_inline_variables 201606L
__cpp_namespace_attributes 201411L
__cpp_nested_namespace_definitions 201411L
__cpp_noexcept_function_type 201510L
__cpp_nontype_template_args 201411L
__cpp_nontype_template_parameter_auto 201606L
__cpp_structured_bindings 202411L
__cpp_template_auto 201606L
__cpp_variadic_using 201611L
)"},
{0xe0380, R"(__cpp_aggregate_paren_init 201902L
__cpp_concepts 202002
__cpp_conditional_explicit 201806L
__cpp_consteval 202211L
__cpp_constexpr_dynamic_alloc 201907L
__cpp_constinit 201907L
__cpp_designated_initializers 201707L
__cpp_generic_lambdas 201707L
__cpp_impl_coroutine 201902L
__cpp_impl_three_way_comparison 201907L
__cpp_init_captures 201803L
__cpp_modules 1
__cpp_using_enum 201907L
)"},
{0xf83e0, R"(__cpp_aggregate_nsdmi 201304L
__cpp_binary_literals 201304L
__cpp_decltype_auto 201304L
__cpp_digit_separators 201309L
__cpp_return_type_deduction 201304L
__cpp_variable_templates 201304L
)"},
{0x8, R"(__UINT64_FMTB__ "lB"
__UINT64_FMTb__ "lb"
__UINT_FAST64_FMTB__ "lB"
__UINT_FAST64_FMTb__ "lb"
__UINT_LEAST64_FMTB__ "lB"
__UINT_LEAST64_FMTb__ "lb"
)"},
{0xc0300, R"(__cpp_explicit_this_parameter 202110L
__cpp_if_consteval 202106L
__cpp_implicit_move 202207L
__cpp_multidimensional_subscript 202211L
__cpp_range_based_for 202211L
__cpp_size_t_suffix 202011L
)"},
{0x2000, R"(__UINT64_FMTB__ "llB"
__UINT64_FMTb__ "llb"
__UINT_FAST64_FMTB__ "llB"
__UINT_FAST64_FMTb__ "llb"
__UINT_LEAST64_FMTB__ "llB"
__UINT_LEAST64_FMTb__ "llb"
)"},
{0x4010, R"(__cplusplus 201103L
__cpp_constexpr 200704
)"},
{0x8020, R"(__cplusplus 201402L
__cpp_constexpr 201304L
)"},
{0x18060, R"(__cpp_generic_lambdas 201304L
__cpp_init_captures 201304L
)"},
{0x10040, R"(__cplusplus 201703L
__cpp_constexpr 201603L
)"},
{0x20080, R"(__cplusplus 202002L
__cpp_constexpr 202002L
)"},
{0x40100, R"(__cplusplus 202302L
__cpp_constexpr 202211L
)"},
{0x80200, R"(__cplusplus 202400L
__cpp_constexpr 202406L
)"},
{0x401, R"(__STDC_VERSION__ 199901L
)"},
{0x802, R"(__STDC_VERSION__ 201112L
)"},
{0x1004, R"(__STDC_VERSION__ 201710L
)"},
{0x3f0, R"(_GNU_SOURCE 1
)"},
{0xc030, R"(__cpp_range_based_for 200907
)"},
{0x300c0, R"(__cpp_range_based_for 201603L
)"},
};
// clang-format on

std::string predefinedMacros(const PredefineOptions &o) {
  std::string text;
  text.reserve(1 << 15);
  auto define = [&](std::string_view macro) { text.append("#define ").append(macro).push_back('\n'); };
  for (const Group &g : groups)
    if (g.standards >> (o.lang.standard + (o.target.isMacOS() ? 10 : 0)) & 1)
      for (size_t pos = 0; pos != g.macros.size();) {
        size_t end = g.macros.find('\n', pos);
        const std::string_view macro = g.macros.substr(pos, end - pos);
        const bool is_absent = (!o.target_os && macro.starts_with("TARGET_")) ||
                               (o.no_sse && (macro.starts_with("__SSE") || macro.starts_with("__FLT16_"))) ||
                               (o.no_mmx && macro == "__MMX__ 1") ||
                               (o.is_x86_64_v2 && macro.find("k8") != macro.npos) ||
                               (o.is_kernel_model && macro == "__code_model_small__ 1") ||
                               (!o.unwind_tables && macro == "__GCC_HAVE_DWARF2_CFI_ASM 1");
        if (!is_absent)
          define(macro);
        pos = end + 1;
      }
  define("__lamvil__ 1");
  // Code asks for the width before it uses a wider type, which only clang has.
  define(o.has_fallback ? "__BITINT_MAXWIDTH__ 8388608" : "__BITINT_MAXWIDTH__ 128");
  bool is_cxx = o.lang.isCXX();
  if (is_cxx && o.lang.gnu && !o.target.isMacOS())
    define("__GLIBCXX_BITSIZE_INT_N_0 128"), define("__GLIBCXX_TYPE_INT_N_0 __int128");
  if (o.opt_level)
    define("__OPTIMIZE__ 1");
  if (o.no_inline)
    define("__NO_INLINE__ 1");
  if (o.optimizes_size)
    define("__OPTIMIZE_SIZE__ 1");
  define(o.fast_math ? "__FINITE_MATH_ONLY__ 1" : "__FINITE_MATH_ONLY__ 0");
  if (o.fast_math)
    define("__FAST_MATH__ 1");
  define(o.hosted ? "__STDC_HOSTED__ 1" : "__STDC_HOSTED__ 0");
  if (!o.math_errno)
    define("__NO_MATH_ERRNO__ 1");
  bool gnu_inline = is_cxx || o.gnu89_inline;
  define(gnu_inline ? "__GNUC_GNU_INLINE__ 1" : "__GNUC_STDC_INLINE__ 1");
  if (!o.lang.gnu)
    define("__STRICT_ANSI__ 1");
  else if (!o.target.isMacOS())
    define("linux 1"), define("unix 1");
  if (o.target.isMacOS()) {
    const unsigned version = (o.target.macos_version >> 8) * 100 + (o.target.macos_version & 255);
    define("__ENVIRONMENT_MAC_OS_X_VERSION_MIN_REQUIRED__ " + std::to_string(version) + "00");
    define("__ENVIRONMENT_OS_VERSION_MIN_REQUIRED__ " + std::to_string(version) + "00");
  }
  if (const int level = o.stack_protector < 0 ? o.target.isMacOS() : o.stack_protector) {
    constexpr const char *names[] = {"__SSP__ 1", "__SSP_STRONG__ 2", "__SSP_ALL__ 3"};
    define(names[level - 1]);
  }
  if (o.is_kernel_model)
    define("__code_model_kernel__ 1");
  if (o.is_x86_64_v2)
    define("__LAHF_SAHF__ 1");
  if (o.cx16)
    define("__GCC_HAVE_SYNC_COMPARE_AND_SWAP_16 1");
  for (const X86Extension &e : x86_extensions)
    if ((o.x86_features & e.bits) == e.bits)
      define(e.macro);
  for (size_t i = 0; i != std::size(x86_intrinsic_extensions); ++i)
    if (o.x86_intrinsic_extensions >> i & 1) {
      std::string name(x86_intrinsic_extensions[i].name);
      for (char &c : name)
        c = c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
      define("__" + name + "__ 1");
    }
  if (const std::string name(o.x86_processor); !name.empty())
    for (const std::string &macro : {"__" + name, "__" + name + "__", "__tune_" + name + "__"})
      define(macro + " 1");
  if (o.shstk)
    define("__SHSTK__ 1");
  if (o.cf_protection)
    define("__CET__ " + std::to_string(o.cf_protection));
  if (o.pic_level)
    for (const char *name : {"__pic__ ", "__PIC__ ", "__pie__ ", "__PIE__ "})
      if (o.is_pie || name[4] == 'c' || name[4] == 'C')
        define(name + std::to_string(o.pic_level));
  if (o.exceptions)
    define("__EXCEPTIONS 1");
  if (is_cxx && o.exceptions)
    define("__cpp_exceptions 199711L");
  if (is_cxx && o.rtti)
    define("__GXX_RTTI 1"), define("__cpp_rtti 199711L");
  if (is_cxx && o.threadsafe_statics)
    define("__cpp_threadsafe_static_init 200806L");
  if (o.lang.hasChar8())
    define("__cpp_char8_t 202207L");
  if (o.lang.hasChar8() || o.lang.standard == LangOptions::C23)
    define("__CLANG_ATOMIC_CHAR8_T_LOCK_FREE 2"), define("__GCC_ATOMIC_CHAR8_T_LOCK_FREE 2");
  if (o.lang.hasAlignedNew())
    define("__cpp_aligned_new 201606L");
  if (o.sized_deallocation)
    define("__cpp_sized_deallocation 201309L");
  if (o.unsigned_char)
    define("__CHAR_UNSIGNED__ 1");
  if (o.pthread)
    define("_REENTRANT 1");
  if (o.lang.short_wchar) {
    for (const char *name : {"__SIZEOF_WCHAR_T__", "__WCHAR_MAX__", "__WCHAR_MIN__", "__WCHAR_TYPE__", "__WCHAR_WIDTH__",
                             "__clang_wide_literal_encoding__"})
      text.append("#undef ").append(name).push_back('\n');
    define("__SIZEOF_WCHAR_T__ 2"), define("__WCHAR_MAX__ 65535"), define("__WCHAR_MIN__ 0");
    define("__WCHAR_TYPE__ unsigned short"), define("__WCHAR_UNSIGNED__ 1"), define("__WCHAR_WIDTH__ 16");
    define("__clang_wide_literal_encoding__ \"UTF-16\"");
  }
  return text;
}
} // namespace lamvil
