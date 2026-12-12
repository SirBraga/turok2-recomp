#include "n64mem.h"

enum {
    BUTTON_HISTORY = 0x2C,
    HISTORY_ENTRY_SIZE = 4,
    HISTORY_ENTRIES = 20,
    ENTRY_AGE = 1,
    ENTRY_REPEAT = 2,
    ENTRY_HELD = 3,
    AUTHORED_VI_HZ = 60,
    MAX_CONTROLLERS = 4,
    CONTROLLERS = 0x800F5EC0,
    CONTROLLER_SIZE = 0x224,
};

uint32_t turok2_host_vi_hz(void);
void func_00284EB8_recomp(uint8_t* rdram, recomp_context* ctx);

static int8_t load_s8(uint8_t* rdram, n64ptr addr) {
    return (int8_t)MEM_B(0, n64_reg(addr));
}

static void store_s8(uint8_t* rdram, n64ptr addr, int8_t value) {
    MEM_B(0, n64_reg(addr)) = value;
}

// Controller_ProcessInput runs once per VI. Its double-tap window, hold
// timer and auto-repeat countdown are counted in authored 60 Hz VIs, so at
// a 120 Hz VI they ran twice as fast. On the VIs between authored ones,
// undo the plain one-step ticks but keep anything a press or repeat fired.
static void undo_plain_ticks(uint8_t* rdram, n64ptr history, const int8_t* before) {
    for (int i = 0; i < HISTORY_ENTRIES; i++) {
        const n64ptr entry = history + (n64ptr)(i * HISTORY_ENTRY_SIZE);
        const int8_t* old = before + i * HISTORY_ENTRY_SIZE;
        const int8_t age = load_s8(rdram, entry + ENTRY_AGE);
        if (age == (int8_t)(old[ENTRY_AGE] + 1)) {
            store_s8(rdram, entry + ENTRY_AGE, old[ENTRY_AGE]);
        }
        const int8_t repeat = load_s8(rdram, entry + ENTRY_REPEAT);
        if (repeat == (int8_t)(old[ENTRY_REPEAT] - 1)) {
            store_s8(rdram, entry + ENTRY_REPEAT, old[ENTRY_REPEAT]);
        }
        const uint8_t held = (uint8_t)load_s8(rdram, entry + ENTRY_HELD);
        if (held == (uint8_t)((uint8_t)old[ENTRY_HELD] + 1)) {
            store_s8(rdram, entry + ENTRY_HELD, old[ENTRY_HELD]);
        }
    }
}

static int controller_slot(n64ptr controller) {
    const uint32_t offset = controller - CONTROLLERS;
    if (offset % CONTROLLER_SIZE != 0 || offset / CONTROLLER_SIZE >= MAX_CONTROLLERS) {
        return -1;
    }
    return (int)(offset / CONTROLLER_SIZE);
}

static void process_input(uint8_t* rdram, recomp_context* ctx) {
    static uint32_t vi_credit[MAX_CONTROLLERS];
    const n64ptr controller = n64_arg(ctx, 0);
    const int slot = controller_slot(controller);
    const uint32_t vi_hz = turok2_host_vi_hz();
    if (slot < 0 || vi_hz <= AUTHORED_VI_HZ) {
        func_00284EB8_recomp(rdram, ctx);
        return;
    }

    vi_credit[slot] += AUTHORED_VI_HZ;
    const int authored = vi_credit[slot] >= vi_hz;
    if (authored) {
        vi_credit[slot] -= vi_hz;
        func_00284EB8_recomp(rdram, ctx);
        return;
    }

    int8_t before[HISTORY_ENTRIES * HISTORY_ENTRY_SIZE];
    const n64ptr history = controller + BUTTON_HISTORY;
    for (int i = 0; i < HISTORY_ENTRIES * HISTORY_ENTRY_SIZE; i++) {
        before[i] = load_s8(rdram, history + (n64ptr)i);
    }
    func_00284EB8_recomp(rdram, ctx);
    undo_plain_ticks(rdram, history, before);
}

HYBRID_REPLACE(00284EB8, process_input)
