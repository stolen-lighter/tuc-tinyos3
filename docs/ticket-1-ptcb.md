# Ticket 1 PTCB and process thread linking

Implements the process-level thread metadata and PCB–PTCB–TCB links needed
for multithreaded processes. The main thread now receives a PTCB before it
can run, and `ThreadSelf()` returns its PTCB-based identifier.

Related issue: [#1](https://github.com/stolen-lighter/tuc-tinyos3/issues/1)

Branch: `feature/1-ptcb-process-linking`

## Changes

### Process thread metadata

Added `process_thread_control_block` (`PTCB`) in `kernel_proc.h`, with:

- Links to the owning PCB and scheduler TCB.
- Exit status and an exited flag.
- A detached flag and joiner counter for the upcoming lifecycle API.
- An intrusive list node and an exit condition variable.

The PTCB is separate from the TCB because the scheduler can reclaim a
terminated thread's TCB before another thread retrieves its exit status.

Added `PCB::thread_list` and `TCB::ptcb`. Updated `util.h` with a PTCB
forward declaration and a PTCB pointer in the `rlnode` union.

### Allocation and cleanup

Added `acquire_PTCB()` to initialize metadata, insert the PTCB into the
process thread list, and establish the TCB back-pointer.

Added `release_PTCB()` to unlink and free the PTCB, clearing the TCB
back-pointer when a valid TCB is still attached. These helpers require
the kernel lock obtained through `kernel_lock()`, not a directly held
internal `kernel_mutex`.

`acquire_PCB()` releases leftover PTCBs before reusing a PCB. Reuse requires
all threads of the previous process to have terminated. The full
multithreaded enforcement of this requirement belongs to tickets #2–#3.

### Main thread creation

`sys_Exec()` attaches the main thread's PTCB between `spawn_thread()` and
`wakeup()`:

```c
newproc->main_thread = spawn_thread(newproc, start_main_thread);
acquire_PTCB(newproc, newproc->main_thread);
wakeup(newproc->main_thread);
```

All links are initialized before another core can execute the thread.
`Exec(NULL)` creates no thread and therefore no PTCB. Normal TCB creation
and idle thread initialization set `ptcb` to `NULL` before attachment.

### Thread identity and exit bookkeeping

`sys_ThreadSelf()` returns the current PTCB address cast to `Tid_t`, or
`NOTHREAD` when no PTCB is attached.

`sys_Exit()` records the exit value in the PTCB, sets `exited`, clears both
PTCB–TCB links, and broadcasts `exit_cv` before leaving the scheduler.
The PTCB remains on the process list for later reclamation.

### Documentation

The source comments distinguish implemented behavior from the planned
Join, Detach and ThreadExit behavior. They describe why outstanding
joiners must keep a PTCB alive, and why an exited, unjoined, joinable
thread must retain its result for a later join.

## Files changed

- `kernel_proc.h`
- `kernel_proc.c`
- `kernel_sched.h`
- `kernel_sched.c`
- `kernel_threads.c`
- `util.h`

## Validation

Validated on 2 November 2026 using Ubuntu 24.04.3 LTS on WSL2, with kernel
`5.15.167.4-microsoft-standard-WSL2`. The repository was built on the Linux
filesystem with GCC and make.

```bash
make
./test_util
./validate_api -c 1,2,4 -t 0,1,2 basic_tests
```

- **Build:** passed. The linker reported an executable-stack warning for
  `validate_api.o`.
- **Utility tests:** passed with no failures.
- **Basic API tests:** the suite reported `tests=31, failed=0` across the
  configured nine combinations of core and terminal counts. Tests requiring
  terminals were skipped in zero-terminal configurations.
- **Additional PTCB smoke check:** passed with 1, 2 and 4 cores. A temporary
  standalone harness checked stable, nonzero `ThreadSelf()` identifiers,
  distinct identifiers for a parent and its live child, and expected exit
  status through 128 sequential `Exec()` / `WaitChild()` cycles per run
  (384 child lifecycles total).
- **Diff whitespace check:** `git diff --check` passed.

The smoke harness was external to the repository and is not part of the
committed test suite. It did not test `CreateThread()`, concurrent joins,
detach, or memory leak freedom.

`test_threadself` is defined in `validate_api.c` but is not registered in
the test suites in this snapshot. Invoking it by name returned
`Unknown test`; it is not counted as a passing test. The standalone smoke
check was used instead.

## Scope and remaining work

This change establishes the metadata and linking foundation. It does not
complete multithreaded process support:

- `CreateThread`, `ThreadJoin`, `ThreadDetach` and `ThreadExit` remain stubs.
- Per-thread task/argument storage and active-thread accounting remain to
  be added.
- Final process cleanup still follows the original single-threaded path.
- Join admission and safe reclamation under concurrent join/detach require
  implementation and focused tests in tickets #2–#3.
- MLFQ, pipes, sockets and `OpenInfo` are outside this change.

Valgrind validation was not run. Passing the basic tests and smoke check
does not establish the correctness of the future multithreaded lifecycle.
