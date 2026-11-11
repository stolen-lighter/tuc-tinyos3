#ifndef __KERNEL_PROC_H
#define __KERNEL_PROC_H

/**
  @file kernel_proc.h
  @brief The process table and process management.

  @defgroup proc Processes
  @ingroup kernel
  @brief The process table and process management.

  This file defines the PCB structure and basic helpers for
  process access.

  @{
*/ 

#include "tinyos.h"
#include "kernel_sched.h"

/**
  @brief PID state

  A PID can be either free (no process is using it), ALIVE (some running process is
  using it), or ZOMBIE (a zombie process is using it).
  */
typedef enum pid_state_e {
  FREE,   /**< @brief The PID is free and available */
  ALIVE,  /**< @brief The PID is given to a process */
  ZOMBIE  /**< @brief The PID is held by a zombie */
} pid_state;

/**
  @brief Process Thread Control Block.

  One PTCB is the process-level identity of one thread. A @c Tid_t is the
  address of a PTCB; @c NOTHREAD is not a PTCB. The scheduler's @c TCB is a
  different object: it lives from @c spawn_thread until the thread sleeps
  in the @c EXITED state and the scheduler releases it. After that the TCB
  must not be touched.

  Implemented in this ticket:

  - @c acquire_PTCB allocates a joinable PTCB (@c detached == 0,
    @c exited == 0, @c joiners == 0), links it into @c PCB::thread_list,
    and stores it in @c TCB::ptcb.
  - @c Exec does this for the main thread, before @c wakeup. @c Exec(NULL),
    the idle process, creates no PTCB.
  - @c sys_Exit stores @c exitval, sets @c exited, clears the PTCB↔TCB
    link while the TCB is still alive, and broadcasts @c exit_cv.
    @c ThreadJoin does not wait yet, so that broadcast has no waiters.
  - @c release_PTCB unlinks a PTCB and frees it. @c acquire_PCB does this
    for PTCBs still linked to a PCB that is about to be reused. Reuse is
    legal only after every thread of the previous process has terminated.

  Planned behavior for tickets #2–#3:

  @c CreateThread, @c ThreadJoin, @c ThreadDetach and @c ThreadExit are
  still empty. Nothing below runs today. @c CreateThread will allocate a
  PTCB the same way @c Exec does for the main thread, and @c ThreadExit
  will do the same bookkeeping @c sys_Exit does now. The main thread is
  not special: another thread of the same process must be able to join
  or detach it.

  - @c ThreadJoin waits on @c exit_cv until the target exits. The tid must
    name a thread of the same process. Joining the caller, an unknown tid,
    or a detached thread fails.
  - Joiners already blocked in @c ThreadJoin when the target exits all
    complete successfully and read the same @c exitval, provided the
    thread has not been detached. @c joiners counts
    every admitted joiner still inside @c ThreadJoin, whether that call
    will succeed or fail after a detach. While the count is non-zero
    the PTCB stays allocated.
  - After one join has returned success, a new @c ThreadJoin on that tid
    fails. A PTCB that is still allocated only so the rest of the blocked
    joiners can finish does not accept a new joiner. A later call succeeds
    only if the tid was recycled for a new thread.
  - A join that arrives after the thread has exited, and before any join
    of that thread has succeeded, still succeeds. That is the first join,
    not a call after a successful one.
  - @c ThreadDetach is legal only before exit and is idempotent. Detach
    after exit fails. A detached thread is not joinable. Detach wakes
    blocked joiners; those calls fail, but they stay counted in
    @c joiners until each has finished returning.
  - The PTCB is released only in these cases:
      - the thread has exited, it is detached, and @c joiners is zero;
      - a @c ThreadJoin has returned success, and every other admitted
        joiner has finished returning;
      - the previous process is finally cleaned up, after every one of
        its threads has terminated.
    A joinable thread that has exited with @c joiners == 0, and that
    nobody has joined yet, keeps its PTCB so a later @c ThreadJoin can
    still succeed. Exit or detach alone does not release it while a
    woken joiner is still inside @c ThreadJoin.
*/
typedef struct process_thread_control_block {

  TCB* tcb;               /**< @brief Scheduler half. NULL once sys_Exit has dropped the link. */
  Task task;
  PCB* owner;             /**< @brief Process that owns this thread. */

  int exitval;            /**< @brief Stored by sys_Exit. ThreadExit will store it too
                               (planned behavior for tickets #2–#3). */
  int exited;             /**< @brief Set by sys_Exit. ThreadExit will set it too
                               (planned behavior for tickets #2–#3). */
  int detached;           /**< @brief Planned behavior for tickets #2–#3.
                               Stays zero today. ThreadDetach sets it before exit. */

  /**
    @brief Joiners still inside ThreadJoin on this PTCB.

    Planned behavior for tickets #2–#3. @c ThreadJoin is a stub, so this
    stays zero.

    Counts every admitted joiner that has not finished returning yet:
    those that will succeed after exit, and those that will fail after a
    detach. Incremented when a joiner is admitted (it will wait, or the
    thread has already exited and no join has succeeded yet). Decremented
    after that joiner has either read @c exitval or observed detach and
    is about to return. Every joiner already blocked at exit time must
    succeed, unless the thread was detached; those joiners fail.
    A new @c ThreadJoin that starts after one successful join
    has returned fails, even while this count is still non-zero. The
    PTCB is not released while this count is non-zero. Reaching zero
    does not release a joinable exited thread that nobody has joined.
  */
  int joiners;

  rlnode thread_node;     /**< @brief Intrusive node for @c PCB::thread_list */

  /**
    @brief Wait point for ThreadJoin.

    @c sys_Exit broadcasts it. Planned behavior for tickets #2–#3:
    @c ThreadJoin waits here, and @c ThreadDetach broadcasts it so
    blocked joiners fail. Nobody waits today.
  */
  CondVar exit_cv;

} PTCB;


