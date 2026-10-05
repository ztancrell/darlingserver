// File ports: a Mach port that stands for an open file, so that a descriptor can travel in a Mach
// message. XNU's own port code (osfmk/kern/ipc_misc.c) is used as is; what it calls a fileglob is,
// here, the server's own descriptor for the same open file.

#include <darlingserver/duct-tape.h>
#include <darlingserver/duct-tape/stubs.h>

#include <kern/kalloc.h>
#include <ipc/ipc_object.h>
#include <ipc/ipc_port.h>
#include <ipc/ipc_space.h>
#include <kern/ipc_misc.h>

int close(int fd);
int dup(int fd);
void fileport_releasefg(struct fileglob* fg);

struct fileglob {
	int fd;
};

// takes ownership of `fd`
uint32_t dtape_fileport_makeport(int fd) {
	struct fileglob* fg = kalloc(sizeof(*fg));
	if (!fg) {
		close(fd);
		return MACH_PORT_NULL;
	}
	fg->fd = fd;

	ipc_port_t port = fileport_alloc(fg);
	if (!IP_VALID(port)) {
		fileport_releasefg(fg);
		return MACH_PORT_NULL;
	}

	// consumes the send right; if this fails, the port has no senders left and fileport_notify() releases `fg`
	mach_port_name_t name = ipc_port_copyout_send(port, current_space());
	return MACH_PORT_VALID(name) ? name : MACH_PORT_NULL;
};

// returns a new descriptor that the caller owns, or -1 if `name` is not a file port
int dtape_fileport_makefd(uint32_t name) {
	ipc_port_t port = IP_NULL;
	int fd = -1;

	if (ipc_object_copyin(current_space(), name, MACH_MSG_TYPE_COPY_SEND, (ipc_object_t*)&port, 0, NULL, IPC_OBJECT_COPYIN_FLAGS_ALLOW_IMMOVABLE_SEND) != KERN_SUCCESS) {
		return -1;
	}

	// the send right held here keeps the port, and so `fg`, alive
	struct fileglob* fg = fileport_port_to_fileglob(port);
	if (fg) {
		fd = dup(fg->fd);
	}

	ipc_port_release_send(port);
	return fd;
};

// called by fileport_notify() once the last send right is gone
void fileport_releasefg(struct fileglob* fg) {
	close(fg->fd);
	kfree(fg, sizeof(*fg));
};
