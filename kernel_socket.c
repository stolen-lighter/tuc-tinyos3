#include "tinyos.h"
#include "kernel_streams.h"
#include "kernel_cc.h"
#include <stdlib.h>

static socket_cb* PORT_MAP[MAX_PORT + 1] = {NULL};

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

/* Helper. Retrieve and validate socket_cb from Fid_t 7 */
static socket_cb* get_socket_cb(Fid_t sock)
{
        FCB *fcb = get_fcb(sock);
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

Fid_t sys_Socket(port_t port)
{
	return NOFILE;
}

int sys_Listen(Fid_t sock)
{
	return -1;
}


Fid_t sys_Accept(Fid_t lsock)
{
	return NOFILE;
}


int sys_Connect(Fid_t sock, port_t port, timeout_t timeout)
{
	return -1;
}


int sys_ShutDown(Fid_t sock, shutdown_mode how)
{
	return -1;
}
