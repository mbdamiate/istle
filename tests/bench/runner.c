/*
 * Runs each benchmark several times and shows its median time:
 * runner <istle executable> <runs> <program.ist> ...
 *
 * The programs write to /dev/null. A run that does not end with status 0 stops the benchmarks.
 */

#define _POSIX_C_SOURCE 200809L

#include <fcntl.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <time.h>

#define MAX_RUNS 100

extern char **environ;

static double seconds_now(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)now.tv_sec + (double)now.tv_nsec / 1e9;
}

/* Gives the seconds that one run took, or a negative number if it failed. */
static double run_once(const char *istle, const char *program) {
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, 1, "/dev/null", O_WRONLY, 0);
    char *argv[] = {(char *)istle, (char *)program, NULL};
    double start = seconds_now();
    pid_t pid;
    int status = 0;
    int failed = posix_spawn(&pid, istle, &actions, NULL, argv, environ);
    posix_spawn_file_actions_destroy(&actions);
    if (failed != 0 || waitpid(pid, &status, 0) != pid || !WIFEXITED(status) ||
        WEXITSTATUS(status) != 0) {
        return -1;
    }
    return seconds_now() - start;
}

static int compare(const void *a, const void *b) {
    double x = *(const double *)a;
    double y = *(const double *)b;
    return (x > y) - (x < y);
}

int main(int argc, char **argv) {
    int runs = argc > 2 ? atoi(argv[2]) : 0;
    if (argc < 4 || runs < 1 || runs > MAX_RUNS) {
        fprintf(stderr, "usage: runner <istle executable> <runs, 1 to %d> <program.ist> ...\n",
                MAX_RUNS);
        return 2;
    }
    printf("%-32s %10s %10s\n", "benchmark", "median", "fastest");
    for (int i = 3; i < argc; i++) {
        double times[MAX_RUNS];
        for (int run = 0; run < runs; run++) {
            times[run] = run_once(argv[1], argv[i]);
            if (times[run] < 0) {
                fprintf(stderr, "runner: %s failed\n", argv[i]);
                return 1;
            }
        }
        qsort(times, (size_t)runs, sizeof times[0], compare);
        double median =
            runs % 2 == 1 ? times[runs / 2] : (times[runs / 2 - 1] + times[runs / 2]) / 2;
        printf("%-32s %8.3f s %8.3f s\n", argv[i], median, times[0]);
        fflush(stdout);
    }
    return 0;
}
