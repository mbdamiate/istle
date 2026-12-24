#define _DEFAULT_SOURCE /* mkdtemp */
#define _DARWIN_C_SOURCE

#include "../libraries/files/deletion.h"
#include "test.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

/*
 * Covers libraries/files/deletion.c one step at a time, with other programs that change the tree
 * between any two of them. The functions of Istle over it are in tests/files_test.c.
 */

/* The tests run inside an empty directory of their own. */

static void make_file(const char *path) {
    CHECK(close(open(path, O_WRONLY | O_CREAT | O_EXCL, 0666)) == 0);
}

static bool exists(const char *path) {
    struct stat status;
    return lstat(path, &status) == 0;
}

static int count_descriptors(void) {
    int count = 0;
    for (int i = 0; i < 256; i++) {
        count += fcntl(i, F_GETFD) >= 0;
    }
    return count;
}

/* Runs the steps that are left. Gives the failure, or 0. */
static int finish(struct deletion *deletion) {
    while (deletion_step(deletion)) {
    }
    int failure = deletion_failure(deletion);
    deletion_release(deletion);
    return failure;
}

static int delete_all(const char *path) { return finish(deletion_start(path)); }

/* Names that are also in the tree, which a deletion that got lost would delete. */
static const char *const outside_files[] = {"outside/keep", "outside/x", "outside/y"};
static const char *const outside_directories[] = {"outside/a", "outside/b", "outside/c"};

static void make_outside(void) {
    CHECK(mkdir("outside", 0777) == 0);
    for (int i = 0; i < 3; i++) {
        make_file(outside_files[i]);
        CHECK(mkdir(outside_directories[i], 0777) == 0);
    }
}

static bool outside_is_whole(void) {
    bool whole = true;
    for (int i = 0; i < 3; i++) {
        whole = whole && exists(outside_files[i]) && exists(outside_directories[i]);
    }
    return whole;
}

static void remove_outside(void) {
    for (int i = 0; i < 3; i++) {
        CHECK(unlink(outside_files[i]) == 0);
        CHECK(rmdir(outside_directories[i]) == 0);
    }
    CHECK(rmdir("outside") == 0);
}

static void test_allowed_paths(void) {
    static const char *const refused[] = {"",   "/",   "//",     ".",   "..",
                                          "./", "a/.", "a/..//", "/..", "../.."};
    static const char *const allowed[] = {"a", "a/", "/a", "../a", "a/../b", ".a", "...", "a//b//"};
    for (size_t i = 0; i < sizeof refused / sizeof refused[0]; i++) {
        CHECK(!deletion_allows(refused[i]));
    }
    for (size_t i = 0; i < sizeof allowed / sizeof allowed[0]; i++) {
        CHECK(deletion_allows(allowed[i]));
    }
}

/* Links to directories, files, nothing, themselves and the tree, at each level. */
static void test_symbolic_links(void) {
    static const char *const levels[] = {"tree", "tree/a", "tree/a/b"};
    static const char *const targets[] = {"/outside", "/outside/keep", "/none", "/tree", "/tree/a"};
    char here[512];
    CHECK(getcwd(here, sizeof here) != NULL);
    make_outside();
    for (int i = 0; i < 3; i++) {
        CHECK(mkdir(levels[i], 0777) == 0);
        for (int j = 0; j < 5; j++) {
            char target[1024];
            char path[64];
            snprintf(target, sizeof target, "%s%s", here, targets[j]);
            snprintf(path, sizeof path, "%s/link%d", levels[i], j);
            CHECK(symlink(target, path) == 0);
        }
        char path[64];
        snprintf(path, sizeof path, "%s/itself", levels[i]);
        CHECK(symlink("itself", path) == 0);
        snprintf(path, sizeof path, "%s/above", levels[i]);
        CHECK(symlink("..", path) == 0);
    }
    CHECK(delete_all("tree") == 0);
    CHECK(!exists("tree") && outside_is_whole());

    CHECK(symlink("outside", "link") == 0);
    CHECK(delete_all("link") == ENOTDIR && delete_all("link/") == ENOTDIR);
    CHECK(delete_all("outside/keep") == ENOTDIR);
    CHECK(outside_is_whole() && unlink("link") == 0);

    /* Only the last part of the path must not be a link. */
    CHECK(symlink("outside", "way") == 0 && mkdir("outside/tree", 0777) == 0);
    CHECK(delete_all("way/tree") == 0);
    CHECK(!exists("outside/tree") && outside_is_whole() && unlink("way") == 0);
    remove_outside();
}

