#include <process/signal.h>
#include <drivers/tty.h>
#include <drivers/serial.h>
#include <gui/console.h>
#include <sync/sync.h>
#include <arch/io.h>
#include <process/process.h>
#include <uapi/abi.h>
#include <drivers/input.h>
#include <fs/vfs.h>
#include <lib/string.h>

#define LINE_MAX 256
#define RING 2048
#define HISTORY 32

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

static int serial_state;

static void serial_plain(char c) {
    if (serial_state == 1) {
        serial_state = c == '[' ? 2 : 0;
        return;
    }
    if (serial_state == 2) {
        if ((unsigned char)c >= 0x40 && (unsigned char)c <= 0x7E)
            serial_state = 0;
        return;
    }
    if (c == 0x1B) {
        serial_state = 1;
        return;
    }
    serial_putc(c);
}

static void echo(char c) {
    if (!echo_on && c != '\n')
        return;
    uint64_t flags = irq_save();
    console_putc(c);
    serial_plain(c);
    irq_restore(flags);
}

static char history[HISTORY][LINE_MAX];
static int history_count, history_pos;
static uint64_t cur;
static char prompt[96];
static int prompt_len;

static void echo_str(const char *str, uint64_t n) {
    for (uint64_t i = 0; i < n; i++)
        echo(str[i]);
}

static void cursor_left(uint64_t n) {
    for (uint64_t i = 0; i < n; i++)
        echo_str("\x1b[D", 3);
}

static void cursor_right(uint64_t n) {
    for (uint64_t i = 0; i < n; i++)
        echo_str("\x1b[C", 3);
}

static void redraw_from(uint64_t from, int extra) {
    echo_str(line + from, line_len - from);
    for (int i = 0; i < extra; i++)
        echo(' ');
    cursor_left(line_len - cur + (uint64_t)extra);
}

static void erase_line(void) {
    cursor_right(line_len - cur);
    for (uint64_t i = 0; i < line_len; i++)
        echo('\b');
    line_len = cur = 0;
}

static void set_line(const char *text) {
    erase_line();
    uint64_t n = strlen(text);
    if (n > LINE_MAX - 2)
        n = LINE_MAX - 2;
    memcpy(line, text, n);
    line_len = cur = n;
    echo_str(line, n);
}

static void insert(char c) {
    if (line_len >= LINE_MAX - 2)
        return;
    if (cur == line_len) {
        line[line_len++] = c;
        cur++;
        echo(c);
        return;
    }
    memmove(line + cur + 1, line + cur, line_len - cur);
    line[cur] = c;
    line_len++;
    echo(c);
    cur++;
    redraw_from(cur, 0);
}

static void delete_at(uint64_t at) {
    memmove(line + at, line + at + 1, line_len - at - 1);
    line_len--;
}

static void backspace(void) {
    if (cur == 0)
        return;
    if (cur == line_len) {
        line_len--;
        cur--;
        echo('\b');
        return;
    }
    cur--;
    delete_at(cur);
    cursor_left(1);
    redraw_from(cur, 1);
}

static void remember(void) {
    if (!echo_on || line_len == 0)
        return;
    line[line_len] = 0;
    if (history_count && strcmp(history[(history_count - 1) % HISTORY], line) == 0)
        return;
    strcpy(history[history_count % HISTORY], line);
    history_count++;
}

static void browse(int dir) {
    int oldest = history_count > HISTORY ? history_count - HISTORY : 0;
    int pos = history_pos + dir;
    if (pos < oldest || pos > history_count)
        return;
    history_pos = pos;
    set_line(pos == history_count ? "" : history[pos % HISTORY]);
}

static const char *shell_cwd(void) {
    struct process *p = session ? process_find(session) : 0;
    return p ? p->cwd : "/";
}

static int matches(const char *dir, const char *prefix, int list, char *common, int *is_dir) {
    int count = 0;
    uint64_t plen = strlen(prefix);
    struct dirent d;
    for (uint64_t i = 0; vfs_readdir(dir, i, &d) == 1 && i < 4096; i++) {
        if (strncmp(d.name, prefix, plen) != 0 || (!plen && d.name[0] == '.'))
            continue;
        if (list) {
            echo_str(d.name, strlen(d.name));
            echo_str(d.type == DT_DIR ? "/  " : "  ", d.type == DT_DIR ? 3 : 2);
            continue;
        }
        if (count == 0) {
            strcpy(common, d.name);
            *is_dir = d.type == DT_DIR;
        } else {
            uint64_t k = 0;
            while (common[k] && common[k] == d.name[k])
                k++;
            common[k] = 0;
        }
        count++;
    }
    return count;
}

