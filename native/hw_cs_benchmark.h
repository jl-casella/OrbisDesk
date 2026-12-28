/* SPDX-License-Identifier: MIT */
#ifndef HW_CS_BENCHMARK_H
#define HW_CS_BENCHMARK_H
/* Uses the existing checked I/O helpers. Each stage is a fresh Wine/title boot.
 * Never changes flags inside a live Wine world. No request means no action. */
#ifndef CB_ROOT
#define CB_ROOT "/data/orbisdesk/cs-benchmark"
#define CB_RESULTS "/data/wine-prefix/drive_c/orbis/cs-benchmark"
#define CB_CONTROL "/data/orbisdesk/"
#endif
static const char *const cb_files[]={"parallel-experiments.txt","cpu-sync-experiments.txt","cpu-profile.txt","cpu-detail.txt","perf-experiments.txt","cs-experiments.txt"};
struct cb_state {char session[25];unsigned step,present,repeats;};
static unsigned cb_count(const struct cb_state *c){return 48*c->repeats;}
static unsigned cb_flags(unsigned step){unsigned group=(step/3)%16;return step%3==1&&group<15?group+1:0;}
static unsigned cb_trace(unsigned step){return (step/3)%16==15?step%3==1:1;}
static int cb_next(const struct cb_state *c,char *text,size_t size)
{return snprintf(text,size,"C:\\orbis\\csbench32.exe\n--session\n%s\n--step\n%u\n--cs-flags\n%u\n--cs-trace\n%u\n",c->session,c->step,cb_flags(c->step),cb_trace(c->step));}
static int cb_parse(char *text,struct cb_state *c,int active)
{
    unsigned seen=0;memset(c,0,sizeof(*c));
    for(char *p=text;*p;){char *end=strchr(p,'\n');if(end)*end=0;char *v=strchr(p,'=');if(!v)return 0;*v++=0;unsigned bit;
        if(!strcmp(p,"session")){bit=1;if(!pb_session_valid(v))return 0;strcpy(c->session,v);}
        else if(!strcmp(p,"repeats")){bit=8;if(!pb_uint(v,&c->repeats)||c->repeats<1||c->repeats>3)return 0;}
        else if(active&&!strcmp(p,"step")){bit=2;if(!pb_uint(v,&c->step)||c->step>=144)return 0;}
        else if(active&&!strcmp(p,"present")){bit=4;if(!pb_uint(v,&c->present)||c->present>63)return 0;}
        else return 0;
        if(seen&bit)return 0;seen|=bit;if(!end)break;p=end+1;
    }
    return seen==(active?15u:9u)&&(!active||c->step<cb_count(c));
}
static int cb_owned(const struct cb_state *c,unsigned file,unsigned step,char *text,size_t size)
{
    unsigned mask=cb_flags(step);
    switch(file){
    case 0:return snprintf(text,size,"version=1\nobject_lanes=1\ncs_wake=1\n");
    case 1:return snprintf(text,size,"version=1\natomic_lock=1\ndefer_signals=1\npe_fast_sync=%u\n",!!(mask&1));
    case 2:return snprintf(text,size,"csbench32.exe\n");
    case 3:return snprintf(text,size,"0\n");
    case 4:return snprintf(text,size,"run=cs-%s-s%02u\ntrace=1\nlimit=off\nfg=0\nsubmit_batch=1\ncopy_coalesce=1\nstream_updates=1\nupload_onion=1\nwait_spin=1\n",c->session,step);
    default:return snprintf(text,size,"version=1\ncodec_fixed=%u\nformat_cache=%u\nweak_flush=%u\ntrace=%u\n",!!(mask&2),!!(mask&4),!!(mask&8),cb_trace(step));
    }
}
static int cb_save(const struct cb_state *c)
{char text[192];int n=snprintf(text,sizeof(text),"session=%s\nstep=%u\npresent=%u\nrepeats=%u\n",c->session,c->step,c->present,c->repeats);return pb_write(CB_ROOT "/active.txt",text,n);}
static int cb_restore(const struct cb_state *c,const char *why)
{
    int ok=1;
    char pending[1024],expected[1024];int actual_size=pb_read(PB_NEXT,pending,sizeof(pending)),expected_size=cb_next(c,expected,sizeof(expected));
    if(actual_size==expected_size&&actual_size>0&&!memcmp(pending,expected,actual_size)&&pb_remove(PB_NEXT))ok=0;
    for(unsigned i=0;i<6;i++){
        char path[320],saved_path[320],saved[4097],actual[4097],owned[512];
        snprintf(path,sizeof(path),CB_CONTROL "%s",cb_files[i]);snprintf(saved_path,sizeof(saved_path),CB_ROOT "/saved-%u.txt",i);
        int a=pb_read(path,actual,sizeof(actual)),s=pb_read(saved_path,saved,sizeof(saved));
        if(s<0){ok=0;continue;}
        int original=(c->present&(1u<<i))?(s==a&&a>=0&&!memcmp(saved,actual,a)):a==-1;
        int ours=0;for(unsigned step=0;step<cb_count(c)&&!ours;step++){int n=cb_owned(c,i,step,owned,sizeof(owned));ours=a==n&&n>0&&!memcmp(actual,owned,n);}
        if(original)continue;
        if(!ours){PB_NOTE("PWCSBENCH preserved_external=%s\n",cb_files[i]);continue;}
        if(c->present&(1u<<i)){if(!pb_write(path,saved,s))ok=0;}
        else if(pb_remove(path))ok=0;
    }
    if(ok){char archive[320];snprintf(archive,sizeof(archive),CB_ROOT "/%s-%s.txt",c->session,why);if(pb_rename(CB_ROOT "/active.txt",archive))ok=0;}
    PB_NOTE("PWCSBENCH session=%s status=%s restored=%d\n",c->session,why,ok);return ok;
}
static int cb_done(const struct cb_state *c)
{
    char path[320],actual[256],expected[256];snprintf(path,sizeof(path),CB_RESULTS "/%s-s%02u.complete",c->session,c->step);
    int got=pb_read(path,actual,sizeof(actual));if(got<0)return 0;
    int n=snprintf(expected,sizeof(expected),"schema=1\nsession=%s\nstep=%u\nflags=%u\ncpu_flags=%u\ntrace=%u\nstatus=pass\n",c->session,c->step,cb_flags(c->step),cb_flags(c->step)&1?7:3,cb_trace(c->step));
    return got==n&&!memcmp(actual,expected,n);
}
static int cb_campaign_boot(void)
{
    char text[4097],next[1024],path[320];struct cb_state c;int got=pb_read(CB_ROOT "/active.txt",text,sizeof(text));
    if(got==-1){
        got=pb_read(CB_ROOT "/request.txt",text,sizeof(text));if(got==-1)return 0;
        if(got<0||!cb_parse(text,&c,0)){PB_NOTE("PWCSBENCH rejected=request\n");return -1;}
        /* Never compete with a user launch or the legacy GPU campaign. */
        if(pb_read(XB_ROOT "/active.txt",next,sizeof(next))!=-1||pb_read(XB_ROOT "/request.txt",next,sizeof(next))!=-1||pb_read(PB_NEXT,next,sizeof(next))!=-1||pb_read(PB_STATE_ROOT "/active.txt",next,sizeof(next))!=-1||pb_read(PB_STATE_ROOT "/request.txt",next,sizeof(next))!=-1)return -1;
        snprintf(path,sizeof(path),CB_ROOT "/%s-request.txt",c.session);if(pb_read(path,next,sizeof(next))!=-1)return -1;
        for(unsigned i=0;i<6;i++){
            char control[320],saved[320];snprintf(control,sizeof(control),CB_CONTROL "%s",cb_files[i]);int n=pb_read(control,text,sizeof(text));if(n< -1)return -1;
            if(n>=0)c.present|=1u<<i;snprintf(saved,sizeof(saved),CB_ROOT "/saved-%u.txt",i);if(!pb_write(saved,text,n>=0?(size_t)n:0))return -1;
        }
        if(!cb_save(&c)||pb_rename(CB_ROOT "/request.txt",path))return -1;
    }else{
        if(got<0||!cb_parse(text,&c,1)){PB_NOTE("PWCSBENCH error=active_state\n");return -1;}
        if(!cb_done(&c)){cb_restore(&c,"aborted");return -1;}
        if(c.step+1==cb_count(&c))return cb_restore(&c,"complete")?0:-1;
        /* External edits abort instead of being overwritten. */
        for(unsigned i=0;i<6;i++){char expected[512];snprintf(path,sizeof(path),CB_CONTROL "%s",cb_files[i]);int n=cb_owned(&c,i,c.step,expected,sizeof(expected));got=pb_read(path,text,sizeof(text));if(n!=got||memcmp(text,expected,n)){cb_restore(&c,"aborted");return -1;}}
        if(pb_read(PB_NEXT,next,sizeof(next))!=-1){cb_restore(&c,"aborted");return -1;}
        c.step++;if(!cb_save(&c)){cb_restore(&c,"aborted");return -1;}
    }
    for(unsigned i=0;i<6;i++){snprintf(path,sizeof(path),CB_CONTROL "%s",cb_files[i]);int n=cb_owned(&c,i,c.step,text,sizeof(text));if(n<=0||!pb_write(path,text,n)){cb_restore(&c,"aborted");return -1;}}
    int n=cb_next(&c,next,sizeof(next));
    if(n<=0||n>=(int)sizeof(next)||!pb_write(PB_NEXT,next,n)){cb_restore(&c,"aborted");return -1;}
    PB_NOTE("PWCSBENCH session=%s step=%u/%u flags=%u cpu_flags=%u trace=%u\n",c.session,c.step+1,cb_count(&c),cb_flags(c.step),cb_flags(c.step)&1?7:3,cb_trace(c.step));return 1;
}
#endif
