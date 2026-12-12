#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

#include "recomp.h"

extern "C" {
void func_00200500(uint8_t*, recomp_context*);
void func_00200518(uint8_t*, recomp_context*);
void func_00200574(uint8_t*, recomp_context*);
void func_002005D0(uint8_t*, recomp_context*);
void func_00200684(uint8_t*, recomp_context*);
void func_00200738(uint8_t*, recomp_context*);
void func_00200500_recomp(uint8_t*, recomp_context*);
void func_00200518_recomp(uint8_t*, recomp_context*);
void func_00200574_recomp(uint8_t*, recomp_context*);
void func_002005D0_recomp(uint8_t*, recomp_context*);
void func_00200684_recomp(uint8_t*, recomp_context*);
void func_00200738_recomp(uint8_t*, recomp_context*);
}

extern "C" void turok2_get_keyboard_movement(float* x, float* y) { if (x) *x = 0.0f; if (y) *y = 0.0f; }
extern "C" void turok2_get_weapon_keys(bool* previous, bool* next) { if (previous) *previous = false; if (next) *next = false; }
extern "C" void turok2_take_mouse_deltas(float* dx, float* dy, bool* captured) {
    if (dx) *dx = 0.0f;
    if (dy) *dy = 0.0f;
    if (captured) *captured = false;
}
void turok2_debug_tick(uint8_t*, int) {}

namespace {
using RecompFn = void (*)(uint8_t*, recomp_context*);

struct Op {
    RecompFn native;
    RecompFn recomp;
};

constexpr Op kConstruct{func_00200500, func_00200500_recomp};
constexpr Op kAddHead{func_00200518, func_00200518_recomp};
constexpr Op kAddTail{func_00200574, func_00200574_recomp};
constexpr Op kInsertBefore{func_002005D0, func_002005D0_recomp};
constexpr Op kInsertAfter{func_00200684, func_00200684_recomp};
constexpr Op kRemove{func_00200738, func_00200738_recomp};

constexpr size_t kRdramSize = 8 * 1024 * 1024;
constexpr uint32_t kList = 0x80100000u;
constexpr uint32_t kElements = 0x80200000u;
constexpr uint32_t kStride = 0x40;
constexpr int kElementCount = 64;

gpr reg(uint32_t value) {
    return static_cast<gpr>(static_cast<int32_t>(value));
}

struct Pair {
    std::vector<uint8_t> native = std::vector<uint8_t>(kRdramSize);
    std::vector<uint8_t> recomp = std::vector<uint8_t>(kRdramSize);

    void call(const Op& op, uint32_t a0, uint32_t a1, uint32_t a2) {
        recomp_context ctx_native{};
        ctx_native.r4 = reg(a0);
        ctx_native.r5 = reg(a1);
        ctx_native.r6 = reg(a2);
        recomp_context ctx_recomp = ctx_native;
        op.native(native.data(), &ctx_native);
        op.recomp(recomp.data(), &ctx_recomp);
    }

    bool same() const {
        return std::memcmp(native.data(), recomp.data(), kRdramSize) == 0;
    }
};

uint32_t element(int index) {
    return kElements + static_cast<uint32_t>(index) * kStride;
}

bool run_seed(uint32_t seed, int steps) {
    std::mt19937 rng(seed);
    Pair pair;
    const uint32_t last_offset = (rng() % 8) * 4;
    uint32_t next_offset = (rng() % 8) * 4;
    if (next_offset == last_offset) next_offset = (next_offset + 4) % 32;
    pair.call(kConstruct, kList, last_offset, next_offset);

    std::vector<bool> member(kElementCount, false);
    auto pick = [&](bool want) -> int {
        std::vector<int> pool;
        for (int i = 0; i < kElementCount; ++i) if (member[i] == want) pool.push_back(i);
        return pool.empty() ? -1 : pool[rng() % pool.size()];
    };

    for (int step = 0; step < steps; ++step) {
        const int kind = static_cast<int>(rng() % 5);
        const int outside = pick(false);
        const int inside = pick(true);
        if (kind == 0 && outside >= 0) {
            pair.call(kAddHead, kList, element(outside), 0);
            member[outside] = true;
        } else if (kind == 1 && outside >= 0) {
            pair.call(kAddTail, kList, element(outside), 0);
            member[outside] = true;
        } else if (kind == 2 && outside >= 0 && inside >= 0) {
            pair.call(kInsertBefore, kList, element(inside), element(outside));
            member[outside] = true;
        } else if (kind == 3 && outside >= 0 && inside >= 0) {
            pair.call(kInsertAfter, kList, element(inside), element(outside));
            member[outside] = true;
        } else if (inside >= 0) {
            pair.call(kRemove, kList, element(inside), 0);
            member[inside] = false;
        }
        if (!pair.same()) {
            std::printf("seed %u diverged at step %d (op %d)\n", seed, step, kind);
            return false;
        }
    }
    return true;
}
}

int main() {
    int failures = 0;
    for (uint32_t seed = 1; seed <= 200; ++seed) {
        if (!run_seed(seed, 500)) ++failures;
    }
    std::printf("CList native vs recomp: %d/200 seeds diverged\n", failures);
    return failures == 0 ? 0 : 1;
}
