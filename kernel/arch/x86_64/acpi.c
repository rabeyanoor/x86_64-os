#include <arch/acpi.h>
#include <arch/io.h>
#include <kernel/boot_info.h>
#include <kernel/printk.h>
#include <drivers/timer.h>
#include <mm/mmio.h>
#include <lib/string.h>

struct header {
    char sig[4];
    uint32_t length;
    uint8_t revision, checksum;
    char oem[6], oem_table[8];
    uint32_t oem_rev, creator, creator_rev;
} __attribute__((packed));

static struct acpi_info info;
static uint32_t pm1a_cnt, pm1b_cnt, smi_cmd;
static uint8_t acpi_enable, reset_space, reset_value;
static uint64_t reset_addr;
static uint16_t slp_a, slp_b;

const struct acpi_info *acpi(void) {
    return &info;
}

static const void *map(uint64_t phys, uint64_t len) {
    return phys ? (const void *)mmio_map(phys, len) : 0;
}

static const struct header *table(uint64_t phys) {
    const struct header *h = map(phys, sizeof *h);
    if (!h || h->length < sizeof *h || h->length > 1024 * 1024)
        return 0;
    h = map(phys, h->length);
    uint8_t sum = 0;
    for (uint32_t i = 0; i < h->length; i++)
        sum += ((const uint8_t *)h)[i];
    return sum == 0 ? h : 0;
}

static uint32_t rd32(const uint8_t *p, uint32_t off) {
    uint32_t v;
    memcpy(&v, p + off, 4);
    return v;
}

static uint64_t rd64(const uint8_t *p, uint32_t off) {
    uint64_t v;
    memcpy(&v, p + off, 8);
    return v;
}

static int aml_int(const uint8_t *p, const uint8_t *end, uint16_t *out, int *used) {
    if (p >= end)
        return -1;
    if (*p == 0x0A && p + 1 < end) {
        *out = p[1];
        *used = 2;
    } else if (*p == 0x00 || *p == 0x01) {
        *out = *p;
        *used = 1;
    } else if (*p == 0xFF) {
        *out = 0xFF;
        *used = 1;
    } else {
        return -1;
    }
    return 0;
}

static void parse_s5(const struct header *dsdt) {
    const uint8_t *p = (const uint8_t *)dsdt + sizeof *dsdt, *end = (const uint8_t *)dsdt + dsdt->length;
    for (; p + 8 < end; p++) {
        if (memcmp(p, "_S5_", 4) != 0 || p[4] != 0x12)
            continue;
        if (!(p[-1] == 0x08 || (p[-2] == 0x08 && p[-1] == '\\')))
            continue;
        const uint8_t *q = p + 5;
        q += ((*q & 0xC0) >> 6) + 1;
        q++;
        int used;
        if (aml_int(q, end, &slp_a, &used))
            return;
        q += used;
        if (aml_int(q, end, &slp_b, &used))
            slp_b = 0;
        info.can_shutdown = pm1a_cnt != 0;
        return;
    }
}

static void parse_fadt(const struct header *f) {
    const uint8_t *p = (const uint8_t *)f;
    smi_cmd = rd32(p, 48);
    acpi_enable = p[52];
    pm1a_cnt = rd32(p, 64);
    pm1b_cnt = rd32(p, 68);
    if (f->length >= 129 && (rd32(p, 112) & (1u << 10))) {
        reset_space = p[116];
        reset_addr = rd64(p, 120);
        reset_value = p[128];
        info.can_reset = reset_addr != 0 && (reset_space == 0 || reset_space == 1);
    }
    uint64_t dsdt = rd32(p, 40);
    if (f->length >= 148 && rd64(p, 140))
        dsdt = rd64(p, 140);
    const struct header *d = table(dsdt);
    if (d && memcmp(d->sig, "DSDT", 4) == 0)
        parse_s5(d);
}

static void parse_madt(const struct header *m) {
    const uint8_t *p = (const uint8_t *)m + 44, *end = (const uint8_t *)m + m->length;
    info.cpus = 0;
    while (p + 2 <= end && p[1] >= 2 && p + p[1] <= end) {
        if (p[0] == 0 && p[1] >= 8 && (rd32(p, 4) & 3))
            info.cpus++;
        else if (p[0] == 9 && p[1] >= 16 && (rd32(p, 8) & 3))
            info.cpus++;
        p += p[1];
    }
}

void acpi_init(void) {
    info.cpus = 1;
    uint64_t rsdp_phys = boot_info()->rsdp;
    if (rsdp_phys >= boot_info()->hhdm_offset)
        rsdp_phys -= boot_info()->hhdm_offset;
    const uint8_t *rsdp = map(rsdp_phys, 36);
    if (!rsdp || memcmp(rsdp, "RSD PTR ", 8) != 0) {
        kprintf("[--] ACPI: no RSDP, using fallback power control\n");
        return;
    }
    info.revision = rsdp[15];
    memcpy(info.oem, rsdp + 9, 6);
    info.oem[6] = 0;
    uint64_t root = info.revision >= 2 ? rd64(rsdp, 24) : rd32(rsdp, 16);
    int wide = info.revision >= 2;
    const struct header *r = table(root);
    if (!r) {
        kprintf("[--] ACPI: bad root table\n");
        return;
    }
    info.present = 1;
    uint32_t entries = (r->length - sizeof *r) / (wide ? 8 : 4);
    const uint8_t *list = (const uint8_t *)r + sizeof *r;
    for (uint32_t i = 0; i < entries; i++) {
        uint64_t phys = wide ? rd64(list, i * 8) : rd32(list, i * 4);
        const struct header *t = table(phys);
        if (!t)
            continue;
        if (memcmp(t->sig, "FACP", 4) == 0)
            parse_fadt(t);
        else if (memcmp(t->sig, "APIC", 4) == 0)
            parse_madt(t);
    }
    if (info.cpus < 1)
        info.cpus = 1;
    kprintf("[OK] ACPI %d.0 (%s): %d CPU%s, power off %s, reset %s\n", info.revision >= 2 ? 2 : 1, info.oem, info.cpus,
            info.cpus == 1 ? "" : "s", info.can_shutdown ? "via S5" : "fallback",
            info.can_reset ? "via FADT" : "via port CF9");
}

void acpi_shutdown(void) {
    if (!info.can_shutdown)
        return;
    if (smi_cmd && acpi_enable && !(inw((uint16_t)pm1a_cnt) & 1)) {
        outb((uint16_t)smi_cmd, acpi_enable);
        for (int i = 0; i < 300 && !(inw((uint16_t)pm1a_cnt) & 1); i++)
            for (volatile int k = 0; k < 100000; k++)
                ;
    }
    outw((uint16_t)pm1a_cnt, (uint16_t)(slp_a << 10 | 1u << 13));
    if (pm1b_cnt)
        outw((uint16_t)pm1b_cnt, (uint16_t)(slp_b << 10 | 1u << 13));
}

void acpi_reset(void) {
    if (info.can_reset) {
        if (reset_space == 1)
            outb((uint16_t)reset_addr, reset_value);
        else
            *(volatile uint8_t *)mmio_map(reset_addr, 1) = reset_value;
    }
    outb(0xCF9, 0x02);
    outb(0xCF9, 0x06);
}
