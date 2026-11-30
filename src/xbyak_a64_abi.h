// Copyright © 2026 Danele Murua
// SPDX-License-Identifier: MIT

#pragma once

// The x86-64 ABI helpers used by the JIT, for the arm64 code generator in xbyak_a64.h.

#include <bitset>
#include <initializer_list>
#include <vector>
#include "common_types.h"
#include "xbyak_a64.h"

namespace Teakra {

constexpr std::size_t RegToIndex(const Xbyak::Reg& reg) {
    return reg.getIdx() + (reg.getKind() == Xbyak::Operand::REG ? 0 : 16);
}

inline std::bitset<32> BuildRegSet(std::initializer_list<Xbyak::Reg> regs) {
    std::bitset<32> bits;
    for (const Xbyak::Reg& reg : regs) {
        bits[RegToIndex(reg)] = true;
    }
    return bits;
}

constexpr inline Xbyak::Reg ABI_RETURN = Xbyak::util::rax;
constexpr inline Xbyak::Reg ABI_PARAM1 = Xbyak::util::rdi;

const std::bitset<32> ABI_ALL_CALLER_SAVED_GPR = BuildRegSet({
    Xbyak::util::rcx,
    Xbyak::util::rdx,
    Xbyak::util::rdi,
    Xbyak::util::rsi,
    Xbyak::util::r8,
    Xbyak::util::r9,
    Xbyak::util::r10,
    Xbyak::util::r11,
});

const std::bitset<32> ABI_ALL_CALLEE_SAVED = BuildRegSet({
    Xbyak::util::rbx,
    Xbyak::util::rbp,
    Xbyak::util::r12,
    Xbyak::util::r13,
    Xbyak::util::r14,
    Xbyak::util::r15,
});

// The host registers behind a set of x86 registers. Entering emitted code saves every AArch64
// callee-saved register, including the frame pointer and the link register.
inline std::vector<int> ABI_HostRegisters(std::bitset<32> regs) {
    std::vector<int> host;
    if (regs == ABI_ALL_CALLEE_SAVED) {
        for (int i = 19; i <= 30; ++i) {
            host.push_back(i);
        }
        return host;
    }
    for (int i = 0; i < 16; ++i) {
        if (regs[i] && i != Xbyak::Operand::RSP) {
            host.push_back(Xbyak::CodeGenerator::HostIndex(i));
        }
    }
    return host;
}

inline std::size_t ABI_PushRegistersAndAdjustStack(Xbyak::CodeGenerator& code,
                                                   std::bitset<32> regs, std::size_t,
                                                   std::size_t needed_frame_size = 0) {
    code.PushHost(ABI_HostRegisters(regs), needed_frame_size);
    return 0;
}

inline void ABI_PopRegistersAndAdjustStack(Xbyak::CodeGenerator& code, std::bitset<32> regs,
                                           std::size_t, std::size_t needed_frame_size = 0) {
    code.PopHost(ABI_HostRegisters(regs), needed_frame_size);
}

template <typename T>
inline void CallFarFunction(Xbyak::CodeGenerator& code, const T f) {
    static_assert(std::is_pointer_v<T>, "Argument must be a (function) pointer.");
    code.CallFunction(reinterpret_cast<const void*>(f));
}

} // namespace Teakra
