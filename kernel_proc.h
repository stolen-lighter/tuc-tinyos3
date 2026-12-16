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

  One PTCB is the process-level identity of one thread. The scheduler
  TCB is a separate object. This ticket creates a PTCB for the main
  thread in @c sys_Exec, stores its task and arguments, and links it
  into @c PCB::ptcb_list before @c wakeup. @c Exec(NULL) creates none.

  @c refcount starts at 1 because the live thread holds one reference.
  @c CreateThread, @c ThreadJoin, @c ThreadDetach and @c ThreadExit are
  still empty. Ticket #3 frees the PTCB and drops @c refcount.
*/
typedef struct process_thread_control_block {

  TCB* tcb;              /**< @brief Scheduler half of this thread. */
  Task task;             /**< @brief Function this thread runs. */
  int argl;              /**< @brief Length of @c args. */
  void* args;            /**< @brief Process-owned argument block. */
  int exitval;           /**< @brief Exit status. Ticket #3 stores it. */
  int exited;            /**< @brief Nonzero after exit. Ticket #3. */
  int detached;          /**< @brief Nonzero when detached. Ticket #3. */
  int joined;            /**< @brief Nonzero once a join has succeeded. */
  CondVar exit_cv;       /**< @brief Joiners wait here. Ticket #3. */
  int refcount;          /**< @brief Live thread, plus later joiners. */
  rlnode ptcb_list_node; /**< @brief Node in @c PCB::ptcb_list. */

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

  rlnode children_list;   /**< @brief List of children */
  rlnode exited_list;     /**< @brief List of exited children */

  rlnode children_node;   /**< @brief Intrusive node for @c children_list */
  rlnode exited_node;     /**< @brief Intrusive node for @c exited_list */

  CondVar child_exit;     /**< @brief Condition variable for @c WaitChild.

                             This condition variable is  broadcast each time a child
                             process terminates. It is used in the implementation of
                             @c WaitChild() */

  FCB* FIDT[MAX_FILEID];  /**< @brief The fileid table of the process */

  rlnode ptcb_list;       /**< @brief PTCBs of this process. */
  int thread_count;       /**< @brief Live threads. The main thread counts as one. */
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

  The block is linked into @c pcb->ptcb_list, @c tcb->ptcb points at it,
  and @c refcount is 1. The caller fills @c task, @c argl and @c args,
  and counts the thread in @c PCB::thread_count, before waking the TCB.
  Must be called under @c kernel_lock().

  @param pcb the owning process
  @param tcb the scheduler object of this thread
  @returns the new PTCB
*/
PTCB* acquire_PTCB(PCB* pcb, TCB* tcb);

/**
  @brief Unlink a PTCB and free it.

  Ticket #3 calls this when the last reference is dropped. This ticket
  does not free a PTCB on process exit. Must be called under @c kernel_lock().

  @param ptcb the block to release
*/
void release_PTCB(PTCB* ptcb);

/**
  @brief Control block for the OpenInfo stream.
*/
typedef struct procinfo_control_block {
  procinfo info;    /**< @brief Current procinfo record buffer */
  Pid_t cursor;     /**< @brief Next PT index to scan (0 .. MAX_PROC) */
  size_t offset;    /**< @brief Byte offset inside info for partial reads */
} procinfo_cb;

int procinfo_read(void* picb_t, char* buf, unsigned int size);
int procinfo_close(void* picb_t);

/** @} */

#endif
