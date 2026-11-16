#include "tinyos.h"
#include "kernel_sched.h"
#include "kernel_proc.h"
#include "kernel_cc.h"
#include "kernel_streams.h"

void start_process_thread()
{
        PTCB* ptcb = cur_thread()->ptcb;
        Task call = ptcb->task;
        int argl = ptcb->argl;
        void* args = ptcb->args;

        int return_value = call(argl, args);
        ThreadExit(return_value);
}
/**
  @brief Create a new thread in the current process.
  */
Tid_t sys_CreateThread(Task task, int argl, void* args)
{
        if ( task == NULL )
                return NOTHREAD;

        TCB* new_tcb = spawn_thread(CURPROC, start_process_thread);

        PTCB* ptcb = acquire_PTCB(CURPROC, new_tcb);

        ptcb->task = task;
        ptcb->argl = argl;
        ptcb->args = args;

        CURPROC->thread_count++;

        wakeup(new_tcb);
        return (Tid_t) ptcb;
}

/**
  @brief Return the Tid of the current thread.
 */
Tid_t sys_ThreadSelf()
{
        PTCB* ptcb = cur_thread()->ptcb;
        if (ptcb == NULL)
                return NOTHREAD;

	return (Tid_t) ptcb;
}

/**
  @brief Join the given thread.
  */
int sys_ThreadJoin(Tid_t tid, int* exitval)
{
    if (tid == NOTHREAD)
        return -1;

    PTCB* target_ptcb = (PTCB*) tid;

    if (rlist_find(&CURPROC->ptcb_list, target_ptcb, NULL) == NULL)
        return -1;

    if (target_ptcb == cur_thread()->ptcb || target_ptcb->detached || target_ptcb->joined)
        return -1;

    target_ptcb->refcount++;

    while (!target_ptcb->exited && !target_ptcb->detached) {
        kernel_wait(&target_ptcb->exit_cv, SCHED_USER);
    }

    target_ptcb->refcount--;

    if (target_ptcb->detached) {
        if (target_ptcb->refcount == 0)
            release_PTCB(target_ptcb);
        return -1;
    }

    /* Reject new callers while the other admitted joiners finish. */
    target_ptcb->joined = 1;
    if (exitval != NULL)
        *exitval = target_ptcb->exitval;

    if (target_ptcb->refcount == 0)
        release_PTCB(target_ptcb);

    return 0;
}

/**
  @brief Detach the given thread.
  */
int sys_ThreadDetach(Tid_t tid)
{
    if (tid == NOTHREAD)
        return -1;

    PTCB* ptcb = (PTCB*) tid;

    if (rlist_find(&CURPROC->ptcb_list, ptcb, NULL) == NULL)
        return -1;

    if (ptcb->exited)
        return -1;

    ptcb->detached = 1;

    kernel_broadcast(&ptcb->exit_cv);

    return 0;
}

/**
  @brief Terminate the current thread.
  */
void sys_ThreadExit(int exitval)
{
    PCB* curproc = CURPROC;
    PTCB* ptcb = cur_thread()->ptcb;

    if (ptcb != NULL) {
        ptcb->exitval = exitval;
        ptcb->exited = 1;
        ptcb->tcb = NULL;
        cur_thread()->ptcb = NULL;
        ptcb->refcount--;

        kernel_broadcast(&ptcb->exit_cv);

        if (ptcb->detached && ptcb->refcount == 0) {
            release_PTCB(ptcb);
        }
    }

    curproc->thread_count--;

    if (curproc->thread_count == 0) {

        if (get_pid(curproc) == 1) {
            while (sys_WaitChild(NOPROC, NULL) != NOPROC);
        } else {
            PCB* initpcb = get_pcb(1);
            while (!is_rlist_empty(&curproc->children_list)) {
                rlnode* child = rlist_pop_front(&curproc->children_list);
                child->pcb->parent = initpcb;
                rlist_push_front(&initpcb->children_list, child);
            }

            if (!is_rlist_empty(&curproc->exited_list)) {
                rlist_append(&initpcb->exited_list, &curproc->exited_list);
                kernel_broadcast(&initpcb->child_exit);
            }

            rlist_push_front(&curproc->parent->exited_list, &curproc->exited_node);
            kernel_broadcast(&curproc->parent->child_exit);
        }

        assert(is_rlist_empty(&curproc->children_list));
        assert(is_rlist_empty(&curproc->exited_list));

        if (curproc->args) {
            free(curproc->args);
            curproc->args = NULL;
        }

        for (int i = 0; i < MAX_FILEID; i++) {
            if (curproc->FIDT[i] != NULL) {
                FCB_decref(curproc->FIDT[i]);
                curproc->FIDT[i] = NULL;
            }
        }

        while (!is_rlist_empty(&curproc->ptcb_list)) {
            release_PTCB(curproc->ptcb_list.next->ptcb);
        }

        curproc->main_thread = NULL;
        curproc->pstate = ZOMBIE;
    }

    kernel_sleep(EXITED, SCHED_USER);
}