static void complete(void) {
    if (cur != line_len || !echo_on)
        return;
    uint64_t start = cur;
    while (start > 0 && line[start - 1] != ' ')
        start--;
    char word[LINE_MAX];
    memcpy(word, line + start, cur - start);
    word[cur - start] = 0;
    int first = 1;
    for (uint64_t i = 0; i < start; i++)
        if (line[i] != ' ')
            first = 0;
    char dir[PATH_MAX], base[LINE_MAX];
    char *slash = 0;
    for (char *c = word; *c; c++)
        if (*c == '/')
            slash = c;
    if (first && !slash) {
        strcpy(dir, "/bin");
        strcpy(base, word);
    } else if (slash) {
        char part[LINE_MAX];
        uint64_t n = (uint64_t)(slash - word) + 1;
        memcpy(part, word, n);
        part[n] = 0;
        if (vfs_resolve(shell_cwd(), part, dir))
            return;
        strcpy(base, slash + 1);
    } else {
        strcpy(dir, shell_cwd());
        strcpy(base, word);
    }
    char common[64];
    int is_dir = 0;
    int count = matches(dir, base, 0, common, &is_dir);
    if (count == 0)
        return;
    uint64_t have = strlen(base);
    for (uint64_t i = have; common[i]; i++)
        insert(common[i]);
    if (count == 1) {
        insert(is_dir ? '/' : ' ');
        return;
    }
    if (strlen(common) > have)
        return;
    echo('\n');
    matches(dir, base, 1, common, &is_dir);
    echo('\n');
    echo_str(prompt, (uint64_t)prompt_len);
    echo_str(line, line_len);
}

static void submit(void) {
    remember();
    history_pos = history_count;
    line[line_len++] = '\n';
    echo('\n');
    uint64_t flags = irq_save();
    if (head - tail + line_len <= RING) {
        for (uint64_t i = 0; i < line_len; i++)
            ring[head++ % RING] = line[i];
        sem_post(&lines);
    }
    irq_restore(flags);
    line_len = cur = 0;
    prompt_len = 0;
}

void tty_key(int key) {
    switch (key) {
    case KEY_UP: browse(-1); break;
    case KEY_DOWN: browse(1); break;
    case KEY_LEFT:
        if (cur > 0) {
            cur--;
            cursor_left(1);
        }
        break;
    case KEY_RIGHT:
        if (cur < line_len) {
            cur++;
            cursor_right(1);
        }
        break;
    case KEY_HOME:
        cursor_left(cur);
        cur = 0;
        break;
    case KEY_END:
        cursor_right(line_len - cur);
        cur = line_len;
        break;
    case KEY_DELETE:
        if (cur < line_len) {
            delete_at(cur);
            redraw_from(cur, 1);
        }
        break;
    }
}

void tty_input(char c) {
    if (c == '\b') {
        backspace();
        return;
    }
    if (c == 3 || c == 26 || c == 28) {
        echo('^');
        echo(c == 3 ? 'C' : c == 26 ? 'Z' : '\\');
        echo('\n');
        line_len = cur = 0;
        history_pos = history_count;
        if (fg_pgrp)
            signal_group(fg_pgrp, c == 3 ? SIGINT : c == 26 ? SIGTSTP : SIGQUIT, UID_ROOT);
        return;
    }
    if (c == 1) {
        tty_key(KEY_HOME);
        return;
    }
    if (c == 5) {
        tty_key(KEY_END);
        return;
    }
    if (c == 21) {
        set_line("");
        return;
    }
    if (c == '\t') {
        complete();
        return;
    }
    if (c == '\n') {
        submit();
        return;
    }
    if (c < ' ' || c > '~')
        return;
    insert(c);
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
    for (uint64_t i = 0; i < n; i++) {
        console_putc(buf[i]);
        serial_plain(buf[i]);
        if (buf[i] == '\n')
            prompt_len = 0;
        else if (prompt_len < (int)sizeof prompt)
            prompt[prompt_len++] = buf[i];
    }
    irq_restore(flags);
    return n;
}

int tty_readable(void) {
    return lines.count > 0;
}
