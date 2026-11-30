// Copyright © 2026 Danele Murua
// SPDX-License-Identifier: MIT

#pragma once

// The subset of the Xbyak API that the JIT uses, emitting AArch64 code through oaknut, so that
// jit_x64.h builds unchanged on arm64. Each x86-64 instruction keeps its exact semantics,
// including partial register writes and the flags that the JIT reads back.

#include <algorithm>
#include <bitset>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <vector>
#include <oaknut/code_block.hpp>
#include <oaknut/oaknut.hpp>
#include <oaknut/oaknut_exception.hpp>

#define TEAKRA_JIT_A64 1

namespace Xbyak {

struct Error : std::runtime_error {
    explicit Error(const char* what) : std::runtime_error(what) {
        if (std::getenv("XBYAK_A64_TRACE")) {
            std::fprintf(stderr, "xbyak_a64: %s\n", what);
        }
    }
};

class Operand {
public:
    enum Kind { NONE = 0, MEM = 1, REG = 2, XMM = 4 };
    enum Code { RAX = 0, RCX, RDX, RBX, RSP, RBP, RSI, RDI, R8, R9, R10, R11, R12, R13, R14, R15 };
    static constexpr int AL = 0, CL = 1, DL = 2, BL = 3;

    constexpr Operand() = default;
    constexpr Operand(int idx, Kind kind, int bit, bool ext8 = false)
        : idx_(idx), kind_(kind), bit_(bit), ext8_(ext8) {}

    constexpr int getIdx() const {
        return idx_;
    }
    constexpr Kind getKind() const {
        return kind_;
    }
    constexpr int getBit() const {
        return bit_;
    }
    constexpr bool isREG() const {
        return kind_ == REG;
    }
    constexpr bool isMEM() const {
        return kind_ == MEM;
    }
    constexpr bool isXMM() const {
        return kind_ == XMM;
    }
    // ah, ch, dh, bh: bits 8 to 15 of rax, rcx, rdx, rbx.
    constexpr bool isHigh8() const {
        return kind_ == REG && bit_ == 8 && !ext8_ && idx_ >= 4 && idx_ < 8;
    }
    constexpr bool isExt8() const {
        return ext8_;
    }

protected:
    int idx_ = 0;
    Kind kind_ = NONE;
    int bit_ = 0;
    bool ext8_ = false;
};

class Reg8;
class Reg16;
class Reg32;
class Reg64;

class Reg : public Operand {
public:
    constexpr Reg() = default;
    constexpr Reg(int idx, Kind kind, int bit, bool ext8 = false) : Operand(idx, kind, bit, ext8) {}
    constexpr Reg8 cvt8() const;
    constexpr Reg16 cvt16() const;
    constexpr Reg32 cvt32() const;
    constexpr Reg64 cvt64() const;
};

class Reg8 : public Reg {
public:
    constexpr explicit Reg8(int idx = 0, bool ext8 = false) : Reg(idx, REG, 8, ext8) {}
};
class Reg16 : public Reg {
public:
    constexpr explicit Reg16(int idx = 0) : Reg(idx, REG, 16) {}
};
class Reg32 : public Reg {
public:
    constexpr explicit Reg32(int idx = 0) : Reg(idx, REG, 32) {}
};
class Reg64 : public Reg {
public:
    constexpr explicit Reg64(int idx = 0) : Reg(idx, REG, 64) {}
};
class Xmm : public Reg {
public:
    constexpr explicit Xmm(int idx = 0) : Reg(idx, XMM, 128) {}
};

constexpr Reg8 Reg::cvt8() const {
    return Reg8(idx_, idx_ >= 4);
}
constexpr Reg16 Reg::cvt16() const {
    return Reg16(idx_);
}
constexpr Reg32 Reg::cvt32() const {
    return Reg32(idx_);
}
constexpr Reg64 Reg::cvt64() const {
    return Reg64(idx_);
}

struct RegExp {
    int base = -1;
    int index = -1;
    int scale = 1;
    std::int64_t disp = 0;

    constexpr RegExp() = default;
    constexpr RegExp(std::int64_t d) : disp(d) {}
    constexpr RegExp(const Reg& r, int s = 1) {
        if (s == 1) {
            base = r.getIdx();
        } else {
            index = r.getIdx();
            scale = s;
        }
    }
};

constexpr RegExp operator+(const RegExp& a, const RegExp& b) {
    RegExp r = a;
    r.disp += b.disp;
    if (b.base >= 0) {
        if (r.base < 0) {
            r.base = b.base;
        } else if (r.index < 0) {
            r.index = b.base;
            r.scale = 1;
        } else {
            throw Error("address has too many registers");
        }
    }
    if (b.index >= 0) {
        if (r.index >= 0) {
            if (r.base >= 0 || r.scale != 1) {
                throw Error("address has too many registers");
            }
            r.base = r.index;
        }
        r.index = b.index;
        r.scale = b.scale;
    }
    return r;
}
template <typename T, typename = std::enable_if_t<std::is_integral_v<T>>>
constexpr RegExp operator+(const Reg& a, T d) {
    return RegExp(a) + RegExp(static_cast<std::int64_t>(d));
}
template <typename T, typename = std::enable_if_t<std::is_integral_v<T>>>
constexpr RegExp operator+(const RegExp& a, T d) {
    return a + RegExp(static_cast<std::int64_t>(d));
}
template <typename T, typename = std::enable_if_t<std::is_integral_v<T>>>
constexpr RegExp operator-(const RegExp& a, T d) {
    return a + RegExp(-static_cast<std::int64_t>(d));
}
template <typename T, typename = std::enable_if_t<std::is_integral_v<T>>>
constexpr RegExp operator-(const Reg& a, T d) {
    return RegExp(a) + RegExp(-static_cast<std::int64_t>(d));
}
constexpr RegExp operator+(const Reg& a, const Reg& b) {
    return RegExp(a) + RegExp(b);
}
constexpr RegExp operator+(const Reg& a, const RegExp& b) {
    return RegExp(a) + b;
}
constexpr RegExp operator*(const Reg& r, int s) {
    return RegExp(r, s);
}
constexpr RegExp operator*(int s, const Reg& r) {
    return RegExp(r, s);
}

class Address : public Operand {
public:
    constexpr Address(int bit, const RegExp& e) : Operand(0, MEM, bit), e_(e) {}
    constexpr const RegExp& getRegExp() const {
        return e_;
    }

private:
    RegExp e_;
};

struct AddressFrame {
    int bit;
    constexpr Address operator[](const RegExp& e) const {
        return Address(bit, e);
    }
};

// What the x86 flags currently are, in terms of the host NZCV or a register.
struct FlagState {
    enum class Kind : std::uint8_t { Unknown, Nzcv, Lazy };
    enum class Carry : std::uint8_t { Unknown, Zero, Carry, Borrow, NotZ };
    Kind kind = Kind::Unknown;
    bool zs = false; // ZF and SF are Z and N
    Carry c = Carry::Unknown;
    bool o = false; // OF is V
    // Lazy: ZF and SF of the low lazy_bits of host register lazy_reg, CF and OF as above.
    int lazy_reg = -1;
    int lazy_bits = 0;

