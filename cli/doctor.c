#define _DEFAULT_SOURCE /* glibc hides popen from -std=c11 */

#include "../libraries/openssl/look.h"
#include "cli.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/utsname.h>
#include <unistd.h>

/*
 * istle doctor (ADR-093): what a program that was already built takes from the system as it runs.
 * It installs nothing and uses no network. What building needs, make says.
 */

/* The version of git that has protocol.allow, which istle packages uses (ADR-092). */
enum { GIT_MAJOR = 2, GIT_MINOR = 12 };

/* On macOS without its developer tools, /usr/bin/git only opens a window that offers them. */
static const char git_command[] =
#ifdef __APPLE__
    "case $(command -v git) in /usr/bin/git) /usr/bin/xcode-select -p >/dev/null 2>&1 || exit 1;; "
    "esac; "
#endif
    "git --version 2>/dev/null";

/* The first line that git gives about its version, or an empty one without git. */
static void read_git_version(char *line, int size) {
    line[0] = '\0';
    /* NOLINTNEXTLINE(bugprone-command-processor): the command is always the same one */
    FILE *output = popen(git_command, "r");
    if (output == NULL) {
        return;
    }
    if (fgets(line, size, output) == NULL) {
        line[0] = '\0';
    }
    pclose(output);
}

/* How the packages of this system are installed. */
enum installer { APT, DNF, HOMEBREW, OTHER };

static enum installer find_installer(void) {
#ifdef __APPLE__
    return HOMEBREW;
#else
    return access("/usr/bin/apt-get", X_OK) == 0 ? APT
           : access("/usr/bin/dnf", X_OK) == 0   ? DNF
                                                 : OTHER;
#endif
}

static void show_missing(const char *without, const char *install) {
    printf("  without it, these do not work: %s\n  to have it: %s\n", without, install);
}

static bool check_openssl(enum installer installer) {
    static const char users[] = "TLS and https, cryptography, WebSockets and istle packages";
    struct openssl_look look = openssl_look();
    if (look.version[0] != '\0') {
        printf("OpenSSL %s: found\n", look.version);
        return true;
    }
    printf("OpenSSL %d: missing (%s)\n", look.needed, look.problem);
    char install[160];
    if (look.other != 0) {
        snprintf(install, sizeof install,
                 "this system has OpenSSL %d, so build Istle from its source here", look.other);
    } else if (installer == HOMEBREW) {
        snprintf(install, sizeof install, "brew install openssl@%d", look.needed);
    } else {
        snprintf(install, sizeof install, "%s",
                 installer == APT   ? "apt install openssl"
                 : installer == DNF ? "dnf install openssl-libs"
                                    : "install the shared libraries of OpenSSL");
    }
    show_missing(users, install);
    return false;
}

static bool check_git(enum installer installer) {
    static const char start[] = "git version ";
    static const char *const installs[] = {
        [APT] = "apt install git",
        [DNF] = "dnf install git",
        [HOMEBREW] = "xcode-select --install, or brew install git",
        [OTHER] = "install git",
    };
    char line[128];
    read_git_version(line, sizeof line);
    char *version = line + strlen(line); /* nothing, unless git says it */
    if (strncmp(line, start, sizeof start - 1) == 0) {
        version = line + sizeof start - 1;
        version[strcspn(version, " \n")] = '\0';
    }
    char *end;
    long major = strtol(version, &end, 10);
    long minor = *end == '.' ? strtol(end + 1, NULL, 10) : 0;
    if (major > GIT_MAJOR || (major == GIT_MAJOR && minor >= GIT_MINOR)) {
        printf("git %s: found\n", version);
        return true;
    }
    if (version[0] == '\0') {
        printf("git: missing\n");
    } else {
        printf("git %s: too old, as it has to be %d.%d or later\n", version, GIT_MAJOR, GIT_MINOR);
    }
    show_missing("istle packages", installs[installer]);
    return false;
}

int cli_run_doctor(void) {
    struct utsname names;
    if (uname(&names) >= 0) {
        printf("istle %s, on %s %s\n", cli_version,
               strcmp(names.sysname, "Darwin") == 0 ? "macOS" : names.sysname,
               strcmp(names.machine, "aarch64") == 0 ? "arm64" : names.machine);
    }
    enum installer installer = find_installer();
    bool has_openssl = check_openssl(installer);
    bool has_git = check_git(installer);
    return has_openssl && has_git ? EXIT_SUCCESS : EXIT_FAILURE;
}
