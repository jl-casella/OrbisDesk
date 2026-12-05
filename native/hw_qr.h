/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* A small QR Code encoder (ISO/IEC 18004 model 2) for the overlay's SHARE SETTINGS screen: byte mode, error
 * correction M (L when M does not fit), versions 1..HW_QR_MAX_VERSION, the mask with the lowest penalty.
 * OrbisDesk's own code; the layout follows the standard. tests/test_overlay_share_host.py decodes its output
 * with an independent reader and checks the Reed-Solomon syndromes. */
#ifndef HW_QR_H
#define HW_QR_H
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {HW_QR_MAX_VERSION=20,HW_QR_MAX_SIZE=17+4*HW_QR_MAX_VERSION};
enum {HW_QR_ECC_L,HW_QR_ECC_M};
struct hw_qr {
    int size,version,ecc,mask;
    unsigned char dark[HW_QR_MAX_SIZE*HW_QR_MAX_SIZE];  /* row-major, 1 = dark */
    unsigned char function[HW_QR_MAX_SIZE*HW_QR_MAX_SIZE];
};

/* per version (index 0 unused): error correction codewords per block and number of blocks, for L and M */
static const signed char hw_qr_ecc_per_block[2][41]={
    {-1,7,10,15,20,26,18,20,24,30,18,20,24,26,30,22,24,28,30,28,28,28,28,30,30,26,28,30,30,30,30,30,30,30,30,30,30,30,30,30,30},
    {-1,10,16,26,18,24,16,18,22,22,26,30,22,22,24,24,28,28,26,26,26,26,28,28,28,28,28,28,28,28,28,28,28,28,28,28,28,28,28,28,28}};
static const signed char hw_qr_blocks[2][41]={
    {-1,1,1,1,1,1,2,2,2,2,4,4,4,4,4,6,6,6,6,7,8,8,9,9,10,12,12,12,13,14,15,16,17,18,19,19,20,21,22,24,25},
    {-1,1,1,1,2,2,4,4,4,5,5,5,8,9,9,10,10,11,13,14,16,17,17,18,20,21,23,25,26,28,29,31,33,35,37,38,40,43,45,47,49}};
static const int hw_qr_format_ecc[2]={1,0};  /* the two format bits: L is 01, M is 00 */

