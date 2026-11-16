#include <drivers/virtio_blk.h>
#include <kernel/printk.h>
#include <lib/string.h>

static struct disk *disks[MAX_DISKS];
static int count;

int blk_register(struct disk *d) {
    if (count >= MAX_DISKS)
        return -1;
    disks[count++] = d;
    kprintf("[OK] Disk %s: %s, %s, %lu MB\n", d->name, d->bus, d->model[0] ? d->model : "no model name",
            d->sectors * SECTOR_SIZE / (1024 * 1024));
    return 0;
}

int blk_init(void) {
    virtio_blk_probe();
    ahci_probe();
    nvme_probe();
    return count ? 0 : -1;
}

int blk_count(void) {
    return count;
}

struct disk *blk_get(int index) {
    return index >= 0 && index < count ? disks[index] : 0;
}

int blk_present(void) {
    return count > 0;
}

uint64_t blk_sectors(void) {
    return count ? disks[0]->sectors : 0;
}

const char *blk_model(void) {
    return count ? disks[0]->model : "";
}

const char *blk_bus(void) {
    return count ? disks[0]->bus : "";
}

int blk_read(uint64_t lba, uint32_t n, void *buf) {
    if (!count || lba + n > disks[0]->sectors)
        return -1;
    return disks[0]->read(disks[0], lba, n, buf);
}

int blk_write(uint64_t lba, uint32_t n, const void *buf) {
    if (!count || lba + n > disks[0]->sectors)
        return -1;
    return disks[0]->write(disks[0], lba, n, buf);
}
