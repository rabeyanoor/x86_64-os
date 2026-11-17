#include <arch/smp.h>
#include <arch/gdt.h>
#include <arch/idt.h>
#include <arch/cpu.h>
#include <arch/lapic.h>
#include <arch/io.h>
#include <kernel/boot_info.h>
#include <kernel/syscall.h>
#include <kernel/printk.h>
#include <drivers/timer.h>
#include <process/scheduler.h>
#include <mm/heap.h>
#include <mm/vmm.h>
#include <mm/pmm.h>
#include <lib/string.h>

#define AP_STACK_SIZE (16 * 1024)
#define MSR_EFER      0xC0000080

static struct cpu cpus[MAX_CPUS];
static int cpu_total = 1;
static volatile int cpus_online = 1;
static uint32_t timer_count;
static uint64_t bsp_efer;

static volatile uint32_t giant_next = 1, giant_serving;
static volatile int giant_owner;

struct cpu *cpu_get(int index) {
    return index >= 0 && index < MAX_CPUS ? &cpus[index] : 0;
}

int cpu_online_count(void) {
    return cpus_online;
}

void cpu_describe(char *out, int size) {
    char brand[64];
    cpu_brand(brand, sizeof brand);
    if (cpus_online > 1)
        ksnprintf(out, size, "%s, %d cores", brand, cpus_online);
    else
        ksnprintf(out, size, "%s", brand);
}

void cpu_totals(uint64_t *busy, uint64_t *idle) {
    *busy = *idle = 0;
    for (int i = 0; i < cpu_total; i++) {
        *busy += cpus[i].busy_ticks;
        *idle += cpus[i].idle_ticks;
    }
}

void giant_lock(void) {
    uint32_t ticket = __atomic_fetch_add(&giant_next, 1, __ATOMIC_ACQUIRE);
    while (__atomic_load_n(&giant_serving, __ATOMIC_ACQUIRE) != ticket)
        asm volatile ("pause");
    giant_owner = this_cpu()->index;
}

int giant_trylock(void) {
    uint32_t serving = __atomic_load_n(&giant_serving, __ATOMIC_ACQUIRE);
    uint32_t expected = serving;
    if (!__atomic_compare_exchange_n(&giant_next, &expected, serving + 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
        return 0;
    giant_owner = this_cpu()->index;
    return 1;
}

void giant_unlock(void) {
    giant_owner = -1;
    __atomic_store_n(&giant_serving, giant_serving + 1, __ATOMIC_RELEASE);
}

int giant_held(void) {
    return giant_owner == this_cpu()->index;
}

static uint64_t rdmsr(uint32_t msr) {
    uint32_t lo, hi;
    asm volatile ("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((uint64_t)hi << 32) | lo;
}

static void wrmsr(uint32_t msr, uint64_t v) {
    asm volatile ("wrmsr" : : "c"(msr), "a"((uint32_t)v), "d"((uint32_t)(v >> 32)));
}

void smp_kick(void) {
    if (cpus_online < 2)
        return;
    for (int i = 1; i < cpu_total; i++) {
        struct cpu *c = &cpus[i];
        if (c->online && c->current == c->idle && c != this_cpu()) {
            lapic_send_ipi(c->lapic_id, VECTOR_WAKE);
            return;
        }
    }
}

void ap_main(struct limine_mp_info *info) {
    struct cpu *c = (struct cpu *)info->extra_argument;
    asm volatile ("mov %0, %%cr3" : : "r"(VIRT_TO_PHYS(vmm_kernel_pml4())) : "memory");
    wrmsr(MSR_EFER, rdmsr(MSR_EFER) | (bsp_efer & ((1u << 11) | 1u)));
    cpu_local_init(c);
    idt_load();
    cpu_ap_init();
    syscall_cpu_init();
    lapic_enable();
    giant_lock();
    sched_add_cpu(c);
    c->online = 1;
    cpus_online++;
    lapic_timer_start(timer_count);
    sched_idle_loop();
}

extern void ap_start(struct limine_mp_info *info);

static void wait_ms(int ms) {
    pit_wait(ms * PIT_HZ / 1000);
}

void smp_init(void) {
    struct limine_mp_response *mp = boot_info()->mp;
    cpus[0].lapic_id = lapic_id();
    cpus[0].online = 1;
    char value[8];
    if (!mp || mp->cpu_count < 2 || boot_flag_off("smp")) {
        kprintf("[OK] CPU cores: 1 online\n");
        return;
    }
    if (boot_option("smp", value, sizeof value) && value[0] == '1' && value[1] == 0) {
        kprintf("[OK] CPU cores: 1 online (limited by boot option)\n");
        return;
    }
    bsp_efer = rdmsr(MSR_EFER);
    timer_use_tsc();
    uint32_t per_ms = lapic_timer_calibrate(wait_ms, 20);
    timer_count = per_ms * (1000 / AP_HZ);
    if (!timer_count)
        timer_count = 100000;
    cpus[0].lapic_id = mp->bsp_lapic_id;
    for (uint64_t i = 0; i < mp->cpu_count && cpu_total < MAX_CPUS; i++) {
        struct limine_mp_info *info = mp->cpus[i];
        if (info->lapic_id == mp->bsp_lapic_id)
            continue;
        struct cpu *c = &cpus[cpu_total];
        uint8_t *stack = kmalloc(AP_STACK_SIZE);
        c->fault_stack = kmalloc(4096);
        if (!stack || !c->fault_stack)
            break;
        c->index = cpu_total++;
        c->lapic_id = info->lapic_id;
        c->kernel_rsp = ((uint64_t)stack + AP_STACK_SIZE) & ~0xFULL;
        info->extra_argument = (uint64_t)c;
        int before = cpus_online;
        uint64_t flags = irq_save();
        __atomic_store_n(&info->goto_address, ap_start, __ATOMIC_RELEASE);
        giant_unlock();
        uint64_t end = uptime_ms() + 1000;
        while (cpus_online == before && uptime_ms() < end)
            asm volatile ("pause");
        giant_lock();
        irq_restore(flags);
        if (cpus_online == before)
            kprintf("[WARN] CPU core %d (APIC %u) did not start\n", c->index, c->lapic_id);
    }
    kprintf("[OK] CPU cores: %d online, timekeeping by TSC\n", cpus_online);
}
