// The encodings of instructions for operating systems are those of clang.
// RUN: clang -c %s -o %t.ref.o && lamvil -fno-clang -c %s -o %t.o
// RUN: llvm-objdump -dr --no-addresses %t.ref.o | tail -n +3 > %t.expected && llvm-objdump -dr --no-addresses %t.o | tail -n +3 | diff %t.expected -
// RUN: not lamvil -fno-clang -c -DINVALID='"mov %%ax, %%cr0"' %s 2>&1 | grep "instruction 'mov'"
// RUN: not lamvil -fno-clang -c -DINVALID='"outb %%ax, %%dx"' %s 2>&1 | grep "instruction 'outb'"
// RUN: not lamvil -fno-clang -c -DINVALID='"outb %%al, %%cx"' %s 2>&1 | grep "instruction 'outb'"
// RUN: not lamvil -fno-clang -c -DINVALID='"crc32q %%rax, %%ecx"' %s 2>&1 | grep "instruction 'crc32q'"
// RUN: not lamvil -fno-clang -c -DINVALID='"mov $0x100000000, %%ecx"' %s 2>&1 | grep "instruction 'mov'"
// RUN: not lamvil -fno-clang -c -DINVALID='"ltr %%eax"' %s 2>&1 | grep "instruction 'ltr'"
// RUN: not lamvil -fno-clang -c -DINVALID='"rdrand (%%rax)"' %s 2>&1 | grep "instruction 'rdrand'"
#ifdef INVALID
asm(INVALID);
#else
asm("system:\n"
    "mov %cr0, %rax; movq %cr3, %r9; mov %rdx, %cr4; movq %r10, %cr8; mov %db7, %rcx; mov %r8, %db6\n"
    "movw %ax, %ds; movl %ecx, %es; mov %r9d, %ss; mov %esi, %fs; movw (%rax), %gs; mov 8(%r9), %fs\n"
    "mov %ds, %ax; mov %es, %ecx; movl %gs, %r10d; mov %cs, %rax; movw %fs, (%rax); mov %ss, 8(%r9)\n"
    "inb %dx, %al; inw %dx, %ax; inl %dx, %eax; inb $0x80, %al; inl $4, %eax; in %dx, %al; inl (%dx), %eax; outw %ax, (%dx)\n"
    "outb %al, %dx; outw %ax, %dx; outl %eax, %dx; outb %al, $0xed; outw %ax, $4; rep outsl; rep; insb\n"
    "lar %eax, %ecx; lar (%rax), %cx; lsl %r9d, %r10d; lsl %ax, %cx; verw (%rax); verw %ax; verr %r9w\n"
    "ltr %ax; ltr (%rcx); lldt %r8w; str %eax; str %rax; str (%rax); sldt %cx; sldt %r9\n"
    "sgdt (%rax); sidt 8(%rsp); lgdt (%r9); lidt (%rax,%rcx,4); invlpg (%rdi); invpcid (%rax), %r9\n"
    "rdrand %ax; rdrand %eax; rdrandq %r9; rdseed %rcx; rdpid %rax; rdpid %r9\n"
    "rdfsbase %rax; rdgsbase %r9d; wrfsbase %r10; wrgsbase %ecx; swapgs\n"
    "movnti %eax, (%rcx); movnti %r9, 8(%rax); ljmpl *(%rax); ljmpq *(%rax); lcallw *8(%r9)\n"
    "rdpkru; wrpkru; vmcall; vmmcall; movntdqa (%rax), %xmm0; movntdqa 16(%r9), %xmm12\n"
    "vmread %rax, %r9; vmread %r10, 8(%rcx); vmwrite %r9, %rax; vmwrite (%rcx), %r10; invept (%rax), %r9; invvpid (%r9), %rax\n"
    "vmclear (%rax); vmptrld (%r9); vmptrst 8(%rax); vmxon (%rcx); vmxoff; vmlaunch; vmresume; vmfunc; vmrun %rax\n"
    "vmload %rax; vmsave %rax; invlpga %rax, %ecx; stgi; clgi; encls; enclu; enclv; wrussq %r9, (%rax); wrssq %rax, 8(%r9)\n"
    "adcxq %rax, %r9; adcxl (%r9), %ecx; adoxq 8(%rax), %r10; adoxl %r9d, %eax; adcx %rcx, %rdx\n"
    "pshufb %xmm9, %xmm1; pshufb (%rax), %xmm10; movntdq %xmm9, (%rax); movntdq %xmm0, 8(%r9)\n"
    "pextrb $3, %xmm0, %r10d; pextrb $3, %xmm9, (%rax); pextrd $1, %xmm0, %eax; pextrd $2, %xmm1, 8(%r9); pextrq $1, %xmm12, %r9; pextrq $1, %xmm1, (%rax)\n"
    "pmulld %xmm9, %xmm1; pcmpgtq (%rax), %xmm10; pmovsxbd %xmm9, %xmm1; pmovsxbw (%rax), %xmm0; pmovzxbd (%rax), %xmm0; pmovzxbq (%r9), %xmm9\n"
    "inl %dx; inb %dx; inw $4; outb %dx; outl $0x80; movq %mm0, (%rax); movq %mm7, 8(%r9); movq (%r10), %mm3; rep; vmmcall\n\r"
    "crc32b %cl, %eax; crc32b %r9b, %r10d; crc32b (%rax), %ecx; crc32w %cx, %edx; crc32l (%r9), %esi; crc32q %rax, %r9\n"
    "mov $~0xfa1e0ff3, %eax; mov $~0xfa1e0ff3, %r9d; .balign ((1UL) << 0); .long 2ull + 0x10L\n"
    "cs nop; ds clflush (%rax); incl %gs:system(%rip); movq %gs:8, %rax; movq %fs:(%rax,%rcx,8), %r9\n"
    "fnstsw %ax; fsubp %st, %st(1); fdivp %st,%st(1)\n"
    // Addresses as operands.
    "movl $system, %eax; movq $system + 4, %rax; pushq $system; cmpq $system, (%rax); addl $system, 4(%rip)\n"
    "movq system(,%rax,8), %rcx; movq system+8(%rcx), %r9; leaq system + 8(%rip), %rax; jmp *system(,%rax,8)\n"
    "movl system, %ecx; lea 16(%rip), %rax; call *system(%rip)");
#endif
