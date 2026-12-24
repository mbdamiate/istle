#define _DEFAULT_SOURCE  /* glibc hides parts of POSIX from -std=c11 */
#define _DARWIN_C_SOURCE /* and so does macOS */

#include "lookup.h"

#include "istle.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

struct lookup {
    char *host;
    char port[16];
    int reader; /* of a pipe that the thread closes when it ends, or -1 without a thread */
    int writer;
    atomic_int owners; /* the caller and the thread, and the last one frees it */
    atomic_bool ended; /* what comes next belongs to the thread until then */
    struct addrinfo *addresses;
    int failure;
    int system_failure; /* errno */
};

static void disown(struct lookup *lookup) {
    if (atomic_fetch_sub(&lookup->owners, 1) > 1) {
        return;
    }
    if (lookup->addresses != NULL) {
        freeaddrinfo(lookup->addresses);
    }
    istle_free(lookup->host);
    istle_free(lookup);
}

static void find_addresses(struct lookup *lookup, int flags) {
    const struct addrinfo hints = {.ai_family = AF_UNSPEC,
                                   .ai_socktype = SOCK_STREAM,
                                   .ai_protocol = IPPROTO_TCP,
                                   .ai_flags = AI_NUMERICSERV | flags};
    lookup->addresses = NULL;
    lookup->failure = getaddrinfo(lookup->host, lookup->port, &hints, &lookup->addresses);
    lookup->system_failure = errno;
    if (lookup->failure != 0) {
        lookup->addresses = NULL;
    }
}

static void *run_thread(void *data) {
    struct lookup *lookup = data;
    find_addresses(lookup, 0);
    atomic_store(&lookup->ended, true);
    close(lookup->writer);
    disown(lookup);
    return NULL;
}

static bool open_pipe(struct lookup *lookup) {
    int ends[2];
    if (pipe(ends) != 0) {
        return false;
    }
    fcntl(ends[0], F_SETFD, FD_CLOEXEC);
    fcntl(ends[1], F_SETFD, FD_CLOEXEC);
    lookup->reader = ends[0];
    lookup->writer = ends[1];
    return true;
}

/* Gives 0 or the reason why it failed. Signals stay with the threads of the program. */
static int start_thread(struct lookup *lookup) {
    pthread_t thread;
    sigset_t all;
    sigset_t previous;
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &previous);
    int failure = pthread_create(&thread, NULL, run_thread, lookup);
    pthread_sigmask(SIG_SETMASK, &previous, NULL);
    if (failure == 0) {
        pthread_detach(thread);
    }
    return failure;
}

struct lookup *lookup_start(const char *host, int port) {
    struct lookup *lookup = istle_allocate(sizeof *lookup);
    size_t size = strlen(host) + 1;
    *lookup = (struct lookup){.host = istle_allocate(size), .reader = -1, .writer = -1};
    memcpy(lookup->host, host, size);
    snprintf(lookup->port, sizeof lookup->port, "%d", port);
    atomic_init(&lookup->owners, 1);
    atomic_init(&lookup->ended, false);

    find_addresses(lookup, AI_NUMERICHOST);
    if (lookup->failure == 0) {
        atomic_store(&lookup->ended, true);
        return lookup;
    }
    int failure = 0;
    if (!open_pipe(lookup)) {
        failure = errno;
    } else {
        atomic_store(&lookup->owners, 2);
        failure = start_thread(lookup);
        if (failure != 0) {
            atomic_store(&lookup->owners, 1);
            close(lookup->writer);
        }
    }
    if (failure != 0) {
        lookup_release(lookup);
        errno = failure;
        return NULL;
    }
    return lookup;
}

bool lookup_has_ended(const struct lookup *lookup) { return atomic_load(&lookup->ended); }

int lookup_descriptor(const struct lookup *lookup) { return lookup->reader; }

struct addrinfo *lookup_take(struct lookup *lookup, int *failure) {
    struct addrinfo *addresses = lookup->addresses;
    lookup->addresses = NULL;
    *failure = lookup->failure;
    errno = lookup->system_failure;
    return addresses;
}

void lookup_release(struct lookup *lookup) {
    if (lookup->reader >= 0) {
        close(lookup->reader);
    }
    disown(lookup);
}
