#include "tinyos.h"
#include "kernel_streams.h"
#include "kernel_cc.h"
#include <stdlib.h>

static socket_cb* PORT_MAP[MAX_PORT + 1] = { NULL };

/* Forward declarations for socket_file_ops */
static int socket_read(void* sockcb_t, char* buf, unsigned int n);
static int socket_write(void* sockcb_t, const char* buf, unsigned int n);
static int socket_close(void* sockcb_t);

static file_ops socket_file_ops = {
  .Open = NULL,
  .Read = socket_read,
  .Write = socket_write,
  .Close = socket_close
};

/* Helper: retrieve and validate socket_cb from Fid_t */
static socket_cb* get_socket_cb(Fid_t sock)
{
  FCB* fcb = get_fcb(sock);
  if (fcb == NULL || fcb->streamfunc != &socket_file_ops)
    return NULL;
  return (socket_cb*)fcb->streamobj;
}

/* Helper: reference-counted free so sleeping Accept/Connect never UAF */
static void socket_decref(socket_cb* scb)
{
  scb->refcount--;
  if (scb->refcount == 0) {
    free(scb);
  }
}

static void finish_request(connection_request* req, connection_status status)
{
  rlist_remove(&req->queue_node);
  req->status = status;
  kernel_signal(&req->connected_cv);
}

Fid_t sys_Socket(port_t port)
{
  if (port < NOPORT || port > MAX_PORT)
    return NOFILE;

  Fid_t fid;
  FCB* fcb;
  if (!FCB_reserve(1, &fid, &fcb))
    return NOFILE;

  socket_cb* scb = (socket_cb*)malloc(sizeof(socket_cb));
  if (scb == NULL) {
    FCB_unreserve(1, &fid, &fcb);
    return NOFILE;
  }

  scb->refcount = 1;
  scb->fcb = fcb;
  scb->type = SOCKET_UNBOUND;
  scb->port = port;
  scb->pending = NULL;

  fcb->streamobj = scb;
  fcb->streamfunc = &socket_file_ops;

  return fid;
}

int sys_Listen(Fid_t sock)
{
  socket_cb* scb = get_socket_cb(sock);
  if (scb == NULL)
    return -1;

  /* Must be unbound, bound to a legal non-zero port, and port must be free */
  if (scb->type != SOCKET_UNBOUND || scb->pending != NULL ||
      scb->port == NOPORT || PORT_MAP[scb->port] != NULL)
    return -1;

  PORT_MAP[scb->port] = scb;
  scb->type = SOCKET_LISTENER;
  rlnode_init(&scb->listener_s.queue, NULL);
  scb->listener_s.req_available = COND_INIT;

  return 0;
}

Fid_t sys_Accept(Fid_t lsock)
{
  socket_cb* lscb = get_socket_cb(lsock);
  if (lscb == NULL || lscb->type != SOCKET_LISTENER)
    return NOFILE;

  lscb->refcount++;

  /* Wait until a request arrives or the listener is closed */
  while (is_rlist_empty(&lscb->listener_s.queue) && PORT_MAP[lscb->port] == lscb) {
    kernel_wait(&lscb->listener_s.req_available, SCHED_PIPE);
  }

  /* Re-check if listener was closed while we were sleeping */
  if (PORT_MAP[lscb->port] != lscb) {
    socket_decref(lscb);
    return NOFILE;
  }

  connection_request* req = lscb->listener_s.queue.next->obj;

  /* Create server-side peer socket */
  Fid_t new_fid = sys_Socket(NOPORT);
  if (new_fid == NOFILE) {
    finish_request(req, CONNECTION_REJECTED);
    socket_decref(lscb);
    return NOFILE;
  }

  socket_cb* peer1 = req->peer;
  socket_cb* peer2 = get_socket_cb(new_fid);

  /* Allocate two unidirectional pipes (Approach 2) */
  pipe_cb* p1 = pipe_cb_create(peer2->fcb, peer1->fcb); /* peer1 -> peer2 */
  pipe_cb* p2 = pipe_cb_create(peer1->fcb, peer2->fcb); /* peer2 -> peer1 */
  if (p1 == NULL || p2 == NULL) {
    free(p1);
    free(p2);
    sys_Close(new_fid);
    finish_request(req, CONNECTION_REJECTED);
    socket_decref(lscb);
    return NOFILE;
  }

  /* Wire both sockets as SOCKET_PEER */
  peer1->type = SOCKET_PEER;
  peer1->peer_s.peer = peer2;
  peer1->peer_s.write_pipe = p1;
  peer1->peer_s.read_pipe = p2;

  peer2->type = SOCKET_PEER;
  peer2->peer_s.peer = peer1;
  peer2->peer_s.write_pipe = p2;
  peer2->peer_s.read_pipe = p1;

  /* Admit request and wake Connect() */
  finish_request(req, CONNECTION_ACCEPTED);

  socket_decref(lscb);
  return new_fid;
}

