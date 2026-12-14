#ifndef WRK_H
#define WRK_H

#include "types.h"

/*
 * wrk: Real-time execution & background pipeline tracer ("<command> | wrk")
 * Zero heap allocation, negligible overhead when inactive.
 */

void wrk_begin(const char *cmd_line);
void wrk_end(const char *cmd_name, int exit_code);
int  wrk_is_enabled(void);
void wrk_set_paused(int paused);

/* Live stage logging helpers (all no-op instantly when wrk is disabled) */
void wrk_step(const char *stage, const char *msg);
void wrk_kv(const char *stage, const char *key, const char *val);
void wrk_num(const char *stage, const char *msg, int64_t val, const char *unit);
void wrk_hex(const char *stage, const char *msg, uint64_t val);
void wrk_opt(int line, const char *rule, const char *detail);
void wrk_reloc(const char *sym_name, uint32_t patch_off, int64_t disp, const char *kind);

#endif
