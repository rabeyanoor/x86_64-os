#include <libc.h>

int main(int argc, char **argv) {
    int admin = 0;
    const char *name = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-a") == 0)
            admin = 1;
        else
            name = argv[i];
    }
    if (!name) {
        puts("usage: useradd [-a] <name>   (-a adds the user to the admin group)");
        return 1;
    }
    if (geteuid() != UID_ROOT) {
        puts("useradd: only root can add users (try su)");
        return 1;
    }
    if (!valid_user_name(name)) {
        puts("useradd: a name starts with a-z and uses a-z, 0-9, _ or -");
        return 1;
    }
    struct passwd pw;
    if (getpwnam(name, &pw) == 0) {
        printf("useradd: user %s already exists\n", name);
        return 1;
    }
    memset(&pw, 0, sizeof pw);
    strncpy(pw.name, name, sizeof pw.name - 1);
    pw.uid = pw.gid = next_free_uid();
    strncpy(pw.gecos, name, sizeof pw.gecos - 1);
    snprintf(pw.home, sizeof pw.home, "/home/%s", name);
    strcpy(pw.shell, "/bin/shell");
    if (mkdir(pw.home) < 0 || chown(pw.home, pw.uid) < 0 || chmod(pw.home, 0755) < 0) {
        printf("useradd: cannot create %s: %s\n", pw.home, strerror(errno));
        return 1;
    }
    if (add_user_entry(&pw) < 0 || set_password_hash(name, "!") < 0) {
        printf("useradd: cannot update the user database: %s\n", strerror(errno));
        return 1;
    }
    add_to_group(name, "users");
    if (admin)
        add_to_group(name, "admin");
    printf("useradd: added %s (uid %d, home %s)%s\n", name, pw.uid, pw.home, admin ? " as administrator" : "");
    printf("Set a password with: passwd %s\n", name);
    return 0;
}
