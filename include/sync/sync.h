#pragma once

#include <stdint.h>
#include <process/scheduler.h>
#include <sync/spinlock.h>

typedef struct mutex_s {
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
int mutex_lock_checked(mutex_t *m);
void mutex_release_owner(mutex_t *m, struct thread *t);
int deadlocks_detected(void);
void sem_init(semaphore_t *s, int64_t count);
void sem_wait(semaphore_t *s);
void sem_post(semaphore_t *s);
int sem_trywait(semaphore_t *s);
int sem_wait_interruptible(semaphore_t *s);
int mutex_lock_interruptible(mutex_t *m);
int thread_killed(struct thread *t);