    bool operator==(const FlagState& other) const {
        return kind == other.kind && zs == other.zs && c == other.c && o == other.o &&
               lazy_reg == other.lazy_reg && lazy_bits == other.lazy_bits;
    }
};

class Label {
public:
    Label() = default;
    Label(const Label&) = delete;
    Label& operator=(const Label&) = delete;

private:
    friend class CodeGenerator;
    oaknut::Label l;
    bool has_flags = false;
    bool flags_conflict = false;
    FlagState flags;
};

namespace util {
inline constexpr Reg64 rax(0), rcx(1), rdx(2), rbx(3), rsp(4), rbp(5), rsi(6), rdi(7), r8(8), r9(9),
    r10(10), r11(11), r12(12), r13(13), r14(14), r15(15);
inline constexpr Reg32 eax(0), ecx(1), edx(2), ebx(3), esp(4), ebp(5), esi(6), edi(7), r8d(8),
    r9d(9), r10d(10), r11d(11), r12d(12), r13d(13), r14d(14), r15d(15);
inline constexpr Reg16 ax(0), cx(1), dx(2), bx(3), sp(4), bp(5), si(6), di(7), r8w(8), r9w(9),
    r10w(10), r11w(11), r12w(12), r13w(13), r14w(14), r15w(15);
inline constexpr Reg8 al(0), cl(1), dl(2), bl(3), ah(4), ch(5), dh(6), bh(7), spl(4, true),
    bpl(5, true), sil(6, true), dil(7, true), r8b(8), r9b(9), r10b(10), r11b(11), r12b(12),
    r13b(13), r14b(14), r15b(15);
inline constexpr Xmm xmm0(0), xmm1(1), xmm2(2), xmm3(3), xmm4(4), xmm5(5), xmm6(6), xmm7(7),
    xmm8(8), xmm9(9), xmm10(10), xmm11(11), xmm12(12), xmm13(13), xmm14(14), xmm15(15);
inline constexpr AddressFrame ptr{0}, byte{8}, word{16}, dword{32}, qword{64}, xword{128};
} // namespace util

class CodeGenerator {
public:
    enum LabelType { T_SHORT, T_NEAR, T_FAR, T_AUTO };

    // x86-64 register i lives in host register HostIndex(i). Callee-saved x86 registers map to
    // callee-saved AArch64 ones, so calls out of the emitted code save the same registers as on
    // x86-64. x16, x17, x8, x5, x4 are scratch inside one instruction, x0 carries call arguments.
    static constexpr int HostIndex(int x86_index) {
        constexpr int map[16] = {9, 10, 11, 19, 31, 20, 12, 13, 14, 15, 6, 7, 21, 22, 23, 24};
        return map[x86_index];
    }

    static constexpr Reg64 rsp{4};
    static constexpr AddressFrame ptr{0}, byte{8}, word{16}, dword{32}, qword{64}, xword{128};

    explicit CodeGenerator(std::size_t max_size, void* = nullptr, void* = nullptr)
        : mem(max_size), a(mem.ptr()), max_size(max_size) {
        BeginWrite();
    }

    // Where the code memory is either writable or executable (macOS), makes it writable. ready()
    // makes it executable again.
    void BeginWrite() {
        mem.unprotect();
    }

    void setDefaultJmpNEAR(bool) {}

    template <typename T = const std::uint8_t*>
    T getCurr() const {
        return reinterpret_cast<T>(a.xptr<std::uintptr_t>());
    }
    std::size_t getSize() const {
        return static_cast<std::size_t>(a.offset());
    }
    void setSize(std::size_t size) {
        a.set_offset(static_cast<std::ptrdiff_t>(size));
        flush_from = std::min(flush_from, size);
        flags = {};
        reachable = true;
    }
    // Makes the code written since the last call visible to instruction fetch.
    void ready() {
        mem.protect();
        const std::size_t end = getSize();
        if (end > flush_from) {
            mem.invalidate(reinterpret_cast<std::uint32_t*>(
                               reinterpret_cast<std::uint8_t*>(mem.ptr()) + flush_from),
                           end - flush_from);
        }
        flush_from = end;
    }

    void L(Label& label) {
        const bool jumped_to = label.has_flags;
        if (reachable) {
            Materialize();
            Merge(label, flags);
        }
        // A later jump back here may bring any flags.
        flags = jumped_to && !label.flags_conflict ? label.flags : FlagState{};
        label.has_flags = true;
        label.flags_conflict = false;
        label.flags = flags;
        reachable = true;
        try {
            a.l(label.l);
        } catch (const oaknut::OaknutException& e) {
            throw Error(e.what());
        }
    }

    // ---- Moves ----

    void mov(const Operand& dst, const Operand& src) {
        if (dst.isMEM()) {
            const auto v = Read(src, T0, false);
            Store(static_cast<const Address&>(dst), v, src.getBit());
            return;
        }
        const Reg& r = static_cast<const Reg&>(dst);
        const auto v = src.isMEM() ? Load(static_cast<const Address&>(src), T0, r.getBit())
                                   : Read(src, T0, false);
        Write(r, v);
    }
    void mov(const Operand& dst, std::uint64_t imm) {
        const int bits = dst.getBit();
        if (dst.isMEM()) {
            if (bits == 0) {
                throw Error("memory operand size");
            }
            if (bits < 64) {
                const std::int64_t rest = static_cast<std::int64_t>(imm) >> bits;
                if (rest != 0 && rest != -1) {
                    throw Error("immediate too big");
                }
            } else if (SignExtendImm32(imm) != imm) {
                throw Error("immediate too big");
            }
            std::uint64_t value = bits == 64 ? SignExtendImm32(imm) : imm;
            if (Truncate(value, bits) == 0) {
                Store(static_cast<const Address&>(dst), XZR, bits);
                return;
            }
            a.MOV(T0, Truncate(value, bits));
            Store(static_cast<const Address&>(dst), T0, bits);
            return;
        }
        const Reg& r = static_cast<const Reg&>(dst);
        Def(r);
        if (bits == 64) {
            a.MOV(X(r), imm);
        } else if (bits == 32) {
            a.MOV(W(r), static_cast<std::uint32_t>(imm));
        } else if (bits == 16) {
            a.MOVK(X(r), oaknut::MovImm16(static_cast<std::uint16_t>(imm)));
        } else {
            a.MOV(W(T0), static_cast<std::uint32_t>(imm & 0xFF));
            Write(r, T0);
        }
    }

