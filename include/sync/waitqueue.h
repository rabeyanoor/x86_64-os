#pragma once

#include <process/scheduler.h>

static inline void waitqueue_push(struct thread **list, struct thread *t) {
    t->wait_next = 0;
    while (*list)
        list = &(*list)->wait_next;
    *list = t;
}

static inline struct thread *waitqueue_pop(struct thread **list) {
    struct thread *t = *list;
    if (t)
        *list = t->wait_next;
    return t;
}
