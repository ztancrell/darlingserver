# Mach-port kqueue out-of-line receive

Compile `machport-ool.c` as a Darwin executable against the runtime under test.
Run in a disposable Darling prefix, first with `inline`, then with `ool`.
Both must report `PASS` and exit 0. The OOL case verifies the received byte
and deallocates the memory returned by Mach. The inline case is the control.

Before the S2C impersonation fix, `inline` passes but `ool` hangs indefinitely
inside `kevent64`, despite a three-second timeout. The guest takes the S2C signal
and waits in `dserver_rpc_explicit_interrupt_enter`, while the kqchan worker
keeps that guest's server microthread deferred. Shut down the disposable prefix
to clean up a hung run; do not apply `timeout` to the Darling launcher.