    void movzx(const Reg& dst, const Operand& src) {
        Def(dst);
        const auto d = X(dst);
        if (src.isMEM()) {
            const auto m = Addr(static_cast<const Address&>(src), src.getBit() / 8);
            if (src.getBit() == 8) {
                LoadB(W(d), m);
            } else {
                LoadH(W(d), m);
            }
        } else {
            const Reg& s = static_cast<const Reg&>(src);
            if (s.isHigh8()) {
                a.UBFX(W(d), W(HostX(s.getIdx() - 4)), 8, 8);
            } else if (src.getBit() == 8) {
                a.UXTB(W(d), W(s));
            } else {
                a.UXTH(W(d), W(s));
            }
        }
        if (dst.getBit() == 16) {
            throw Error("movzx to a 16-bit register");
        }
    }

    void movsx(const Reg& dst, const Operand& src) {
        Def(dst);
        const bool wide = dst.getBit() == 64;
        if (dst.getBit() == 16) {
            throw Error("movsx to a 16-bit register");
        }
        if (src.isMEM()) {
            const auto m = Addr(static_cast<const Address&>(src), src.getBit() / 8);
            if (src.getBit() == 16) {
                a.LDRSH(T0, m.base, static_cast<std::uint32_t>(m.off));
                if (wide) {
                    a.MOV(X(dst), T0);
                } else {
                    a.MOV(W(dst), W(T0));
                }
            } else {
                throw Error("movsx from an 8-bit memory operand");
            }
            return;
        }
        const Reg& s = static_cast<const Reg&>(src);
        if (s.isHigh8()) {
            throw Error("movsx from a high byte register");
        }
        if (src.getBit() == 8) {
            if (wide) {
                a.SXTB(X(dst), W(s));
            } else {
                a.SXTB(W(dst), W(s));
            }
        } else {
            if (wide) {
                a.SXTH(X(dst), W(s));
            } else {
                a.SXTH(W(dst), W(s));
            }
        }
    }

    void movsxd(const Reg& dst, const Operand& src) {
        Def(dst);
        if (src.isMEM()) {
            const auto m = Addr(static_cast<const Address&>(src), 4);
            a.LDRSW(X(dst), m.base, static_cast<std::uint32_t>(m.off));
        } else {
            a.SXTW(X(dst), W(static_cast<const Reg&>(src)));
        }
    }

    void movdqu(const Operand& dst, const Operand& src) {
        if (dst.isXMM() && src.isMEM()) {
            const auto m = Addr(static_cast<const Address&>(src), 16);
            a.LDR(oaknut::QReg(dst.getIdx()), m.base, static_cast<std::uint32_t>(m.off));
        } else if (dst.isMEM() && src.isXMM()) {
            const auto m = Addr(static_cast<const Address&>(dst), 16);
            a.STR(oaknut::QReg(src.getIdx()), m.base, static_cast<std::uint32_t>(m.off));
        } else {
            throw Error("movdqu form");
        }
    }

    void lea(const Reg& dst, const Address& src) {
        const RegExp& e = src.getRegExp();
        oaknut::XReg base = XZR;
        if (e.base >= 0) {
            base = HostX(e.base);
        }
        if (e.index >= 0) {
            a.ADD(T0, base, HostX(e.index), oaknut::AddSubShift::LSL, ScaleShift(e.scale));
            base = T0;
        }
        AddImm(T0, base, e.disp);
        Def(dst);
        if (dst.getBit() == 64) {
            a.MOV(X(dst), T0);
        } else if (dst.getBit() == 32) {
            a.MOV(W(dst), W(T0));
        } else {
            throw Error("lea to a narrow register");
        }
    }

    void xchg(const Operand& x, const Operand& y) {
        if (x.isREG() && y.isREG() && x.getBit() == 64 && y.getBit() == 64) {
            const Reg& rx = static_cast<const Reg&>(x);
            const Reg& ry = static_cast<const Reg&>(y);
            Def(rx);
            Def(ry);
            a.MOV(T0, X(rx));
            a.MOV(X(rx), X(ry));
            a.MOV(X(ry), T0);
            return;
        }
        const Operand& m = x.isMEM() ? x : y;
        const Operand& r = x.isMEM() ? y : x;
        if (!m.isMEM() || !r.isREG() || r.getBit() != m.getBit()) {
            throw Error("xchg form");
        }
        const Reg& reg = static_cast<const Reg&>(r);
        const auto old = Load(static_cast<const Address&>(m), T0, m.getBit());
        Store(static_cast<const Address&>(m), Read(reg, T1, false), m.getBit());
        Write(reg, old);
    }

    template <typename Cond>
    void cmov_impl(Cond cc, const Reg& dst, const Operand& src) {
        const oaknut::Cond cond = HostCond(cc);
        const auto s = src.isMEM() ? Load(static_cast<const Address&>(src), T1, dst.getBit())
                                   : Read(src, T1, false);
        Def(dst);
        if (cond == oaknut::Cond::NV || cond == oaknut::Cond::AL) {
            // A 32-bit cmov clears the upper half whether it moves or not.
            if (cond == oaknut::Cond::AL) {
                Write(dst, s);
            } else if (dst.getBit() == 32) {
                a.MOV(W(dst), W(dst));
            }
            return;
        }
        if (dst.getBit() == 64) {
            a.CSEL(X(dst), s, X(dst), cond);
        } else if (dst.getBit() == 32) {
            a.CSEL(W(dst), W(s), W(dst), cond);
        } else if (dst.getBit() == 16) {
            a.CSEL(W(T0), W(s), W(dst), cond);
            a.BFI(X(dst), T0, 0, 16);
        } else {
            throw Error("cmov on an 8-bit register");
        }
    }

    // ---- Arithmetic and logic ----

    void add(const Operand& d, const Operand& s) {
        Alu(AluOp::Add, d, &s, 0);
    }
    void add(const Operand& d, std::uint32_t imm) {
        Alu(AluOp::Add, d, nullptr, imm);
    }
    void sub(const Operand& d, const Operand& s) {
        Alu(AluOp::Sub, d, &s, 0);
    }
    void sub(const Operand& d, std::uint32_t imm) {
        Alu(AluOp::Sub, d, nullptr, imm);
    }
    void cmp(const Operand& d, const Operand& s) {
        Alu(AluOp::Cmp, d, &s, 0);
    }
    void cmp(const Operand& d, std::uint32_t imm) {
        Alu(AluOp::Cmp, d, nullptr, imm);
    }
    void and_(const Operand& d, const Operand& s) {
        Alu(AluOp::And, d, &s, 0);
    }
    void and_(const Operand& d, std::uint32_t imm) {
        Alu(AluOp::And, d, nullptr, imm);
    }
    void test(const Operand& d, const Operand& s) {
        Alu(AluOp::Test, d, &s, 0);
    }
    void test(const Operand& d, std::uint32_t imm) {
        Alu(AluOp::Test, d, nullptr, imm);
    }
    void or_(const Operand& d, const Operand& s) {
        Alu(AluOp::Or, d, &s, 0);
    }
    void or_(const Operand& d, std::uint32_t imm) {
        Alu(AluOp::Or, d, nullptr, imm);
    }
    void xor_(const Operand& d, const Operand& s) {
        Alu(AluOp::Xor, d, &s, 0);
    }
    void xor_(const Operand& d, std::uint32_t imm) {
        Alu(AluOp::Xor, d, nullptr, imm);
    }

