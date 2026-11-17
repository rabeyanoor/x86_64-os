#pragma once

#include <stdint.h>

enum {
    SYS_READ, SYS_WRITE, SYS_OPEN, SYS_CLOSE, SYS_EXIT, SYS_EXEC, SYS_WAIT, SYS_FORK,
    SYS_READDIR, SYS_STAT, SYS_MKDIR, SYS_UNLINK, SYS_CHDIR, SYS_GETCWD, SYS_CHMOD,
    SYS_MOUNT, SYS_UMOUNT, SYS_MOUNTS,
    SYS_SLEEP, SYS_GETPID, SYS_GETPPID, SYS_GETUID, SYS_SETUID, SYS_EXECVE, SYS_SBRK, SYS_UPTIME,
    SYS_MEMINFO, SYS_SYSINFO, SYS_PS, SYS_KILL, SYS_SETPRIORITY, SYS_SCHEDINFO,
    SYS_SCHEDSET, SYS_YIELD, SYS_POWER,
    SYS_NETINFO, SYS_PING, SYS_RESOLVE, SYS_SOCKET, SYS_CONNECT, SYS_SEND, SYS_RECV,
    SYS_SOCKCLOSE, SYS_ARPTABLE,
    SYS_WIN_CREATE, SYS_WIN_UPDATE, SYS_WIN_EVENT, SYS_NOTIFY,
    SYS_MUTEX_CREATE, SYS_MUTEX_LOCK, SYS_MUTEX_UNLOCK, SYS_MUTEX_DESTROY,
    SYS_THREAD_CREATE, SYS_THREAD_EXIT, SYS_THREAD_JOIN, SYS_GETTID, SYS_USBINFO, SYS_TCSETPGRP, SYS_LISTEN, SYS_ACCEPT,
    SYS_DUP, SYS_DUP2, SYS_LSEEK, SYS_PIPE, SYS_MMAP, SYS_MUNMAP, SYS_MPROTECT,
    SYS_SIGACTION, SYS_SIGPROCMASK, SYS_SIGRETURN, SYS_POLL,
    SYS_TCGETPGRP, SYS_SETPGID, SYS_GETPGID, SYS_SETSID, SYS_GETSID,
    SYS_GETEUID, SYS_CHOWN, SYS_TTYECHO, SYS_FUTEX,
    SYS_COUNT
};

#define EPERM        1
#define ENOENT       2
#define ESRCH        3
#define EIO          5
#define ENOEXEC      8
#define EBADF        9
#define ENOMEM      12
#define EACCES      13
#define EFAULT      14
#define EBUSY       16
#define EEXIST      17
#define ENOTDIR     20
#define EISDIR      21
#define EINVAL      22
#define EMFILE      24
#define ENOSPC      28
#define EROFS       30
#define ENOSYS      38
#define ENOTEMPTY   39
#define ECHILD      10
#define ETIMEDOUT  110
#define ECONNREFUSED 111
#define EHOSTUNREACH 113
#define EDEADLK     35
#define EINTR        4
#define EAGAIN      11
#define ESPIPE      29
#define EPIPE       32
#define ENODEV      19
#define ENOTSOCK    88
#define ENOTCONN   107
#define ENOTTY      25

#define O_READ   0
#define O_CREATE 1
#define O_TRUNC  2
#define O_APPEND 4
#define O_WRITE  8

#define PROT_NONE  0
#define PROT_READ  1
#define PROT_WRITE 2
#define PROT_EXEC  4

#define MAP_SHARED    0x01
#define MAP_PRIVATE   0x02
#define MAP_FIXED     0x10
#define MAP_ANONYMOUS 0x20

#define SIGHUP   1
#define SIGINT   2
#define SIGQUIT  3
#define SIGILL   4
#define SIGTRAP  5
#define SIGABRT  6
#define SIGBUS   7
#define SIGFPE   8
#define SIGKILL  9
#define SIGUSR1 10
#define SIGSEGV 11
#define SIGUSR2 12
#define SIGPIPE 13
#define SIGALRM 14
#define SIGTERM 15
#define SIGCHLD 17
#define SIGCONT 18
#define SIGSTOP 19
#define SIGTSTP 20
#define SIGTTIN 21
#define SIGTTOU 22
#define NSIG    32

