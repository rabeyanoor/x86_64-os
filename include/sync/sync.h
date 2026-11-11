#pragma once

#include <stdint.h>
#include <process/scheduler.h>
#include <sync/spinlock.h>

typedef struct {
    int locked;
    struct thread *owner;
    struct thread *waiters;
} mutex_t;

typedef struct {
    int64_t count;
    struct thread *waiters;
} semaphore_t;

void mutex_lock(mutex_t *m);
void mutex_unlock(mutex_t *m);
int mutex_trylock(mutex_t *m);
void sem_init(semaphore_t *s, int64_t count);
void sem_wait(semaphore_t *s);
void sem_post(semaphore_t *s);
int sem_trywait(semaphore_t *s);
