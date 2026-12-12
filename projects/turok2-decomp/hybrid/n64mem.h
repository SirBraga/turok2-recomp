#ifndef TUROK2_HYBRID_N64MEM_H
#define TUROK2_HYBRID_N64MEM_H

#include "recomp.h"

typedef uint32_t n64ptr;

static inline gpr n64_reg(n64ptr addr) {
    return (gpr)(int32_t)addr;
}

static inline uint32_t n64_load_u32(uint8_t* rdram, n64ptr addr) {
    return (uint32_t)MEM_W(0, n64_reg(addr));
}

static inline void n64_store_u32(uint8_t* rdram, n64ptr addr, uint32_t value) {
    MEM_W(0, n64_reg(addr)) = (int32_t)value;
}

static inline n64ptr n64_arg(const recomp_context* ctx, int index) {
    const gpr args[4] = { ctx->r4, ctx->r5, ctx->r6, ctx->r7 };
    return (n64ptr)args[index];
}

static inline uint16_t n64_load_u16(uint8_t* rdram, n64ptr addr) {
    return (uint16_t)MEM_HU(0, n64_reg(addr));
}

static inline int turok2_n64_in_ram(n64ptr addr) {
    return addr >= 0x80000000u && addr < 0x80800000u;
}

static inline int turok2_n64_readable(n64ptr addr) {
    return turok2_n64_in_ram(addr) ||
        (addr >= RECOMP_USEG_BANKS_START && addr < RECOMP_USEG_BANKS_END);
}

int turok2_hybrid_enabled(void);

#define HYBRID_REPLACE(vram, native_fn)                                          \
    void func_##vram##_recomp(uint8_t* rdram, recomp_context* ctx);              \
    RECOMP_FUNC void func_##vram(uint8_t* rdram, recomp_context* ctx) {          \
        if (!turok2_hybrid_enabled()) {                                          \
            func_##vram##_recomp(rdram, ctx);                                    \
            return;                                                              \
        }                                                                        \
        native_fn(rdram, ctx);                                                   \
    }

#endif
