#include <stdint.h>
#include <kernel/printk.h>
#include <drivers/serial.h>

struct source_location {
    const char *file;
    uint32_t line;
    uint32_t column;
};

static unsigned reports;

static void report(const char *kind, void *data) {
    const struct source_location *loc = data;
    if (reports++ >= 32)
        return;
    char line[160];
    ksnprintf(line, sizeof line, "UBSAN: %s at %s:%u:%u\n", kind, loc ? loc->file : "?",
              loc ? loc->line : 0, loc ? loc->column : 0);
    serial_write(line);
}

#define HANDLER(name, kind) \
    void __ubsan_handle_##name(void *data, void *a, void *b) { (void)a; (void)b; report(kind, data); } \
    void __ubsan_handle_##name##_abort(void *data, void *a, void *b) { (void)a; (void)b; report(kind, data); }

HANDLER(add_overflow, "addition overflow")
HANDLER(sub_overflow, "subtraction overflow")
HANDLER(mul_overflow, "multiplication overflow")
HANDLER(negate_overflow, "negation overflow")
HANDLER(divrem_overflow, "division overflow or by zero")
HANDLER(shift_out_of_bounds, "shift out of bounds")
HANDLER(out_of_bounds, "array index out of bounds")
HANDLER(type_mismatch_v1, "misaligned or null pointer use")
HANDLER(pointer_overflow, "pointer overflow")
HANDLER(load_invalid_value, "invalid value loaded")
HANDLER(builtin_unreachable, "unreachable code reached")
HANDLER(missing_return, "missing return")
HANDLER(vla_bound_not_positive, "non-positive VLA bound")
HANDLER(nonnull_arg, "null passed as non-null argument")
HANDLER(nonnull_return_v1, "null returned from non-null function")
HANDLER(invalid_builtin, "invalid builtin use")
HANDLER(alignment_assumption, "alignment assumption violated")
