#pragma once

#include <stdint.h>

struct sound_info {
    int present;
    int volume, muted;
    int rate, channels, bits;
    uint64_t bytes;
    char codec[40];
    char output[16];
};

int hda_init(void);
const struct sound_info *sound(void);
void sound_set_volume(int volume, int muted);
