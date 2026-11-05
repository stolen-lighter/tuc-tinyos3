
#include "tinyos.h"
#include "kernel_sched.h"
#include "kernel_proc.h"

/** 
  @brief Create a new thread in the current process.
  */
Tid_t sys_CreateThread(Task task, int argl, void* args)
{
        TCB* new_tcb = spawn_thread(CURPROC, start_process_thread);

        PTCB* ptcb = acquire_ptcb();

        ptcb->tcb = new_tcb;

        rlist_push_back(&CURPROC->threads, &ptcb->ptcb_list_node);
        CURPROC->thread_count++;

        ptcb->task = task;
        ptcb->argl = argl;
        ptcb->exited = 0;
        ptcb->detac hed = 0;

        wakeup(new_tcb);
        return (Tid_t) ptcb;
}

void start_process_thread()
{
        Task call = CURTHREAD->ptcb->task;
        int argl = CURTHREAD->ptcb->argl;
        void* args = CURTHREAD->ptcb->args;

        int return_value = call(argl, args);
        ThreadExit(return_value;)
}

/**
  @brief Return the Tid of the current thread.
 */
Tid_t sys_ThreadSelf()
{
	return (Tid_t) CURTHREAD->ptcb;
}

/**
  @brief Join the given thread.
  */
int sys_ThreadJoin(Tid_t tid, int* exitval)
{
        PTCB* target_ptcb = (PTCB*)tid;
        if (target_ptcb == NULL)
                return -1;

        if (target_ptcb->detached)
                return -1;

        while (!target_ptcb->exited)
                kernel_wait(&target_ptcb->exit_cv);

        if (exitval!= NULL)
                *exitval = target_ptcb->exitval;

        return 0;
}

/**
  @brief Detach the given thread.
  */
int sys_ThreadDetach(Tid_t tid)
{
	return -1;
}

/**
  @brief Terminate the current thread.
  */
void sys_ThreadExit(int exitval)
{

}