    void not_(const Operand& d) {
        const int bits = d.getBit();
        const auto v = Read(d, T0, false);
        if (bits == 64) {
            if (d.isREG()) {
                Def(static_cast<const Reg&>(d));
                a.MVN(X(static_cast<const Reg&>(d)), v);
                return;
            }
            a.MVN(T0, v);
        } else {
            a.MVN(W(T0), W(v));
        }
        Put(d, T0);
    }

    void imul(const Reg& d, const Operand& s) {
        if (d.getBit() != 32 && d.getBit() != 64) {
            throw Error("imul width");
        }
        const auto v = Read(s, T1, false);
        Def(d);
        if (d.getBit() == 64) {
            a.MUL(X(d), X(d), v);
        } else {
            a.MUL(W(d), W(d), W(v));
        }
        flags = {};
    }
    void imul(const Reg& d, const Operand& s, int imm) {
        if (d.getBit() != 32) {
            throw Error("imul width");
        }
        const auto v = Read(s, T1, false);
        a.MOV(W(T0), static_cast<std::uint32_t>(imm));
        Def(d);
        a.MUL(W(d), W(v), W(T0));
        flags = {};
    }

    void lzcnt(const Reg& d, const Operand& s) {
        const auto v = Read(s, T1, false);
        Def(d);
        if (d.getBit() == 64) {
            a.CLZ(X(d), v);
        } else if (d.getBit() == 32) {
            a.CLZ(W(d), W(v));
        } else {
            throw Error("lzcnt width");
        }
        flags = {};
    }

    // ---- Shifts and rotates ----

    void shl(const Operand& d, int n) {
        Shift(ShiftOp::Shl, d, n, nullptr);
    }
    void shr(const Operand& d, int n) {
        Shift(ShiftOp::Shr, d, n, nullptr);
    }
    void sar(const Operand& d, int n) {
        Shift(ShiftOp::Sar, d, n, nullptr);
    }
    void rol(const Operand& d, int n) {
        Shift(ShiftOp::Rol, d, n, nullptr);
    }
    void ror(const Operand& d, int n) {
        Shift(ShiftOp::Ror, d, n, nullptr);
    }
    void shl(const Operand& d, const Reg8& count) {
        Shift(ShiftOp::Shl, d, 0, &count);
    }
    void shr(const Operand& d, const Reg8& count) {
        Shift(ShiftOp::Shr, d, 0, &count);
    }
    void sar(const Operand& d, const Reg8& count) {
        Shift(ShiftOp::Sar, d, 0, &count);
    }

    void rorx(const Reg& d, const Operand& s, int n) {
        const auto v = Read(s, T1, false);
        Def(d);
        if (d.getBit() == 64) {
            a.ROR(X(d), v, n & 63);
        } else if (d.getBit() == 32) {
            a.ROR(W(d), W(v), n & 31);
        } else {
            throw Error("rorx width");
        }
    }

    // ---- Bit tests ----

    void bt(const Operand& d, int bit) {
        BitTest(d, bit);
    }
    void bt(const Operand& d, const Reg& bit) {
        if (!d.isREG() || d.getBit() != 64 || bit.getBit() != 64) {
            throw Error("bt form");
        }
        a.LSR(T0, X(static_cast<const Reg&>(d)), X(bit));
        a.TST(T0, oaknut::BitImm64(1));
        flags = {FlagState::Kind::Nzcv, false, FlagState::Carry::NotZ, false};
    }
    void bts(const Operand& d, int bit) {
        BitTest(d, bit);
        BitModify(d, bit, true);
    }
    void btr(const Operand& d, int bit) {
        BitTest(d, bit);
        BitModify(d, bit, false);
    }

    // ---- Conditions ----

    enum class CC { Z, NZ, C, NC, A, L, LE, O };

    void setz(const Operand& d) {
        SetCC(CC::Z, d);
    }
    void sete(const Operand& d) {
        SetCC(CC::Z, d);
    }
    void setnz(const Operand& d) {
        SetCC(CC::NZ, d);
    }
    void setne(const Operand& d) {
        SetCC(CC::NZ, d);
    }
    void setc(const Operand& d) {
        SetCC(CC::C, d);
    }
    void seta(const Operand& d) {
        SetCC(CC::A, d);
    }
    void seto(const Operand& d) {
        SetCC(CC::O, d);
    }

    void cmovz(const Reg& d, const Operand& s) {
        cmov_impl(CC::Z, d, s);
    }
    void cmove(const Reg& d, const Operand& s) {
        cmov_impl(CC::Z, d, s);
    }
    void cmovnz(const Reg& d, const Operand& s) {
        cmov_impl(CC::NZ, d, s);
    }
    void cmovc(const Reg& d, const Operand& s) {
        cmov_impl(CC::C, d, s);
    }
    void cmovb(const Reg& d, const Operand& s) {
        cmov_impl(CC::C, d, s);
    }
    void cmova(const Reg& d, const Operand& s) {
        cmov_impl(CC::A, d, s);
    }

    // ---- Control flow ----

    void jmp(Label& label, LabelType = T_AUTO) {
        Materialize();
        Merge(label, flags);
        a.B(label.l);
        reachable = false;
    }
    void jmp(const Reg& target) {
        a.BR(X(target));
        reachable = false;
    }
    void jmp(const Address& target) {
        const auto m = Addr(target, 8);
        a.LDR(T0, m.base, static_cast<std::uint32_t>(m.off));
        a.BR(T0);
        reachable = false;
    }

    void jz(Label& l, LabelType = T_AUTO) {
        Jcc(CC::Z, l);
    }
    void je(Label& l, LabelType = T_AUTO) {
        Jcc(CC::Z, l);
    }
    void jnz(Label& l, LabelType = T_AUTO) {
        Jcc(CC::NZ, l);
    }
    void jne(Label& l, LabelType = T_AUTO) {
        Jcc(CC::NZ, l);
    }
    void jc(Label& l, LabelType = T_AUTO) {
        Jcc(CC::C, l);
    }
    void jb(Label& l, LabelType = T_AUTO) {
        Jcc(CC::C, l);
    }
    void jnc(Label& l, LabelType = T_AUTO) {
        Jcc(CC::NC, l);
    }
    void jl(Label& l, LabelType = T_AUTO) {
        Jcc(CC::L, l);
    }
    void jle(Label& l, LabelType = T_AUTO) {
        Jcc(CC::LE, l);
    }

