/* SPDX-License-Identifier: MIT */
#ifndef HW_PARALLEL_BENCHMARK_H
#define HW_PARALLEL_BENCHMARK_H
/* Uses the existing checked I/O helpers. Each stage is a fresh Wine/title boot.
 * Never changes flags inside a live Wine world. No request means no action. */
#ifndef XB_ROOT
#define XB_ROOT "/data/orbisdesk/parallel-benchmark"
#define XB_RESULTS "/data/wine-prefix/drive_c/orbis/parallel-benchmark"
#define XB_CONTROL "/data/orbisdesk/"
#endif
static const char *const xb_files[]={"parallel-experiments.txt","cpu-sync-experiments.txt","cpu-profile.txt","cpu-detail.txt","perf-experiments.txt"};
struct xb_state {char session[25];unsigned step,present;};
static unsigned xb_flags(unsigned step){return step%3==1?1u+(step/3)%3:0;}
static int xb_next(const struct xb_state *c,char *text,size_t size)
{return snprintf(text,size,"C:\\orbis\\parallelbench32.exe\n--session\n%s\n--step\n%u\n--parallel-flags\n%u\n",c->session,c->step,xb_flags(c->step));}
static int xb_parse(char *text,struct xb_state *c,int active)
{
    unsigned seen=0;memset(c,0,sizeof(*c));
    for(char *p=text;*p;){char *end=strchr(p,'\n');if(end)*end=0;char *v=strchr(p,'=');if(!v)return 0;*v++=0;unsigned bit;
        if(!strcmp(p,"session")){bit=1;if(!pb_session_valid(v))return 0;strcpy(c->session,v);}
        else if(active&&!strcmp(p,"step")){bit=2;if(!pb_uint(v,&c->step)||c->step>=27)return 0;}
        else if(active&&!strcmp(p,"present")){bit=4;if(!pb_uint(v,&c->present)||c->present>31)return 0;}
        else return 0;
        if(seen&bit)return 0;seen|=bit;if(!end)break;p=end+1;
    }
    return seen==(active?7u:1u);
}
static int xb_owned(const struct xb_state *c,unsigned file,unsigned step,char *text,size_t size)
{
    unsigned mask=xb_flags(step);
    switch(file){
    case 0:return snprintf(text,size,"version=1\nobject_lanes=%u\ncs_wake=%u\n",!!(mask&1),!!(mask&2));
    case 1:return snprintf(text,size,"version=1\natomic_lock=1\ndefer_signals=1\npe_fast_sync=0\n");
    case 2:return snprintf(text,size,"parallelbench32.exe\n");
    case 3:return snprintf(text,size,"0\n");
    default:return snprintf(text,size,"run=parallel-%s-s%02u\ntrace=1\nlimit=off\nfg=0\nsubmit_batch=0\ncopy_coalesce=1\nstream_updates=0\nupload_onion=0\nwait_spin=0\n",c->session,step);
    }
}
static int xb_save(const struct xb_state *c)
{char text[192];int n=snprintf(text,sizeof(text),"session=%s\nstep=%u\npresent=%u\n",c->session,c->step,c->present);return pb_write(XB_ROOT "/active.txt",text,n);}
static int xb_restore(const struct xb_state *c,const char *why)
{
    int ok=1;
    char pending[1024],expected[1024];int actual_size=pb_read(PB_NEXT,pending,sizeof(pending)),expected_size=xb_next(c,expected,sizeof(expected));
    if(actual_size==expected_size&&actual_size>0&&!memcmp(pending,expected,actual_size)&&pb_remove(PB_NEXT))ok=0;
    for(unsigned i=0;i<5;i++){
        char path[320],saved_path[320],saved[4097],actual[4097],owned[512];
        snprintf(path,sizeof(path),XB_CONTROL "%s",xb_files[i]);snprintf(saved_path,sizeof(saved_path),XB_ROOT "/saved-%u.txt",i);
        int a=pb_read(path,actual,sizeof(actual)),s=pb_read(saved_path,saved,sizeof(saved));
        if(s<0){ok=0;continue;}
        int original=(c->present&(1u<<i))?(s==a&&a>=0&&!memcmp(saved,actual,a)):a==-1;
        int ours=0;for(unsigned step=0;step<27&&!ours;step++){int n=xb_owned(c,i,step,owned,sizeof(owned));ours=a==n&&n>0&&!memcmp(actual,owned,n);}
        if(original)continue;
        if(!ours){PB_NOTE("PWPARBENCH preserved_external=%s\n",xb_files[i]);continue;}
        if(c->present&(1u<<i)){if(!pb_write(path,saved,s))ok=0;}
        else if(pb_remove(path))ok=0;
    }
    if(ok){char archive[320];snprintf(archive,sizeof(archive),XB_ROOT "/%s-%s.txt",c->session,why);if(pb_rename(XB_ROOT "/active.txt",archive))ok=0;}
    PB_NOTE("PWPARBENCH session=%s status=%s restored=%d\n",c->session,why,ok);return ok;
}
static int xb_done(const struct xb_state *c)
{
    char path[320],actual[256],expected[256];snprintf(path,sizeof(path),XB_RESULTS "/%s-s%02u.complete",c->session,c->step);
    int got=pb_read(path,actual,sizeof(actual));if(got<0)return 0;
    int n=snprintf(expected,sizeof(expected),"schema=1\nsession=%s\nstep=%u\nflags=%u\ncpu_flags=3\nstatus=pass\n",c->session,c->step,xb_flags(c->step));
    return got==n&&!memcmp(actual,expected,n);
}
static int xb_campaign_boot(void)
{
    char text[4097],next[1024],path[320];struct xb_state c;int got=pb_read(XB_ROOT "/active.txt",text,sizeof(text));
    if(got==-1){
        got=pb_read(XB_ROOT "/request.txt",text,sizeof(text));if(got==-1)return 0;
        if(got<0||!xb_parse(text,&c,0)){PB_NOTE("PWPARBENCH rejected=request\n");return -1;}
        /* Never compete with a user launch or the legacy GPU campaign. */
        if(pb_read(PB_NEXT,next,sizeof(next))!=-1||pb_read(PB_STATE_ROOT "/active.txt",next,sizeof(next))!=-1||pb_read(PB_STATE_ROOT "/request.txt",next,sizeof(next))!=-1)return -1;
        snprintf(path,sizeof(path),XB_ROOT "/%s-request.txt",c.session);if(pb_read(path,next,sizeof(next))!=-1)return -1;
        for(unsigned i=0;i<5;i++){
            char control[320],saved[320];snprintf(control,sizeof(control),XB_CONTROL "%s",xb_files[i]);int n=pb_read(control,text,sizeof(text));if(n< -1)return -1;
            if(n>=0)c.present|=1u<<i;snprintf(saved,sizeof(saved),XB_ROOT "/saved-%u.txt",i);if(!pb_write(saved,text,n>=0?(size_t)n:0))return -1;
        }
        if(!xb_save(&c)||pb_rename(XB_ROOT "/request.txt",path))return -1;
    }else{
        if(got<0||!xb_parse(text,&c,1)){PB_NOTE("PWPARBENCH error=active_state\n");return -1;}
        if(!xb_done(&c)){xb_restore(&c,"aborted");return -1;}
        if(c.step==26)return xb_restore(&c,"complete")?0:-1;
        /* External edits abort instead of being overwritten. */
        for(unsigned i=0;i<5;i++){char expected[512];snprintf(path,sizeof(path),XB_CONTROL "%s",xb_files[i]);int n=xb_owned(&c,i,c.step,expected,sizeof(expected));got=pb_read(path,text,sizeof(text));if(n!=got||memcmp(text,expected,n)){xb_restore(&c,"aborted");return -1;}}
        if(pb_read(PB_NEXT,next,sizeof(next))!=-1){xb_restore(&c,"aborted");return -1;}
        c.step++;if(!xb_save(&c)){xb_restore(&c,"aborted");return -1;}
    }
    for(unsigned i=0;i<5;i++){snprintf(path,sizeof(path),XB_CONTROL "%s",xb_files[i]);int n=xb_owned(&c,i,c.step,text,sizeof(text));if(n<=0||!pb_write(path,text,n)){xb_restore(&c,"aborted");return -1;}}
    int n=xb_next(&c,next,sizeof(next));
    if(n<=0||n>=(int)sizeof(next)||!pb_write(PB_NEXT,next,n)){xb_restore(&c,"aborted");return -1;}
    PB_NOTE("PWPARBENCH session=%s step=%u/27 flags=%u cpu_flags=3\n",c.session,c.step+1,xb_flags(c.step));return 1;
}
#endif
