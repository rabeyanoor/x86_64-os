#include <libc.h>

#define W 48
#define H 16

static char grid[H][W], next[H][W];

static int neighbours(int y, int x) {
    int n = 0;
    for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++)
            if ((dy || dx) && grid[(y + dy + H) % H][(x + dx + W) % W])
                n++;
    return n;
}

static void seed(uint64_t s) {
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            s ^= s << 13;
            s ^= s >> 7;
            s ^= s << 17;
            grid[y][x] = (s % 4) == 0;
        }
}

static int show(int gen) {
    int alive = 0;
    printf("generation %d\n", gen);
    for (int y = 0; y < H; y++) {
        char row[W + 2];
        for (int x = 0; x < W; x++) {
            row[x] = grid[y][x] ? '#' : '.';
            alive += grid[y][x];
        }
        row[W] = '\n';
        row[W + 1] = 0;
        write(1, row, W + 1);
    }
    return alive;
}

int main(int argc, char **argv) {
    int gens = argc > 1 ? atoi(argv[1]) : 10;
    if (gens < 1)
        gens = 1;
    seed(argc > 2 ? (uint64_t)atoi(argv[2]) : uptime_ms() | 1);
    int alive = 0;
    for (int g = 1; g <= gens; g++) {
        alive = show(g);
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                int n = neighbours(y, x);
                next[y][x] = n == 3 || (n == 2 && grid[y][x]);
            }
        memcpy(grid, next, sizeof grid);
        if (g < gens)
            sleep_ms(150);
    }
    printf("%d cells alive after %d generations\n", alive, gens);
    return 0;
}