    void ret() {
        a.RET();
        reachable = false;
    }

    // ---- Calls and frames, used by the ABI helpers ----

    // Calls f with the x86 ABI_PARAM1 (rdi) as its argument and puts its result in rax.
    void CallFunction(const void* f) {
        a.MOV(oaknut::XReg(0), HostX(7));
        a.MOV(T0, reinterpret_cast<std::uint64_t>(f));
        a.BLR(T0);
        a.MOV(HostX(0), oaknut::XReg(0));
        flags = {};
    }

    // Saves host registers on the stack, keeping it 16-byte aligned. extra is added to the frame.
    void PushHost(const std::vector<int>& regs, std::size_t extra) {
        const std::size_t size = FrameSize(regs.size(), extra);
        a.SUB(oaknut::util::SP, oaknut::util::SP, static_cast<std::uint32_t>(size));
        for (std::size_t i = 0; i < regs.size(); i += 2) {
            const oaknut::XReg r1(regs[i]);
            if (i + 1 < regs.size()) {
                a.STP(r1, oaknut::XReg(regs[i + 1]), oaknut::util::SP, static_cast<int>(i * 8));
            } else {
                a.STR(r1, oaknut::util::SP, static_cast<std::uint32_t>(i * 8));
            }
        }
    }
    void PopHost(const std::vector<int>& regs, std::size_t extra) {
        const std::size_t size = FrameSize(regs.size(), extra);
        for (std::size_t i = 0; i < regs.size(); i += 2) {
            const oaknut::XReg r1(regs[i]);
            if (i + 1 < regs.size()) {
                a.LDP(r1, oaknut::XReg(regs[i + 1]), oaknut::util::SP, static_cast<int>(i * 8));
            } else {
                a.LDR(r1, oaknut::util::SP, static_cast<std::uint32_t>(i * 8));
            }
        }
        a.ADD(oaknut::util::SP, oaknut::util::SP, static_cast<std::uint32_t>(size));
    }

private:
    enum class AluOp { Add, Sub, Cmp, And, Test, Or, Xor };
    enum class ShiftOp { Shl, Shr, Sar, Rol, Ror };

    struct MemRef {
        oaknut::XReg base;
        std::int64_t off;
    };

    static constexpr oaknut::XReg T0{16}, T1{8}, T2{5}, AT{17};
    static constexpr oaknut::XReg XZR{31};

    oaknut::CodeBlock mem;
    oaknut::CodeGenerator a;
    std::size_t max_size;
    std::size_t flush_from = 0;
    FlagState flags;
    bool reachable = true;

    static std::size_t FrameSize(std::size_t count, std::size_t extra) {
        return (count * 8 + extra + 15) & ~std::size_t{15};
    }

    static constexpr oaknut::XReg HostX(int x86_index) {
        return oaknut::XReg(HostIndex(x86_index));
    }
    static oaknut::XReg X(const Reg& r) {
        if (r.isHigh8()) {
            throw Error("high byte register used as a full register");
        }
        return HostX(r.getIdx());
    }
    static oaknut::WReg W(const Reg& r) {
        return X(r).toW();
    }
    static oaknut::WReg W(oaknut::XReg r) {
        return r.toW();
    }

    static std::uint64_t Truncate(std::uint64_t v, int bits) {
        return bits >= 64 ? v : v & ((std::uint64_t{1} << bits) - 1);
    }
    static std::uint64_t SignExtendImm32(std::uint64_t v) {
        return static_cast<std::uint64_t>(static_cast<std::int64_t>(static_cast<std::int32_t>(v)));
    }
    static int ScaleShift(int scale) {
        switch (scale) {
        case 1:
            return 0;
        case 2:
            return 1;
        case 4:
            return 2;
        case 8:
            return 3;
        }
        throw Error("address scale");
    }

    void AddImm(oaknut::XReg d, oaknut::XReg n, std::int64_t imm) {
        if (imm == 0) {
            if (d.index() != n.index()) {
                a.MOV(d, n);
            }
            return;
        }
        const bool neg = imm < 0;
        std::uint64_t mag = neg ? static_cast<std::uint64_t>(-imm) : static_cast<std::uint64_t>(imm);
        if (mag < (std::uint64_t{1} << 24)) {
            oaknut::XReg src = n;
            if (mag & 0xFFF) {
                if (neg) {
                    a.SUB(d, src, static_cast<std::uint32_t>(mag & 0xFFF));
                } else {
                    a.ADD(d, src, static_cast<std::uint32_t>(mag & 0xFFF));
                }
                src = d;
            }
            if (mag >> 12) {
                if (neg) {
                    a.SUB(d, src, static_cast<std::uint32_t>(mag & 0xFFF000));
                } else {
                    a.ADD(d, src, static_cast<std::uint32_t>(mag & 0xFFF000));
                }
            }
            return;
        }
        if (d.index() == n.index()) {
            throw Error("address offset too large");
        }
        a.MOV(d, static_cast<std::uint64_t>(imm));
        a.ADD(d, n, d);
    }

    MemRef Addr(const Address& m, int size) {
        const RegExp& e = m.getRegExp();
        if (e.base < 0 && e.index < 0) {
            throw Error("absolute address");
        }
        oaknut::XReg base = e.base >= 0 ? HostX(e.base) : XZR;
        if (e.index >= 0) {
            if (e.base >= 0) {
                a.ADD(AT, base, HostX(e.index), oaknut::AddSubShift::LSL, ScaleShift(e.scale));
            } else {
                a.LSL(AT, HostX(e.index), ScaleShift(e.scale));
            }
            base = AT;
        }
        const std::int64_t d = e.disp;
        if (d >= 0 && d % size == 0 && d / size < 4096) {
            return {base, d};
        }
        AddImm(AT, base, d);
        return {AT, 0};
    }

    void LoadB(oaknut::WReg t, const MemRef& m) {
        a.LDRB(t, m.base, static_cast<std::uint32_t>(m.off));
    }
    void LoadH(oaknut::WReg t, const MemRef& m) {
        a.LDRH(t, m.base, static_cast<std::uint32_t>(m.off));
    }

    // Loads a memory operand zero extended into t.
    oaknut::XReg Load(const Address& m, oaknut::XReg t, int bits) {
        const auto r = Addr(m, bits / 8);
        const auto off = static_cast<std::uint32_t>(r.off);
        switch (bits) {
        case 8:
            a.LDRB(W(t), r.base, off);
            break;
        case 16:
            a.LDRH(W(t), r.base, off);
            break;
        case 32:
            a.LDR(W(t), r.base, off);
            break;
        case 64:
            a.LDR(t, r.base, off);
            break;
        default:
            throw Error("load width");
        }
        return t;
    }

