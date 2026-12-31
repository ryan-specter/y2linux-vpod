#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <assert.h>
#include "vdisk.h"

static uint32_t rd16(const uint8_t *p){return p[0]|p[1]<<8;}
static uint32_t rd32(const uint8_t *p){return rd16(p)|(uint32_t)rd16(p+2)<<16;}
static uint32_t part, spc, fat_lba, data_lba, root_cl, ncl;
static uint8_t sec[512];

static uint32_t fat_get(uint32_t c){
    vdisk_read(fat_lba + (c*4)/512, 1, sec);
    return rd32(sec + (c*4)%512) & 0x0fffffff;
}
static uint32_t clus_lba(uint32_t c){return data_lba + (c-2)*spc;}
static void read_clus(uint32_t c, uint8_t *buf){vdisk_read(clus_lba(c), spc, buf);}

static int find(uint32_t dir_cl, const char *want, uint32_t *cl_out, uint32_t *size_out, int *is_dir){
    uint32_t cb = spc*512;
    uint8_t *cl = malloc(cb);
    uint32_t c = dir_cl; int guard=0;
    uint16_t lfn[260]; int lfn_ok=0;
    while (c>=2 && c<ncl+2 && guard++<10000) {
        read_clus(c, cl);
        for (uint32_t off=0; off+32<=cb; off+=32) {
            uint8_t *e = cl+off;
            if (e[0]==0) { free(cl); return 0; }
            if (e[0]==0xe5) { lfn_ok=0; continue; }
            uint8_t attr=e[11];
            if (attr==0x0f) {
                int seq=e[0]&0x1f;
                if (e[0]&0x40) { memset(lfn,0,sizeof lfn); lfn_ok=1; }
                static const int pos[13]={1,3,5,7,9,14,16,18,20,22,24,28,30};
                if (seq>=1 && seq<=20) for(int i=0;i<13;i++) lfn[(seq-1)*13+i]=rd16(e+pos[i]);
                continue;
            }
            if (attr&0x08) { lfn_ok=0; continue; }
            if (!memcmp(e,".          ",11)||!memcmp(e,"..         ",11)) continue;
            char name[1024];
            if (lfn_ok && lfn[0]) {
                int o=0;
                for (int i=0;i<260 && lfn[i];i++) {
                    uint16_t u=lfn[i];
                    if (u<0x80) name[o++]=(char)u;
                    else if (u<0x800){name[o++]=(char)(0xc0|(u>>6));name[o++]=(char)(0x80|(u&0x3f));}
                    else {name[o++]=(char)(0xe0|(u>>12));name[o++]=(char)(0x80|((u>>6)&0x3f));name[o++]=(char)(0x80|(u&0x3f));}
                }
                name[o]=0;
            } else {
                char base[9],ext[4]; int nb=0,ne=0;
                for(int i=0;i<8;i++) if(e[i]!=' ') base[nb++]=(char)(e[i]|(e[12]&0x08 && e[i]>='A'&&e[i]<='Z'?32:0));
                base[nb]=0;
                for(int i=8;i<11;i++) if(e[i]!=' ') ext[ne++]=(char)(e[i]|(e[12]&0x10 && e[i]>='A'&&e[i]<='Z'?32:0));
                ext[ne]=0;
                snprintf(name,sizeof name,"%s%s%s",base,ne?".":"",ext);
            }
            lfn_ok=0;
            if (!strcasecmp(name,want)) {
                uint32_t st=((uint32_t)rd16(e+20)<<16)|rd16(e+26);
                uint32_t sz=rd32(e+28);
                if (cl_out) *cl_out=st;
                if (size_out) *size_out=sz;
                if (is_dir) *is_dir=(attr&0x10)!=0;
                free(cl); return 1;
            }
        }
        c = fat_get(c);
        if (c>=0x0ffffff8) break;
    }
    free(cl); return 0;
}

static int path(const char *p, uint32_t *cl, uint32_t *sz, int *isdir){
    uint32_t cur=root_cl;
    char tmp[512]; snprintf(tmp,sizeof tmp,"%s",p);
    char *save=NULL; char *part_s=strtok_r(tmp,"/",&save);
    while(part_s){
        char *next=strtok_r(NULL,"/",&save);
        uint32_t ncl2=0,nsz=0; int nd=0;
        if(!find(cur,part_s,&ncl2,&nsz,&nd)) return 0;
        if(next){ if(!nd) return 0; cur=ncl2; }
        else { if(cl)*cl=ncl2; if(sz)*sz=nsz; if(isdir)*isdir=nd; return 1; }
        part_s=next;
    }
    return 0;
}

int main(int argc,char**argv){
    setbuf(stdout, NULL); setbuf(stderr, NULL);
    assert(argc==2);
    struct vdisk_config cfg={argv[1],NULL,NULL,NULL,256ull<<20,200ull<<20,512};
    int vrc = vdisk_open(&cfg); if (vrc) { fprintf(stderr, "vdisk_open rc=%d\n", vrc); return 2; }
    vdisk_read(0,1,sec);
    part=rd32(sec + 0x1d6);
    vdisk_read(part,1,sec);
    spc=sec[13];
    uint32_t res=rd16(sec+14), nf=sec[16], fs=rd32(sec+36);
    fat_lba=part+res; data_lba=part+res+nf*fs; root_cl=rd32(sec+44);
    /* cluster count estimate */
    ncl=rd32(sec+32)/spc;
    const char *must[] = {
        "iPod_Control/iTunes/iTunesDB",
        "iPod_Control/Artwork/ArtworkDB",
        "iPod_Control/Music/F00/ONE.m4a",
        "iPod_Control/Games_RO/com.example/audio/click.wav",
        "Recordings/memo.wav",
        "Notes/readme.txt",
        "Reprise/Games/game/ship.wav",
    };
    for (unsigned i=0;i<sizeof must/sizeof must[0];i++){
        uint32_t cl=0,sz=0; int d=0;
        if(!path(must[i],&cl,&sz,&d)) { fprintf(stderr,"MISSING %s\n",must[i]); return 1; }
        printf("OK %s (%u bytes)\n",must[i],sz);
    }
    /* ArtworkDB content equals the native one copied into the store */
    uint32_t cl=0,sz=0; int d=0;
    if (!path("iPod_Control/Artwork/ArtworkDB",&cl,&sz,&d)) { fprintf(stderr,"no ArtworkDB\n"); return 3; }
    uint8_t buf[512]; vdisk_read(clus_lba(cl),1,buf);
    if (memcmp(buf,"mhfd",4)) { fprintf(stderr,"bad ArtworkDB\n"); return 4; }
    printf("closing\n");
    vdisk_close();
    printf("closed\n");
    printf("VDISK NATIVE PASS\n");
    return 0;
}
