#include "tinyos.h"
#include "kernel_streams.h"
#include "kernel_cc.h"
#include <stdlib.h>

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
  pcb->size = 0;
  pcb->active_io = 0;

  return pcb;
}

static void pipe_release_if_closed(pipe_cb* pcb)
{
  if (pcb->reader == NULL && pcb->writer == NULL && pcb->active_io == 0)
    free(pcb);
}

static int write_to_pipe(pipe_cb* pcb, const char *buf, unsigned int n)
{
  /* Read end is closed: writes fail immediately */
  if (pcb->reader == NULL)
    return -1;

  if (n == 0)
    return 0;

  /* Atomic write guarantee when n <= PIPE_BUFFER_SIZE */
  if (n <= PIPE_BUFFER_SIZE) {
    while ((PIPE_BUFFER_SIZE - pcb->size) < (int)n &&
           pcb->reader != NULL && pcb->writer != NULL) {
      kernel_wait(&pcb->has_space, SCHED_PIPE);
    }

    if (pcb->reader == NULL || pcb->writer == NULL)
      return -1;

    for (unsigned int i = 0; i < n; i++) {
      pcb->BUFFER[pcb->w_position] = buf[i];
      pcb->w_position = (pcb->w_position + 1) % PIPE_BUFFER_SIZE;
      pcb->size++;
    }

    kernel_broadcast(&pcb->has_data);
    return (int)n;
  }

  /* Non-atomic chunked write when n > PIPE_BUFFER_SIZE */
  unsigned int written = 0;
  while (written < n) {
    while (pcb->size == PIPE_BUFFER_SIZE &&
           pcb->reader != NULL && pcb->writer != NULL) {
      kernel_wait(&pcb->has_space, SCHED_PIPE);
    }

    if (pcb->reader == NULL || pcb->writer == NULL)
      return (written > 0) ? (int)written : -1;

    while (pcb->size < PIPE_BUFFER_SIZE && written < n) {
      pcb->BUFFER[pcb->w_position] = buf[written++];
      pcb->w_position = (pcb->w_position + 1) % PIPE_BUFFER_SIZE;
      pcb->size++;
    }

    kernel_broadcast(&pcb->has_data);
  }

  return (int)written;
}

int pipe_write(void* pipecb_t, const char *buf, unsigned int n)
{
  pipe_cb* pcb = (pipe_cb*)pipecb_t;
  if (pcb == NULL || pcb->writer == NULL || buf == NULL)
    return -1;

  pcb->active_io++;
  int count = write_to_pipe(pcb, buf, n);
  pcb->active_io--;
  pipe_release_if_closed(pcb);
  return count;
}

static int read_from_pipe(pipe_cb* pcb, char *buf, unsigned int n)
{
  if (n == 0)
    return 0;

  /* Wait while buffer is empty and writer end is still open */
  while (pcb->size == 0 && pcb->writer != NULL && pcb->reader != NULL) {
    kernel_wait(&pcb->has_data, SCHED_PIPE);
  }

  if (pcb->reader == NULL)
    return -1;

  /* Buffer is empty and writer is closed -> EOF */
  if (pcb->size == 0 && pcb->writer == NULL)
    return 0;

  /* Consume available bytes up to n (returns at least 1 byte without blocking for more) */
  unsigned int bytes_read = 0;
  while (pcb->size > 0 && bytes_read < n) {
    buf[bytes_read++] = pcb->BUFFER[pcb->r_position];
    pcb->r_position = (pcb->r_position + 1) % PIPE_BUFFER_SIZE;
    pcb->size--;
  }

  kernel_broadcast(&pcb->has_space);
  return (int)bytes_read;
}

int pipe_read(void* pipecb_t, char *buf, unsigned int n)
{
  pipe_cb* pcb = (pipe_cb*)pipecb_t;
  if (pcb == NULL || pcb->reader == NULL || buf == NULL)
    return -1;

  pcb->active_io++;
  int count = read_from_pipe(pcb, buf, n);
  pcb->active_io--;
  pipe_release_if_closed(pcb);
  return count;
}

static file_ops reader_file_ops = {
  .Open = NULL,
  .Read = pipe_read,
  .Write = NULL,
  .Close = pipe_reader_close
};

static file_ops writer_file_ops = {
  .Open = NULL,
  .Read = NULL,
  .Write = pipe_write,
  .Close = pipe_writer_close
};

int sys_Pipe(pipe_t* pipe)
{
  if (pipe == NULL)
    return -1;

  Fid_t fid[2];
  FCB* fcb[2];

  if (!FCB_reserve(2, fid, fcb))
    return -1;

  pipe_cb* pcb = pipe_cb_create(fcb[0], fcb[1]);
  if (pcb == NULL) {
    FCB_unreserve(2, fid, fcb);
    return -1;
  }

  fcb[0]->streamobj = pcb;
  fcb[0]->streamfunc = &reader_file_ops;

  fcb[1]->streamobj = pcb;
  fcb[1]->streamfunc = &writer_file_ops;

  pipe->read = fid[0];
  pipe->write = fid[1];

  return 0;
}

int pipe_reader_close(void* _pipecb)
{
  pipe_cb* pcb = (pipe_cb*)_pipecb;
  if (pcb == NULL)
    return -1;

  pcb->reader = NULL;
  kernel_broadcast(&pcb->has_space);
  kernel_broadcast(&pcb->has_data);
  pipe_release_if_closed(pcb);

  return 0;
}

int pipe_writer_close(void* _pipecb)
{
  pipe_cb* pcb = (pipe_cb*)_pipecb;
  if (pcb == NULL)
    return -1;

  pcb->writer = NULL;
  kernel_broadcast(&pcb->has_data);
  kernel_broadcast(&pcb->has_space);
  pipe_release_if_closed(pcb);

  return 0;
}
