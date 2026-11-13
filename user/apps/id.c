#include <libc.h>

int main(void) {
    int uid = getuid(), euid = geteuid();
    struct passwd pw;
    int known = getpwuid(uid, &pw) == 0;
    printf("uid=%d(%s)", uid, user_name(uid));
    if (euid != uid)
        printf(" euid=%d(%s)", euid, user_name(euid));
    if (known)
        printf(" admin=%s", uid == UID_ROOT || in_group(pw.name, "admin") ? "yes" : "no");
    printf("\n");
    return 0;
}
