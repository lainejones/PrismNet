/*
 * Online, Offline - switch a SANA-II network driver on or off the wire.
 * Part of PrismNet. GPL-3.0-only, see LICENSE.
 *
 *   Online  DEVICE [UNIT]
 *   Offline DEVICE [UNIT]
 *
 * Asks the driver itself (S2_ONLINE, S2_OFFLINE); the TCP/IP stack stays as it
 * is. DEVICE is looked for as given, then in Networks/.
 * Built twice: -DOFFLINE makes Offline.
 */
#include <stdio.h>
#include <string.h>

#include <exec/types.h>
#include <exec/io.h>
#include <exec/errors.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <prismnet/sana2defs.h>

#ifdef OFFLINE
#define NAME "Offline"
#define CMD  S2_OFFLINE
#define DONE "offline"
#else
#define NAME "Online"
#define CMD  S2_ONLINE
#define DONE "online"
#endif

static const char ver[] __attribute__((used)) = "$VER: " NAME " 1.0 (23.12.2026) PrismNet";

int main(void)
{
    LONG args[2] = { 0 };
    static char path[256];
    struct RDArgs *rda = ReadArgs((CONST_STRPTR)"DEVICE/A,UNIT/N", args, NULL);
    struct MsgPort *port = NULL;
    struct IOSana2Req *io = NULL;
    LONG unit, err;
    const char *dev;
    int rc = RETURN_ERROR;

    if (!rda) {
        PrintFault(IoErr(), (CONST_STRPTR)NAME);
        return RETURN_FAIL;
    }
    dev = (const char *)args[0];
    unit = args[1] ? *(LONG *)args[1] : 0;
    if (!(port = CreateMsgPort()) || !(io = (struct IOSana2Req *)CreateIORequest(port, sizeof(*io)))) {
        printf(NAME ": no memory\n");
        goto out;
    }
    err = OpenDevice((CONST_STRPTR)dev, unit, (struct IORequest *)io, 0);
    if (err && !strpbrk(dev, ":/") && strlen(dev) < sizeof(path) - 10) {
        sprintf(path, "Networks/%s", dev);
        err = OpenDevice((CONST_STRPTR)path, unit, (struct IORequest *)io, 0);
    }
    if (err) {
        printf(NAME ": cannot open %s unit %ld (error %ld)\n", dev, (long)unit, (long)err);
        goto out;
    }
    io->ios2_Req.io_Command = CMD;
    if (DoIO((struct IORequest *)io) == 0) {
        printf("%s unit %ld is " DONE "\n", dev, (long)unit);
        rc = RETURN_OK;
    } else if (io->ios2_Req.io_Error == IOERR_NOCMD || io->ios2_Req.io_Error == S2ERR_NOT_SUPPORTED)
        printf(NAME ": %s does not know this command\n", dev);
    else
        printf(NAME ": %s unit %ld: error %ld, %lu\n", dev, (long)unit, (long)io->ios2_Req.io_Error,
               (unsigned long)io->ios2_WireError);
    CloseDevice((struct IORequest *)io);
out:
    if (io) DeleteIORequest((struct IORequest *)io);
    if (port) DeleteMsgPort(port);
    FreeArgs(rda);
    return rc;
}
