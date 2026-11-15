# Ticket 1 PTCB and process thread linking

Gives every process thread a process-level control block and links it to
its PCB and scheduler TCB. The main thread's PTCB holds the task and the
process-owned arguments, and `start_main_thread` runs those values.

Related issue: [#1](https://github.com/stolen-lighter/tuc-tinyos3/issues/1)

Branch: `feature/1-ptcb-process-linking`

## Changes

### Process thread metadata

`process_thread_control_block` (`PTCB`) in `kernel_proc.h` contains:

- `tcb`, the scheduler half of the thread.
- `task`, `argl`, and `args`.
- `exitval`, `exited`, `detached`, and `exit_cv`, present for ticket #3 and unused by this ticket.
- `refcount`, set to 1 while the thread is alive.
- `ptcb_list_node`, the intrusive node on the process list.

The PTCB is separate from the TCB. Ticket #3 needs the PTCB after the
scheduler has freed the TCB.

`PCB` gains `ptcb_list` and `thread_count`. `TCB` gains `ptcb`.
`util.h` adds a PTCB forward declaration and a `PTCB*` member in the
`rlnode` union.

There is no `owner` field and no `joiners` field. The process list is
`ptcb_list`, not `thread_list`.

### Allocation

`acquire_PTCB()` allocates a PTCB, zeroes the exit flags, sets
`refcount` to 1, links `ptcb_list_node` into `pcb->ptcb_list`, and stores
the pointer in `tcb->ptcb`. It does not increment `thread_count`. Ticket
#2's `CreateThread` already does that increment itself after
`acquire_PTCB`, and it fills `task`, `argl`, and `args` afterwards.

`initialize_PCB()` sets `thread_count` to 0. `acquire_PCB()` sets it to 0
again, so a reused PCB does not keep the previous process's count.

`release_PTCB()` unlinks and frees a PTCB. This ticket does not call it.

### Main thread

`sys_Exec()` still copies `args` into storage owned by the new PCB.
`Exec(NULL)` creates no thread and no PTCB, and leaves `thread_count` at 0.
For any other task, after `spawn_thread` and before `wakeup`:

```c
PTCB* ptcb = acquire_PTCB(newproc, newproc->main_thread);
ptcb->task = call;
ptcb->argl = newproc->argl;
ptcb->args = newproc->args;
newproc->thread_count++;
```

`start_main_thread` reads `task`, `argl`, and `args` from
`cur_thread()->ptcb`, calls the task, and then calls `Exit`. The PCB
fields `main_task`, `argl`, and `args` stay as they were. `sys_Exit`
still frees the process-owned argument block.

`thread_count` is 1 for a live single-threaded process. That matches
ticket #2, which increments the same counter for each extra thread, and
ticket #3, which decrements it in `ThreadExit` and runs process cleanup
when the count reaches 0.

### Left on the base implementation

`sys_ThreadSelf()` is the base call. It returns `(Tid_t) cur_thread()`.
Ticket #2 implements the PTCB identifier.

`sys_Exit()` is the base single-thread exit. It does not write the PTCB,
clear `tcb->ptcb`, or broadcast `exit_cv`.

`acquire_PCB()` does not walk `ptcb_list`.

## Dependency on ticket #3

Safe reclamation depends on ticket #3. This ticket does not free a PTCB
when its thread exits.

`kernel_sleep(EXITED)` leads to `release_TCB()`, which frees the TCB.
Nothing clears `PTCB::tcb` first, so that pointer is stale after exit.
The PTCB stays on `ptcb_list` and `refcount` stays 1. `thread_count`
stays 1 until `acquire_PCB()` reuses the PCB and sets the count back to 0.

A later `Exec` of a reused PCB therefore pushes a new PTCB onto a list
that still holds the previous one. Each process creation and exit leaks
one PTCB. Ticket #1 does not sweep those blocks: the review asked to keep
exit bookkeeping out of `sys_Exit` and to leave `acquire_PCB()` without a
PTCB cleanup loop. The loop that used to free them also depended on
`sys_Exit` clearing `PTCB::tcb` before the TCB was freed.

Ticket #3's `ThreadExit` has to, before the PCB returns to the free list:

- store `exitval` and set `exited`;
- clear both directions of the PTCB–TCB link while the TCB is still allocated;
- decrement `refcount` and `thread_count`;
- call `release_PTCB()` when no joiner still needs the block;
- run the process cleanup that `sys_Exit` does today when `thread_count` reaches 0.

Until that lands, do not walk `ptcb_list` of a reused PCB and dereference
`PTCB::tcb`.

Ticket #2 is compatible with the fields this ticket initializes.
`CreateThread` on that branch calls `acquire_PTCB(CURPROC, new_tcb)`,
then sets `task`, `argl`, and `args`, then increments `thread_count`.
It does not write `refcount`, so the value 1 from `acquire_PTCB` remains.
Its `ThreadSelf` belongs in that branch, not here.

## Files changed

- `kernel_proc.h`
- `kernel_proc.c`
- `kernel_sched.h`
- `kernel_sched.c`
- `util.h`
- `docs/ticket-1-ptcb.md`

`kernel_threads.c` matches `dev`.

## Validation

Validated on 15 November 2026 on Ubuntu WSL2, kernel
`5.15.167.4-microsoft-standard-WSL2`. `G:` is a Google Drive volume and is
not mounted in WSL, so the worktree sources were copied to
`/home/jkara/tuc-tinyos3-pr6` and built there. Valgrind headers are not
installed, so the build defined `NVALGRIND`.

```bash
make
./test_util
./validate_api -c 1,2,4 -t 0,1,2 basic_tests
```

- **Build:** passed, no compiler warnings. The linker reported the usual
  executable-stack warning for `validate_api.o`.
- **`./test_util`:** exit 0. `rlist_tests` completed `tests=7, failed=0`,
  and `all_tests` completed `tests=2, failed=0`.
- **`basic_tests`:** exit 0. The suite completed `tests=31, failed=0` for
  cores 1, 2 and 4 and terminals 0, 1 and 2. Terminal tests were skipped
  when no terminal was configured.
- **`Exec` and `WaitChild`:** `test_exec_copies_arguments`,
  `test_exec_getpid_wait`, `test_exit_returns_status` and
  `test_main_return_returns_status` passed in all nine configurations.
  The child runs the task, sees the copied arguments, and `WaitChild`
  returns that exit status.

These tests do not free PTCBs and do not check `refcount` or
`thread_count`. The leak described above is still present.