#define WNOHANG    1
#define WUNTRACED  2
#define WCONTINUED 8

#define WSTOP_MARK 0x7F000000
#define WCONT_MARK 0x7E000000
#define WIFSTOPPED(s)   (((s) & 0x7FFFFF00) == WSTOP_MARK)
#define WSTOPSIG(s)     ((s) & 0xFF)
#define WIFCONTINUED(s) ((s) == WCONT_MARK)

#define SIG_BLOCK   0
#define SIG_UNBLOCK 1
#define SIG_SETMASK 2

#define POLLIN   0x01
#define POLLOUT  0x04
#define POLLERR  0x08
#define POLLHUP  0x10
#define POLLNVAL 0x20

struct pollfd {
    int fd;
    short events;
    short revents;
};

#define FUTEX_WAIT 0
#define FUTEX_WAKE 1

#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

#define DT_FILE 1
#define DT_DIR  2
#define DT_DEV  3

#define UID_ROOT 0
#define UID_USER 1000

struct dirent {
    char name[64];
    uint64_t size;
    uint32_t type;
    uint32_t mode;
    uint32_t uid;
    uint32_t mtime;
};

enum { PROC_NEW, PROC_READY, PROC_RUNNING, PROC_BLOCKED, PROC_SLEEPING, PROC_TERMINATED, PROC_STOPPED };

struct proc_info {
    int pid, ppid;
    int pgid, sid;
    char name[32];
    int state;
    int priority;
    int uid;
    uint64_t cpu_ms;
    uint64_t mem_kb;
    int threads;
};

struct mem_info {
    uint64_t total_kb, free_kb, used_kb, kernel_kb, heap_kb, user_kb, page_size;
    uint64_t page_faults, cow_copies;
};

struct sys_info {
    char os_name[16];
    char version[16];
    char boot_mode[32];
    char cpu[64];
    uint64_t uptime_ms;
    uint64_t total_kb, free_kb, heap_kb, fs_kb;
    uint64_t processes;
    uint64_t disk_total_kb, disk_free_kb;
    uint64_t boot_ms;
    uint64_t syscalls;
    char boot_options[64];
    uint64_t cpus;
    uint64_t cpu_busy_ms[16];
    uint64_t cpu_idle_ms[16];
};

enum { SCHED_FCFS, SCHED_SJF, SCHED_PRIORITY, SCHED_RR, SCHED_MLFQ };

struct sched_info {
    int policy;
    char policy_name[16];
    uint64_t quantum_ms;
    uint64_t switches;
    uint64_t threads;
    uint64_t total_ticks;
    uint64_t idle_ticks;
    uint64_t completed;
    uint64_t avg_wait_ms;
    uint64_t avg_turnaround_ms;
    uint64_t avg_response_ms;
};

struct mount_info {
    char source[32];
    char target[64];
    char type[16];
};

#define SOCK_UDP 1
#define SOCK_TCP 2

struct net_info {
    uint8_t mac[6];
    uint8_t up, dhcp;
    uint32_t ip, netmask, gateway, dns;
    uint64_t rx_packets, tx_packets, rx_bytes, tx_bytes, dropped;
};

struct arp_info {
    uint32_t ip;
    uint8_t mac[6];
};

enum { GUI_NONE, GUI_KEY, GUI_MOUSE, GUI_CLOSE, GUI_RESIZE };

#define GK_UP    0x100
#define GK_DOWN  0x101
#define GK_LEFT  0x102
#define GK_RIGHT 0x103

struct gui_event {
    int type;
    int key;
    int x, y;
    int w, h;
};

struct usb_info {
    uint16_t vendor, product;
    uint8_t cls, subclass, protocol;
    uint8_t port, addr, low_speed;
    char name[32];
    char maker[32];
};
