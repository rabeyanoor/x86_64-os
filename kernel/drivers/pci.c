#include <drivers/pci.h>
#include <arch/io.h>
#include <kernel/printk.h>

#define CONFIG_ADDRESS 0xCF8
#define CONFIG_DATA    0xCFC

static uint32_t address(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
    return 0x80000000u | ((uint32_t)bus << 16) | ((uint32_t)slot << 11) |
           ((uint32_t)func << 8) | (offset & 0xFC);
}

static uint32_t read_raw(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
    outl(CONFIG_ADDRESS, address(bus, slot, func, offset));
    return inl(CONFIG_DATA);
}

uint32_t pci_read(const struct pci_device *d, uint8_t offset) {
    return read_raw(d->bus, d->slot, d->func, offset);
}

void pci_write(const struct pci_device *d, uint8_t offset, uint32_t value) {
    outl(CONFIG_ADDRESS, address(d->bus, d->slot, d->func, offset));
    outl(CONFIG_DATA, value);
}

static int visit(int (*fn)(struct pci_device *, void *), void *ctx) {
    for (int bus = 0; bus < 256; bus++) {
        for (int slot = 0; slot < 32; slot++) {
            int funcs = 1;
            for (int func = 0; func < funcs; func++) {
                uint32_t id = read_raw(bus, slot, func, 0);
                if ((id & 0xFFFF) == 0xFFFF)
                    continue;
                if (func == 0 && (read_raw(bus, slot, 0, 0x0C) & 0x800000))
                    funcs = 8;
                uint32_t cls = read_raw(bus, slot, func, 0x08);
                struct pci_device d = {
                    .bus = bus, .slot = slot, .func = func,
                    .vendor = id & 0xFFFF, .device = id >> 16,
                    .class_code = cls >> 24, .subclass = (cls >> 16) & 0xFF,
                    .prog_if = (cls >> 8) & 0xFF,
                };
                if (fn(&d, ctx))
                    return 1;
            }
        }
    }
    return 0;
}

struct find_ctx {
    uint16_t vendor, device;
    struct pci_device *out;
};

static int match(struct pci_device *d, void *ctx) {
    struct find_ctx *c = ctx;
    if (d->vendor != c->vendor || d->device != c->device)
        return 0;
    *c->out = *d;
    return 1;
}

struct class_ctx {
    uint8_t cls, sub, prog_if;
    int skip;
    struct pci_device *out;
};

static int match_class(struct pci_device *d, void *ctx) {
    struct class_ctx *c = ctx;
    if (d->class_code != c->cls || d->subclass != c->sub || d->prog_if != c->prog_if)
        return 0;
    if (c->skip-- > 0)
        return 0;
    *c->out = *d;
    return 1;
}

int pci_find_class(uint8_t cls, uint8_t sub, uint8_t prog_if, int skip, struct pci_device *out) {
    struct class_ctx c = { cls, sub, prog_if, skip, out };
    return visit(match_class, &c);
}

int pci_find(uint16_t vendor, uint16_t device, struct pci_device *out) {
    struct find_ctx c = { vendor, device, out };
    return visit(match, &c);
}

uint32_t pci_bar(const struct pci_device *d, int index) {
    return pci_read(d, 0x10 + index * 4);
}

void pci_enable(const struct pci_device *d) {
    uint32_t cmd = pci_read(d, 0x04);
    pci_write(d, 0x04, (cmd & 0xFFFF) | 0x7);
}

static int count(struct pci_device *d, void *ctx) {
    (void)d;
    (*(int *)ctx)++;
    return 0;
}

int pci_scan(void) {
    int n = 0;
    visit(count, &n);
    kprintf("[OK] PCI: %d devices\n", n);
    return n;
}

int pci_irq(const struct pci_device *d) {
    uint8_t line = pci_read(d, 0x3C) & 0xFF;
    uint8_t pin = (pci_read(d, 0x3C) >> 8) & 0xFF;
    if (pin == 0 || line == 0 || line >= 16 || line == 2)
        return -1;
    return line;
}

struct count_ctx {
    uint8_t cls;
    int n;
};

static int count_class(struct pci_device *d, void *ctx) {
    struct count_ctx *c = ctx;
    if (d->class_code == c->cls)
        c->n++;
    return 0;
}

int pci_count_class(uint8_t cls) {
    struct count_ctx c = { cls, 0 };
    visit(count_class, &c);
    return c.n;
}
