/* SPDX-License-Identifier: MIT */
#ifndef HW_CS_EXPERIMENTS_H
#define HW_CS_EXPERIMENTS_H
/* Included after hw_perf_experiments.h. Frozen before any Wine world starts. */
#ifndef HW_CS_FILE
#define HW_CS_FILE "/data/orbisdesk/cs-experiments.txt"
#endif
struct hw_cs_config {unsigned flags,trace;};
static int hw_cs_parse(const char *data,size_t size,struct hw_cs_config *out)
{
    const char *keys[]={"version","codec_fixed","format_cache","weak_flush","trace"};
    char text[256];unsigned seen=0;struct hw_cs_config c={0,0};
    if(!size||size>=sizeof(text)||memchr(data,0,size))return 0;
    memcpy(text,data,size);text[size]=0;
    for(char *p=text;*p;){char *line=p;while(*p&&*p!='\r'&&*p!='\n')p++;if(*p)*p++=0;if(!*line)continue;
        char *v=strchr(line,'=');if(!v)return 0;*v++=0;unsigned k;
        for(k=0;k<5&&strcmp(line,keys[k]);k++);
        if(k==5||(seen&(1u<<k))||strlen(v)!=1||(*v!='0'&&*v!='1'))return 0;
        seen|=1u<<k;if(!k){if(*v!='1')return 0;}else if(k==4)c.trace=*v=='1';else if(*v=='1')c.flags|=1u<<(k-1);
    }
    if(seen!=31)return 0;*out=c;return 1;
}
static struct hw_cs_config hw_cs_load(void)
{
    struct hw_cs_config c={PW_DEFAULT_CS_FLAGS,0};char data[256];size_t used=0;int present=0,failed=0;
#ifdef __ORBIS__
    int fd=sceKernelOpen(HW_CS_FILE,0,0);
    if(fd>=0){present=1;while(used<sizeof(data)){int64_t n=(int64_t)sceKernelRead(fd,data+used,sizeof(data)-used);if(n<0||(uint64_t)n>sizeof(data)-used){failed=1;break;}if(!n)break;used+=(size_t)n;}sceKernelClose(fd);}
    else if(fd!=(int32_t)0x80020002){present=1;failed=1;}
#else
    FILE *f=fopen(HW_CS_FILE,"rb");if(f){present=1;used=fread(data,1,sizeof(data),f);failed=ferror(f);fclose(f);}else if(errno!=ENOENT){present=1;failed=1;}
#endif
    int accepted=!present||(!failed&&hw_cs_parse(data,used,&c));
    if(!accepted)c=(struct hw_cs_config){0,0};
    const char *names[]={"PW_CS_CODEC_FIXED","PW_CS_FORMAT_CACHE","PW_CS_WEAK_FLUSH","PW_CS_TRACE"};
    for(unsigned i=0;i<4;i++)hw_perf_setenv(names[i],(i==3?c.trace:!!(c.flags&(1u<<i)))?"1":"0");
    fprintf(stderr,"PWCSCONFIG version=1 present=%d accepted=%d flags=%u trace=%u\n",present,accepted,c.flags,c.trace);
    return c;
}
#endif
