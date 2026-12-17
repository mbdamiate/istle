/*
 * Runs each benchmark several times and shows its median time, and the largest peak of memory of
 * its runs: runner <interpreter> <runs> <program> ...
 *
 * The programs write to /dev/null. A run that does not end with status 0 stops the benchmarks.
 */

#define _DEFAULT_SOURCE /* for wait4 */
#define _DARWIN_C_SOURCE

#include <fcntl.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>

#define MAX_RUNS 100

extern char **environ;

static double seconds_now(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)now.tv_sec + (double)now.tv_nsec / 1e9;
}

/* The peak of memory of a process, in megabytes, from what wait4 gives. */
static double megabytes(const struct rusage *usage) {
#ifdef __APPLE__
    return (double)usage->ru_maxrss / (1024.0 * 1024.0); /* in bytes */
#else
    return (double)usage->ru_maxrss / 1024.0; /* in kilobytes */
#endif
}

/*
 * Gives the seconds that one run took, or a negative number if it failed, and raises the peak of
 * memory to that of the run.
 */
static double run_once(const char *interpreter, const char *program, double *peak) {
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, 1, "/dev/null", O_WRONLY, 0);
    char *argv[] = {(char *)interpreter, (char *)program, NULL};
    double start = seconds_now();
    pid_t pid;
    int status = 0;
    struct rusage usage;
    int failed = posix_spawn(&pid, interpreter, &actions, NULL, argv, environ);
    posix_spawn_file_actions_destroy(&actions);
    if (failed != 0 || wait4(pid, &status, 0, &usage) != pid || !WIFEXITED(status) ||
        WEXITSTATUS(status) != 0) {
        return -1;
    }
    double seconds = seconds_now() - start;
    if (megabytes(&usage) > *peak) {
        *peak = megabytes(&usage);
    }
    return seconds;
}

static int compare(const void *a, const void *b) {
    double x = *(const double *)a;
    double y = *(const double *)b;
    return (x > y) - (x < y);
}

int main(int argc, char **argv) {
    int runs = argc > 2 ? atoi(argv[2]) : 0;
    if (argc < 4 || runs < 1 || runs > MAX_RUNS) {
        fprintf(stderr, "usage: runner <interpreter> <runs, 1 to %d> <program> ...\n", MAX_RUNS);
        return 2;
    }
    printf("%-36s %10s %10s %10s\n", "benchmark", "median", "fastest", "memory");
    for (int i = 3; i < argc; i++) {
        double times[MAX_RUNS];
        double peak = 0;
        for (int run = 0; run < runs; run++) {
            times[run] = run_once(argv[1], argv[i], &peak);
            if (times[run] < 0) {
                fprintf(stderr, "runner: %s failed\n", argv[i]);
                return 1;
            }
        }
        qsort(times, (size_t)runs, sizeof times[0], compare);
        double median =
            runs % 2 == 1 ? times[runs / 2] : (times[runs / 2 - 1] + times[runs / 2]) / 2;
        printf("%-36s %8.3f s %8.3f s %7.1f MB\n", argv[i], median, times[0], peak);
        fflush(stdout);
    }
    return 0;
}