    void Store(const Address& m, oaknut::XReg v, int bits) {
        if (m.getBit() != 0) {
            bits = m.getBit();
        }
        const auto r = Addr(m, bits / 8);
        const auto off = static_cast<std::uint32_t>(r.off);
        switch (bits) {
        case 8:
            a.STRB(W(v), r.base, off);
            break;
        case 16:
            a.STRH(W(v), r.base, off);
            break;
        case 32:
            a.STR(W(v), r.base, off);
            break;
        case 64:
            a.STR(v, r.base, off);
            break;
        default:
            throw Error("store width");
        }
    }

    // A register holding the operand in its low bits. Narrow register operands are returned in
    // place with undefined upper bits unless zext is set.
    oaknut::XReg Read(const Operand& op, oaknut::XReg t, bool zext) {
        if (op.isMEM()) {
            return Load(static_cast<const Address&>(op), t, op.getBit());
        }
        const Reg& r = static_cast<const Reg&>(op);
        if (r.isHigh8()) {
            a.UBFX(W(t), W(HostX(r.getIdx() - 4)), 8, 8);
            return t;
        }
        if (!zext || r.getBit() == 64) {
            return X(r);
        }
        switch (r.getBit()) {
        case 8:
            a.UXTB(W(t), W(r));
            break;
        case 16:
            a.UXTH(W(t), W(r));
            break;
        default:
            a.MOV(W(t), W(r));
            break;
        }
        return t;
    }

    // Writes v into a register as an x86 instruction of that width would.
    void Write(const Reg& r, oaknut::XReg v) {
        if (r.isHigh8()) {
            const auto host = HostX(r.getIdx() - 4);
            DefHost(host.index());
            a.BFI(host, v, 8, 8);
            return;
        }
        Def(r);
        switch (r.getBit()) {
        case 64:
            if (X(r).index() != v.index()) {
                a.MOV(X(r), v);
            }
            break;
        case 32:
            a.MOV(W(r), W(v));
            break;
        case 16:
            a.BFI(X(r), v, 0, 16);
            break;
        case 8:
            a.BFI(X(r), v, 0, 8);
            break;
        default:
            throw Error("register width");
        }
    }

    void Put(const Operand& d, oaknut::XReg v) {
        if (d.isMEM()) {
            Store(static_cast<const Address&>(d), v, d.getBit());
        } else {
            Write(static_cast<const Reg&>(d), v);
        }
    }

    // Called before a register is written. Flags that are still read from it are computed first.
    void Def(const Reg& r) {
        DefHost(r.isHigh8() ? HostIndex(r.getIdx() - 4) : HostIndex(r.getIdx()));
    }
    void DefHost(int host) {
        if (flags.kind == FlagState::Kind::Lazy && flags.lazy_reg == host) {
            Materialize();
        }
    }

    void Materialize() {
        if (flags.kind != FlagState::Kind::Lazy) {
            return;
        }
        const oaknut::XReg r(flags.lazy_reg);
        switch (flags.lazy_bits) {
        case 64:
            a.TST(r, r);
            break;
        case 32:
            a.TST(W(r), W(r));
            break;
        default:
            a.CMN(oaknut::WReg(31), W(r), oaknut::AddSubShift::LSL, 32 - flags.lazy_bits);
            break;
        }
        flags.kind = FlagState::Kind::Nzcv;
        flags.lazy_reg = -1;
        flags.lazy_bits = 0;
    }

    void SetLazy(const Reg& r, int bits, FlagState::Carry c, bool o) {
        if (r.isHigh8()) {
            throw Error("lazy flags of a high byte register");
        }
        flags = {FlagState::Kind::Lazy, true, c, o, HostIndex(r.getIdx()), bits};
    }

    static void Merge(Label& label, const FlagState& state) {
        if (label.l.is_bound()) {
            if (label.flags.kind != FlagState::Kind::Unknown && !(label.flags == state)) {
                throw Error("jump back with different flags");
            }
            return;
        }
        if (!label.has_flags) {
            label.has_flags = true;
            label.flags = state;
        } else if (!(label.flags == state)) {
            label.flags_conflict = true;
        }
    }

    oaknut::Cond HostCond(CC cc) {
        Materialize();
        if (flags.kind != FlagState::Kind::Nzcv) {
            throw Error("flags read when unknown");
        }
        using C = FlagState::Carry;
        const auto need_zs = [&] {
            if (!flags.zs) {
                throw Error("ZF/SF read when unknown");
            }
        };
        switch (cc) {
        case CC::Z:
            need_zs();
            return oaknut::Cond::EQ;
        case CC::NZ:
            need_zs();
            return oaknut::Cond::NE;
        case CC::C:
        case CC::NC: {
            const bool set = cc == CC::C;
            switch (flags.c) {
            case C::Carry:
                return set ? oaknut::Cond::CS : oaknut::Cond::CC;
            case C::Borrow:
                return set ? oaknut::Cond::CC : oaknut::Cond::CS;
            case C::NotZ:
                return set ? oaknut::Cond::NE : oaknut::Cond::EQ;
            case C::Zero:
                return set ? oaknut::Cond::NV : oaknut::Cond::AL;
            default:
                throw Error("CF read when unknown");
            }
        }
        case CC::A:
            need_zs();
            if (flags.c == C::Borrow) {
                return oaknut::Cond::HI;
            }
            if (flags.c == C::Zero) {
                return oaknut::Cond::NE;
            }
            throw Error("above read with this carry");
        case CC::L:
        case CC::LE:
            need_zs();
            if (!flags.o) {
                throw Error("OF read when unknown");
            }
            return cc == CC::L ? oaknut::Cond::LT : oaknut::Cond::LE;
        case CC::O:
            if (!flags.o) {
                throw Error("OF read when unknown");
            }
            return oaknut::Cond::VS;
        }
        throw Error("condition");
    }

    void SetCC(CC cc, const Operand& d) {
        const oaknut::Cond cond = HostCond(cc);
        if (cond == oaknut::Cond::NV) {
            a.MOV(W(T0), oaknut::WReg(31));
        } else if (cond == oaknut::Cond::AL) {
            a.MOV(W(T0), 1u);
        } else {
            a.CSET(W(T0), cond);
        }
        if (d.isMEM()) {
            // setcc stores one byte whatever the size of the memory operand.
            Store(Address(8, static_cast<const Address&>(d).getRegExp()), T0, 8);
            return;
        }
        if (d.getBit() != 8) {
            throw Error("setcc width");
        }
        Put(d, T0);
    }

