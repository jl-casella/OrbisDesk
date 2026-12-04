/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include <errno.h>
#include <stdio.h>
#include <sys/socket.h>
#include <unistd.h>
#include <orbis/libkernel.h>
/* W188: socket option numbers. The SDK's netinet headers carry Linux's values for the TCP, IP
 * and IPv6 levels, and the console's kernel reads FreeBSD's; the socket level (SOL_SOCKET
 * 0xffff) already matches. Wine's keep-alive values (SIO_KEEPALIVE_VALS) set TCP_KEEPIDLE, 4,
 * which is FreeBSD's TCP_NOPUSH: the kernel then held short segments back, and Pale Moon's TLS
 * hello and HTTP requests never left (W186: names resolved, pages blank, no error). The final
 * link wraps setsockopt and getsockopt (tools/build-wine-hardware.py, --wrap) so every caller,
 * ntdll's socket code included, comes here. An option with no FreeBSD equivalent fails with
 * ENOPROTOOPT and a trace instead of reaching a different option. This file is linked only
 * into that final link: elsewhere (ntdll.so, bootstrap) __real_* has nothing to resolve to, and
 * create-fself refuses an unresolved symbol. */
int __real_setsockopt(int,int,int,const void *,socklen_t);
int __real_getsockopt(int,int,int,void *,socklen_t *);
enum {LINUX_IPPROTO_IP=0,LINUX_IPPROTO_TCP=6,LINUX_IPPROTO_IPV6=41};
static int kernel_option(int level,int name)
{
    static const struct {int level,linux_name,kernel_name;} table[]={
        {LINUX_IPPROTO_TCP,1,1},{LINUX_IPPROTO_TCP,2,2},              /* TCP_NODELAY, TCP_MAXSEG */
        {LINUX_IPPROTO_TCP,4,0x100},{LINUX_IPPROTO_TCP,5,0x200},{LINUX_IPPROTO_TCP,6,0x400}, /* KEEPIDLE/INTVL/CNT */
        {LINUX_IPPROTO_IP,1,3},{LINUX_IPPROTO_IP,2,4},{LINUX_IPPROTO_IP,3,2},{LINUX_IPPROTO_IP,4,1}, /* TOS TTL HDRINCL OPTIONS */
        {LINUX_IPPROTO_IP,32,9},{LINUX_IPPROTO_IP,33,10},{LINUX_IPPROTO_IP,34,11}, /* MULTICAST_IF/TTL/LOOP */
        {LINUX_IPPROTO_IP,35,12},{LINUX_IPPROTO_IP,36,13},            /* ADD/DROP_MEMBERSHIP */
        {LINUX_IPPROTO_IP,12,65},{LINUX_IPPROTO_IP,13,68},            /* RECVTTL, RECVTOS */
        {LINUX_IPPROTO_IPV6,16,4},{LINUX_IPPROTO_IPV6,17,9},{LINUX_IPPROTO_IPV6,18,10},{LINUX_IPPROTO_IPV6,19,11},
        {LINUX_IPPROTO_IPV6,20,12},{LINUX_IPPROTO_IPV6,21,13},{LINUX_IPPROTO_IPV6,26,27}, /* JOIN LEAVE V6ONLY */
        {LINUX_IPPROTO_IPV6,62,62},                                   /* DONTFRAG (RFC 3542, the same number) */
    };
    if(level!=LINUX_IPPROTO_TCP && level!=LINUX_IPPROTO_IP && level!=LINUX_IPPROTO_IPV6) return name;
    for(unsigned i=0;i<sizeof(table)/sizeof(table[0]);i++)
        if(table[i].level==level && table[i].linux_name==name) return table[i].kernel_name;
    return -1;
}
static int option_unsupported(const char *call,int fd,int level,int name)
{
    static unsigned reported;
    if(reported++<32) {
        char text[128];
        int length=snprintf(text,sizeof(text),"PWNET %s fd=%d level=%d option=%d unsupported\n",call,fd,level,name);
        sceKernelDebugOutText(0,text);
        /* also in the process's own log: a separate process (native/pop_wine_child.c) has no kernel log reader */
        if(length>0) (void)!write(2,text,(size_t)length<sizeof(text)?(size_t)length:sizeof(text)-1);
    }
    errno=ENOPROTOOPT;
    return -1;
}
/* Windows' IP_DONTFRAGMENT reaches here as Linux's IP_MTU_DISCOVER (10): Wine uses it when the headers have no
 * IP_DONTFRAG, as the SDK's do not. FreeBSD has IP_DONTFRAG (67), a flag. Linux's IP_PMTUDISC_DO (2) and _PROBE (3)
 * set the don't-fragment bit; _DONT (0) and _WANT (1) clear it, and a read gives DO or DONT back, which is what Wine
 * compares. The Valve Steam client sets it on every socket it makes ("Unable to set default socket options",
 * WSAEINVAL from ENOPROTOOPT, 05.42 run-0144). */
enum {LINUX_IP_MTU_DISCOVER=10,LINUX_IP_PMTUDISC_DONT=0,LINUX_IP_PMTUDISC_DO=2,LINUX_IP_PMTUDISC_PROBE=3,
      KERNEL_IP_DONTFRAG=67};
