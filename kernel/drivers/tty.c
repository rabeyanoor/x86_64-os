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
static int fg_pgrp;
static int echo_on = 1;
static int session;

void tty_init(void) {
    sem_init(&lines, 0);
}

static void echo(char c) {
    if (!echo_on && c != '\n')
        return;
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
    if (c == 3 || c == 26 || c == 28) {
        echo('^');
        echo(c == 3 ? 'C' : c == 26 ? 'Z' : '\\');
        echo('\n');
        line_len = 0;
        if (fg_pgrp)
            signal_group(fg_pgrp, c == 3 ? SIGINT : c == 26 ? SIGTSTP : SIGQUIT, UID_ROOT);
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

static int session_alive(void) {
    struct process *leader = session ? process_find(session) : 0;
    return leader && !leader->exited;
}

void tty_set_echo(int on) {
    echo_on = on != 0;
}

int tty_getpgrp(void) {
    return session_alive() ? fg_pgrp : 0;
}

int tty_setpgrp(int pgid) {
    struct process *p = process_current();
    uint64_t flags = irq_save();
    int r = 0;
    if (!session_alive()) {
        if (p->sid != p->pid)
            r = -ENOTTY;
        else
            session = p->sid, fg_pgrp = p->pgid;
    } else if (p->sid != session) {
        r = -ENOTTY;
    }
    if (!r && (pgid <= 0 || !process_group_exists(pgid, p->sid, 0)))
        r = -EPERM;
    if (!r && p->pgid != fg_pgrp && process_group_exists(fg_pgrp, session, 1) && !signal_ignored(p, SIGTTOU)) {
        signal_group(p->pgid, SIGTTOU, UID_ROOT);
        r = -EINTR;
    }
    if (!r) {
        fg_pgrp = pgid;
        echo_on = 1;
    }
    irq_restore(flags);
    return r;
}

void tty_session_exit(struct process *p) {
    uint64_t flags = irq_save();
    if (session && p->pid == session) {
        if (fg_pgrp && fg_pgrp != p->pgid)
            signal_group(fg_pgrp, SIGHUP, UID_ROOT);
        for (struct process *q = process_first(); q; q = q->next)
            if (q != p && q->sid == session && q->stopped && !q->exited) {
                signal_send(q, SIGHUP);
                signal_send(q, SIGCONT);
            }
        session = 0;
        fg_pgrp = 0;
    }
    irq_restore(flags);
}

static int may_read(struct process *p) {
    if (!p)
        return 1;
    uint64_t flags = irq_save();
    int ok;
    if (!session_alive() || !process_group_exists(fg_pgrp, session, 1) || p->pgid == fg_pgrp)
        ok = 1;
    else if (p->sid == session)
        ok = -1;
    else
        ok = 0;
    irq_restore(flags);
    return ok;
}

int64_t tty_read(char *buf, uint64_t n) {
    if (n == 0)
        return 0;
    struct process *p = process_current();
    int ok;
    while ((ok = may_read(p)) != 1) {
        if (ok < 0) {
            if (signal_ignored(p, SIGTTIN))
                return -EIO;
            signal_group(p->pgid, SIGTTIN, UID_ROOT);
            signal_check_stop();
        } else {
            sleep(50);
        }
        if (thread_killed(thread_current()))
            return -EINTR;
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