    void Jcc(CC cc, Label& label) {
        const oaknut::Cond cond = HostCond(cc);
        if (cond == oaknut::Cond::NV) {
            return;
        }
        Merge(label, flags);
        if (cond == oaknut::Cond::AL) {
            a.B(label.l);
            reachable = false;
            return;
        }
        if (label.l.is_bound()) {
            const std::ptrdiff_t distance = label.l.offset() - a.offset();
            if (distance < -(1 << 20) + 4 || distance >= (1 << 20)) {
                oaknut::Label skip;
                a.B(Invert(cond), skip);
                a.B(label.l);
                a.l(skip);
                return;
            }
        }
        a.B(cond, label.l);
    }

    static oaknut::Cond Invert(oaknut::Cond c) {
        return static_cast<oaknut::Cond>(static_cast<int>(c) ^ 1);
    }

    void Alu(AluOp op, const Operand& d, const Operand* s, std::uint32_t imm32) {
        const int bits = d.getBit() != 0 ? d.getBit() : (s ? s->getBit() : 0);
        if (bits != 8 && bits != 16 && bits != 32 && bits != 64) {
            throw Error("alu width");
        }
        if (s && s->getBit() != bits) {
            throw Error("alu operand widths differ");
        }
        if (!s && op != AluOp::Test && bits == 16) {
            const std::uint32_t high = imm32 & 0xFFFF0000;
            if (high != 0 && high != 0xFFFF0000) {
                throw Error("immediate too big");
            }
        }
        const std::uint64_t imm = bits == 64 ? SignExtendImm32(imm32) : Truncate(imm32, bits);
        const bool arith = op == AluOp::Add || op == AluOp::Sub || op == AluOp::Cmp;
        const bool sub = op == AluOp::Sub || op == AluOp::Cmp;
        const bool writes = op != AluOp::Cmp && op != AluOp::Test;
        const bool reg_dst = d.isREG();
        const bool wide = bits >= 32;
        const bool x = bits == 64;
        const int sh = 32 - bits;

        const oaknut::XReg lhs = Read(d, T1, false);
        // The right operand is a register, or an immediate encoded in the instruction.
        oaknut::XReg rhs = XZR;
        bool rhs_imm = false;
        if (s) {
            rhs = Read(*s, T2, false);
        } else if (arith) {
            const std::uint64_t v = wide ? imm : (imm << sh) & 0xFFFFFFFF;
            if (wide && oaknut::AddSubImm::is_valid(v)) {
                rhs_imm = true;
            } else if (v != 0) {
                a.MOV(T2, v);
                rhs = T2;
            }
        } else if (imm != 0 && LogicalImmOk(imm, x ? 64 : 32)) {
            rhs_imm = true;
        } else if (imm != 0) {
            a.MOV(T2, imm);
            rhs = T2;
        }
        // Every one of these sets the flags, so flags still read from a register are dropped.
        flags = {};

        if (wide) {
            const oaknut::XReg out = writes ? (reg_dst ? X(static_cast<const Reg&>(d)) : T1) : XZR;
            const oaknut::WReg wout = W(out), wl = W(lhs), wr = W(rhs);
            switch (op) {
            case AluOp::Add:
            case AluOp::Sub:
            case AluOp::Cmp:
                if (rhs_imm) {
                    const oaknut::AddSubImm i(imm);
                    if (x) {
                        sub ? a.SUBS(out, lhs, i) : a.ADDS(out, lhs, i);
                    } else {
                        sub ? a.SUBS(wout, wl, i) : a.ADDS(wout, wl, i);
                    }
                } else if (x) {
                    sub ? a.SUBS(out, lhs, rhs) : a.ADDS(out, lhs, rhs);
                } else {
                    sub ? a.SUBS(wout, wl, wr) : a.ADDS(wout, wl, wr);
                }
                flags = {FlagState::Kind::Nzcv, true,
                         sub ? FlagState::Carry::Borrow : FlagState::Carry::Carry, true};
                break;
            case AluOp::And:
            case AluOp::Test:
                if (rhs_imm) {
                    x ? a.ANDS(out, lhs, oaknut::BitImm64(imm))
                      : a.ANDS(wout, wl, oaknut::BitImm32(static_cast<std::uint32_t>(imm)));
                } else {
                    x ? a.ANDS(out, lhs, rhs) : a.ANDS(wout, wl, wr);
                }
                flags = {FlagState::Kind::Nzcv, true, FlagState::Carry::Zero, true};
                break;
            case AluOp::Or:
            case AluOp::Xor: {
                const bool orr = op == AluOp::Or;
                if (rhs_imm) {
                    if (x) {
                        orr ? a.ORR(out, lhs, oaknut::BitImm64(imm)) : a.EOR(out, lhs, oaknut::BitImm64(imm));
                    } else {
                        const oaknut::BitImm32 i(static_cast<std::uint32_t>(imm));
                        orr ? a.ORR(wout, wl, i) : a.EOR(wout, wl, i);
                    }
                } else if (x) {
                    orr ? a.ORR(out, lhs, rhs) : a.EOR(out, lhs, rhs);
                } else {
                    orr ? a.ORR(wout, wl, wr) : a.EOR(wout, wl, wr);
                }
                if (reg_dst) {
                    SetLazy(static_cast<const Reg&>(d), bits, FlagState::Carry::Zero, true);
                } else {
                    x ? a.TST(out, out) : a.TST(wout, wout);
                    flags = {FlagState::Kind::Nzcv, true, FlagState::Carry::Zero, true};
                }
                break;
            }
            }
            if (writes && !reg_dst) {
                Store(static_cast<const Address&>(d), T1, bits);
            }
            return;
        }

        // 8 and 16 bits: the result is computed in T0, the flags from it shifted to the top.
        const oaknut::WReg t = W(T0);
        if (arith) {
            a.LSL(t, W(lhs), sh);
            if (s) {
                sub ? a.SUBS(t, t, W(rhs), oaknut::AddSubShift::LSL, sh)
                    : a.ADDS(t, t, W(rhs), oaknut::AddSubShift::LSL, sh);
            } else {
                sub ? a.SUBS(t, t, W(rhs)) : a.ADDS(t, t, W(rhs));
            }
            flags = {FlagState::Kind::Nzcv, true,
                     sub ? FlagState::Carry::Borrow : FlagState::Carry::Carry, true};
            if (writes) {
                a.LSR(t, t, sh);
                PutKeepFlags(d, T0);
            }
            return;
        }
        if (rhs_imm) {
            const oaknut::BitImm32 i(static_cast<std::uint32_t>(imm));
            op == AluOp::Or ? a.ORR(t, W(lhs), i) : op == AluOp::Xor ? a.EOR(t, W(lhs), i) : a.AND(t, W(lhs), i);
        } else {
            op == AluOp::Or ? a.ORR(t, W(lhs), W(rhs))
                            : op == AluOp::Xor ? a.EOR(t, W(lhs), W(rhs)) : a.AND(t, W(lhs), W(rhs));
        }
        if (writes && reg_dst) {
            Write(static_cast<const Reg&>(d), T0);
            SetLazy(static_cast<const Reg&>(d), bits, FlagState::Carry::Zero, true);
            return;
        }
        a.CMN(oaknut::WReg(31), t, oaknut::AddSubShift::LSL, sh);
        flags = {FlagState::Kind::Nzcv, true, FlagState::Carry::Zero, true};
        if (writes) {
            Store(static_cast<const Address&>(d), T0, bits);
        }
    }

