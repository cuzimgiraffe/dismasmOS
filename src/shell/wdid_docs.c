#include "wdid.h"

extern const struct wdid_entry wdid_doc_wdid;
extern const struct wdid_entry wdid_doc_help;
extern const struct wdid_entry wdid_doc_clear;
extern const struct wdid_entry wdid_doc_colr;
extern const struct wdid_entry wdid_doc_lang;
extern const struct wdid_entry wdid_doc_uname;
extern const struct wdid_entry wdid_doc_memrep;
extern const struct wdid_entry wdid_doc_shutdown;
extern const struct wdid_entry wdid_doc_reboot;

extern const struct wdid_entry wdid_doc_heap;
extern const struct wdid_entry wdid_doc_calc;
extern const struct wdid_entry wdid_doc_dump;
extern const struct wdid_entry wdid_doc_reg;
extern const struct wdid_entry wdid_doc_asm;
extern const struct wdid_entry wdid_doc_compasm;
extern const struct wdid_entry wdid_doc_pr;

extern const struct wdid_entry wdid_doc_lsf;
extern const struct wdid_entry wdid_doc_cd;
extern const struct wdid_entry wdid_doc_makedir;
extern const struct wdid_entry wdid_doc_changes;
extern const struct wdid_entry wdid_doc_em;
extern const struct wdid_entry wdid_doc_cat;
extern const struct wdid_entry wdid_doc_echo;
extern const struct wdid_entry wdid_doc_touch;
extern const struct wdid_entry wdid_doc_rm;
extern const struct wdid_entry wdid_doc_grep;
extern const struct wdid_entry wdid_doc_blkid;
extern const struct wdid_entry wdid_doc_ntfsinfo;
extern const struct wdid_entry wdid_doc_ntfsformat;

/* Operator && manual entry */
static const char * const doc_chain_lines[] = {
    "NAME",
    "  && - Sequential command chaining operator with fail-fast execution",
    "",
    "SYNOPSIS",
    "  <command1> && <command2> [&& <command3> ...]",
    "",
    "DESCRIPTION",
    "  The && operator enables chaining multiple shell commands together on a",
    "  single line. Commands are executed sequentially from left to right.",
    "",
    "FAIL-FAST BEHAVIOR",
    "  - If command1 succeeds (returns status 0), execution automatically advances",
    "    to command2.",
    "  - If any command in the chain fails (returns non-zero), execution of all",
    "    subsequent commands in the pipeline is immediately aborted, and the 1 ms",
    "    3000 Hz PC speaker error tone sounds.",
    "",
    "PRACTICAL EXAMPLES",
    "  touch test.txt && echo Data > test.txt && cat test.txt",
    "    Creates test.txt, writes 'Data' into it, and prints its contents.",
    "",
    "  cd /boot && lsf -sp",
    "    Switches to /boot and immediately lists its contents with permissions.",
    "",
    "SEE ALSO",
    "  help, wdid"
};

static const struct wdid_entry wdid_doc_chain = {
    "&&", "chain", "Sequential command chaining operator with fail-fast execution",
    doc_chain_lines, sizeof(doc_chain_lines) / sizeof(doc_chain_lines[0])
};

/* Live background work tracer '| wrk' manual entry */
static const char * const doc_wrk_lines[] = {
    "NAME",
    "  | wrk - Live background pipeline and kernel activity tracer",
    "",
    "SYNOPSIS",
    "  <command> [args...] | wrk",
    "",
    "DESCRIPTION",
    "  Appending '| wrk' to any shell command activates real-time kernel",
    "  instrumentation for that command, displaying every background stage,",
    "  cycle delta, VFS call, optimization rule, relocation patch, and",
    "  execution step as it happens.",
    "",
    "WHAT IT SHOWS",
    "  - Shell dispatch: working directory, command lookup, argument count.",
    "  - compasm builds: source read, heap allocation, IR parsing, symbol",
    "    validation, -O0 baseline, every -O2 optimization rule firing per",
    "    line, branch relaxation iterations, DASO (.o) emission, PIC",
    "    relocation patching, FNV-1a checksum packaging, and VFS commit.",
    "  - Program runs: DASX verification, executable RAM load address,",
    "    trampoline entry, and heap cleanup.",
    "  - VFS / Shell ops: node creation, payload writes, unlinks, and",
    "    total elapsed CPU cycles with final exit status.",
    "",
    "EXAMPLES",
    "  compasm hello.asm -r | wrk",
    "    Traces every pass of assembling, optimizing, linking, and running.",
    "",
    "  compasm opt.asm | wrk && ./opt | wrk",
    "    Combines '| wrk' cleanly with '&&' command chaining.",
    "",
    "  lsf -sp | wrk",
    "    Shows shell dispatch and timing around directory listing.",
    "",
    "SEE ALSO",
    "  compasm, &&, help, wdid"
};

static const struct wdid_entry wdid_doc_wrk = {
    "wrk", "|", "Live background pipeline & kernel work tracer (<cmd> | wrk)",
    doc_wrk_lines, sizeof(doc_wrk_lines) / sizeof(doc_wrk_lines[0])
};

const struct wdid_entry * const wdid_entries[] = {
    &wdid_doc_wdid,
    &wdid_doc_help,
    &wdid_doc_clear,
    &wdid_doc_colr,
    &wdid_doc_lang,
    &wdid_doc_uname,
    &wdid_doc_memrep,
    &wdid_doc_shutdown,
    &wdid_doc_reboot,
    &wdid_doc_heap,
    &wdid_doc_calc,
    &wdid_doc_dump,
    &wdid_doc_reg,
    &wdid_doc_asm,
    &wdid_doc_compasm,
    &wdid_doc_pr,
    &wdid_doc_lsf,
    &wdid_doc_cd,
    &wdid_doc_makedir,
    &wdid_doc_changes,
    &wdid_doc_em,
    &wdid_doc_cat,
    &wdid_doc_echo,
    &wdid_doc_touch,
    &wdid_doc_rm,
    &wdid_doc_grep,
    &wdid_doc_blkid,
    &wdid_doc_ntfsinfo,
    &wdid_doc_ntfsformat,
    &wdid_doc_chain,
    &wdid_doc_wrk
};

const size_t wdid_entry_count = sizeof(wdid_entries) / sizeof(wdid_entries[0]);