/**
  @brief Process Control Block.

  This structure holds all information pertaining to a process.
 */
typedef struct process_control_block {
  pid_state  pstate;      /**< @brief The pid state for this PCB */

  PCB* parent;            /**< @brief Parent's pcb. */
  int exitval;            /**< @brief The exit value of the process */

  TCB* main_thread;       /**< @brief The main thread */
  Task main_task;         /**< @brief The main thread's function */
  int argl;               /**< @brief The main thread's argument length */
  void* args;             /**< @brief The main thread's argument string */

  rlnode thread_list;     /**< @brief PTCBs of this process, including the main thread */

  rlnode children_list;   /**< @brief List of children */
  rlnode exited_list;     /**< @brief List of exited children */

  rlnode children_node;   /**< @brief Intrusive node for @c children_list */
  rlnode exited_node;     /**< @brief Intrusive node for @c exited_list */

  CondVar child_exit;     /**< @brief Condition variable for @c WaitChild. 

                             This condition variable is  broadcast each time a child
                             process terminates. It is used in the implementation of
                             @c WaitChild() */

  FCB* FIDT[MAX_FILEID];  /**< @brief The fileid table of the process */

} PCB;


/**
  @brief Initialize the process table.

  This function is called during kernel initialization, to initialize
  any data structures related to process creation.
*/
void initialize_processes();

/**
  @brief Get the PCB for a PID.

  This function will return a pointer to the PCB of 
  the process with a given PID. If the PID does not
  correspond to a process, the function returns @c NULL.

  @param pid the pid of the process 
  @returns A pointer to the PCB of the process, or NULL.
*/
PCB* get_pcb(Pid_t pid);

/**
  @brief Get the PID of a PCB.

  This function will return the PID of the process 
  whose PCB is pointed at by @c pcb. If the pcb does not
  correspond to a process, the function returns @c NOPROC.

  @param pcb the pcb of the process 
  @returns the PID of the process, or NOPROC.
*/
Pid_t get_pid(PCB* pcb);

/**
  @brief Allocate a PTCB and bind it to a TCB.

  The PTCB is joinable, has not exited, and is linked into
  @c pcb->thread_list. @c tcb->ptcb is set to the new block.
  Must be called under @c kernel_lock(), before the new thread is
  woken up. That is the kernel lock, not a held @c kernel_mutex:
  @c kernel_lock() drops the mutex before the system call body runs.

  @param pcb the owning process
  @param tcb the scheduler object of this thread
  @returns the new PTCB
*/
PTCB* acquire_PTCB(PCB* pcb, TCB* tcb);

/**
  @brief Unlink a PTCB and free it.

  After this call the tid, which is the address of @c ptcb, is no
  longer a legal thread id. Must be called under @c kernel_lock().
  That is the kernel lock, not a held @c kernel_mutex.
  Does not touch the TCB except to clear @c TCB::ptcb.

  @param ptcb the block to release
*/
void release_PTCB(PTCB* ptcb);

/** @} */

#endif
