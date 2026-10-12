# Wait-to-suspend wakeup regression

Run `ruby tests/wait-suspend.rb` from darlingserver. It extracts the production
`thread_block_parameter` and `thread_unblock` functions and forces a wakeup
between releasing the XNU thread lock and suspending the host microthread.
The host hooks model the real behavior: resume of a still-running thread is
ignored. The previous code fails the lost-wakeup assertion instead of hanging.
An optional git revision selects baseline source, e.g. `ruby tests/wait-suspend.rb HEAD^`.

The harness tests 1000 boundary races, an already-awakened wait, and both paths
with continuations at O0/O2 under ASan/UBSan. In a sandbox that blocks LeakSanitizer
process inspection, use `ASAN_OPTIONS=detect_leaks=0`; address and undefined
behavior checks remain enabled. This is a controlled scheduler handoff test,
not full client validation.

The harness also delivers a real unblock before entering
`thread_block_parameter`, without clearing the XNU wait flags in test code.
The production unblock must clear `TH_WAIT`, `TH_UNINT`, and `TH_WAIT_REPORT`
while preserving other state bits. Otherwise a host resume before suspension
is ignored and the following block consumes the stale waiting state forever.
The earlier harness pre-cleared the flags in its waker, masking this case.
`ASAN_OPTIONS=detect_leaks=0 ruby tests/wait-suspend.rb 919ab32` fails the new
state assertion; the repaired source passes both timing windows.

Run 119's server core supplied the live failure: 557 queued kernel jobs,
two available but suspended workers, an empty semaphore wait queue and count
555. Both XNU threads were runnable. The wakeup was consumed before the host
suspension flag became visible, stranding timer and kqchan work.
