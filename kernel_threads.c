
#include "tinyos.h"
#include "kernel_sched.h"
#include "kernel_proc.h"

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
	return -1;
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

