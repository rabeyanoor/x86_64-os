#pragma once

struct window;

struct window *files_create(int x, int y);
struct window *hardware_create(int x, int y);
struct window *software_create(int x, int y);
struct window *updates_create(int x, int y);
struct window *recovery_create(int x, int y);
struct window *installer_create(int x, int y);
struct window *taskmgr_create(int x, int y);
struct window *settings_create(int x, int y);