static void make_tree(void) {
    CHECK(mkdir("tree", 0777) == 0 && mkdir("tree/a", 0777) == 0);
    CHECK(mkdir("tree/a/b", 0777) == 0 && mkdir("tree/a/b/c", 0777) == 0);
    make_file("tree/x");
    make_file("tree/a/x");
    make_file("tree/a/y");
    make_file("tree/a/b/x");
    make_file("tree/a/b/c/x");
}

/*
 * After each number of steps, one of the directories is moved out of the tree and a link to where
 * it went takes its place. What was already outside stays, whatever the deletion says.
 */
static void test_replaced_directories(void) {
    static const char *const victims[] = {"tree", "tree/a", "tree/a/b", "tree/a/b/c"};
    make_outside();
    int replaced = 0;
    for (int victim = 0; victim < 4; victim++) {
        for (int steps = 0; steps < 40; steps++) {
            make_tree();
            struct deletion *deletion = deletion_start("tree");
            for (int i = 0; i < steps; i++) {
                deletion_step(deletion);
            }
            char target[256];
            CHECK(getcwd(target, sizeof target - 16) != NULL);
            strcat(target, "/outside");
            if (rename(victims[victim], "outside/moved") == 0) {
                CHECK(symlink(target, victims[victim]) == 0);
                replaced++;
            }
            finish(deletion);
            CHECK(outside_is_whole());
            CHECK(!exists("outside/moved") || delete_all("outside/moved") == 0);
            CHECK(unlink("tree") == 0 || !exists("tree") || delete_all("tree") == 0);
        }
    }
    CHECK(replaced > 20);
    remove_outside();
}

/* A file that turns into a directory, and the other way around, is deleted as what it is. */
static void test_replaced_entries(void) {
    for (int steps = 0; steps < 12; steps++) {
        CHECK(mkdir("tree", 0777) == 0 && mkdir("tree/b", 0777) == 0);
        make_file("tree/a");
        struct deletion *deletion = deletion_start("tree");
        for (int i = 0; i < steps; i++) {
            deletion_step(deletion);
        }
        if (unlink("tree/a") == 0) {
            CHECK(mkdir("tree/a", 0777) == 0);
            make_file("tree/a/inside");
        }
        if (rmdir("tree/b") == 0) {
            make_file("tree/b");
        }
        finish(deletion);
        CHECK(!exists("tree") || delete_all("tree") == 0);
    }
}

/* What appears in the tree is deleted too, or keeps its directory from being deleted. */
static void test_new_entries(void) {
    for (int steps = 0; steps < 30; steps++) {
        make_tree();
        struct deletion *deletion = deletion_start("tree");
        for (int i = 0; i < steps; i++) {
            deletion_step(deletion);
        }
        int descriptor = open("tree/a/new", O_WRONLY | O_CREAT, 0666);
        if (descriptor >= 0) {
            close(descriptor);
        }
        int failure = finish(deletion);
        CHECK(failure == 0 ? !exists("tree") : failure == ENOTEMPTY || failure == EEXIST);
        CHECK(!exists("tree") || delete_all("tree") == 0);
    }
}

/* Two deletions of one tree leave nothing, and what one deleted is no failure for the other. */
static void test_two_deletions(void) {
    for (int ahead = 0; ahead < 30; ahead++) {
        make_tree();
        struct deletion *first = deletion_start("tree");
        struct deletion *second = deletion_start("tree");
        for (int i = 0; i < ahead; i++) {
            deletion_step(first);
        }
        bool first_goes = true;
        bool second_goes = true;
        while (first_goes || second_goes) {
            first_goes = first_goes && deletion_step(first);
            second_goes = second_goes && deletion_step(second);
        }
        CHECK(deletion_failure(first) == 0 || deletion_failure(second) == 0);
        CHECK(!exists("tree"));
        deletion_release(first);
        deletion_release(second);
    }
}

/* Goes down by descriptors, since the path is longer than the system takes. */
static void make_deep(const char *name, int depth) {
    CHECK(mkdir("tree", 0777) == 0);
    int current = open("tree", O_RDONLY | O_DIRECTORY);
    for (int i = 0; i < depth; i++) {
        CHECK(mkdirat(current, name, 0777) == 0);
        int next = openat(current, name, O_RDONLY | O_DIRECTORY);
        CHECK(next >= 0);
        close(openat(current, "file", O_WRONLY | O_CREAT, 0666));
        close(current);
        current = next;
    }
    close(current);
}

