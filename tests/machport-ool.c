// Darwin integration regression for kqchan copyout calling S2C while impersonating.
#include <mach/mach.h>
#include <sys/event.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <errno.h>

static void check(kern_return_t kr, const char *where) {
    if (kr) { fprintf(stderr, "%s: %#x\n", where, kr); exit(2); }
}
struct options { int ool; int iterations; };
static void *exercise(void *context) {
    const struct options *options = context;
    mach_port_t port;
    check(mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE, &port), "allocate");
    check(mach_port_insert_right(mach_task_self(), port, port, MACH_MSG_TYPE_MAKE_SEND), "insert");
    int kq = kqueue();
    if (kq < 0) { perror("kqueue"); exit(2); }
    union { mach_msg_header_t hdr; unsigned char bytes[8192]; } receive = {0};
    struct kevent64_s change = { .ident = port, .filter = EVFILT_MACHPORT,
        .flags = EV_ADD | EV_ENABLE, .fflags = MACH_RCV_MSG,
        .ext = {(uintptr_t)&receive, sizeof(receive)} };
    struct timespec zero = {0};
    if (kevent64(kq, &change, 1, NULL, 0, 0, &zero) < 0) { perror("register"); exit(2); }
    unsigned char *payload = malloc(4096);
    if (!payload) exit(2);
    for (int i = 0; i < 4096; ++i) payload[i] = (unsigned char)(i ^ 0x5a);
    for (int i = 0; i < options->iterations; ++i) {
        struct { mach_msg_header_t hdr; mach_msg_body_t body; mach_msg_ool_descriptor_t data; } msg = {0};
        msg.hdr.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, 0) | (options->ool ? MACH_MSGH_BITS_COMPLEX : 0);
        msg.hdr.msgh_remote_port = port;
        msg.hdr.msgh_id = 42 + i;
        msg.hdr.msgh_size = options->ool ? sizeof(msg) : sizeof(msg.hdr);
        msg.body.msgh_descriptor_count = 1;
        msg.data.address = payload;
        msg.data.size = 4096;
        msg.data.copy = MACH_MSG_VIRTUAL_COPY;
        msg.data.type = MACH_MSG_OOL_DESCRIPTOR;
        check(mach_msg(&msg.hdr, MACH_SEND_MSG, msg.hdr.msgh_size, 0, MACH_PORT_NULL, 0, MACH_PORT_NULL), "send");
        if (!i) fprintf(stderr, "pid=%d port=%u sent; waiting for kevent (3 second timeout)\n", getpid(), port);
        memset(&receive, 0, sizeof(receive));
        struct timespec now, deadline, timeout;
        clock_gettime(CLOCK_MONOTONIC, &deadline);
        deadline.tv_sec += 3;
        struct kevent64_s event = {0};
        int n;
        do {
            clock_gettime(CLOCK_MONOTONIC, &now);
            timeout.tv_sec = deadline.tv_sec - now.tv_sec;
            timeout.tv_nsec = deadline.tv_nsec - now.tv_nsec;
            if (timeout.tv_nsec < 0) { --timeout.tv_sec; timeout.tv_nsec += 1000000000; }
            if (timeout.tv_sec < 0) { n = 0; break; }
            n = kevent64(kq, NULL, 0, &event, 1, 0, &timeout);
            // A stale readiness notification can produce an empty batch in
            // Darling. Keep the deadline fixed while draining these batches.
        } while (n == 0 || (n < 0 && errno == EINTR));
        if (n != 1 || receive.hdr.msgh_id != 42 + i) {
            fprintf(stderr, "kevent returned %d data=%lld id=%d iteration=%d\n", n, (long long)event.data, receive.hdr.msgh_id, i);
            exit(3);
        }
        if (options->ool) {
            typeof(msg) *got = (void*)&receive;
            if (!got->data.address || got->data.size != 4096 || memcmp(got->data.address, payload, 4096)) exit(4);
            check(vm_deallocate(mach_task_self(), (vm_address_t)got->data.address, got->data.size), "deallocate");
        }
    }
    if (close(kq)) { perror("close kqueue"); exit(2); }
    check(mach_port_destroy(mach_task_self(), port), "destroy port");
    free(payload);
    return NULL;
}
int main(int argc, char **argv) {
    struct options options = { argc > 1 && strcmp(argv[1], "ool") == 0, argc > 2 ? atoi(argv[2]) : 1 };
    int workers = argc > 3 ? atoi(argv[3]) : 1;
    if (options.iterations < 1 || options.iterations > 10000 || workers < 1 || workers > 16) return 2;
    if (workers == 1) {
        exercise(&options);
    } else {
        pthread_t threads[16];
        for (int i = 0; i < workers; ++i) if (pthread_create(&threads[i], NULL, exercise, &options)) return 2;
        for (int i = 0; i < workers; ++i) if (pthread_join(threads[i], NULL)) return 2;
    }
    fprintf(stderr, "PASS %s: %d workers x %d messages, contents and cleanup verified\n", options.ool ? "ool" : "inline", workers, options.iterations);
    return 0;
}
