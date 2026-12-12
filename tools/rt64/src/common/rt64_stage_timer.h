//
// RT64
//

#pragma once

#include <chrono>
#include <cstdio>
#include <cstdlib>

namespace RT64 {
    // TUROK2_HITCH_LOG: split one pass of a thread loop into named stages and
    // print them only when the whole pass is slow, so a stall can be pinned
    // to the stage that owns it.
    class StageTimer {
    public:
        explicit StageTimer(const char *name) : name(name), start(Clock::now()), last(start) {}

        void mark(const char *stage) {
            if (!enabled() || (count >= MaxStages)) {
                return;
            }
            const Clock::time_point now = Clock::now();
            stages[count] = { stage, std::chrono::duration<double, std::milli>(now - last).count() };
            count++;
            last = now;
        }

        void report(double thresholdMs) {
            if (!enabled()) {
                return;
            }
            static uint64_t reports = 0;
            const double totalMs = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
            if ((totalMs <= thresholdMs) || (reports >= 3000)) {
                return;
            }
            reports++;
            const double clockMs = std::chrono::duration<double, std::milli>(Clock::now().time_since_epoch()).count();
            char line[512];
            int length = std::snprintf(line, sizeof(line), "[hitch:stages] t=%.0f %s total=%.1fms", clockMs, name, totalMs);
            for (int i = 0; (i < count) && (length > 0) && (length < int(sizeof(line))); i++) {
                if (stages[i].ms >= 0.5) {
                    length += std::snprintf(line + length, sizeof(line) - length, " %s=%.1f", stages[i].stage, stages[i].ms);
                }
            }
            std::fprintf(stderr, "%s\n", line);
        }

    private:
        using Clock = std::chrono::steady_clock;
        static constexpr int MaxStages = 16;

        struct Stage {
            const char *stage;
            double ms;
        };

        static bool enabled() {
            static const bool on = std::getenv("TUROK2_HITCH_LOG") != nullptr;
            return on;
        }

        const char *name;
        Clock::time_point start;
        Clock::time_point last;
        Stage stages[MaxStages] = {};
        int count = 0;
    };
};
