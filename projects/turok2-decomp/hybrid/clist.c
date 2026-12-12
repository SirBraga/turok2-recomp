#include "n64mem.h"

enum {
    CLIST_HEAD = 0x00,
    CLIST_TAIL = 0x04,
    CLIST_LAST_OFFSET = 0x08,
    CLIST_NEXT_OFFSET = 0x0C,
    CLIST_COUNT = 0x10,
};

typedef struct CListView {
    uint8_t* rdram;
    n64ptr list;
} CListView;

static n64ptr list_get(const CListView* v, uint32_t field) {
    return n64_load_u32(v->rdram, v->list + field);
}

static void list_set(const CListView* v, uint32_t field, n64ptr value) {
    n64_store_u32(v->rdram, v->list + field, value);
}

static n64ptr last_link(const CListView* v, n64ptr element) {
    return element + list_get(v, CLIST_LAST_OFFSET);
}

static n64ptr next_link(const CListView* v, n64ptr element) {
    return element + list_get(v, CLIST_NEXT_OFFSET);
}

static n64ptr get_last(const CListView* v, n64ptr element) {
    return n64_load_u32(v->rdram, last_link(v, element));
}

static n64ptr get_next(const CListView* v, n64ptr element) {
    return n64_load_u32(v->rdram, next_link(v, element));
}

static void set_last(const CListView* v, n64ptr element, n64ptr value) {
    n64_store_u32(v->rdram, last_link(v, element), value);
}

static void set_next(const CListView* v, n64ptr element, n64ptr value) {
    n64_store_u32(v->rdram, next_link(v, element), value);
}

static void bump_count(const CListView* v, int32_t delta) {
    list_set(v, CLIST_COUNT, (n64ptr)((int32_t)list_get(v, CLIST_COUNT) + delta));
}

static void clist_construct(const CListView* v, n64ptr last_offset, n64ptr next_offset) {
    list_set(v, CLIST_LAST_OFFSET, last_offset);
    list_set(v, CLIST_NEXT_OFFSET, next_offset);
    list_set(v, CLIST_TAIL, 0);
    list_set(v, CLIST_HEAD, 0);
    list_set(v, CLIST_COUNT, 0);
}

static void clist_add_head(const CListView* v, n64ptr element) {
    n64ptr head = list_get(v, CLIST_HEAD);
    if (head != 0) {
        set_next(v, element, head);
        set_last(v, head, element);
    } else {
        set_next(v, element, 0);
        list_set(v, CLIST_TAIL, element);
    }
    set_last(v, element, 0);
    list_set(v, CLIST_HEAD, element);
    bump_count(v, 1);
}

static void clist_add_tail(const CListView* v, n64ptr element) {
    n64ptr tail = list_get(v, CLIST_TAIL);
    if (tail != 0) {
        set_last(v, element, tail);
        set_next(v, tail, element);
    } else {
        set_last(v, element, 0);
        list_set(v, CLIST_HEAD, element);
    }
    set_next(v, element, 0);
    list_set(v, CLIST_TAIL, element);
    bump_count(v, 1);
}

static void clist_insert_before(const CListView* v, n64ptr anchor, n64ptr element) {
    n64ptr prev = get_last(v, anchor);
    if (prev == 0) {
        clist_add_head(v, element);
        return;
    }
    set_next(v, prev, element);
    set_last(v, element, prev);
    set_last(v, anchor, element);
    set_next(v, element, anchor);
    bump_count(v, 1);
}

static void clist_insert_after(const CListView* v, n64ptr anchor, n64ptr element) {
    n64ptr next = get_next(v, anchor);
    if (next == 0) {
        clist_add_tail(v, element);
        return;
    }
    set_last(v, next, element);
    set_next(v, element, next);
    set_next(v, anchor, element);
    set_last(v, element, anchor);
    bump_count(v, 1);
}

static void clist_remove(const CListView* v, n64ptr element) {
    n64ptr prev = get_last(v, element);
    if (prev != 0) {
        set_next(v, prev, get_next(v, element));
    }
    n64ptr next = get_next(v, element);
    if (next != 0) {
        set_last(v, next, get_last(v, element));
    }
    if (list_get(v, CLIST_HEAD) == element) {
        list_set(v, CLIST_HEAD, get_next(v, element));
    }
    if (list_get(v, CLIST_TAIL) == element) {
        list_set(v, CLIST_TAIL, get_last(v, element));
    }
    bump_count(v, -1);
}

#define HYBRID_OVERRIDE(vram, body)                                              \
    void func_##vram##_recomp(uint8_t* rdram, recomp_context* ctx);              \
    RECOMP_FUNC void func_##vram(uint8_t* rdram, recomp_context* ctx) {          \
        if (!turok2_hybrid_enabled()) {                                          \
            func_##vram##_recomp(rdram, ctx);                                    \
            return;                                                              \
        }                                                                        \
        const CListView view = { rdram, n64_arg(ctx, 0) };                       \
        body;                                                                    \
    }

HYBRID_OVERRIDE(00200500, clist_construct(&view, n64_arg(ctx, 1), n64_arg(ctx, 2)))
HYBRID_OVERRIDE(00200518, clist_add_head(&view, n64_arg(ctx, 1)))
HYBRID_OVERRIDE(00200574, clist_add_tail(&view, n64_arg(ctx, 1)))
HYBRID_OVERRIDE(002005D0, clist_insert_before(&view, n64_arg(ctx, 1), n64_arg(ctx, 2)))
HYBRID_OVERRIDE(00200684, clist_insert_after(&view, n64_arg(ctx, 1), n64_arg(ctx, 2)))
HYBRID_OVERRIDE(00200738, clist_remove(&view, n64_arg(ctx, 1)))
