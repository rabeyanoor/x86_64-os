#include <process/signal.h>
#include <drivers/tty.h>
#include <drivers/serial.h>
#include <gui/console.h>
#include <gui/cursor.h>
#include <sync/sync.h>
#include <arch/io.h>
#include <process/process.h>
#include <uapi/minios.h>

#define LINE_MAX 256
#define RING 2048

static char line[LINE_MAX];
static uint64_t line_len;
static char ring[RING];
static uint64_t head, tail;
static semaphore_t lines;
static mutex_t read_lock;
#define MAX_FG 4

static int foreground[MAX_FG];
static int foreground_count;
static int owner;

void tty_init(void) {
    sem_init(&lines, 0);
}

static void echo(char c) {
    uint64_t flags = irq_save();
    cursor_hide();
    console_putc(c);
    cursor_show();
    serial_putc(c);
    irq_restore(flags);
}

void tty_input(char c) {
    if (c == '\b') {
        if (line_len > 0) {
            line_len--;
            echo('\b');
        }
        return;
    }
    if (c == 3) {
        echo('^');
        echo('C');
        echo('\n');
        line_len = 0;
        for (int i = 0; i < foreground_count; i++)
            if (foreground[i] > 1)
                signal_kill(foreground[i], SIGINT, UID_ROOT);
        return;
    }
    if (c != '\n' && (c < ' ' || c > '~'))
        return;
    if (c != '\n' && line_len >= LINE_MAX - 1)
        return;
    line[line_len++] = c;
    echo(c);
    if (c != '\n')
        return;
    uint64_t flags = irq_save();
    if (head - tail + line_len <= RING) {
        for (uint64_t i = 0; i < line_len; i++)
            ring[head++ % RING] = line[i];
        sem_post(&lines);
    }
    irq_restore(flags);
    line_len = 0;
}

void tty_set_foreground(int pid, int caller) {
    uint64_t flags = irq_save();
    if (pid > 0) {
        if (foreground_count < MAX_FG)
            foreground[foreground_count++] = pid;
    } else {
        foreground_count = 0;
        owner = caller;
    }
    irq_restore(flags);
}

static int may_read(void) {
    struct process *p = process_current();
    if (!p)
        return 1;
    uint64_t flags = irq_save();
    int ok;
    if (foreground_count > 0) {
        ok = 0;
        for (int i = 0; i < foreground_count; i++)
            if (foreground[i] == p->pid)
                ok = 1;
    } else {
        struct process *o = owner ? process_find(owner) : 0;
        ok = !o || o->exited || o == p;
    }
    irq_restore(flags);
    return ok;
}

int64_t tty_read(char *buf, uint64_t n) {
    if (n == 0)
        return 0;
    while (!may_read()) {
        if (thread_killed(thread_current()))
            return -EINTR;
        sleep(50);
    }
    if (mutex_lock_interruptible(&read_lock))
        return -EINTR;
    if (sem_wait_interruptible(&lines)) {
        mutex_unlock(&read_lock);
        return -EINTR;
    }
    uint64_t flags = irq_save();
    uint64_t got = 0;
    int ended = 0;
    while (got < n && tail < head) {
        char c = ring[tail++ % RING];
        buf[got++] = c;
        if (c == '\n') {
            ended = 1;
            break;
        }
    }
    irq_restore(flags);
    if (!ended)
        sem_post(&lines);
    mutex_unlock(&read_lock);
    return got;
}

int64_t tty_write(const char *buf, uint64_t n) {
    uint64_t flags = irq_save();
    cursor_hide();
    for (uint64_t i = 0; i < n; i++) {
        console_putc(buf[i]);
        serial_putc(buf[i]);
    }
    cursor_show();
    irq_restore(flags);
    return n;
}

int tty_readable(void) {
    return lines.count > 0;
}
