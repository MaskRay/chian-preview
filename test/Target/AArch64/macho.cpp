// Sections, symbols, relocations and unwind information of Mach-O files.
// RUN: lamvil++ -fno-clang --target=arm64-apple-macosx15.2 -c %s -o %t.o
// RUN: lamvil++ -fno-clang --target=arm64-apple-macosx15.2 -funwind-tables -fno-define-target-os-macros -DNO_TARGET_OS -c %s -o /dev/null
// RUN: llvm-objdump --macho --private-headers %t.o | FileCheck %s --check-prefix=HEADER
// RUN: llvm-objdump --macho --syms -r --unwind-info %t.o | FileCheck %s
// RUN: llvm-objdump -s --section=__cfstring --section=__ustring %t.o | FileCheck %s --check-prefix=WIDE
// Only libstdc++ knows names of types with a star.
// RUN: grep -qa 'Z5localvE4Type' %t.o
// RUN: not grep -qa '\*Z' %t.o
// The callee destroys an Owned.
// RUN: not grep -qa OwnedD1Ev %t.o
#if defined(TARGET_OS_MAC) == defined(NO_TARGET_OS)
#error TARGET_OS_MAC
#endif
#if !defined __arm64__ || !defined __APPLE__ || defined __linux__ || __ENVIRONMENT_OS_VERSION_MIN_REQUIRED__ != 150200
#error "macros of another target"
#endif
namespace std { struct type_info; }
// Unlike on Linux, a packed class packs its bases.
struct Aligned { long l; int i; };
struct __attribute__((packed)) PackedBase : Aligned { char c; };
struct __attribute__((packed)) PackedVirtualBase : virtual Aligned { char c; };
static_assert(sizeof(PackedBase) == 17 && alignof(PackedBase) == 1);
static_assert(sizeof(PackedVirtualBase) == 25 && alignof(PackedVirtualBase) == 1);
// <os/log.h> wants to see the first one.
static_assert(__has_builtin(__builtin_os_log_format) && __has_builtin(__builtin___CFStringMakeConstantString));
extern const void *const cf_string = __builtin___CFStringMakeConstantString("constant" " string");
// As UTF-16, up to what is not UTF-8.
extern const void *const cf_wide = __builtin___CFStringMakeConstantString("a\0\u00e9\U0001F600\xff" "b");
const std::type_info &local() { struct Type {}; return typeid(Type); }
static_assert(sizeof(long double) == 8 && !__is_same(long double, double) && char(-1) < 0);
static_assert(__is_same(__builtin_va_list, char *));

// A thread-local variable has a descriptor, which refers to its initial value.
extern "C" int puts(const char *);
struct T { ~T(); };
void may_throw();
thread_local int counter = 5;
int zero[100], data = 3;
extern const int *const pointer = &data;
inline int shared = 4;
struct V { virtual int f(); };
int V::f() { return 1; }
T global;
int *reads() { ++counter; return &shared; }
void cleans() { T t; may_throw(); puts("text"); }
struct __attribute__((trivial_abi)) Owned { long a[3]; Owned(const Owned &); ~Owned(); };
void takes(Owned) noexcept;
void passes(Owned &o) { takes(o); }
template <class> struct Dynamic { virtual int f() { return 1; } };
template struct Dynamic<int>;
const std::type_info &plain() { return typeid(Owned); }
__attribute__((destructor)) static void at_exit() { puts("exit"); }

// WIDE: d0070000 00000000 {{.*}}
// WIDE-NEXT: 00000000 00000000 05000000
// WIDE: 61000000 e9003dd8 00de0000

// HEADER-DAG: sectname __text
// HEADER-DAG: sectname __cstring
// HEADER-DAG: sectname __thread_vars
// HEADER-DAG: sectname __thread_data
// HEADER-DAG: sectname __mod_init_func
// HEADER-DAG: sectname __gcc_except_tab
// HEADER-DAG: sectname __compact_unwind
// HEADER-NOT: __mod_term_func
// HEADER:     cmd LC_BUILD_VERSION
// HEADER:     platform macos
// HEADER:     minos 15.2

// CHECK-DAG: BR26 {{.*}} __Z9may_throwv
// CHECK-DAG: TLVLDP {{.*}} _counter
// CHECK-DAG: TLVLDPOF{{.*}} _counter
// CHECK-DAG: GOTLDP {{.*}} _shared
// CHECK-DAG: Relocation information (__DATA,__cfstring) 4 entries
// CHECK-DAG: UNSIGND {{.*}} ___CFConstantStringClassReference
// CHECK-DAG: BR26 {{.*}} ___cxa_atexit

// Destructor functions are registered last, so that they run before the destructors of variables.
// CHECK-DAG: Relocation information (__DATA,__mod_init_func) 2 entries
// CHECK-DAG: 00000000 {{.*}} __GLOBAL__sub_I_macho.cpp
// CHECK-DAG: 00000008 {{.*}} ___register_dtor.at_exit

// Other images have their own type information of a class, but may use that of an explicit instantiation.
// CHECK-DAG: w     O __DATA,__const .hidden __ZTI5Owned
// CHECK-DAG: w     O __DATA,__const __ZTI7DynamicIiE

// CHECK-DAG: g     O __DATA,__thread_vars _counter
// CHECK-DAG: l     O __DATA,__thread_data _counter$tlv$init
// CHECK-DAG: g     O __DATA,__data _data
// CHECK-DAG: w    O __DATA,__data _shared
// CHECK-DAG: *UND* {{.*}}__ZTVN10__cxxabiv117__class_type_infoE

// CHECK: Contents of __compact_unwind section:
// CHECK:       compact encoding: 0x04000000
// CHECK:       compact encoding: 0x44000000
// CHECK-NEXT:  personality function: {{.*}} ___gxx_personality_v0
// CHECK-NEXT:  LSDA:
