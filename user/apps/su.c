#include <libc.h>

int main(int argc, char **argv) {
    const char *target = argc > 1 ? argv[1] : "root";
    struct passwd to, me;
    if (getpwnam(target, &to) < 0) {
        printf("su: user %s does not exist\n", target);
        return 1;
    }
    int caller = getuid();
    if (getpwuid(caller, &me) < 0) {
        puts("su: cannot identify the current user");
        return 1;
    }
    if (caller != UID_ROOT) {
        int admin = to.uid == UID_ROOT && in_group(me.name, "admin");
        const char *who = admin ? me.name : to.name;
        char pass[PASSWORD_MAX];
        if (password_state(who) == PW_EMPTY)
            pass[0] = 0;
        else
            read_password(admin ? "Your password: " : "Password: ", pass, sizeof pass);
        if (!check_password(who, pass)) {
            sleep_ms(1000);
            puts("su: Authentication failure");
            return 1;
        }
    }
    start_session(&to);
    printf("su: cannot start a shell: %s\n", strerror(errno));
    return 1;
}