static int hw_qr_raw_modules(int version)
{
    int n=(16*version+128)*version+64;
    if(version>=2) {
        int align=version/7+2;
        n-=(25*align-10)*align-55;
        if(version>=7) n-=36;
    }
    return n;
}
static int hw_qr_data_codewords(int version,int ecc)
{
    return hw_qr_raw_modules(version)/8-hw_qr_ecc_per_block[ecc][version]*hw_qr_blocks[ecc][version];
}
/* the largest byte-mode payload a version holds at a level */
static int hw_qr_capacity(int version,int ecc)
{
    int bits=hw_qr_data_codewords(version,ecc)*8-4-(version<10?8:16);
    return bits<0?0:bits/8;
}
static unsigned hw_qr_gf_mul(unsigned x,unsigned y)
{
    unsigned z=0;
    for(int i=7;i>=0;i--) {z=(z<<1)^((z>>7)*0x11d);z^=((y>>i)&1)*x;}
    return z&0xff;
}
static void hw_qr_rs_divisor(int degree,unsigned char *out)
{
    unsigned root=1;
    memset(out,0,(size_t)degree);out[degree-1]=1;
    for(int i=0;i<degree;i++) {
        for(int j=0;j<degree;j++) {
            out[j]=(unsigned char)hw_qr_gf_mul(out[j],root);
            if(j+1<degree) out[j]^=out[j+1];
        }
        root=hw_qr_gf_mul(root,2);
    }
}
static void hw_qr_rs_remainder(const unsigned char *data,int length,const unsigned char *divisor,int degree,unsigned char *out)
{
    memset(out,0,(size_t)degree);
    for(int i=0;i<length;i++) {
        unsigned factor=data[i]^out[0];
        memmove(out,out+1,(size_t)degree-1);out[degree-1]=0;
        for(int j=0;j<degree;j++) out[j]^=(unsigned char)hw_qr_gf_mul(divisor[j],factor);
    }
}
static void hw_qr_set(struct hw_qr *qr,int x,int y,int dark,int function)
{
    qr->dark[y*qr->size+x]=(unsigned char)!!dark;
    if(function) qr->function[y*qr->size+x]=1;
}
static int hw_qr_alignment(int version,int *out)
{
    if(version==1) return 0;
    int count=version/7+2,size=17+4*version;
    int step=version==32?26:(version*4+count*2+1)/(count*2-2)*2;
    out[0]=6;
    for(int i=count-1,pos=size-7;i>=1;i--,pos-=step) out[i]=pos;
    return count;
}
static void hw_qr_format(struct hw_qr *qr,int mask)
{
    int data=hw_qr_format_ecc[qr->ecc]<<3|mask,rem=data,size=qr->size;
    for(int i=0;i<10;i++) rem=(rem<<1)^((rem>>9)*0x537);
    int bits=(data<<10|rem)^0x5412;
    for(int i=0;i<=5;i++) hw_qr_set(qr,8,i,bits>>i&1,1);
    hw_qr_set(qr,8,7,bits>>6&1,1);hw_qr_set(qr,8,8,bits>>7&1,1);hw_qr_set(qr,7,8,bits>>8&1,1);
    for(int i=9;i<15;i++) hw_qr_set(qr,14-i,8,bits>>i&1,1);
    for(int i=0;i<8;i++) hw_qr_set(qr,size-1-i,8,bits>>i&1,1);
    for(int i=8;i<15;i++) hw_qr_set(qr,8,size-15+i,bits>>i&1,1);
    hw_qr_set(qr,8,size-8,1,1);  /* the dark module */
}
static void hw_qr_function_patterns(struct hw_qr *qr)
{
    int size=qr->size,pos[7],count;
    for(int i=0;i<size;i++) {hw_qr_set(qr,6,i,i%2==0,1);hw_qr_set(qr,i,6,i%2==0,1);}
    const int finders[3][2]={{3,3},{size-4,3},{3,size-4}};
    for(int f=0;f<3;f++)
        for(int dy=-4;dy<=4;dy++) for(int dx=-4;dx<=4;dx++) {
            int x=finders[f][0]+dx,y=finders[f][1]+dy,ax=dx<0?-dx:dx,ay=dy<0?-dy:dy,dist=ax>ay?ax:ay;
            if(x>=0 && x<size && y>=0 && y<size) hw_qr_set(qr,x,y,dist!=2 && dist!=4,1);
        }
    count=hw_qr_alignment(qr->version,pos);
    for(int i=0;i<count;i++) for(int j=0;j<count;j++) {
        if((!i && !j) || (!i && j==count-1) || (i==count-1 && !j)) continue;
        for(int dy=-2;dy<=2;dy++) for(int dx=-2;dx<=2;dx++) {
            int ax=dx<0?-dx:dx,ay=dy<0?-dy:dy;
            hw_qr_set(qr,pos[i]+dx,pos[j]+dy,(ax>ay?ax:ay)!=1,1);
        }
    }
    hw_qr_format(qr,0);  /* reserved now, written for the chosen mask later */
    if(qr->version>=7) {
        int rem=qr->version;
        for(int i=0;i<12;i++) rem=(rem<<1)^((rem>>11)*0x1f25);
        long bits=(long)qr->version<<12|rem;
        for(int i=0;i<18;i++) {
            int bit=(int)(bits>>i&1),a=size-11+i%3,b=i/3;
            hw_qr_set(qr,a,b,bit,1);hw_qr_set(qr,b,a,bit,1);
        }
    }
}
static int hw_qr_mask_bit(int mask,int x,int y)
{
    switch(mask) {
    case 0: return (x+y)%2==0;
    case 1: return y%2==0;
    case 2: return x%3==0;
    case 3: return (x+y)%3==0;
    case 4: return (x/3+y/2)%2==0;
    case 5: return x*y%2+x*y%3==0;
    case 6: return (x*y%2+x*y%3)%2==0;
    default: return ((x+y)%2+x*y%3)%2==0;
    }
}
static void hw_qr_apply_mask(struct hw_qr *qr,int mask)
{
    for(int y=0;y<qr->size;y++) for(int x=0;x<qr->size;x++)
        if(!qr->function[y*qr->size+x] && hw_qr_mask_bit(mask,x,y)) qr->dark[y*qr->size+x]^=1;
}
static int hw_qr_at(const struct hw_qr *qr,int x,int y) {return qr->dark[y*qr->size+x];}
/* the standard's four penalty rules; any mask gives a valid symbol, this one only picks the most readable */
static long hw_qr_penalty(const struct hw_qr *qr)
{
    int size=qr->size;long penalty=0,dark=0;
    static const unsigned char finder[11]={1,0,1,1,1,0,1,0,0,0,0};
    for(int pass=0;pass<2;pass++)
        for(int a=0;a<size;a++) {
            int run=0,colour=-1;
            for(int b=0;b<size;b++) {
                int x=pass?a:b,y=pass?b:a,c=hw_qr_at(qr,x,y);
                if(c==colour) {if(++run==5) penalty+=3;else if(run>5) penalty++;}
                else {colour=c;run=1;}
                if(b+11<=size) {
                    int fwd=1,back=1;
                    for(int k=0;k<11;k++) {
                        int v=pass?hw_qr_at(qr,a,b+k):hw_qr_at(qr,b+k,a);
                        if(v!=finder[k]) fwd=0;
                        if(v!=finder[10-k]) back=0;
                    }
                    penalty+=40*(fwd+back);
                }
            }
        }
    for(int y=0;y+1<size;y++) for(int x=0;x+1<size;x++) {
        int c=hw_qr_at(qr,x,y);
        if(c==hw_qr_at(qr,x+1,y) && c==hw_qr_at(qr,x,y+1) && c==hw_qr_at(qr,x+1,y+1)) penalty+=3;
    }
    for(int i=0;i<size*size;i++) dark+=qr->dark[i];
    long total=(long)size*size,k=(labs(dark*20-total*10)+total-1)/total-1;
    if(k>0) penalty+=k*10;
    return penalty;
}
/* Encodes data; returns 1 on success, 0 when it does not fit in HW_QR_MAX_VERSION (or max_version) at level L. */
static int hw_qr_encode(const unsigned char *data,size_t length,int max_version,struct hw_qr *qr)
{
    enum {MAX_CODEWORDS=1200};  /* version 20's raw codewords: 1156 */
    enum {MAX_BLOCKS=16};  /* version 20 at M: 16 blocks */
    unsigned char codewords[MAX_CODEWORDS],out[MAX_CODEWORDS],divisor[30],ecc_blocks[MAX_BLOCKS][30];
    int version=0,ecc=HW_QR_ECC_M;
    if(max_version<1 || max_version>HW_QR_MAX_VERSION) max_version=HW_QR_MAX_VERSION;
    for(int level=HW_QR_ECC_M;level>=HW_QR_ECC_L && !version;level--)
        for(int v=1;v<=max_version;v++) if((size_t)hw_qr_capacity(v,level)>=length) {version=v;ecc=level;break;}
    if(!version) return 0;
    memset(qr,0,sizeof(*qr));
    qr->version=version;qr->ecc=ecc;qr->size=17+4*version;
    /* the data bits: byte mode, the count, the bytes, a terminator and the pad codewords */
    int capacity=hw_qr_data_codewords(version,ecc),bit=0;
    memset(codewords,0,sizeof(codewords));
#define HW_QR_PUT(value,count) do{for(int i_=(count)-1;i_>=0;i_--,bit++) if(((value)>>i_)&1) codewords[bit>>3]|=(unsigned char)(0x80>>(bit&7));}while(0)
    HW_QR_PUT(4,4);
    HW_QR_PUT((unsigned)length,version<10?8:16);
    for(size_t i=0;i<length;i++) HW_QR_PUT(data[i],8);
    int terminator=capacity*8-bit<4?capacity*8-bit:4;
    bit+=terminator;
    bit=(bit+7)&~7;
    for(int pad=0xec;bit<capacity*8;pad^=0xec^0x11) HW_QR_PUT(pad,8);
#undef HW_QR_PUT
    /* the blocks, their error correction, interleaved */
    int blocks=hw_qr_blocks[ecc][version],ecc_len=hw_qr_ecc_per_block[ecc][version];
    int raw=hw_qr_raw_modules(version)/8,short_blocks=blocks-raw%blocks,short_len=raw/blocks,n=0;
    hw_qr_rs_divisor(ecc_len,divisor);
    for(int b=0,at=0;b<blocks;b++) {
        int len=short_len-ecc_len+(b<short_blocks?0:1);
        hw_qr_rs_remainder(codewords+at,len,divisor,ecc_len,ecc_blocks[b]);
        at+=len;
    }
    for(int i=0;i<short_len-ecc_len+1;i++)
        for(int b=0,at=0;b<blocks;b++) {
            int len=short_len-ecc_len+(b<short_blocks?0:1);
            if(i<len) out[n++]=codewords[at+i];
            at+=len;
        }
    for(int i=0;i<ecc_len;i++)
        for(int b=0;b<blocks;b++) out[n++]=ecc_blocks[b][i];
    /* the modules: function patterns, then the codewords in the zigzag */
    hw_qr_function_patterns(qr);
    int i=0,size=qr->size;
    for(int right=size-1;right>=1;right-=2) {
        if(right==6) right=5;
        for(int vert=0;vert<size;vert++)
            for(int j=0;j<2;j++) {
                int x=right-j,up=((right+1)&2)==0,y=up?size-1-vert:vert;
                if(!qr->function[y*size+x] && i<raw*8) {
                    qr->dark[y*size+x]=(unsigned char)(out[i>>3]>>(7-(i&7))&1);
                    i++;
                }
            }
    }
    /* the mask with the lowest penalty */
    long best=-1;int best_mask=0;
    for(int mask=0;mask<8;mask++) {
        hw_qr_apply_mask(qr,mask);hw_qr_format(qr,mask);
        long p=hw_qr_penalty(qr);
        if(best<0 || p<best) {best=p;best_mask=mask;}
        hw_qr_apply_mask(qr,mask);
    }
    hw_qr_apply_mask(qr,best_mask);hw_qr_format(qr,best_mask);
    qr->mask=best_mask;
    return 1;
}
#endif
