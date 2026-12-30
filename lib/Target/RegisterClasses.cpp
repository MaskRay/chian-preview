//===- RegisterClasses.cpp - The register classes of all targets ----------===//
#include "Target/AArch64/Registers.h"
#include "Target/X86/Registers.h"

namespace lamvil::mir {
constexpr PhysReg x86_gp[] = {X86::RAX, X86::RCX, X86::RDX, X86::RSI, X86::RDI, X86::R8,  X86::R9,  X86::R10,
                              X86::R11, X86::RBX, X86::R14, X86::R15, X86::R12, X86::R13, X86::RBP, X86::RSP};
constexpr PhysReg x86_tail_call[] = {X86::RAX, X86::RCX, X86::RDX, X86::RSI, X86::RDI, X86::R8, X86::R9, X86::R11};
constexpr PhysReg x86_xmm[] = {17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32};
static_assert(x86_xmm[0] == X86::XMM0 && x86_xmm[15] == X86::XMM15);

// Arguments first, then what a call changes, then what the function has to keep.
constexpr PhysReg a64_gp[] = {1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13,
                              14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26};
static_assert(a64_gp[0] == A64::X0 && a64_gp[15] == A64::X15 && a64_gp[25] == A64::X28);
constexpr PhysReg a64_gp_sp[] = {1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13,     14,
                                 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, A64::SP};
constexpr PhysReg a64_tail_call[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
constexpr PhysReg a64_fp[] = {28, 29, 30, 31, 32, 33, 34, 35, 44, 45, 46, 47, 48, 49, 50, 51,
                              52, 53, 54, 55, 56, 57, 58, 59, 36, 37, 38, 39, 40, 41, 42, 43};
static_assert(a64_fp[0] == A64::V0 && a64_fp[23] == A64::V31 && a64_fp[24] == A64::V8 && a64_fp[31] == A64::V15);
constexpr PhysReg a64_vector[] = {28, 29, 30, 31, 32, 33, 34, 35, 44, 45, 46, 47,
                                  48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59};

template <size_t n> static constexpr RegUnits unitsOf(const PhysReg (&members)[n]) {
  uint64_t bits = 0;
  for (PhysReg r : members)
    bits |= uint64_t(1) << r;
  return RegUnits(bits);
}
#define CLASS(Name, Members, Whole, Part) {Name, Members, unitsOf(Members), Whole, Part}

constexpr RegisterClass register_classes[] = {
    // In the order of X86::RegClass.
    CLASS("gr64", x86_gp, X86::GR64, sub_none),
    CLASS("gr64_tc", x86_tail_call, X86::GR64_TC, sub_none),
    CLASS("vr128", x86_xmm, X86::VR128, sub_none),
    CLASS("gr8", x86_gp, X86::GR64, sub_8bit),
    CLASS("gr16", x86_gp, X86::GR64, sub_16bit),
    CLASS("gr32", x86_gp, X86::GR64, sub_32bit),
    CLASS("fr32", x86_xmm, X86::VR128, sub_none),
    CLASS("fr64", x86_xmm, X86::VR128, sub_none),
    // In the order of A64::RegClass.
    CLASS("x", a64_gp, A64::GR64, sub_none),
    CLASS("x_tc", a64_tail_call, A64::GR64_TC, sub_none),
    CLASS("f", a64_fp, A64::FR, sub_none),
    CLASS("q", a64_vector, A64::VR128, sub_none),
    CLASS("w", a64_gp, A64::GR64, sub_32bit),
    CLASS("s", a64_fp, A64::FR, sub_none),
    CLASS("d", a64_fp, A64::FR, sub_none),
    CLASS("x_sp", a64_gp_sp, A64::GR64_SP, sub_none),
};

const char *const X86::register_names[] = {
    "none", "rax",  "rcx",  "rdx",   "rbx",   "rsp",   "rbp",   "rsi",   "rdi",   "r8",    "r9",   "r10",
    "r11",  "r12",  "r13",  "r14",   "r15",   "xmm0",  "xmm1",  "xmm2",  "xmm3",  "xmm4",  "xmm5", "xmm6",
    "xmm7", "xmm8", "xmm9", "xmm10", "xmm11", "xmm12", "xmm13", "xmm14", "xmm15", "eflags"};

const char *const A64::register_names[] = {
    "none", "x0",  "x1",  "x2",  "x3",  "x4",  "x5",  "x6",  "x7",  "x8",  "x9",  "x10", "x11", "x12", "x13", "x14",
    "x15",  "x19", "x20", "x21", "x22", "x23", "x24", "x25", "x26", "x27", "x28", "sp",  "v0",  "v1",  "v2",  "v3",
    "v4",   "v5",  "v6",  "v7",  "v8",  "v9",  "v10", "v11", "v12", "v13", "v14", "v15", "v16", "v17", "v18", "v19",
    "v20",  "v21", "v22", "v23", "v24", "v25", "v26", "v27", "v28", "v29", "v30", "v31", "nzcv"};
} // namespace lamvil::mir
