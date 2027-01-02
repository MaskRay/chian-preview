// The encodings of instructions with VEX and EVEX prefixes are those of clang.
// RUN: clang -c %s -o %t.ref.o && lamvil -fno-clang -c %s -o %t.o
// RUN: llvm-objdump -dr --no-addresses %t.ref.o | tail -n +3 > %t.expected && llvm-objdump -dr --no-addresses %t.o | tail -n +3 | diff %t.expected -
// RUN: not lamvil -fno-clang -c -DINVALID='"pxor %%ymm0, %%ymm1"' %s 2>&1 | grep "instruction 'pxor'"
// RUN: not lamvil -fno-clang -c -DINVALID='"vpxor %%ymm0, %%ymm1"' %s 2>&1 | grep "instruction 'vpxor'"
// RUN: not lamvil -fno-clang -c -DINVALID='"vpxor %%xmm0, %%ymm1, %%ymm2"' %s 2>&1 | grep "instruction 'vpxor'"
// RUN: not lamvil -fno-clang -c -DINVALID='"vpxor %%zmm0, %%zmm1, %%zmm2"' %s 2>&1 | grep "instruction 'vpxor'"
// RUN: not lamvil -fno-clang -c -DINVALID='"vptest %%ymm16, %%ymm1"' %s 2>&1 | grep "instruction 'vptest'"
// RUN: not lamvil -fno-clang -c -DINVALID='"vpsraw $4, (%%rax), %%ymm1"' %s 2>&1 | grep "instruction 'vpsraw'"
// RUN: not lamvil -fno-clang -c -DINVALID='"vpcmpgtb %%zmm0, %%zmm1, %%zmm2"' %s 2>&1 | grep "instruction 'vpcmpgtb'"
// RUN: not lamvil -fno-clang -c -DINVALID='"vbroadcasti128 %%xmm0, %%ymm1"' %s 2>&1 | grep "instruction 'vbroadcasti128'"
// RUN: not lamvil -fno-clang -c -DINVALID='"mulxl %%eax, %%rcx, %%rdx"' %s 2>&1 | grep "instruction 'mulxl'"
// RUN: lamvil -fno-clang -DCLOBBERS -O2 -c %s -o %t.o && llvm-objdump -d --no-show-raw-insn -M intel %t.o | FileCheck %s
#ifdef INVALID
asm(INVALID);
#elif defined(CLOBBERS)
// The value of d is not in a register that the assembly overwrites.
// CHECK: movaps [[PLACE:xmm([2-9]|1[0-5])]], xmm0
// CHECK: vmovdqa64
// CHECK: movaps xmm0, [[PLACE]]
double clobbers(double d) {
  asm volatile("vpxor %%ymm0, %%ymm0, %%ymm0; vmovdqa64 %%zmm0, %%zmm1" : : : "ymm0", "zmm1");
  return d;
}
#else
asm("vex:\n"
    "vmovups (%rax), %ymm1; vmovups %xmm9, 8(%r9); vmovaps (%rax,%r9,4), %ymm1; vmovaps %ymm1, (%r9,%rax); vmovapd %Ymm2, %YMM3\n"
    "vmovdqu %gs:(%rax), %ymm8; vmovdqu %ymm8, 300(%rcx); vmovdqa vex(%rip), %ymm15; vmovdqa %ymm15, -128(%rsp); vmovdqa (%r8), %xmm1\n"
    "vmovntdq %ymm1, 32(%rax); vmovntdqa (%rax), %ymm9; vxorps (%rdx), %ymm1, %ymm10; vxorps %ymm1, %ymm12, %ymm3\n"
    "vpxor %ymm5, %ymm4, %ymm4; vpxor 32(%rax), %ymm14, %ymm13; vpxor %xmm1, %xmm2, %xmm3; vpand %ymm0, %ymm15, %ymm15; vpor %ymm1, %ymm2, %ymm3\n"
    "vpaddb %ymm14, %ymm14, %ymm14; vpshufb %ymm6, %ymm1, %ymm1; vpshufb (%r13), %ymm9, %ymm1; vpcmpgtb %ymm4, %ymm5, %ymm5; vpcmpeqb %xmm1, %xmm8, %xmm1\n"
    "vptest %ymm1, %ymm1; vptest (%rax), %xmm9; vpsraw $4, %ymm3, %ymm6; vpsrlw $1, %ymm9, %ymm10; vpsllw $255, %xmm1, %xmm2\n"
    "vpbroadcastb (%rax), %ymm7; vpbroadcastb %xmm9, %ymm7; vbroadcasti128 16(%rax), %ymm4; vzeroupper\n"
    "mulxq 8(%rsi), %r8, %r9; mulx %rax, %rcx, %rdx; mulxl %r9d, %eax, %r10d; andn %rax, %r9, %rcx; pdepq (%rax), %rcx, %r11; pextl %eax, %ecx, %edx\n"
    "evex:\n"
    "vmovdqa64 (%rax), %zmm1; vmovdqa64 64(%rax), %zmm17; vmovdqa64 65(%r9), %zmm8; vmovdqa64 8128(%rax,%r9,8), %zmm31; vmovdqa64 8192(%rax), %zmm2\n"
    "vmovdqa64 %zmm1, -8192(%rax); vmovdqa64 %zmm25, (%r13); vmovdqa64 %zmm16, %zmm30; vmovdqa64 evex(%rip), %zmm1; vmovdqa64 %ymm1, %ymm2; vmovntdq %zmm9, 128(%rdi)\n"
    "vpxorq %zmm1, %zmm2, %zmm3; vpxorq %zmm17, %zmm26, %zmm11; vpxorq 64(%rax), %zmm19, %zmm3; vpxorq %xmm1, %xmm2, %xmm3; vpandq %zmm8, %zmm9, %zmm10\n"
    "vpaddb %zmm4, %zmm4, %zmm4; vpaddb %xmm16, %xmm1, %xmm2; vpshufb %zmm31, %zmm2, %zmm3; vpcmpgtb %zmm4, %zmm5, %k1; vpcmpeqb (%rax), %ymm17, %k7; vpmovm2b %k1, %zmm5\n"
    "vpsraw $4, %zmm3, %zmm26; vpsraw $4, 64(%rax), %zmm3; vpsraw $4, evex(%rip), %zmm3; vpbroadcastb 3(%rax), %zmm7; vpbroadcastb %xmm17, %zmm7\n"
    "vbroadcasti64x2 32(%rax), %zmm4; vmovapd %zmm20, %zmm3; vmovapd 32(%rax), %zmm3; vmovups %ymm18, 32(%rax); vxorps %zmm1, %zmm2, %zmm3; vmovntdqa 64(%rax), %zmm1\n");
#endif
