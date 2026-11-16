#pragma once

#include <stdint.h>

struct window;

struct window *files_create(int x, int y);
struct window *hardware_create(int x, int y);
struct window *software_create(int x, int y);
struct window *updates_create(int x, int y);
struct window *recovery_create(int x, int y);
struct window *installer_create(int x, int y);
struct window *taskmgr_create(int x, int y);
struct window *settings_create(int x, int y);
struct window *performance_create(int x, int y);
struct window *security_create(int x, int y);
struct window *disks_create(int x, int y);
struct window *about_create(int x, int y);
struct window *help_create(int x, int y);
void updates_check_now(void);
int installer_repair_boot(char *msg, int size);
struct window *viewer_create(int x, int y);
void viewer_open(const char *path);
void viewer_launch(void);
struct window *archive_create(int x, int y);
void archive_open(const char *path);
void archive_launch(void);
void screenshot_take(void);
void screenshot_save(const uint32_t *px, int w, int h);
