#include <libc.h>

int main(int argc, char **argv) {
    struct passwd me;
    int caller = getuid();
    if (getpwuid(caller, &me) < 0) {
        puts("passwd: cannot identify the current user");
        return 1;
    }
    const char *target = argc > 1 ? argv[1] : me.name;
    struct passwd pw;
    if (getpwnam(target, &pw) < 0) {
        printf("passwd: user %s does not exist\n", target);
        return 1;
    }
    if (caller != UID_ROOT && pw.uid != caller) {
        puts("passwd: only root can change another user's password");
        return 1;
    }
    if (geteuid() != UID_ROOT) {
        puts("passwd: the program is not set up to run as root");
        return 1;
    }
    char old[PASSWORD_MAX], a[PASSWORD_MAX], b[PASSWORD_MAX];
    if (caller != UID_ROOT && password_state(target) == PW_SET) {
        read_password("Current password: ", old, sizeof old);
        if (!check_password(target, old)) {
            sleep_ms(1000);
            puts("passwd: Authentication failure");
            return 1;
        }
    }
    read_password("New password: ", a, sizeof a);
    read_password("Retype new password: ", b, sizeof b);
    if (strcmp(a, b) != 0) {
        puts("passwd: the passwords do not match");
        return 1;
    }
    if (strlen(a) < 4) {
        puts("passwd: the password must have at least 4 characters");
        return 1;
    }
    char hash[HASH_MAX];
    hash_password(a, hash);
    if (set_password_hash(target, hash) < 0) {
        printf("passwd: cannot write /etc/shadow: %s\n", strerror(errno));
        return 1;
    }
    printf("passwd: password for %s changed\n", target);
    return 0;
}
