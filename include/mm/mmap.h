#pragma once

#include <stdint.h>

struct process;
struct vma;

int64_t mm_map(struct process *p, uint64_t addr, uint64_t len, int prot, int flags);
int mm_unmap(struct process *p, uint64_t addr, uint64_t len);
int mm_protect(struct process *p, uint64_t addr, uint64_t len, int prot);
struct vma *mm_find(struct process *p, uint64_t addr);
uint64_t mm_page_flags(const struct vma *v);
void mm_fork(struct process *parent, struct process *child);
