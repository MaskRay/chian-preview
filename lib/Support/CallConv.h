//===- CallConv.h - Calling conventions -------------------------*- C++ -*-===//
#pragma once

#include <cstdint>

namespace lamvil {
enum class CallConv : uint8_t {
  // Of the psABI of the target.
  Default,
  // The attribute preserve_none: the callee keeps only the frame pointer, and takes arguments in other registers.
  PreserveNone,
  // The attribute ms_abi: the convention of Windows on x86-64.
  MS,
};
} // namespace lamvil