    // Writes a result whose flags are already in NZCV.
    void PutKeepFlags(const Operand& d, oaknut::XReg v) {
        const FlagState keep = flags;
        flags = {};
        Put(d, v);
        flags = keep;
    }

    static bool LogicalImmOk(std::uint64_t v, int bits) {
        if (bits == 64) {
            return oaknut::detail::encode_bit_imm(v).has_value();
        }
        const auto e = oaknut::detail::encode_bit_imm(static_cast<std::uint32_t>(v));
        return e.has_value() && (*e & 0x1000) == 0;
    }

    void Shift(ShiftOp op, const Operand& d, int n, const Reg8* count) {
        const int bits = d.getBit();
        const bool rotate = op == ShiftOp::Rol || op == ShiftOp::Ror;
        if (count) {
            if (count->getIdx() != Operand::CL || rotate) {
                throw Error("variable shift form");
            }
        } else {
            n &= bits == 64 ? 63 : 31;
            if (n == 0) {
                if (d.isREG() && bits == 32) {
                    const Reg& r = static_cast<const Reg&>(d);
                    Def(r);
                    a.MOV(W(r), W(r));
                }
                return;
            }
        }
        if (rotate && d.isREG()) {
            Def(static_cast<const Reg&>(d));
        }
        const auto cnt = HostX(Operand::CL);
        const auto v = Read(d, T1, false);
        const bool in_place = d.isREG() && bits >= 32;
        oaknut::XReg out = in_place ? X(static_cast<const Reg&>(d)) : T0;
        if (in_place && !rotate) {
            flags = {};
        }
        if (bits == 64 || bits == 32) {
            const bool x = bits == 64;
            switch (op) {
            case ShiftOp::Shl:
                count ? (x ? a.LSL(out, v, cnt) : a.LSL(W(out), W(v), W(cnt)))
                      : (x ? a.LSL(out, v, n) : a.LSL(W(out), W(v), n));
                break;
            case ShiftOp::Shr:
                count ? (x ? a.LSR(out, v, cnt) : a.LSR(W(out), W(v), W(cnt)))
                      : (x ? a.LSR(out, v, n) : a.LSR(W(out), W(v), n));
                break;
            case ShiftOp::Sar:
                count ? (x ? a.ASR(out, v, cnt) : a.ASR(W(out), W(v), W(cnt)))
                      : (x ? a.ASR(out, v, n) : a.ASR(W(out), W(v), n));
                break;
            case ShiftOp::Rol:
                x ? a.ROR(out, v, (64 - n) & 63) : a.ROR(W(out), W(v), (32 - n) & 31);
                break;
            case ShiftOp::Ror:
                x ? a.ROR(out, v, n) : a.ROR(W(out), W(v), n);
                break;
            }
        } else {
            const oaknut::WReg t = W(T0);
            const bool b8 = bits == 8;
            switch (op) {
            case ShiftOp::Shl:
                count ? a.LSL(t, W(v), W(cnt)) : a.LSL(t, W(v), n);
                break;
            case ShiftOp::Shr:
                b8 ? a.UXTB(t, W(v)) : a.UXTH(t, W(v));
                count ? a.LSR(t, t, W(cnt)) : a.LSR(t, t, n);
                break;
            case ShiftOp::Sar:
                b8 ? a.SXTB(t, W(v)) : a.SXTH(t, W(v));
                count ? a.ASR(t, t, W(cnt)) : a.ASR(t, t, n);
                break;
            case ShiftOp::Rol:
            case ShiftOp::Ror: {
                int r = n % bits;
                if (op == ShiftOp::Rol) {
                    r = (bits - r) % bits;
                }
                b8 ? a.UXTB(t, W(v)) : a.UXTH(t, W(v));
                a.ORR(t, t, t, oaknut::LogShift::LSL, bits);
                if (r != 0) {
                    a.LSR(t, t, r);
                }
                break;
            }
            }
            out = T0;
        }

        if (rotate) {
            // ZF and SF keep their values. CF and OF change.
            const FlagState keep = flags;
            if (!in_place) {
                flags = {};
                Put(d, out);
            }
            flags = keep;
            flags.c = FlagState::Carry::Unknown;
            flags.o = false;
            return;
        }
        if (count) {
            // With a zero count x86 keeps the flags, otherwise they are those of the result.
            if (!in_place) {
                flags = {};
                Put(d, out);
            }
            flags = {};
            return;
        }
        if (!in_place) {
            flags = {};
            Put(d, out);
        }
        if (d.isREG()) {
            SetLazy(static_cast<const Reg&>(d), bits, FlagState::Carry::Unknown, false);
        } else {
            if (bits == 64) {
                a.TST(T0, T0);
            } else {
                a.CMN(oaknut::WReg(31), W(T0), oaknut::AddSubShift::LSL, 32 - bits);
            }
            flags = {FlagState::Kind::Nzcv, true, FlagState::Carry::Unknown, false};
        }
    }

    void BitTest(const Operand& d, int bit) {
        const int bits = d.getBit();
        bit &= bits - 1;
        const auto v = Read(d, T1, false);
        if (bits == 64) {
            a.TST(v, oaknut::BitImm64(std::uint64_t{1} << bit));
        } else {
            a.TST(W(v), oaknut::BitImm32(std::uint32_t{1} << bit));
        }
        flags = {FlagState::Kind::Nzcv, false, FlagState::Carry::NotZ, false};
    }

    void BitModify(const Operand& d, int bit, bool set) {
        const int bits = d.getBit();
        bit &= bits - 1;
        if (d.isREG() && bits >= 32) {
            const Reg& r = static_cast<const Reg&>(d);
            if (bits == 64) {
                set ? a.ORR(X(r), X(r), oaknut::BitImm64(std::uint64_t{1} << bit))
                    : a.AND(X(r), X(r), oaknut::BitImm64(~(std::uint64_t{1} << bit)));
            } else {
                set ? a.ORR(W(r), W(r), oaknut::BitImm32(std::uint32_t{1} << bit))
                    : a.AND(W(r), W(r), oaknut::BitImm32(~(std::uint32_t{1} << bit)));
            }
            return;
        }
        const auto v = Read(d, T1, false);
        set ? a.ORR(W(T0), W(v), oaknut::BitImm32(std::uint32_t{1} << bit))
            : a.AND(W(T0), W(v), oaknut::BitImm32(~(std::uint32_t{1} << bit)));
        PutKeepFlags(d, T0);
    }
};

} // namespace Xbyak
