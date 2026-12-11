#define _GNU_SOURCE
#include <unistd.h>
#include <stdlib.h>
#include <errno.h>
#include <string.h>
#include <sys/syscall.h>
#include <stdio.h>
// Only launched on disposable test processes. Count the requested sync syscall.
static unsigned seen;
static int fault(const char *name){
    const char *kind=getenv("APEX_FAIL_SYNC_KIND"),*nth=getenv("APEX_FAIL_SYNC_NTH");
    if(kind&&nth&&!strcmp(kind,name)&&++seen==strtoul(nth,0,10)){
        const char msg[]="INJECTED sync EIO\n"; if (write(2,msg,sizeof msg-1) < 0) { /* Best-effort diagnostic */ }errno=EIO;return 1;
    }
    return 0;
}
int fsync(int fd){if(fault("fsync"))return -1;return (int)syscall(SYS_fsync,fd);}
int fdatasync(int fd){if(fault("fdatasync"))return -1;return (int)syscall(SYS_fdatasync,fd);}