int sys_Connect(Fid_t sock, port_t port, timeout_t timeout)
{
  socket_cb* scb = get_socket_cb(sock);
  if (scb == NULL || scb->type != SOCKET_UNBOUND || scb->pending != NULL)
    return -1;

  if (port <= NOPORT || port > MAX_PORT)
    return -1;

  socket_cb* listener = PORT_MAP[port];
  if (listener == NULL || listener->type != SOCKET_LISTENER)
    return -1;

  scb->refcount++;

  connection_request req;
  req.status = CONNECTION_PENDING;
  req.peer = scb;
  req.connected_cv = COND_INIT;
  rlnode_init(&req.queue_node, &req);
  scb->pending = &req;

  /* Enqueue onto listener and wake Accept() */
  rlist_push_back(&listener->listener_s.queue, &req.queue_node);
  kernel_broadcast(&listener->listener_s.req_available);

  /* Block until admitted, listener closes, or timeout expires */
  while (req.status == CONNECTION_PENDING) {
    if (kernel_timedwait(&req.connected_cv, SCHED_PIPE, timeout) == 0)
      break;
  }

  if (req.status == CONNECTION_PENDING)
    rlist_remove(&req.queue_node);
  if (scb->type == SOCKET_UNBOUND)
    scb->pending = NULL;

  socket_decref(scb);
  return req.status == CONNECTION_ACCEPTED ? 0 : -1;
}

int sys_ShutDown(Fid_t sock, shutdown_mode how)
{
  socket_cb* scb = get_socket_cb(sock);
  if (scb == NULL || scb->type != SOCKET_PEER)
    return -1;

  switch (how) {
    case SHUTDOWN_READ:
      if (scb->peer_s.read_pipe != NULL) {
        pipe_reader_close(scb->peer_s.read_pipe);
        scb->peer_s.read_pipe = NULL;
      }
      return 0;

    case SHUTDOWN_WRITE:
      if (scb->peer_s.write_pipe != NULL) {
        pipe_writer_close(scb->peer_s.write_pipe);
        scb->peer_s.write_pipe = NULL;
      }
      return 0;

    case SHUTDOWN_BOTH:
      if (scb->peer_s.read_pipe != NULL) {
        pipe_reader_close(scb->peer_s.read_pipe);
        scb->peer_s.read_pipe = NULL;
      }
      if (scb->peer_s.write_pipe != NULL) {
        pipe_writer_close(scb->peer_s.write_pipe);
        scb->peer_s.write_pipe = NULL;
      }
      return 0;

    default:
      return -1;
  }
}

static int socket_read(void* sockcb_t, char* buf, unsigned int n)
{
  socket_cb* scb = (socket_cb*)sockcb_t;
  if (scb == NULL || scb->type != SOCKET_PEER || scb->peer_s.read_pipe == NULL)
    return -1;
  return pipe_read(scb->peer_s.read_pipe, buf, n);
}

static int socket_write(void* sockcb_t, const char* buf, unsigned int n)
{
  socket_cb* scb = (socket_cb*)sockcb_t;
  if (scb == NULL || scb->type != SOCKET_PEER || scb->peer_s.write_pipe == NULL)
    return -1;
  return pipe_write(scb->peer_s.write_pipe, buf, n);
}

static int socket_close(void* sockcb_t)
{
  socket_cb* scb = (socket_cb*)sockcb_t;
  if (scb == NULL)
    return -1;

  if (scb->type == SOCKET_LISTENER) {
    PORT_MAP[scb->port] = NULL;
    /* Wake all threads blocked in Accept() or Connect() on this listener */
    kernel_broadcast(&scb->listener_s.req_available);
    while (!is_rlist_empty(&scb->listener_s.queue)) {
      connection_request* req = scb->listener_s.queue.next->obj;
      finish_request(req, CONNECTION_REJECTED);
    }
  } else if (scb->type == SOCKET_UNBOUND) {
    if (scb->pending != NULL && scb->pending->status == CONNECTION_PENDING)
      finish_request(scb->pending, CONNECTION_REJECTED);
  } else if (scb->type == SOCKET_PEER) {
    if (scb->peer_s.read_pipe != NULL) {
      pipe_reader_close(scb->peer_s.read_pipe);
      scb->peer_s.read_pipe = NULL;
    }
    if (scb->peer_s.write_pipe != NULL) {
      pipe_writer_close(scb->peer_s.write_pipe);
      scb->peer_s.write_pipe = NULL;
    }
  }

  socket_decref(scb);
  return 0;
}
