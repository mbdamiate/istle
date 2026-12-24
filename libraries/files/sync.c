#define _DEFAULT_SOURCE  /* glibc hides parts of POSIX from -std=c11 */
#define _DARWIN_C_SOURCE /* and macOS hides F_FULLFSYNC */

#include "sync.h"

#include "istle.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <unistd.h>

struct sync {
    int descriptor;
    int reader; /* of a pipe that the thread closes when it ends */
    int writer;
    atomic_int owners; /* the caller and the thread, and the last one frees it */
    atomic_bool ended; /* the failure belongs to the thread until then */
    int failure;       /* errno */
};

static void disown(struct sync *sync) {
    if (atomic_fetch_sub(&sync->owners, 1) == 1) {
        istle_free(sync);
    }
}

/* Gives 0 or errno. */
static int reach_disk(int descriptor) {
    int outcome;
#ifdef F_FULLFSYNC
    /* Here fsync leaves the data in the cache of the disk, which a loss of power empties. */
    do {
        outcome = fcntl(descriptor, F_FULLFSYNC);
    } while (outcome < 0 && errno == EINTR);
    if (outcome >= 0) {
        return 0;
    }
    if (errno != ENOTSUP && errno != EOPNOTSUPP && errno != ENOTTY && errno != EINVAL) {
        return errno; /* the disk failed, which fsync could hide */
    }
#endif
    do {
        outcome = fsync(descriptor);
    } while (outcome != 0 && errno == EINTR);
    return outcome == 0 ? 0 : errno;
}

static void *run_thread(void *data) {
    struct sync *sync = data;
    sync->failure = reach_disk(sync->descriptor);
    close(sync->descriptor);
    atomic_store(&sync->ended, true);
    close(sync->writer);
    disown(sync);
    return NULL;
}

/* Gives 0 or the reason why it failed. Signals stay with the threads of the program. */
static int start_thread(struct sync *sync) {
    pthread_t thread;
    sigset_t all;
    sigset_t previous;
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &previous);
    int failure = pthread_create(&thread, NULL, run_thread, sync);
    pthread_sigmask(SIG_SETMASK, &previous, NULL);
    if (failure == 0) {
        pthread_detach(thread);
    }
    return failure;
}

struct sync *sync_start(int descriptor) {
    int ends[2];
    if (pipe(ends) != 0) {
        int failure = errno;
        close(descriptor);
        errno = failure;
        return NULL;
    }
    fcntl(ends[0], F_SETFD, FD_CLOEXEC);
    fcntl(ends[1], F_SETFD, FD_CLOEXEC);
    struct sync *sync = istle_allocate(sizeof *sync);
    *sync = (struct sync){.descriptor = descriptor, .reader = ends[0], .writer = ends[1]};
    atomic_init(&sync->owners, 2);
    atomic_init(&sync->ended, false);
    int failure = start_thread(sync);
    if (failure != 0) {
        close(descriptor);
        close(ends[0]);
        close(ends[1]);
        istle_free(sync);
        errno = failure;
        return NULL;
    }
    return sync;
}

int sync_descriptor(const struct sync *sync) { return sync->reader; }

bool sync_has_ended(const struct sync *sync) { return atomic_load(&sync->ended); }

int sync_failure(const struct sync *sync) { return sync->failure; }

void sync_release(struct sync *sync) {
    close(sync->reader);
    disown(sync);
}
