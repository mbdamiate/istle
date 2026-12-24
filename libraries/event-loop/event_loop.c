#define _DEFAULT_SOURCE  /* glibc hides parts of POSIX from -std=c11 */
#define _DARWIN_C_SOURCE /* and macOS hides kqueue */

#include "istle.h"

#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifdef __linux__
#include <sys/epoll.h>
#else
#include <sys/event.h>
#endif

/*
 * The event-loop library: waits for descriptors and deadlines with epoll on Linux, and with kqueue
 * on macOS and the BSDs.
 */

#define MAX_EVENTS 64

/* The data of the event loop, the descriptor of its queue, in place of a pointer. */
static void *to_data(int queue) {
    /* NOLINTNEXTLINE(performance-no-int-to-ptr): never used as a pointer */
    return (void *)(intptr_t)queue;
}

static int to_queue(void *data) { return (int)(intptr_t)data; }

static void release(void *data) { close(to_queue(data)); }

#ifdef __linux__

static int open_queue(void) { return epoll_create1(EPOLL_CLOEXEC); }

static istle_status watch(istle_context *context, void *data, const istle_event *event,
                          bool *always_ready) {
    struct epoll_event change = {.events = (event->reading ? (uint32_t)EPOLLIN : 0) |
                                           (event->writing ? (uint32_t)EPOLLOUT : 0),
                                 .data.fd = event->descriptor};
    int queue = to_queue(data);
    if (change.events == 0) {
        /* Closing a descriptor already removes it, so failing is fine. */
        epoll_ctl(queue, EPOLL_CTL_DEL, event->descriptor, &change);
        return ISTLE_OK;
    }
    int outcome = epoll_ctl(queue, EPOLL_CTL_MOD, event->descriptor, &change);
    if (outcome != 0 && errno == ENOENT) {
        outcome = epoll_ctl(queue, EPOLL_CTL_ADD, event->descriptor, &change);
    }
    if (outcome != 0 && (errno == ENOMEM || errno == ENOSPC)) {
        return istle_fault(context, "the event loop cannot watch another descriptor");
    }
    /* epoll refuses files. Whoever uses a descriptor that is not valid finds out by itself. */
    *always_ready = outcome != 0;
    return ISTLE_OK;
}

/* The timeout is in milliseconds, with -1 for no limit. */
static int wait_for_events(int queue, int timeout, istle_event *events, int capacity) {
    struct epoll_event ready[MAX_EVENTS];
    int count = epoll_wait(queue, ready, capacity, timeout);
    for (int i = 0; i < count; i++) {
        bool failed = (ready[i].events & (EPOLLERR | EPOLLHUP)) != 0;
        events[i] = (istle_event){.descriptor = ready[i].data.fd,
                                  .reading = failed || (ready[i].events & EPOLLIN) != 0,
                                  .writing = failed || (ready[i].events & EPOLLOUT) != 0};
    }
    return count;
}

#else

static int open_queue(void) { return kqueue(); }

static int change_filter(int queue, int descriptor, int filter, bool wanted) {
    struct kevent change;
    EV_SET(&change, (uintptr_t)descriptor, filter, wanted ? EV_ADD : EV_DELETE, 0, 0, NULL);
    int outcome = kevent(queue, &change, 1, NULL, 0, NULL);
    return wanted ? outcome : 0; /* what was not being watched cannot be removed, and need not */
}

static istle_status watch(istle_context *context, void *data, const istle_event *event,
                          bool *always_ready) {
    struct stat status;
    if ((event->reading || event->writing) && fstat(event->descriptor, &status) == 0 &&
        S_ISREG(status.st_mode)) {
        *always_ready = true; /* kqueue would wait for a file to grow */
        return ISTLE_OK;
    }
    int queue = to_queue(data);
    int outcome = change_filter(queue, event->descriptor, EVFILT_READ, event->reading);
    if (outcome == 0) {
        outcome = change_filter(queue, event->descriptor, EVFILT_WRITE, event->writing);
    }
    int failure = errno;
    if (outcome != 0) { /* nothing is watched when only a part could be */
        change_filter(queue, event->descriptor, EVFILT_READ, false);
    }
    if (outcome != 0 && failure == ENOMEM) {
        return istle_fault(context, "the event loop cannot watch another descriptor");
    }
    /* Whoever uses a descriptor that is not valid finds out by itself. */
    *always_ready = outcome != 0;
    return ISTLE_OK;
}

/* The timeout is in milliseconds, with -1 for no limit. */
static int wait_for_events(int queue, int timeout, istle_event *events, int capacity) {
    struct kevent ready[MAX_EVENTS];
    const struct timespec limit = {.tv_sec = timeout / 1000, .tv_nsec = timeout % 1000 * 1000000L};
    int count = kevent(queue, NULL, 0, ready, capacity, timeout < 0 ? NULL : &limit);
    for (int i = 0; i < count; i++) {
        events[i] = (istle_event){.descriptor = (int)ready[i].ident,
                                  .reading = ready[i].filter == EVFILT_READ,
                                  .writing = ready[i].filter == EVFILT_WRITE};
    }
    return count;
}

#endif

static istle_status wait_for_any(istle_context *context, void *data, int64_t timeout,
                                 istle_event *events, size_t capacity, size_t *count) {
    int limit = capacity < MAX_EVENTS ? (int)capacity : MAX_EVENTS;
    int longest = timeout < INT_MAX ? (int)timeout : INT_MAX; /* returning early is fine */
    int outcome = wait_for_events(to_queue(data), longest, events, limit);
    if (outcome < 0 && errno != EINTR) {
        return istle_fault(context, "the event loop cannot wait");
    }
    *count = outcome < 0 ? 0 : (size_t)outcome;
    return ISTLE_OK;
}

static int64_t now(void *data) {
    (void)data;
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (int64_t)time.tv_sec * 1000 + time.tv_nsec / 1000000;
}

istle_init istle_event_loop_init;

istle_status istle_event_loop_init(istle_context *context) {
    static const istle_event_loop event_loop = {
        .watch = watch, .wait = wait_for_any, .now = now, .release = release};
    if (istle_library_declare(context, "event-loop", ISTLE_ABI_VERSION) != ISTLE_OK) {
        return ISTLE_FAULT;
    }
    int queue = open_queue();
    if (queue < 0) {
        return istle_fault(context, "event-loop: cannot create the queue of events");
    }
    if (istle_event_loop_set(context, &event_loop, to_data(queue)) != ISTLE_OK) {
        close(queue);
        return ISTLE_FAULT;
    }
    return ISTLE_OK;
}
