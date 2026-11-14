#include <libc.h>

int main(void) {
    if (geteuid() != UID_ROOT) {
        puts("login: must be run by root (use su to switch users)");
        return 1;
    }
    for (int tries = 0; tries < 3; tries++) {
        char name[NAME_MAX_LEN], pass[PASSWORD_MAX];
        printf("\nx86_64-os login: ");
        if (getline(name, sizeof name) <= 0)
            continue;
        struct passwd pw;
        int known = getpwnam(name, &pw) == 0;
        int state = known ? password_state(name) : PW_SET;
        if (state != PW_EMPTY)
            read_password("Password: ", pass, sizeof pass);
        else
            pass[0] = 0;
        if (known && state != PW_LOCKED && check_password(name, pass)) {
            printf("Welcome, %s.\n", pw.gecos[0] ? pw.gecos : pw.name);
            start_session(&pw);
            printf("login: cannot start a shell: %s\n", strerror(errno));
            return 1;
        }
        sleep_ms(1000);
        puts("Login incorrect");
    }
    return 1;
}
