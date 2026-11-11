#pragma once

struct thread;

int umutex_create(void);
int umutex_lock(int id);
int umutex_unlock(int id);
int umutex_destroy(int id);
void umutex_release_thread(struct thread *t);
