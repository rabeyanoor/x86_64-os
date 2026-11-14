#pragma once

#include <stdint.h>

struct pci_device {
    uint8_t bus, slot, func;
    uint16_t vendor, device;
    uint8_t class_code, subclass, prog_if;
};

uint32_t pci_read(const struct pci_device *d, uint8_t offset);
void pci_write(const struct pci_device *d, uint8_t offset, uint32_t value);
int pci_find(uint16_t vendor, uint16_t device, struct pci_device *out);
int pci_find_class(uint8_t cls, uint8_t sub, uint8_t prog_if, int skip, struct pci_device *out);
uint32_t pci_bar(const struct pci_device *d, int index);
void pci_enable(const struct pci_device *d);
int pci_irq(const struct pci_device *d);
int pci_scan(void);
int pci_count_class(uint8_t cls);
