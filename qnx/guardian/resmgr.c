/* /dev/guardian: QNX resource manager exposing the guardian to any shell or tool.
 *   cat /dev/guardian                 live status
 *   echo mode=fixed > /dev/guardian   switch policy (baseline | fixed | smart)
 *   echo reset > /dev/guardian        clear counters
 */
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/iofunc.h> /* before dispatch.h, so RESMGR_OCB_T is iofunc_ocb_t */
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include "guardian.h"

static resmgr_connect_funcs_t connect_funcs;
static resmgr_io_funcs_t io_funcs;
static iofunc_attr_t attr;
static dispatch_t *dpp;

static int io_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb)
{
    int st = iofunc_read_verify(ctp, msg, ocb, NULL);
    if (st != EOK)
        return st;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE)
        return ENOSYS;
    /* one fresh snapshot per open, returned by the first read */
    char buf[4096];
    size_t len = 0;
    if (ocb->offset == 0) {
        g_status(buf, sizeof buf);
        len = strlen(buf);
        if (len > msg->i.nbytes)
            len = msg->i.nbytes;
        ocb->offset = len;
    }
    MsgReply(ctp->rcvid, len, buf, len);
    return _RESMGR_NOREPLY;
}

static int io_write(resmgr_context_t *ctp, io_write_t *msg, RESMGR_OCB_T *ocb)
{
    int st = iofunc_write_verify(ctp, msg, ocb, NULL);
    if (st != EOK)
        return st;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE)
        return ENOSYS;
    size_t nbytes = _IO_WRITE_GET_NBYTES(msg);
    char cmd[128];
    size_t want = nbytes < sizeof cmd - 1 ? nbytes : sizeof cmd - 1;
    ssize_t got = resmgr_msgget(ctp, cmd, want, sizeof msg->i);
    if (got < 0)
        return errno;
    cmd[got] = 0;
    if (g_command(cmd) != 0)
        return EINVAL;
    _IO_SET_WRITE_NBYTES(ctp, nbytes);
    return EOK;
}

static void *serve(void *arg)
{
    (void)arg;
    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    for (;;) {
        if (!(ctp = dispatch_block(ctp)))
            break;
        dispatch_handler(ctp);
    }
    return NULL;
}

int resmgr_start(const char *path)
{
    if (!(dpp = dispatch_create()))
        return -1;
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs, _RESMGR_IO_NFUNCS, &io_funcs);
    io_funcs.read = io_read;
    io_funcs.write = io_write;
    iofunc_attr_init(&attr, S_IFNAM | 0666, NULL, NULL);
    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof rattr);
    rattr.nparts_max = 1;
    rattr.msg_max_size = 2048;
    if (resmgr_attach(dpp, &rattr, path, _FTYPE_ANY, 0, &connect_funcs, &io_funcs, &attr) == -1)
        return -1;
    pthread_t t;
    return pthread_create(&t, NULL, serve, NULL) == 0 ? 0 : -1;
}
