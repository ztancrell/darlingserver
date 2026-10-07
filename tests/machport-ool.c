#include <mach/mach.h>
#include <sys/event.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void check(kern_return_t kr, const char *where) {
    if (kr) { fprintf(stderr, "%s: %#x\n", where, kr); exit(2); }
}
int main(int argc, char **argv) {
    int ool = argc > 1 && strcmp(argv[1], "ool") == 0;
    mach_port_t port;
    check(mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE, &port), "allocate");
    check(mach_port_insert_right(mach_task_self(), port, port, MACH_MSG_TYPE_MAKE_SEND), "insert");
    int kq = kqueue();
    if (kq < 0) { perror("kqueue"); return 2; }
    union { mach_msg_header_t hdr; unsigned char bytes[8192]; } receive = {0};
    struct kevent64_s change = { .ident = port, .filter = EVFILT_MACHPORT,
        .flags = EV_ADD | EV_ENABLE, .fflags = MACH_RCV_MSG,
        .ext = {(uintptr_t)&receive, sizeof(receive)} };
    struct timespec zero = {0};
    if (kevent64(kq, &change, 1, NULL, 0, 0, &zero) < 0) { perror("register"); return 2; }
    struct { mach_msg_header_t hdr; mach_msg_body_t body; mach_msg_ool_descriptor_t data; } msg = {0};
    unsigned char *payload = calloc(1, 4096);
    payload[0] = 0x5a;
    msg.hdr.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, 0) | (ool ? MACH_MSGH_BITS_COMPLEX : 0);
    msg.hdr.msgh_remote_port = port;
    msg.hdr.msgh_id = 42;
    msg.hdr.msgh_size = ool ? sizeof(msg) : sizeof(msg.hdr);
    msg.body.msgh_descriptor_count = 1;
    msg.data.address = payload;
    msg.data.size = 4096;
    msg.data.copy = MACH_MSG_VIRTUAL_COPY;
    msg.data.type = MACH_MSG_OOL_DESCRIPTOR;
    check(mach_msg(&msg.hdr, MACH_SEND_MSG, msg.hdr.msgh_size, 0, MACH_PORT_NULL, 0, MACH_PORT_NULL), "send");
    fprintf(stderr, "pid=%d mode=%s sent; waiting for kevent (3 second timeout)\n", getpid(), ool ? "ool" : "inline");
    struct timespec timeout = {3, 0};
    struct kevent64_s event = {0};
    int n = kevent64(kq, NULL, 0, &event, 1, 0, &timeout);
    fprintf(stderr, "kevent returned %d data=%lld id=%d\n", n, (long long)event.data, receive.hdr.msgh_id);
    if (n != 1 || receive.hdr.msgh_id != 42) return 3;
    if (ool) {
        typeof(msg) *got = (void*)&receive;
        if (!got->data.address || *(unsigned char*)got->data.address != 0x5a) return 4;
        check(vm_deallocate(mach_task_self(), (vm_address_t)got->data.address, got->data.size), "deallocate");
    }
    fprintf(stderr, "PASS %s\n", ool ? "ool" : "inline");
    return 0;
}