/* 05.44: the first 32 options the kernel refuses, with errno (the Valve Steam host's "Unable to set default socket
 * options, error 10022" named none that this file refused) */
static void kernel_refused(const char *call,int fd,int level,int name,int kernel,int error)
{
    static unsigned reported;
    if(reported++>=32) return;
    char text[160];
    int length=snprintf(text,sizeof(text),"PWNET %s fd=%d level=%d option=%d kernel_option=%d errno=%d\n",call,fd,level,
                        name,kernel,error);
    sceKernelDebugOutText(0,text);
    if(length>0) (void)!write(2,text,(size_t)length<sizeof(text)?(size_t)length:sizeof(text)-1);
    errno=error;
}
/* 05.45: what Windows programs ask that this kernel refuses, kept as a success (once in the log each). The Valve
 * Steam host (05.44 run-0146, +winsock) set SO_SNDBUF to 0 on every socket (Windows and Linux accept it; this kernel
 * returns EINVAL) and SIO_KEEPALIVE_VALS, which Wine turns into TCP_KEEPIDLE and TCP_KEEPINTVL (this kernel has
 * neither: ENOPROTOOPT). Each failure made Steam drop the socket ("Unable to set default socket options, error
 * 10022") and it never signed in.
 * - SO_SNDBUF or SO_RCVBUF at 0 or below: the kernel keeps its own buffer size.
 * - TCP_KEEPIDLE, TCP_KEEPINTVL, TCP_KEEPCNT refused as unknown: keep-alive itself is SO_KEEPALIVE, which Wine sets
 *   apart and the kernel accepts; only the timing stays the system's. */
enum {KERNEL_SOL_SOCKET=0xffff,KERNEL_SO_SNDBUF=0x1001,KERNEL_SO_RCVBUF=0x1002,KERNEL_TCP_KEEPIDLE=0x100,KERNEL_TCP_KEEPINTVL=0x200,
      KERNEL_TCP_KEEPCNT=0x400};
static int kept(const char *what,int fd,int level,int name)
{
    static unsigned reported;
    if(reported++<8) {
        char text[160];
        int length=snprintf(text,sizeof(text),"PWNET setsockopt fd=%d level=%d option=%d %s\n",fd,level,name,what);
        sceKernelDebugOutText(0,text);
        if(length>0) (void)!write(2,text,(size_t)length<sizeof(text)?(size_t)length:sizeof(text)-1);
    }
    return 0;
}
int __wrap_setsockopt(int fd,int level,int name,const void *value,socklen_t length)
{
    if(level==KERNEL_SOL_SOCKET && (name==KERNEL_SO_SNDBUF || name==KERNEL_SO_RCVBUF) && value && length>=(socklen_t)sizeof(int)) {
        int size;
        __builtin_memcpy(&size,value,sizeof(size));
        if(size<=0) return kept("buffer_size<=0 kept_kernel_default",fd,level,name);
    }
    if(level==LINUX_IPPROTO_IP && name==LINUX_IP_MTU_DISCOVER) {
        int mode;
        if(!value || length<(socklen_t)sizeof(mode)) {errno=EINVAL;return -1;}
        __builtin_memcpy(&mode,value,sizeof(mode));
        int dontfrag=mode==LINUX_IP_PMTUDISC_DO || mode==LINUX_IP_PMTUDISC_PROBE;
        int rc=__real_setsockopt(fd,LINUX_IPPROTO_IP,KERNEL_IP_DONTFRAG,&dontfrag,sizeof(dontfrag));
        if(rc) kernel_refused("setsockopt",fd,level,name,KERNEL_IP_DONTFRAG,errno);
        return rc;
    }
    int kernel=kernel_option(level,name);
    if(kernel<0) return option_unsupported("setsockopt",fd,level,name);
    int rc=__real_setsockopt(fd,level,kernel,value,length);
    if(rc && errno==ENOPROTOOPT && level==LINUX_IPPROTO_TCP &&
       (kernel==KERNEL_TCP_KEEPIDLE || kernel==KERNEL_TCP_KEEPINTVL || kernel==KERNEL_TCP_KEEPCNT))
        return kept("keepalive_timing_unsupported kept_system_timing",fd,level,name);
    if(rc) kernel_refused("setsockopt",fd,level,name,kernel,errno);
    return rc;
}
int __wrap_getsockopt(int fd,int level,int name,void *value,socklen_t *length)
{
    if(level==LINUX_IPPROTO_IP && name==LINUX_IP_MTU_DISCOVER) {
        int dontfrag=0;
        socklen_t size=sizeof(dontfrag);
        if(!value || !length || *length<(socklen_t)sizeof(int)) {errno=EINVAL;return -1;}
        if(__real_getsockopt(fd,LINUX_IPPROTO_IP,KERNEL_IP_DONTFRAG,&dontfrag,&size)) return -1;
        int mode=dontfrag?LINUX_IP_PMTUDISC_DO:LINUX_IP_PMTUDISC_DONT;
        __builtin_memcpy(value,&mode,sizeof(mode));
        *length=sizeof(mode);
        return 0;
    }
    int kernel=kernel_option(level,name);
    if(kernel<0) return option_unsupported("getsockopt",fd,level,name);
    return __real_getsockopt(fd,level,kernel,value,length);
}
