#include "tinyos.h"
#include "kernel_streams.h"
#include "kernel_cc.h"
#include <stdlib.h>


int sys_Pipe(pipe_t* pipe)
{
	return -1;
}

pipe_cb* pipe_cb_create(FCB *reader, FCB *writer)
{
        pipe_cb* pcb = (pipe_cb*)malloc(sizeof(pipe_cb));
        if (pcb == NULL) return NULL;

        pcb->reader = reader;
        pcb->writer = writer;
        pcb->has_space = COND_INIT;
        pcb->has_data = COND_INIT;
        pcb->w_position = 0;
        pcb->r_position = 0;

        return pcb;
}
