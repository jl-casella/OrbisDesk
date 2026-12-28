/* SPDX-License-Identifier: MIT */
#ifndef ORBIS_PERFBENCH_STATS_H
#define ORBIS_PERFBENCH_STATS_H
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
struct pb_sample { double cpu_ms, gpu_ms, upload_ms; };
struct pb_stats { double mean, p50, p95, p99, max; size_t over_34, over_50, over_100, over_250; };
static int pb_double_compare(const void *a,const void *b)
{ double x=*(const double *)a,y=*(const double *)b;return (x>y)-(x<y); }
/* Nearest rank, including the maximum for tiny samples. Input is sorted. */
static double pb_percentile(const double *values,size_t count,unsigned percent)
{ size_t rank=(count/100)*percent+((count%100)*percent+99)/100;return count?values[(rank?rank:1)-1]:0; }
static struct pb_stats pb_statistics(double *values,size_t count)
{
    struct pb_stats out={0};
    for(size_t i=0;i<count;i++) {
        double v=values[i];out.mean+=v;out.over_34+=v>=34;out.over_50+=v>=50;
        out.over_100+=v>=100;out.over_250+=v>=250;
    }
    if(count) {out.mean/=count;qsort(values,count,sizeof(*values),pb_double_compare);
        out.p50=pb_percentile(values,count,50);out.p95=pb_percentile(values,count,95);
        out.p99=pb_percentile(values,count,99);out.max=values[count-1];}
    return out;
}
#endif
