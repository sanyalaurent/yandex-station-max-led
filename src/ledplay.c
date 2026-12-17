#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define DIR "/data/root/ledcmd"
#define FB "/dev/graphics/fb4"
#define SYS "/sys/class/graphics/fb4/"
enum { FRAME=1200, N=60, COUNT=3*N, MS=1000000, PERIOD=20*MS };
typedef unsigned char frame[FRAME];
static frame data[N], original;
static volatile sig_atomic_t stopped;
static void cancel(int sig) { stopped=sig; }
static int64_t now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec*1000000000LL+t.tv_nsec;
}
static void until(int64_t at) {
    struct timespec t={at/1000000000LL,at%1000000000LL};
    while(!stopped && clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&t,0)==EINTR){}
}
static int readfile(const char *path, void *b, size_t n) {
    int fd=open(path,O_RDONLY|O_CLOEXEC);
    if(fd<0) return -1;
    ssize_t r;
    do r=read(fd,b,n); while(r<0 && errno==EINTR);
    close(fd);
    return (int)r;
}
static int check(const char *path,const char *s){
    char buf[64]={0};
    if(readfile(path,buf,sizeof(buf)-1)<1) return 0;
    buf[strcspn(buf,"\n")]=0;
    return !strcmp(buf,s);
}
static int fb=-1;
static int display(const unsigned char *b,int64_t *split) {
    int fd;
    ssize_t n;
    do n=pwrite(fb,b,FRAME,0); while(n<0 && errno==EINTR);
    if(n!=FRAME) return -1;
    if(split) *split=now();
    // Equivalent to the station's ": > /dev/graphics/fb4".
    fd=open(FB,O_WRONLY|O_CLOEXEC|O_TRUNC);
    return fd<0 ? -1 : close(fd);
}
struct target { pid_t pid; const char *name; uint64_t start; };
static char status_of(struct target *p) {
    char f[72],buf[1024]={0};
    if(p->pid<=1) return 0;
    snprintf(f,sizeof(f),"/proc/%d/cmdline",p->pid);
    if(!check(f,p->name)) return 0;
    snprintf(f,sizeof(f),"/proc/%d/stat",p->pid);
    if(readfile(f,buf,sizeof(buf)-1)<1) return 0;
    char *s=strrchr(buf,')');
    if(!s || !s[1] || !s[2]) return 0;
    s+=2;
    char state=*s;
    for(int i=3;i<22;i++) {
        s=strchr(s,' ');
        if(!s) return 0;
        ++s;
    }
    uint64_t start=strtoull(s,NULL,10);
    if(!start || (p->start && p->start!=start)) return 0;
    p->start=start;
    return state;
}
static struct target sdk={0,"com.yandex.io.sdk",0};
static int resume(void) {
    if(!status_of(&sdk)) return -1;
    return kill(sdk.pid,SIGCONT);
}
static void safeguard(int fd) {
    // This small independent child also runs on EOF if the player dies.
    struct pollfd p={fd,POLLIN,0};
    int64_t limit=now()+4500LL*MS;
    int r;
    do {
        int64_t left=limit-now();
        r=poll(&p,1,left>0?(int)((left+MS-1)/MS):0);
    } while(r<0 && errno==EINTR && now()<limit);
    char c=0;
    if(r>0 && read(fd,&c,1)==1 && c=='K') _exit(0);
    if(status_of(&sdk)) {
        resume();
        dprintf(2,"ledplay emergency resume pid=%d\n",sdk.pid);
    }
    _exit(2);
}
static int cmp(const void *x,const void *y){
    int64_t a=*(const int64_t*)x,b=*(const int64_t*)y;
    return (a>b)-(a<b);
}
static void stats(const char *key,int64_t *v,int n) {
    if(n<1) return;
    qsort(v,n,sizeof(*v),cmp);
    printf(" %s_ms[p50,p95,max]=%.2f,%.2f,%.2f",key,v[n/2]/1e6,v[(95*n-1)/100]/1e6,v[n-1]/1e6);
}
int main(int argc,char **argv) {
    if(argc<2 || argc>3) return 2;
    int verify=argc==3 && !strcmp(argv[2],"--verify");
    if(argc==3 && !verify) return 2;
    sdk.pid=atoi(argv[1]);
    char state=status_of(&sdk);
    if(!state || !strchr("SRD",state)) {
        fprintf(stderr,"ledplay: SDK missing or already paused\n"); return 3;
    }
    int lock=open(DIR "/bikini/frames.bin",O_RDONLY|O_CLOEXEC);
    struct stat st;
    if(lock<0 || flock(lock,LOCK_EX|LOCK_NB) || fstat(lock,&st) ||
       st.st_size!=sizeof(data) || read(lock,data,sizeof(data))!=sizeof(data) ||
       !check(SYS "name","YNDX LED screen") || !check(SYS "stride","75") ||
       !check(SYS "virtual_size","25,16") || !check(SYS "bits_per_pixel","24")) {
        fprintf(stderr,"ledplay: busy or invalid frames/display\n"); return 4;
    }
    fb=open(FB,O_RDWR|O_CLOEXEC);
    if(fb<0 || pread(fb,original,FRAME,0)!=FRAME) { perror("ledplay snapshot"); return 5; }
    signal(SIGINT,cancel); signal(SIGTERM,cancel); signal(SIGHUP,cancel); signal(SIGPIPE,SIG_IGN);
    // Give only this short-lived player a modest scheduling preference.
    // Always retain normal time sharing, and work even if nice is denied.
    if(getpriority(PRIO_PROCESS,0)>-6) (void)setpriority(PRIO_PROCESS,0,-6);
    int priority=getpriority(PRIO_PROCESS,0);
    int ch[2];
    if(pipe(ch)) return 6;
    pid_t guard=fork();
    if(guard<0) return 6;
    if(guard==0) {close(ch[1]); close(fb); safeguard(ch[0]);}
    close(ch[0]);
    int ok=0,paused=0,dirty=0,restored=0,matched=0,held_frames=0,n=0,skips=0;
    int64_t gap[COUNT],write_ns[COUNT],sync_ns[COUNT],late[COUNT],prev=0;
    int64_t pause_at=now(),start=0,elapsed=0;
    frame checkbuf;
    if(stopped || !(state=status_of(&sdk)) || !strchr("SRD",state) || kill(sdk.pid,SIGSTOP)) goto done;
    paused=1;
    for(;;) {
        if(stopped || now()-pause_at>390LL*MS) goto done;
        state=status_of(&sdk);
        if(!state) goto done;
        if(state=='T') break;
        usleep(1000);
    }
    // Capture again after STOP. No disk writes in the hot path.
    if(pread(fb,checkbuf,FRAME,0)!=FRAME) goto done;
    memcpy(original,checkbuf,FRAME);
    start=now();
    for(int i=0;i<COUNT;i++) {
        // Preserve all frames on short stalls. Leave a minimum hold interval during recovery.
        int64_t at=start+(int64_t)i*PERIOD;
        if(prev && at<prev+10LL*MS) at=prev+10LL*MS;
        until(at);
        int64_t t=now(),split=0;
        if(stopped || t-pause_at>4100LL*MS) goto done;
        int due=(int)((t-start)/PERIOD);
        if(due>=i+4) {
            if(due>COUNT) due=COUNT;
            skips+=due-i;
            i=due;
            if(i==COUNT) break;
        }
        dirty=1;
        if(display(data[i%N],&split)) goto done;
        int64_t end=now();
        write_ns[n]=split-t; sync_ns[n]=end-split; late[n]=t-start-(int64_t)i*PERIOD;
        if(n) gap[n-1]=end-prev;
        prev=end; ++n;
        if(verify) {
            if(pread(fb,checkbuf,FRAME,0)!=FRAME) goto done;
            if(!memcmp(checkbuf,data[i%N],FRAME)) ++matched;
            until(end+10LL*MS);
            if(pread(fb,checkbuf,FRAME,0)!=FRAME) goto done;
            if(!memcmp(checkbuf,data[i%N],FRAME)) ++held_frames;
        }
    }
    int64_t finish=start+(int64_t)COUNT*PERIOD;
    until(prev+14LL*MS>finish?prev+14LL*MS:finish);
    ok=!stopped && n==COUNT && (!verify || (n==matched && n==held_frames));
done:
    if(start) elapsed=now()-start;
    if(dirty) {
        restored=display(original,NULL)==0 && pread(fb,checkbuf,FRAME,0)==FRAME && !memcmp(checkbuf,original,FRAME);
        if(!restored) ok=0;
    }
    close(fb);
    int resumed=!paused || !resume();
    int64_t held=now()-pause_at;
    if(resumed) (void)write(ch[1],"K",1);
    close(ch[1]);
    int rc=0;
    while(waitpid(guard,&rc,0)<0 && errno==EINTR) {}
    if(!resumed || rc!=0) ok=0;
    printf("ledplay %s sdk=%d frames=%d/%d skipped=%d play_ms=%.2f pause_ms=%.2f restored=%d continued=%d",ok?"OK":"ERROR",sdk.pid,n,COUNT,skips,elapsed/1e6,held/1e6,restored,resumed);
    printf(" nice=%d",priority);
    if(verify) printf(" matched=%d/%d held=%d/%d",matched,n,held_frames,n);
    stats("interval",gap,n-1); stats("late",late,n);
    stats("write",write_ns,n); stats("sync",sync_ns,n);
    putchar('\n');
    return ok?0:7;
}
