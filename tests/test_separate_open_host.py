#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
"""Which separate processes count as open programs for Big Picture: the real functions of
native/pop_loader_spawn.h, with real processes and a socket pair in place of the loader."""
import pathlib, subprocess, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
header = (ROOT / 'native/pop_loader_spawn.h').read_text()


def part(start, end):
    assert header.count(start) == 1, start
    at = header.index(start)
    return header[at:header.index(end, at)]


# the records and pw_hw_separate_open, then the loader connection that learns the child's pid
real = part('enum {POP_SEP_STARTING_S=30', '/* PoP D.7 (hardware 2026-11-13: after each console reboot')
watcher = header[header.index('static void *pop_separate_watch'):]
for call in ('pop_sep_program_add(app)', 'pop_loader_spawn_elf(elf,program,log)', 'pop_sep_program_failed(program)'):
    assert call in watcher, call
surface = part('static void *pop_sep_surface_thread', '/* Called by win32u')
assert surface.index('pop_sep_window(1)') < surface.index('pop_sep_window(0)')

code = r'''
#include <assert.h>
#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#define POP_SEP_DIR "."
static void pop_sep_log(FILE *log,const char *event,long value){(void)log;(void)event;(void)value;}
static int loader_fd=-1;
static int pop_loader_socket(int port,FILE *log,const char *who){(void)port;(void)log;(void)who;return loader_fd;}
static int pop_loader_send_all(int fd,const unsigned char *buf,size_t n){return write(fd,buf,n)==(ssize_t)n?0:-EPIPE;}
''' + real + r'''
#define LAUNCHER "1\nC:\\GOG\\Diablo\\dx\\DiabloLauncher.exe\nx\nC:\\GOG\n"
#define STEAM "2\nZ:\\orbisdesk\\steam-client\\client\\steam.exe\nx\nZ:\\\n"
static pid_t sleeper(void){pid_t pid=fork();if(!pid){pause();_exit(0);}assert(pid>0);return pid;}
static void end(pid_t pid){kill(pid,SIGKILL);assert(waitpid(pid,NULL,0)==pid);}
static void reset(void){memset(pop_sep_programs,0,sizeof(pop_sep_programs));pop_sep_connected=0;pop_sep_program_next=0;}
int main(int argc,char **argv){
    struct pop_sep_program *p,*steam;pid_t a,b;(void)argc;
    assert(!pw_hw_separate_open());

    /* a launcher: from its request, through its window, until the window goes (GOG Diablo) */
    a=sleeper();p=pop_sep_program_add(LAUNCHER);assert(pw_hw_separate_open());
    assert(pop_sep_program_pid(p,a)==1&&pw_hw_separate_open());
    pop_sep_window(1);assert(pw_hw_separate_open());
    pop_sep_window(0);assert(!pw_hw_separate_open());
    pop_sep_window(1);assert(pw_hw_separate_open());   /* its next window */
    pop_sep_window(0);end(a);assert(!pw_hw_separate_open());

    /* the Steam client alone never counts (Black Mesa, run-0532) */
    reset();b=sleeper();steam=pop_sep_program_add(STEAM);assert(steam->steam_client&&!pw_hw_separate_open());
    pop_sep_program_pid(steam,b);pop_sep_window(1);assert(!pw_hw_separate_open());pop_sep_window(0);

    /* the Steam client started while a launcher is starting, and while its window is open: the launcher counts */
    a=sleeper();p=pop_sep_program_add(LAUNCHER);pop_sep_program_pid(p,a);
    struct pop_sep_program *again=pop_sep_program_add(STEAM);assert(again!=p&&pw_hw_separate_open());
    pop_sep_window(1);pop_sep_program_add(STEAM);assert(pw_hw_separate_open());
    end(a);assert(!pw_hw_separate_open());   /* the launcher ended: a Steam window left does not count */
    end(b);

    /* a launcher that ends before its first window stops counting then, not 30 s later */
    reset();a=sleeper();p=pop_sep_program_add(LAUNCHER);assert(pop_sep_program_pid(p,a)==1&&pw_hw_separate_open());
    end(a);assert(!pw_hw_separate_open());

    /* no pid, or one the title never saw: the 30 s limit */
    reset();p=pop_sep_program_add(LAUNCHER);assert(pw_hw_separate_open());
    a=sleeper();end(a);assert(pop_sep_program_pid(p,a)==0&&pw_hw_separate_open());
    p->until=pop_sep_now_s();assert(!pw_hw_separate_open());
    pop_sep_window(1);assert(pw_hw_separate_open());   /* a first window after the limit still counts */

    /* a start that failed; more starts than records */
    reset();p=pop_sep_program_add(LAUNCHER);pop_sep_program_failed(p);assert(!pw_hw_separate_open());
    for(int i=0;i<3*POP_SEP_PROGRAMS;i++)pop_sep_program_add(LAUNCHER);
    assert(pw_hw_separate_open());

    /* the paths of those still running, the newest first, without the Steam client (native/hw_overlay.c layout_link) */
    char path[512];
    reset();assert(!pw_hw_separate_launcher(0,path,sizeof(path)));
    a=sleeper();b=sleeper();
    p=pop_sep_program_add(LAUNCHER);assert(pop_sep_program_pid(p,a)==1);
    pop_sep_program_add(STEAM);
    p=pop_sep_program_add("3\nE:\\PC\\Sands\\PrinceOfPersia.EXE\nx\nE:\\PC\n");assert(pop_sep_program_pid(p,b)==1);
    assert(pw_hw_separate_launcher(0,path,sizeof(path))&&!strcmp(path,"E:\\PC\\Sands\\PrinceOfPersia.EXE"));
    assert(pw_hw_separate_launcher(1,path,sizeof(path))&&!strcmp(path,"C:\\GOG\\Diablo\\dx\\DiabloLauncher.exe"));
    assert(!pw_hw_separate_launcher(2,path,sizeof(path))&&!path[0]);
    end(b);assert(pw_hw_separate_launcher(0,path,sizeof(path))&&strstr(path,"Diablo"));   /* it ended */
    end(a);assert(!pw_hw_separate_launcher(0,path,sizeof(path)));
    pop_sep_program_add("4\n");pop_sep_program_add("");assert(!pw_hw_separate_launcher(0,path,sizeof(path)));

    /* the pid from the loader's stream, its line in two pieces after other text */
    assert(!pop_sep_stream_pid("")&&!pop_sep_stream_pid("P014 child pid=12")&&!pop_sep_stream_pid("P014 child pid=x "));
    assert(pop_sep_stream_pid("[elfldr] ok\nP014 child pid=123 joining wineserver\n")==123);
    reset();a=sleeper();p=pop_sep_program_add(LAUNCHER);
    int pair[2];assert(!socketpair(AF_UNIX,SOCK_STREAM,0,pair));
    pid_t loader=fork();assert(loader>=0);
    if(!loader){
        char text[64],drop[4096];close(pair[0]);
        while(read(pair[1],drop,sizeof(drop))>0){}
        int n=snprintf(text,sizeof(text),"P014 child pid=%ld joining wineserver\n",(long)a);
        if(write(pair[1],"loader\n",7)!=7||write(pair[1],text,17)!=17)_exit(1);
        usleep(50000);
        _exit(write(pair[1],text+17,(size_t)n-17)!=n-17);
    }
    close(pair[1]);loader_fd=pair[0];
    int status;assert(pop_loader_spawn_elf(argv[1],p,NULL)>0);
    assert(waitpid(loader,&status,0)==loader&&!status);
    assert(p->pid==a&&p->seen&&pw_hw_separate_open());
    end(a);assert(!pw_hw_separate_open());
    puts("PASS separate programs: launcher, Steam client beside it, early end, unknown pid, failed start, stream pid");
    return 0;
}
'''
with tempfile.TemporaryDirectory(prefix='orbisdesk-separate-') as work:
    work = pathlib.Path(work)
    (work / 'test.c').write_text(code)
    (work / 'child.elf').write_bytes(b'\x7fELF' + bytes(100))
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-misleading-indentation', '-g', '-O1', '-fsanitize=address,undefined', '-pthread',
                    str(work / 'test.c'), '-o', str(work / 'test')], check=True)
    subprocess.run([str(work / 'test'), str(work / 'child.elf')], check=True, cwd=work, timeout=30)
