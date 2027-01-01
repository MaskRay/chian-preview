//===- Elf.h - The parts of <elf.h> that lamvil uses ------------*- C++ -*-===//
// macOS has no such header.
#pragma once

#include <cstdint>

namespace lamvil {
constexpr char ELFMAG[] = "\177ELF";
constexpr unsigned SELFMAG = 4;
enum : unsigned { EI_CLASS = 4, EI_DATA = 5, EI_VERSION = 6, EI_OSABI = 7, EI_NIDENT = 16 };
enum : unsigned { ELFCLASS64 = 2, ELFDATA2LSB = 1, EV_CURRENT = 1, ELFOSABI_NONE = 0, ELFOSABI_GNU = 3 };
enum : unsigned { ET_REL = 1, EM_X86_64 = 62, GRP_COMDAT = 1 };
enum : uint32_t {
  SHT_PROGBITS = 1,
  SHT_SYMTAB = 2,
  SHT_STRTAB = 3,
  SHT_RELA = 4,
  SHT_NOTE = 7,
  SHT_NOBITS = 8,
  SHT_INIT_ARRAY = 14,
  SHT_FINI_ARRAY = 15,
  SHT_PREINIT_ARRAY = 16,
  SHT_GROUP = 17,
  SHT_SYMTAB_SHNDX = 18,
  SHT_X86_64_UNWIND = 0x70000001,
};
enum : uint32_t {
  SHF_WRITE = 1 << 0,
  SHF_ALLOC = 1 << 1,
  SHF_EXECINSTR = 1 << 2,
  SHF_MERGE = 1 << 4,
  SHF_STRINGS = 1 << 5,
  SHF_INFO_LINK = 1 << 6,
  SHF_LINK_ORDER = 1 << 7,
  SHF_GROUP = 1 << 9,
  SHF_TLS = 1 << 10,
  SHF_GNU_RETAIN = 1 << 21,
};
enum : unsigned { SHN_UNDEF = 0, SHN_LORESERVE = 0xff00, SHN_ABS = 0xfff1, SHN_COMMON = 0xfff2, SHN_XINDEX = 0xffff };
enum : unsigned { STB_LOCAL = 0, STB_GLOBAL = 1, STB_WEAK = 2, STV_DEFAULT = 0, STV_HIDDEN = 2, STV_PROTECTED = 3 };
enum : unsigned {
  STT_NOTYPE = 0,
  STT_OBJECT = 1,
  STT_FUNC = 2,
  STT_SECTION = 3,
  STT_FILE = 4,
  STT_TLS = 6,
  STT_GNU_IFUNC = 10,
};

constexpr uint8_t ELF64_ST_INFO(unsigned binding, unsigned type) { return binding << 4 | type; }
constexpr uint64_t ELF64_R_INFO(uint64_t symbol, uint32_t type) { return symbol << 32 | type; }

struct Elf64_Ehdr {
  uint8_t e_ident[EI_NIDENT];
  uint16_t e_type, e_machine;
  uint32_t e_version;
  uint64_t e_entry, e_phoff, e_shoff;
  uint32_t e_flags;
  uint16_t e_ehsize, e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx;
};
struct Elf64_Shdr {
  uint32_t sh_name, sh_type;
  uint64_t sh_flags, sh_addr, sh_offset, sh_size;
  uint32_t sh_link, sh_info;
  uint64_t sh_addralign, sh_entsize;
};
struct Elf64_Sym {
  uint32_t st_name;
  uint8_t st_info, st_other;
  uint16_t st_shndx;
  uint64_t st_value, st_size;
};
struct Elf64_Rela {
  uint64_t r_offset, r_info;
  int64_t r_addend;
};
} // namespace lamvil
