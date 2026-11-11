#include <libc.h>

int main(void) {
    int uid = getuid();
    printf("%s (uid %d)\n", user_name(uid), uid);
    return 0;
}
