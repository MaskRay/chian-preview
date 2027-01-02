#pragma once
#include <cstdint>
#include <string_view>

namespace lamvil {
// An instruction with a VEX or EVEX prefix. The operands are in the order of AT&T syntax.
struct VexRow {
  std::string_view name;
  // `ext` is the reg field of Shift and Digit.
  uint8_t prefix, map, byte, ext;
  enum : uint8_t {
    None,  // no operand
    Load,  // rm, reg
    Store, // reg, memory
    Masks, // mask, reg
    Part,  // memory or, for less than 16 bytes, an xmm register; reg
    Digit, // rm, other: general registers; `ext` is the reg field
    // These have three operands.
    Three,   // rm, other, reg
    Compare, // Three, whose result with EVEX is a mask
    Shift,   // immediate, rm, other
    General, // Three with general registers
    Count,   // other, rm, reg: general registers
    Blend,   // a register in a byte behind the instruction, rm, other, reg
  } operands;
  enum : uint8_t { VEX = 1, EVEX = 2, Both = 3 } prefixes;
  // EVEX.W
  bool is_wide = false;
  // The bytes that are loaded, or 0 for a whole vector.
  uint8_t size = 0;
};

constexpr VexRow vex_rows[] = {
    {"vmovups", 0, 1, 0x10, 0, VexRow::Load, VexRow::Both},
    {"vmovups", 0, 1, 0x11, 0, VexRow::Store, VexRow::Both},
    {"vmovaps", 0, 1, 0x28, 0, VexRow::Load, VexRow::Both},
    {"vmovaps", 0, 1, 0x29, 0, VexRow::Store, VexRow::Both},
    {"vmovapd", 0x66, 1, 0x28, 0, VexRow::Load, VexRow::Both, true},
    {"vmovapd", 0x66, 1, 0x29, 0, VexRow::Store, VexRow::Both, true},
    {"vmovdqu", 0xf3, 1, 0x6f, 0, VexRow::Load, VexRow::VEX},
    {"vmovdqu", 0xf3, 1, 0x7f, 0, VexRow::Store, VexRow::VEX},
    {"vmovdqa", 0x66, 1, 0x6f, 0, VexRow::Load, VexRow::VEX},
    {"vmovdqa", 0x66, 1, 0x7f, 0, VexRow::Store, VexRow::VEX},
    {"vmovdqa64", 0x66, 1, 0x6f, 0, VexRow::Load, VexRow::EVEX, true},
    {"vmovdqa64", 0x66, 1, 0x7f, 0, VexRow::Store, VexRow::EVEX, true},
    {"vmovntdq", 0x66, 1, 0xe7, 0, VexRow::Store, VexRow::Both},
    {"vmovntdqa", 0x66, 2, 0x2a, 0, VexRow::Load, VexRow::Both},
    {"vxorps", 0, 1, 0x57, 0, VexRow::Three, VexRow::Both},
    {"vpxor", 0x66, 1, 0xef, 0, VexRow::Three, VexRow::VEX},
    {"vpxorq", 0x66, 1, 0xef, 0, VexRow::Three, VexRow::EVEX, true},
    {"vpand", 0x66, 1, 0xdb, 0, VexRow::Three, VexRow::VEX},
    {"vpandq", 0x66, 1, 0xdb, 0, VexRow::Three, VexRow::EVEX, true},
    {"vpor", 0x66, 1, 0xeb, 0, VexRow::Three, VexRow::VEX},
    {"vpaddb", 0x66, 1, 0xfc, 0, VexRow::Three, VexRow::Both},
    {"vpshufb", 0x66, 2, 0x00, 0, VexRow::Three, VexRow::Both},
    {"vpcmpgtb", 0x66, 1, 0x64, 0, VexRow::Compare, VexRow::Both},
    {"vpcmpeqb", 0x66, 1, 0x74, 0, VexRow::Compare, VexRow::Both},
    {"vpblendvb", 0x66, 3, 0x4c, 0, VexRow::Blend, VexRow::VEX},
    // And vpsllvq, vpsrlvq
    {"vpsllvd", 0x66, 2, 0x47, 0, VexRow::Three, VexRow::VEX},
    {"vpsrlvd", 0x66, 2, 0x45, 0, VexRow::Three, VexRow::VEX},
    {"vpsravd", 0x66, 2, 0x46, 0, VexRow::Three, VexRow::VEX},
    {"vptest", 0x66, 2, 0x17, 0, VexRow::Load, VexRow::VEX},
    {"vpsraw", 0x66, 1, 0x71, 4, VexRow::Shift, VexRow::Both},
    {"vpsrlw", 0x66, 1, 0x71, 2, VexRow::Shift, VexRow::Both},
    {"vpsllw", 0x66, 1, 0x71, 6, VexRow::Shift, VexRow::Both},
    {"vpmovm2b", 0xf3, 2, 0x28, 0, VexRow::Masks, VexRow::EVEX},
    {"vpbroadcastb", 0x66, 2, 0x78, 0, VexRow::Part, VexRow::Both, false, 1},
    {"vbroadcasti128", 0x66, 2, 0x5a, 0, VexRow::Part, VexRow::VEX, false, 16},
    {"vbroadcasti64x2", 0x66, 2, 0x5a, 0, VexRow::Part, VexRow::EVEX, true, 16},
    {"vzeroupper", 0, 1, 0x77, 0, VexRow::None, VexRow::VEX},
    {"mulx", 0xf2, 2, 0xf6, 0, VexRow::General, VexRow::VEX},
    {"andn", 0, 2, 0xf2, 0, VexRow::General, VexRow::VEX},
    {"blsr", 0, 2, 0xf3, 1, VexRow::Digit, VexRow::VEX},
    {"shlx", 0x66, 2, 0xf7, 0, VexRow::Count, VexRow::VEX},
    {"shrx", 0xf2, 2, 0xf7, 0, VexRow::Count, VexRow::VEX},
    {"sarx", 0xf3, 2, 0xf7, 0, VexRow::Count, VexRow::VEX},
    {"pdep", 0xf2, 2, 0xf5, 0, VexRow::General, VexRow::VEX},
    {"pext", 0xf3, 2, 0xf5, 0, VexRow::General, VexRow::VEX},
};
} // namespace lamvil
