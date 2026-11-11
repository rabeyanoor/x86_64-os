#pragma once

struct window *files_create(int x, int y);
struct window *sysinfo_create(int x, int y);
struct window *taskmgr_create(int x, int y);
struct window *calc_create(int x, int y);
struct window *editor_create(int x, int y, const char *path);