static void test_deep_trees(void) {
    char name[201];
    memset(name, 'n', sizeof name - 1);
    name[sizeof name - 1] = '\0';
    int before = count_descriptors();
    make_deep(name, 40);
    CHECK(delete_all("tree") == 0 && !exists("tree"));

    make_deep("d", 600);
    struct deletion *deletion = deletion_start("tree");
    int most = 0;
    while (deletion_step(deletion)) {
        int open_now = count_descriptors() - before;
        most = open_now > most ? open_now : most;
    }
    CHECK(deletion_failure(deletion) == 0 && !exists("tree"));
    CHECK(most <= 2); /* and a third within a step */
    deletion_release(deletion);
    CHECK(count_descriptors() == before);

    /* Stopped at the bottom. */
    make_deep("d", 300);
    deletion = deletion_start("tree");
    for (int i = 0; i < 200; i++) {
        CHECK(deletion_step(deletion));
    }
    deletion_release(deletion);
    CHECK(count_descriptors() == before);
    CHECK(delete_all("tree") == 0);
}

static void test_wide_trees(void) {
    CHECK(mkdir("tree", 0777) == 0);
    for (int i = 0; i < 1500; i++) {
        char path[32];
        snprintf(path, sizeof path, "tree/%d", i);
        if (i % 2 == 0) {
            make_file(path);
        } else {
            CHECK(mkdir(path, 0777) == 0);
            snprintf(path, sizeof path, "tree/%d/file", i);
            make_file(path);
        }
    }
    CHECK(delete_all("tree") == 0 && !exists("tree"));
}

/*
 * Named pipes, which opening could wait for, sockets, files that nobody can read, and names that
 * start with dots.
 */
static void test_other_entries(void) {
    CHECK(mkdir("tree", 0777) == 0 && mkfifo("tree/pipe", 0666) == 0);
    struct sockaddr_un address = {.sun_family = AF_UNIX, .sun_path = "tree/socket"};
    int socket_descriptor = socket(AF_UNIX, SOCK_STREAM, 0);
    CHECK(bind(socket_descriptor, (struct sockaddr *)&address, sizeof address) == 0);
    close(socket_descriptor);
    make_file("tree/closed");
    CHECK(chmod("tree/closed", 0) == 0);
    make_file("tree/.hidden");
    make_file("tree/...");
    CHECK(mkdir("tree/..a", 0777) == 0);
    CHECK(delete_all("tree/") == 0 && !exists("tree"));
    CHECK(delete_all("tree") == ENOENT && delete_all("none/tree") == ENOENT);
}

static void test_forbidden(void) {
    if (geteuid() == 0) {
        return; /* the system refuses nothing */
    }
    CHECK(mkdir("tree", 0777) == 0 && mkdir("tree/a", 0777) == 0);
    make_file("tree/a/x");
    CHECK(chmod("tree/a", 0555) == 0);
    struct deletion *deletion = deletion_start("tree//");
    while (deletion_step(deletion)) {
    }
    CHECK(!deletion_step(deletion)); /* it stays as it ended */
    CHECK(deletion_failure(deletion) == EACCES);
    CHECK(strcmp(deletion_failed_path(deletion), "tree/a/x") == 0);
    CHECK(strcmp(deletion_reason(deletion), strerror(EACCES)) == 0);
    deletion_release(deletion);

    /* One that cannot be read fails when it holds something, and goes when it is empty. */
    CHECK(chmod("tree/a", 0) == 0);
    deletion = deletion_start("tree");
    while (deletion_step(deletion)) {
    }
    CHECK(deletion_failure(deletion) == EACCES);
    CHECK(strcmp(deletion_failed_path(deletion), "tree/a") == 0);
    deletion_release(deletion);
    CHECK(chmod("tree/a", 0777) == 0 && unlink("tree/a/x") == 0 && chmod("tree/a", 0) == 0);
    CHECK(delete_all("tree") == 0 && !exists("tree"));
}

int main(void) {
    char directory[] = "/tmp/istle-deletion-XXXXXX";
    if (mkdtemp(directory) == NULL || chdir(directory) != 0) {
        perror("deletion: cannot use a temporary directory");
        return 1;
    }
    RUN(test_allowed_paths);
    RUN(test_symbolic_links);
    RUN(test_replaced_directories);
    RUN(test_replaced_entries);
    RUN(test_new_entries);
    RUN(test_two_deletions);
    RUN(test_deep_trees);
    RUN(test_wide_trees);
    RUN(test_other_entries);
    RUN(test_forbidden);
    CHECK(rmdir(directory) == 0); /* each test leaves it empty */
    return test_report("deletion");
}
