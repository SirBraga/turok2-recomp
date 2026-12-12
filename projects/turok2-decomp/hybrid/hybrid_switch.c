#include <stdlib.h>
#include <string.h>

#include "n64mem.h"

int turok2_hybrid_enabled(void) {
    static int state = -1;
    if (state < 0) {
        const char* value = getenv("TUROK2_HYBRID_OFF");
        state = (value == NULL || value[0] == '\0' || strcmp(value, "0") == 0) ? 1 : 0;
    }
    return state;
}
