// SPDX-FileCopyrightText: Copyright 2026 Mark Hall
#define _GNU_SOURCE
#include "runtime.h"
#include <stdlib.h>

/* The settings menu of the GPU library restarts through probe.c, which tests do not link. */
void runtime_restart(void) { abort(); }
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <pthread.h>
#include <stdatomic.h>
#include <time.h>
#include <sys/mman.h>
#include <unistd.h>
#include <errno.h>
#include <dirent.h>

#ifdef __APPLE__
/* macOS has no pthread barriers: a minimal one (generation counter) for these tests. */
#define PTHREAD_BARRIER_SERIAL_THREAD (-1)
typedef struct { pthread_mutex_t m; pthread_cond_t c; unsigned count, waiting, generation; } pthread_barrier_t;
static int pthread_barrier_init(pthread_barrier_t *b, const void *attr, unsigned count) {
    (void)attr; b->count=count; b->waiting=0; b->generation=0;
    pthread_mutex_init(&b->m,NULL); return pthread_cond_init(&b->c,NULL);
}
static int pthread_barrier_destroy(pthread_barrier_t *b) {
    pthread_mutex_destroy(&b->m); return pthread_cond_destroy(&b->c);
}
static int pthread_barrier_wait(pthread_barrier_t *b) {
    pthread_mutex_lock(&b->m);
    unsigned generation=b->generation;
    if (++b->waiting==b->count) {
        b->waiting=0; b->generation++; pthread_cond_broadcast(&b->c);
        pthread_mutex_unlock(&b->m); return PTHREAD_BARRIER_SERIAL_THREAD;
    }
    while (generation==b->generation) pthread_cond_wait(&b->c,&b->m);
    pthread_mutex_unlock(&b->m); return 0;
}
#endif

typedef int (ABI *Register)(GuestCallback);
typedef int (ABI *RegisterCxa)(void (ABI *)(void *), void *, void *);
typedef int (ABI *Acquire)(uint64_t *);
typedef void (ABI *Guard)(uint64_t *);
typedef int32_t (ABI *AttrInit)(void **);
typedef int32_t (ABI *AttrType)(void **, int);
typedef int32_t (ABI *MutexInit)(void **, void **, const char *);
typedef int32_t (ABI *HandleOp)(void **);
typedef int32_t (ABI *Allocate)(int64_t, int64_t, uint64_t, uint64_t, int, int64_t *);
typedef int32_t (ABI *Map)(void **, uint64_t, int, int, int64_t, uint64_t);
typedef int32_t (ABI *Unmap)(void *, uint64_t);
typedef int32_t (ABI *Release)(uint64_t, uint64_t);
#define GET(type, name) ((type)runtime_resolve(name, 0))
typedef void *(ABI *TlsAddress)(const uint64_t *);
typedef void *(ABI *ThreadSelf)(void);
typedef int32_t (ABI *ThreadGetAttr)(void *,void **);
typedef int32_t (ABI *ThreadAffinity)(void **,uint64_t *);
static void *main_identity;
static void *tls_worker(void *unused) {
    (void)unused;
    const uint64_t index[]={2,0};
    unsigned char *p=GET(TlsAddress,"vNe1w4diLCs#p#J")(index);
    assert(p[0]==42 && p[1]==17 && p[31]==0);
    p[0]=99;
    assert(GET(ThreadSelf,"aI+OeCz8xrQ#p#J")()!=main_identity);
    return NULL;
}
static void libc_support(void) {
    static const unsigned char initial[]={42,17};
    runtime_set_libc_tls(initial,sizeof(initial),32);
    const uint64_t index[]={2,0}, last[]={2,31};
    TlsAddress tls=GET(TlsAddress,"vNe1w4diLCs#p#J");
    unsigned char *p=tls(index);
    assert(p[0]==42 && p[1]==17 && p[2]==0 && p[31]==0);
    assert(tls(last)==p+31 && tls(index)==p);
    p[0]=23;
    main_identity=GET(ThreadSelf,"aI+OeCz8xrQ#p#J")();
    pthread_t worker;
    assert(pthread_create(&worker,NULL,tls_worker,NULL)==0);
    assert(pthread_join(worker,NULL)==0);
    assert(p[0]==23 && initial[0]==42);
    void *attr=NULL;
    AttrInit init=GET(AttrInit,"nsYoNRywwNg#p#J");
    ThreadGetAttr get=GET(ThreadGetAttr,"x1X76arYMxU#p#J");
    ThreadAffinity affinity=GET(ThreadAffinity,"8+s5BzZjxSg#p#J");
    HandleOp destroy=GET(HandleOp,"62KCwEMmzcM#p#J");
    uint64_t mask=0;
    assert((uint32_t)init(NULL)==0x80020016);
    assert(init(&attr)==0 && get(main_identity,&attr)==0);
    assert(affinity(&attr,&mask)==0 && mask==0x7f);
    assert((uint32_t)get(&mask,&attr)==0x80020003);
    assert((uint32_t)affinity(&attr,NULL)==0x80020016);
    assert(destroy(&attr)==0 && !attr);
    assert((uint32_t)affinity(&attr,&mask)==0x80020016);
    uint64_t param[8]={64};
    runtime_set_procparam(param);
    assert(GET(ThreadSelf,"959qrazPIrg#p#J")()==param);
    typedef void (ABI *SetHeap)(void **);
    void *heap[10]={0};
    GET(SetHeap,"p5EcQeEeJAE#p#J")(heap);
    assert(runtime_application_heap_api()==heap);
    GET(SetHeap,"p5EcQeEeJAE#p#J")(NULL);
    assert(runtime_application_heap_api()==NULL);
    runtime_set_procparam(NULL);
}
static int order[512], count;
static Register register_plain;
static ABI void first(void) { order[count++]=1; }
static ABI void second(void) { order[count++]=2; }
static ABI void with_arg(void *p) { order[count++]=(int)(uintptr_t)p; }
static ABI void add_handler(void) { order[count++]=4; assert(register_plain(first)==0); }

static void exit_handlers(void) {
    register_plain=GET(Register,"8G2LB+A3rzg#q#q");
    RegisterCxa cxa=GET(RegisterCxa,"tsvEmnenz48#q#q");
    assert(register_plain && cxa);
    assert(register_plain(first)==0);
    assert(cxa(with_arg,(void *)3,(void *)11)==0);
    assert(register_plain(second)==0);
    runtime_finalize((void *)11);
    assert(count==1 && order[0]==3);
    runtime_finalize((void *)11); assert(count==1);
    runtime_finalize(NULL);
    assert(count==3 && order[1]==2 && order[2]==1);
    runtime_finalize(NULL); assert(count==3);
    assert(register_plain(add_handler)==0);
    runtime_finalize(NULL);
    assert(count==5 && order[3]==4 && order[4]==1);
    /* Exercise reallocating the registry and strict LIFO ordering. */
    count=0;
    for (uintptr_t i=0; i<200; ++i) assert(cxa(with_arg,(void *)i,(void *)12)==0);
    runtime_finalize((void *)12);
    assert(count==200);
    for (int i=0; i<200; ++i) assert(order[i]==199-i);
}
static void guards(void) {
    uint64_t state=0;
    Acquire acquire=GET(Acquire,"3GPpjQdAMTw#q#q");
    Guard release=GET(Guard,"9rAeANT2tyE#q#q"), abort_guard=GET(Guard,"2emaaluWzUw#q#q");
    assert(acquire(&state)==1 && state==(UINT64_C(1)<<32));
    abort_guard(&state); assert(state==0);
    assert(acquire(&state)==1);
    release(&state); assert(state==1);
    assert(acquire(&state)==0);
}
static void mutexes(void) {
    AttrInit attr_init=GET(AttrInit,"F8bUHwAG284#p#J");
    AttrType type=GET(AttrType,"iMp8QpE+XO4#p#J");
    HandleOp attr_destroy=GET(HandleOp,"smWEktiyyG0#p#J");
    MutexInit init=GET(MutexInit,"cmo1RIYva9o#p#J");
    HandleOp lock=GET(HandleOp,"9UK1vLZQft4#p#J"), unlock=GET(HandleOp,"tn3VlD0hG60#p#J");
    HandleOp trylock=GET(HandleOp,"upoVrzMHFeE#p#J"), destroy=GET(HandleOp,"2Of0f+3mhhE#p#J");
    void *attr=NULL, *mutex=NULL;
    assert((uint32_t)attr_init(NULL)==0x80020016);
    assert(attr_init(&attr)==0);
    assert((uint32_t)type(&attr,99)==0x80020016);
    assert(type(&attr,2)==0 && init(&mutex,&attr,"recursive-test")==0);
    assert(attr_destroy(&attr)==0 && attr==NULL);
    assert(lock(&mutex)==0 && trylock(&mutex)==0);
    assert((uint32_t)destroy(&mutex)==0x80020010);
    assert(unlock(&mutex)==0 && unlock(&mutex)==0 && destroy(&mutex)==0);
    assert((uint32_t)lock(&mutex)==0x80020016);
    mutex=NULL;
    assert(lock(&mutex)==0); /* static initialization */
    assert((uint32_t)lock(&mutex)==0x8002000b);
    assert((uint32_t)trylock(&mutex)==0x80020010);
    assert(unlock(&mutex)==0 && destroy(&mutex)==0);
}
static void posix_mutexes(void) {
    AttrInit init=GET(AttrInit,"dQHWEsJtoE4#I#J");
    AttrType type=GET(AttrType,"mDmgMOGVUqg#I#J");
    HandleOp destroy_attr=GET(HandleOp,"HF7lK46xzjY#I#J");
    typedef int32_t (ABI *PosixInit)(void **,void **);
    PosixInit mutex_init=GET(PosixInit,"ttHNfU+qDBU#I#J");
    HandleOp lock=GET(HandleOp,"7H0iTOciTLo#I#J");
    HandleOp unlock=GET(HandleOp,"2Z+PpY6CaJg#I#J");
    HandleOp trylock=GET(HandleOp,"K-jXhbt2gn4#I#J");
    HandleOp destroy=GET(HandleOp,"ltCfaGr2JGE#I#J");
    void *a=NULL,*m=NULL;
    assert(init(NULL)==22 && init(&a)==0);
    assert(type(&a,99)==22 && type(&a,2)==0);
    assert(mutex_init(&m,&a)==0 && destroy_attr(&a)==0);
    assert(lock(&m)==0 && trylock(&m)==0 && destroy(&m)==16);
    assert(unlock(&m)==0 && unlock(&m)==0 && destroy(&m)==0);
    m=NULL;
    assert(lock(&m)==0 && lock(&m)==11 && trylock(&m)==16);
    assert(unlock(&m)==0 && destroy(&m)==0);
    assert(!runtime_resolve("dQHWEsJtoE4#q#q",0));
}
static void wall_time(void) {
    typedef int (ABI *GetTime)(int64_t *,int32_t *);
    GetTime get=GET(GetTime,"n88vx3C5nW8#I#J");
    struct { int64_t value[2]; uint64_t canary; } t={{0,0},0xabcdef};
    struct { int32_t value[2]; uint32_t canary; } z={{0,0},0x123456};
    time_t before=time(NULL);
    assert(get(t.value,z.value)==0);
    time_t after=time(NULL);
    assert(t.value[0]>=before && t.value[0]<=after);
    assert(t.value[1]>=0 && t.value[1]<1000000);
    assert(t.canary==0xabcdef && z.canary==0x123456);
    assert(get(NULL,NULL)==0 && get(NULL,z.value)==0);
    assert(!runtime_resolve("n88vx3C5nW8#q#q",0));
}
static void direct_memory(void) {
    Allocate alloc=GET(Allocate,"rTXw65xmLIA#p#J");
    Map map=GET(Map,"L-Q3LEjIbgA#p#J");
    Unmap unmap=GET(Unmap,"cQke9UuBQOk#p#J");
    Release release=GET(Release,"MBuItvba6z8#p#J");
    int64_t a=-1,b=-1,c=-1;
    const uint64_t pool=536870912, length=16384;
    assert((uint32_t)alloc(0,pool,1,0,0,&a)==0x80020016 && a==-1);
    assert((uint32_t)alloc(0,8192,length,0,0,&a)==0x80020023);
    assert(alloc(0,pool,length,2097152,0,&a)==0 && a==0);
    assert(alloc(0,pool,length,2097152,0,&b)==0 && b==2097152);
    assert(alloc(0,pool,length,16384,0,&c)==0 && c==16384);
    void *x=NULL,*y=NULL,*invalid=NULL;
    assert((uint32_t)map(&invalid,length*2,3,0,b,0)==0x80020016);
    assert(map(&x,length,3,0,a,2097152)==0 && !((uintptr_t)x%2097152));
    assert(map(&y,length,3,0,a,0)==0);
    assert(*(uint64_t *)x==0);
    *(uint64_t *)x=UINT64_C(0xabcdef0123456789);
    assert(*(uint64_t *)y==UINT64_C(0xabcdef0123456789)); /* real shared backing */
    assert((uint32_t)unmap((char *)x+4096,length)==0x80020016); /* unaligned */
    assert(unmap(x,length)==0 && unmap(y,length)==0);
    assert(release(a,length)==0 && release(b,length)==0 && release(c,length)==0);
    assert(alloc(0,pool,length,0,0,&a)==0 && a==0);
    x=NULL; assert(map(&x,length,3,0,a,0)==0);
    assert(*(uint64_t *)x==0); /* released allocation does not leak previous data */
    assert(release(a,length)==0); /* release also unmaps owned mapping */
}
/* Results reach the game's structs after the region lock is released: values must be unchanged. */
static void memory_results(void) {
    typedef struct { uintptr_t start, end; uint64_t offset; int32_t protection, memory_type; uint32_t flags; char name[32]; } QueryInfo;
    typedef int32_t (ABI *Query)(const void *, int, QueryInfo *, uint64_t);
    typedef int32_t (ABI *TypeOf)(uint64_t, int *, void **, void **);
    typedef int32_t (ABI *ProtectionOf)(void *, void **, void **, uint32_t *);
    typedef int32_t (ABI *Flexible)(void **, uint64_t, int, int);
    typedef int32_t (ABI *Reserve)(void **, uint64_t, int, uint64_t);
    Allocate alloc=GET(Allocate,"rTXw65xmLIA#p#J");
    Map map=GET(Map,"L-Q3LEjIbgA#p#J");
    Unmap unmap=GET(Unmap,"cQke9UuBQOk#p#J");
    Release release=GET(Release,"MBuItvba6z8#p#J");
    Query query=GET(Query,"rVjRvHJ0X6c#p#J");
    TypeOf type_of=GET(TypeOf,"BC+OG5m9+bw#p#J");
    ProtectionOf protection_of=GET(ProtectionOf,"WFcfL2lzido#p#J");
    Flexible flexible=GET(Flexible,"IWIBBdTHit4#p#J");
    Reserve reserve=GET(Reserve,"7oxv3PPCumo#p#J");
    const uint64_t length=16384;
    int64_t a=-1;
    assert(alloc(0,536870912,length,0,3,&a)==0);
    assert(a>=0 && !(a%16384) && (uint64_t)a+length<=GET(uint64_t (ABI *)(void),"pO96TwzOm5E#p#J")());
    void *x=NULL;
    assert(map(&x,length,3,0,a,0)==0 && x);
    QueryInfo info; memset(&info,0xee,sizeof(info));
    assert(query(x,0,&info,sizeof(info))==0);
    assert(info.start==(uintptr_t)x && info.end==(uintptr_t)x+length && info.offset==(uint64_t)a);
    assert(info.protection==3 && info.memory_type==3 && (info.flags&18)==18 && !strcmp(info.name,"direct"));
    memset(&info,0xee,sizeof(info));
    assert((uint32_t)query((char *)x+length*64,0,&info,sizeof(info))==0x8002000d && info.start==0xeeeeeeeeeeeeeeee); /* untouched */
    assert((uint32_t)query(x,0,&info,sizeof(info)-1)==0x80020016);
    int type=-1; void *start=NULL,*end=NULL;
    assert(type_of((uint64_t)a+4096,&type,&start,&end)==0);
    assert(type==3 && start==(void *)(uintptr_t)a && end==(void *)(uintptr_t)(a+length));
    assert(type_of((uint64_t)a+4096,NULL,NULL,NULL)==0);
    assert((uint32_t)type_of((uint64_t)a+length*4,&type,&start,&end)==0x8002000d);
    uint32_t prot=0xff; start=end=NULL;
    assert(protection_of((char *)x+4096,&start,&end,&prot)==0);
    assert(prot==3 && start==x && end==(void *)((char *)x+length));
    void *f=NULL;
    assert(flexible(&f,length,3,0)==0 && f);
    memset(&info,0xee,sizeof(info));
    assert(query(f,0,&info,sizeof(info))==0 && info.start==(uintptr_t)f && (info.flags&1) && !strcmp(info.name,"flexible"));
    void *r=NULL;
    assert(reserve(&r,length,0,0)==0 && r);
    memset(&info,0xee,sizeof(info));
    assert(query(r,0,&info,sizeof(info))==0 && info.start==(uintptr_t)r && !strcmp(info.name,"reserved"));
    assert((uint32_t)flexible(NULL,length,3,0)==0x80020016 && (uint32_t)map(NULL,length,3,0,a,0)==0x80020016);
    assert(unmap(r,length)==0 && unmap(f,length)==0 && unmap(x,length)==0 && release(a,length)==0);
}
/* sceKernelBatchMap (NID 2SKEx6bSq-4#p#J) forwards to batch_map2 with MAP_FIXED; the placing path
 * (start=NULL, no MAP_FIXED) is reached through the BB_TEST_HOOKS-only name "test:BatchMap2". */
typedef struct { void *start; uint64_t offset, length; int8_t prot, type; int16_t reserved; int32_t operation; } TestBatch;
typedef int32_t (ABI *Batch2)(TestBatch *, int, int *, int);
typedef int32_t (ABI *Batch)(TestBatch *, int, int *);
static void batch_map(void) {
    Batch2 batch2=GET(Batch2,"test:BatchMap2");
    Batch fixed=GET(Batch,"2SKEx6bSq-4#p#J");
    Allocate alloc=GET(Allocate,"rTXw65xmLIA#p#J");
    Release release=GET(Release,"MBuItvba6z8#p#J");
    typedef struct { uintptr_t start, end; uint64_t offset; int32_t protection, memory_type; uint32_t flags; char name[32]; } QueryInfo;
    typedef int32_t (ABI *Query)(const void *, int, QueryInfo *, uint64_t);
    typedef int32_t (ABI *Flexible)(void **, uint64_t, int, int);
    Query query=GET(Query,"rVjRvHJ0X6c#p#J");
    Flexible flexible=GET(Flexible,"IWIBBdTHit4#p#J");
    assert(batch2 && fixed && sizeof(TestBatch)==32);
    const uint64_t length=16384; const uint32_t invalid=0x80020016;
    int64_t a=-1;
    assert(alloc(0,536870912,length,0,3,&a)==0);
    /* (a) direct (op 0) + flexible (op 3), start=NULL, no MAP_FIXED: placed address is written back */
    TestBatch e[4]; memset(e,0,sizeof(e));
    e[0]=(TestBatch){NULL,(uint64_t)a,length,3,3,0,0};
    e[1]=(TestBatch){NULL,0,length,3,0,0,3};
    int processed=-1;
    assert(batch2(e,2,&processed,0)==0 && processed==2);
    assert(e[0].start && e[1].start && e[0].start!=e[1].start);
    *(uint64_t *)e[0].start=UINT64_C(0x1122334455667788);
    *(uint64_t *)e[1].start=UINT64_C(0x99aabbccddeeff00);
    QueryInfo info;
    assert(query(e[0].start,0,&info,sizeof(info))==0 && info.start==(uintptr_t)e[0].start && !strcmp(info.name,"direct"));
    assert(query(e[1].start,0,&info,sizeof(info))==0 && info.start==(uintptr_t)e[1].start && !strcmp(info.name,"flexible"));
    /* (b) unmap (op 1) works and its entry is not rewritten: the array sits on the page it unmaps,
     * so a write back (as the PC does for every completed entry) would fault. */
    void *page=NULL; assert(flexible(&page,length,3,0)==0 && page);
    TestBatch *self=page;
    *self=(TestBatch){page,0,length,0,0,0,1};
    processed=-1;
    assert(batch2(self,1,&processed,0)==0 && processed==1);
    assert((uint32_t)query(page,0,&info,sizeof(info))==0x8002000d);
    /* ordinary array: op 1 on both mappings, entries compared whole before and after */
    e[2]=e[0]; e[2].operation=1; e[2].prot=0x55; e[2].offset=0x1234; e[2].reserved=0x6a6a;
    e[3]=e[1]; e[3].operation=1; e[3].length=length; e[3].type=0x33;
    TestBatch before[2]; memcpy(before,e+2,sizeof(before));
    processed=-1;
    assert(batch2(e+2,2,&processed,0)==0 && processed==2);
    assert(!memcmp(before,e+2,sizeof(before)));
    assert((uint32_t)query(e[0].start,0,&info,sizeof(info))==0x8002000d);
    assert((uint32_t)query(e[1].start,0,&info,sizeof(info))==0x8002000d);
    /* (c) an invalid op stops the batch; later entries are untouched */
    TestBatch c[4];
    c[0]=(TestBatch){NULL,0,length,3,0,0,3};
    c[1]=(TestBatch){NULL,(uint64_t)a,length,3,3,0,0};
    c[2]=(TestBatch){(void *)0x1111,0x2222,0x3333,0x44,0x55,0x6666,9};
    c[3]=(TestBatch){NULL,0,length,3,0,0,3};
    TestBatch bad[2]; memcpy(bad,c+2,sizeof(bad));
    processed=-1;
    assert((uint32_t)batch2(c,4,&processed,0)==invalid && processed==2);
    assert(c[0].start && c[1].start && !memcmp(bad,c+2,sizeof(bad)));
    assert(query(c[0].start,0,&info,sizeof(info))==0 && query(c[1].start,0,&info,sizeof(info))==0);
    /* ops 2 (protect) and 4 (protect with type) complete and are not written back either */
    TestBatch p[2]={{c[0].start,0,length,1,0,0,2},{c[1].start,0,length,1,3,0,4}};
    TestBatch pb[2]; memcpy(pb,p,sizeof(pb));
    assert(batch2(p,2,&processed,0)==0 && processed==2 && !memcmp(pb,p,sizeof(pb)));
    assert(query(c[0].start,0,&info,sizeof(info))==0 && info.protection==1);
    TestBatch u[2]={{c[0].start,0,length,0,0,0,1},{c[1].start,0,length,0,0,0,1}};
    assert(batch2(u,2,&processed,0)==0 && processed==2);
    /* multi-chunk: 130 flexible maps, bad op at 100 (second chunk); fixed-address entry points keep start */
    enum { N=130, BAD=100 };
    TestBatch *many=calloc(N,sizeof(*many));
    for (int i=0;i<N;++i) many[i]=(TestBatch){NULL,0,length,3,0,0,3};
    many[BAD].operation=9;
    processed=-1;
    assert((uint32_t)batch2(many,N,&processed,0)==invalid && processed==BAD);
    for (int i=0;i<BAD;++i) assert(many[i].start);
    for (int i=BAD;i<N;++i) assert(!many[i].start);
    for (int i=0;i<BAD;++i) *(uint32_t *)many[i].start=(uint32_t)i;
    for (int i=0;i<BAD;++i) many[i].operation=1;
    processed=-1;
    assert(fixed(many,BAD,&processed)==0 && processed==BAD); /* sceKernelBatchMap: MAP_FIXED unmap */
    for (int i=0;i<BAD;++i) assert((uint32_t)query(many[i].start,0,&info,sizeof(info))==0x8002000d);
    /* MAP_FIXED through the real NID: start=NULL is rejected and nothing is written */
    TestBatch f={NULL,0,length,3,0,0,3};
    processed=-1;
    assert((uint32_t)fixed(&f,1,&processed)==invalid && processed==0 && !f.start);
    assert((uint32_t)batch2(NULL,1,&processed,0)==invalid && (uint32_t)batch2(&f,-1,&processed,0)==invalid);
    processed=-1; assert(batch2(&f,0,&processed,0)==0 && processed==0);
    free(many);
    assert(release(a,length)==0);
}
static void memory_primitives(void) {
    typedef void *(ABI *Set)(void *,int,size_t);
    typedef void *(ABI *Copy)(void *,const void *,size_t);
    typedef int (ABI *Compare)(const void *,const void *,size_t);
    char a[16],b[16];
    assert(GET(Set,"8zTFvBIAIN8#q#q")(a,0x5a,sizeof(a))==a);
    assert(GET(Copy,"Q3VBxCXhUHs#q#q")(b,a,sizeof(a))==b);
    assert(GET(Compare,"DfivPArhucg#q#q")(a,b,sizeof(a))==0);
    memcpy(a,"abcdef",7);
    GET(Copy,"+P6FRGH4LfA#q#q")(a+1,a,6);
    assert(memcmp(a,"aabcdef",7)==0);
    typedef size_t (ABI *Length)(const char *);
    Length length=GET(Length,"j4ViWNHEgww#q#q");
    assert(length("")==0 && length("abc\0def")==3 && length("\xff\x80")==2);
}

static HandleOp rw_read, rw_write, rw_tryread, rw_trywrite, rw_unlock, rw_destroy;
typedef struct { int64_t seconds, nanoseconds; } TestTime;
typedef int32_t (ABI *TimedLock)(void **, const TestTime *);
static void rw_setup(void) {
    rw_read=GET(HandleOp,"Ox9i0c7L5w0#p#J"); rw_write=GET(HandleOp,"mqdNorrB+gI#p#J");
    rw_tryread=GET(HandleOp,"XD3mDeybCnk#p#J"); rw_trywrite=GET(HandleOp,"bIHoZCTomsI#p#J");
    rw_unlock=GET(HandleOp,"+L98PIbGttk#p#J"); rw_destroy=GET(HandleOp,"BB+kb08Tl9A#p#J");
    assert(rw_read && rw_write && rw_tryread && rw_trywrite && rw_unlock && rw_destroy);
}
static void rw_lifecycle(void) {
    rw_setup();
    MutexInit init=GET(MutexInit,"6ULAa0fq4jA#p#J");
    void *lock;
    assert((uint32_t)init(NULL,NULL,NULL)==0x80020016);
    assert(init(&lock,NULL,"rw-test")==0);
    assert(rw_read(&lock)==0 && rw_read(&lock)==0);
    assert((uint32_t)rw_trywrite(&lock)==0x80020010);
    assert((uint32_t)rw_write(&lock)==0x8002000b);
    assert((uint32_t)rw_destroy(&lock)==0x80020010);
    assert(rw_unlock(&lock)==0 && rw_unlock(&lock)==0);
    assert((uint32_t)rw_unlock(&lock)==0x80020001);
    assert(rw_write(&lock)==0);
    assert((uint32_t)rw_tryread(&lock)==0x80020010);
    assert((uint32_t)rw_read(&lock)==0x8002000b);
    assert(rw_unlock(&lock)==0 && rw_destroy(&lock)==0);
    assert((uintptr_t)lock==1);
    assert((uint32_t)rw_read(&lock)==0x80020016);
    assert((uint32_t)rw_destroy(&lock)==0x80020016);
    lock=NULL;
    assert(rw_destroy(&lock)==0);
    assert(rw_read(&lock)==0 && rw_unlock(&lock)==0 && rw_destroy(&lock)==0);
    lock=(void *)(uintptr_t)0xdead;
    assert((uint32_t)rw_tryread(&lock)==0x80020016);
}
typedef struct {
    void *lock;
    pthread_barrier_t ready, release, writer_ready;
    _Atomic int value;
} RwFixture;
static void barrier(pthread_barrier_t *b) {
    int e=pthread_barrier_wait(b); assert(e==0 || e==PTHREAD_BARRIER_SERIAL_THREAD);
}
static void *reader_worker(void *context) {
    RwFixture *f=context;
    assert(rw_read(&f->lock)==0);
    barrier(&f->ready); barrier(&f->release);
    assert(atomic_load(&f->value)==0);
    assert(rw_unlock(&f->lock)==0); return NULL;
}
static void *writer_worker(void *context) {
    RwFixture *f=context;
    assert((uint32_t)rw_trywrite(&f->lock)==0x80020010);
    barrier(&f->writer_ready);
    assert(rw_write(&f->lock)==0);
    atomic_store(&f->value,1);
    assert(rw_unlock(&f->lock)==0); return NULL;
}
static void *holding_writer(void *context) {
    RwFixture *f=context;
    assert(rw_write(&f->lock)==0);
    barrier(&f->ready); barrier(&f->release);
    assert(rw_unlock(&f->lock)==0); return NULL;
}
static void fixture_init(RwFixture *f) {
    assert(pthread_barrier_init(&f->ready,NULL,2)==0);
    assert(pthread_barrier_init(&f->release,NULL,2)==0);
    assert(pthread_barrier_init(&f->writer_ready,NULL,2)==0);
}
static void fixture_destroy(RwFixture *f) {
    assert(rw_destroy(&f->lock)==0);
    assert(pthread_barrier_destroy(&f->ready)==0);
    assert(pthread_barrier_destroy(&f->release)==0);
    assert(pthread_barrier_destroy(&f->writer_ready)==0);
}
static void rw_concurrency(void) {
    rw_setup();
    RwFixture f={0}; fixture_init(&f);
    pthread_t reader,writer;
    assert(rw_read(&f.lock)==0);
    assert(pthread_create(&reader,NULL,reader_worker,&f)==0);
    barrier(&f.ready); /* two threads now hold read locks at once */
    assert(rw_unlock(&f.lock)==0);
    assert(pthread_create(&writer,NULL,writer_worker,&f)==0);
    barrier(&f.writer_ready);
    assert((uint32_t)rw_destroy(&f.lock)==0x80020010);
    assert(atomic_load(&f.value)==0);
    barrier(&f.release);
    assert(pthread_join(reader,NULL)==0 && pthread_join(writer,NULL)==0);
    assert(atomic_load(&f.value)==1);
    fixture_destroy(&f);
}
static void rw_timeouts(void) {
    rw_setup();
    TimedLock read_timed=GET(TimedLock,"iPtZRWICjrM#p#J"), write_timed=GET(TimedLock,"adh--6nIqTk#p#J");
    RwFixture f={0}; fixture_init(&f);
    pthread_t writer; assert(pthread_create(&writer,NULL,holding_writer,&f)==0);
    barrier(&f.ready);
    TestTime expired={0,0},invalid={0,1000000000};
    assert((uint32_t)read_timed(&f.lock,&expired)==0x8002003c);
    assert((uint32_t)write_timed(&f.lock,&expired)==0x8002003c);
    assert((uint32_t)read_timed(&f.lock,&invalid)==0x80020016);
    assert((uint32_t)rw_unlock(&f.lock)==0x80020001);
    barrier(&f.release); assert(pthread_join(writer,NULL)==0);
    assert(read_timed(&f.lock,&invalid)==0); /* available lock ignores deadline */
    assert(rw_unlock(&f.lock)==0);
    fixture_destroy(&f);
}
static void save_dir(void) {
    char dir[700];
    unsetenv("BB_SAVE_DIR");
    runtime_savedata_dir(dir,sizeof(dir));
    const size_t n=strlen(dir);
    assert(n>=9 && !strcmp(dir+n-9,"/savedata"));
    setenv("BB_SAVE_DIR","/tmp/bb saves/it's mine",1);
    runtime_savedata_dir(dir,sizeof(dir));
    assert(!strcmp(dir,"/tmp/bb saves/it's mine"));
    setenv("BB_SAVE_DIR","",1); /* empty: the default */
    runtime_savedata_dir(dir,sizeof(dir));
    assert(strlen(dir)>=9 && !strcmp(dir+strlen(dir)-9,"/savedata"));
    unsetenv("BB_SAVE_DIR");
}
/* runtime_low_alloc: a freed block goes back to its own size class (it went to the class named
 * by the upper half of the old list head: small classes leaked, the 8 KiB class handed out
 * 64-byte blocks); a block over 64 KiB is unmapped when freed. */
static void low_allocator(void) {
    unsigned char *big=runtime_low_alloc(1u<<20);
    assert(big && (uintptr_t)big<UINT64_C(0x0fc0000000));
    memset(big,0xAB,1u<<20);
    unsigned char *page=(unsigned char *)((uintptr_t)big & ~(uintptr_t)(getpagesize()-1));
    char vec[1];
    assert(mincore(page,(size_t)getpagesize(),vec)==0 && (vec[0]&1)); /* written: resident */
    runtime_low_free(big);
    vec[0]=0;
    assert(mincore(page,(size_t)getpagesize(),vec)!=0 || !(vec[0]&1)); /* unmapped: not resident */
    void *small=runtime_low_alloc(100);
    assert(small && (uintptr_t)small<UINT64_C(0x0fc0000000));
    runtime_low_free(small);
    assert(runtime_low_alloc(100)==small); /* back in its own class (LIFO) */
    void *tiny=runtime_low_alloc(40);
    runtime_low_free(tiny);
    void *page_sized=runtime_low_alloc(5000); /* the 8 KiB class */
    assert(page_sized!=tiny);
    memset(page_sized,0xCD,5000);
    assert(runtime_low_alloc(40)==tiny);
    runtime_low_free(page_sized); runtime_low_free(tiny); runtime_low_free(small);
}

/* Saves: a file opened for writing is a temporary copy until close, which replaces it in one rename. */
extern int runtime_file_test_fail_errno; /* BB_TEST_HOOKS build of runtime_file.c */
#define FBSD_WRCT 0x0601 /* O_WRONLY|O_CREAT|O_TRUNC, FreeBSD */
static void put(const char *path, const char *text) { FILE *f = fopen(path, "wb"); assert(f); fputs(text, f); fclose(f); }
static void slurp(const char *path, char *out, size_t size) {
    memset(out, 0, size);
    FILE *f = fopen(path, "rb"); assert(f); fread(out, 1, size - 1, f); fclose(f);
}
static void make_dir(char *dir) { assert(mkdtemp(dir)); }
static void test_save_commit_on_close(void) {
    char dir[] = "/tmp/bb-save-XXXXXX";
    make_dir(dir);
    char file[256]; snprintf(file, sizeof(file), "%s/userdata0010", dir);
    put(file, "old!");
    assert(runtime_file_mount("/savedata0", dir) == 0);
    int64_t fd = runtime_file_open("/savedata0/userdata0010", FBSD_WRCT, 0644);
    assert(fd >= 0);
    assert(runtime_file_write((int)fd, "new", 3) == 3);
    char seen[8];
    slurp(file, seen, sizeof(seen));
    assert(!strcmp(seen, "old!"));         /* still the old save while it is being written */
    char st[120]; int64_t size;
    assert(runtime_file_stat("/savedata0/userdata0010", st) == 0);
    memcpy(&size, st + 72, sizeof(size)); /* FreeBSD stat: st_size */
    assert(size == 3);                  /* by path, the open file is its copy */
    assert(runtime_file_close((int)fd) == 0);
    slurp(file, seen, sizeof(seen));
    assert(!strcmp(seen, "new"));          /* replaced in one rename on close */
    runtime_file_unmount("/savedata0");
    unlink(file); assert(rmdir(dir) == 0); /* no .bbtmp left */
}

/* Copies left by a crash (<file>.<pid>.<n>.bbtmp) are removed when the save directory is mounted. */
static void test_save_stale_temp_removed_on_mount(void) {
    char dir[] = "/tmp/bb-save-XXXXXX";
    make_dir(dir);
    char file[256], stale[256], other[256];
    snprintf(file, sizeof(file), "%s/userdata0010", dir);
    snprintf(stale, sizeof(stale), "%s/userdata0010.4242.7.bbtmp", dir);
    snprintf(other, sizeof(other), "%s/userdata0011", dir);
    put(file, "old"); put(stale, "half"); put(other, "keep");
    assert(runtime_file_mount("/savedata0", dir) == 0);
    assert(access(stale, F_OK) != 0);      /* interrupted save removed */
    assert(access(file, F_OK) == 0 && access(other, F_OK) == 0); /* real saves untouched */
    runtime_file_unmount("/savedata0");
    unlink(file); unlink(other); assert(rmdir(dir) == 0);
}

/* An unmapped path is refused: nothing is opened or created. */
static void test_save_open_unmapped(void) {
    assert(runtime_file_open("/savedata9/x", FBSD_WRCT, 0644) < 0);
}

/* A failed write must not replace the save: the old one is kept, the copy removed, close fails. */
static void test_save_failed_write_keeps_old(void) {
    char dir[] = "/tmp/bb-save-XXXXXX";
    make_dir(dir);
    char file[256]; snprintf(file, sizeof(file), "%s/userdata0010", dir);
    put(file, "old");
    assert(runtime_file_mount("/savedata0", dir) == 0);
    int64_t fd = runtime_file_open("/savedata0/userdata0010", FBSD_WRCT, 0644);
    assert(fd >= 0);
    assert(runtime_file_write((int)fd, "ne", 2) == 2);
    runtime_file_test_fail_errno = ENOSPC;
    assert(runtime_file_write((int)fd, "w", 1) < 0);
    runtime_file_test_fail_errno = 0;
    assert(runtime_file_close((int)fd) < 0);
    char seen[8];
    slurp(file, seen, sizeof(seen));
    assert(!strcmp(seen, "old"));
    runtime_file_unmount("/savedata0");
    unlink(file); assert(rmdir(dir) == 0);
}

/* Opened for writing and closed without a write: the save is untouched and no copy is left. */
static void test_save_close_without_write(void) {
    char dir[] = "/tmp/bb-save-XXXXXX";
    make_dir(dir);
    char file[256]; snprintf(file, sizeof(file), "%s/userdata0010", dir);
    put(file, "old");
    assert(runtime_file_mount("/savedata0", dir) == 0);
    int64_t fd = runtime_file_open("/savedata0/userdata0010", FBSD_WRCT, 0644);
    assert(fd >= 0);
    assert(runtime_file_close((int)fd) == 0);
    char seen[8];
    slurp(file, seen, sizeof(seen));
    assert(!strcmp(seen, "old"));
    runtime_file_unmount("/savedata0");
    unlink(file); assert(rmdir(dir) == 0);
}

/* Mounting cleans stale copies but spares the copy of a file that is open, and never follows a symlink. */
static void test_save_cleanup_spares_open_and_symlinks(void) {
    char dir[] = "/tmp/bb-save-XXXXXX", outside[] = "/tmp/bb-outside-XXXXXX";
    make_dir(dir); make_dir(outside);
    char file[256], link[256], victim[256];
    snprintf(file, sizeof(file), "%s/userdata0010", dir);
    snprintf(link, sizeof(link), "%s/link", dir);
    snprintf(victim, sizeof(victim), "%s/x.1.bbtmp", outside);
    put(file, "old"); put(victim, "not ours");
    assert(symlink(outside, link) == 0);
    assert(runtime_file_mount("/savedata0", dir) == 0);
    int64_t fd = runtime_file_open("/savedata0/userdata0010", FBSD_WRCT, 0644);
    assert(fd >= 0);
    assert(runtime_file_write((int)fd, "new", 3) == 3);
    runtime_file_unmount("/savedata0");
    assert(runtime_file_mount("/savedata0", dir) == 0); /* cleanup runs while the file is open */
    assert(access(victim, F_OK) == 0);                  /* outside the tree: untouched */
    assert(runtime_file_write((int)fd, "!", 1) == 1);   /* its copy survived */
    assert(runtime_file_close((int)fd) == 0);
    char seen[8];
    slurp(file, seen, sizeof(seen));
    assert(!strcmp(seen, "new!"));
    runtime_file_unmount("/savedata0");
    unlink(file); unlink(link); unlink(victim);
    assert(rmdir(dir) == 0); assert(rmdir(outside) == 0);
}

/* Only /savedataN is copied: other writable mounts write in place. */
static void test_nonsave_write_has_no_temp(void) {
    char dir[] = "/tmp/bb-save-XXXXXX";
    make_dir(dir);
    assert(runtime_file_mount("/temp0", dir) == 0);
    int64_t fd = runtime_file_open("/temp0/x", FBSD_WRCT, 0644);
    assert(fd >= 0);
    assert(runtime_file_write((int)fd, "abc", 3) == 3);
    DIR *d = opendir(dir);
    for (struct dirent *e; (e = readdir(d));) assert(!strstr(e->d_name, ".bbtmp"));
    closedir(d);
    assert(runtime_file_close((int)fd) == 0);
    runtime_file_unmount("/temp0");
    char file[256]; snprintf(file, sizeof(file), "%s/x", dir);
    unlink(file); assert(rmdir(dir) == 0);
}

/* AudioOut 7.1 -> stereo fold (src/runtime_audio.c, BB_TEST_HOOKS). SDL's own matrix would put
 * the fronts at ~0.21; the game's mix lives there, so ours keeps them at unity. */
extern uint64_t runtime_audio_downmix_for_test(const float in[8], float *out, int n);
extern float runtime_audio_passthrough_for_test(float v, float gain);
extern int runtime_audio_lead_frames_for_test(int game_frames, int period_frames, int ms);
static int near_f(float a,float b) { return fabsf(a-b)<1e-4f; }
static void test_audio_downmix(void) {
    float out[8];
    /* PS4 order: L R C LFE SL SR BL BR. Front L/R only: unity, nothing leaks across. */
    const float fronts[8]={0.5f,-0.25f,0,0,0,0,0,0};
    runtime_audio_downmix_for_test(fronts,out,2);
    assert(near_f(out[0],0.5f) && near_f(out[1],-0.25f));
    /* Center only: -3 dB into both sides. */
    const float center[8]={0,0,1.f,0,0,0,0,0};
    runtime_audio_downmix_for_test(center,out,2);
    assert(near_f(out[0],0.70710678f) && near_f(out[1],0.70710678f));
    /* Surrounds fold -3 dB to their own side. */
    const float sl[8]={0,0,0,0,1.f,0,0,0}, br[8]={0,0,0,0,0,0,0,1.f};
    runtime_audio_downmix_for_test(sl,out,2);
    assert(near_f(out[0],0.70710678f) && near_f(out[1],0.f));
    runtime_audio_downmix_for_test(br,out,2);
    assert(near_f(out[0],0.f) && near_f(out[1],0.70710678f));
    /* LFE at -6 dB into both. */
    const float lfe[8]={0,0,0,1.f,0,0,0,0};
    runtime_audio_downmix_for_test(lfe,out,2);
    assert(near_f(out[0],0.5f) && near_f(out[1],0.5f));
    /* Full scale clamps to +-1: no wraparound, no value past the rails. */
    const float loud[8]={1.f,-1.f,1.f,1.f,1.f,-1.f,1.f,-1.f};
    runtime_audio_downmix_for_test(loud,out,2);
    assert(out[0]==1.f && out[1]==-1.f);
    const float over[8]={4.f,-4.f,0,0,0,0,0,0};
    runtime_audio_downmix_for_test(over,out,2);
    assert(out[0]==1.f && out[1]==-1.f);
    /* 5.1 keeps C and LFE as their own channels. */
    runtime_audio_downmix_for_test(center,out,6);
    assert(out[2]==1.f && out[0]==0.f);
    /* NaN folds to silence (not a rail, not poison for the other channels) and is counted. */
    const float nan_in[8]={NAN,0.25f,0,0,0,0,0,0};
    assert(runtime_audio_downmix_for_test(nan_in,out,2)==1);
    assert(out[0]==0.f && near_f(out[1],0.25f));
    assert(runtime_audio_downmix_for_test(fronts,out,2)==0);
    /* Pass-through: a hard clamp, not a soft clip that collapses 1.001 to ~0.001. */
    assert(runtime_audio_passthrough_for_test(1.001f,1.f)==1.f);
    assert(runtime_audio_passthrough_for_test(-3.f,1.f)==-1.f);
    assert(near_f(runtime_audio_passthrough_for_test(0.5f,0.6f),0.3f));
    assert(runtime_audio_passthrough_for_test(NAN,0.6f)==0.f);
    /* SDL lead: unset = two game buffers (the old Mac value); 80 ms opts in to at least 3840 frames. */
    assert(runtime_audio_lead_frames_for_test(512,1024,0)==1024);
    assert(runtime_audio_lead_frames_for_test(512,1024,80)>=3840);
    assert(runtime_audio_lead_frames_for_test(512,2048,80)==8192); /* 4 periods wins */
    assert(runtime_audio_lead_frames_for_test(512,1024,200)==9600);
}

extern int runtime_thread_qos_boosted(const char *name,int prio,int game_threads);
/* The QoS boost is for FMOD's threads only (the game's job workers share the 256 band), plus the
 * game's main and GXRenderThread when BB_GAME_QOS=1, and its EzWorkPool job workers at 2. */
static void test_thread_qos_rule(void) {
    assert(runtime_thread_qos_boosted("FMOD mixer thread",256,0));
    assert(runtime_thread_qos_boosted("FMOD stream thread",265,0));
    assert(runtime_thread_qos_boosted("FMOD AudioOut",1,0));
    assert(runtime_thread_qos_boosted("FMOD file thread",320,0));
    assert(!runtime_thread_qos_boosted("EzWorkPool_Type0",256,0));
    assert(!runtime_thread_qos_boosted("FMOD mixer thread",321,0));
    assert(!runtime_thread_qos_boosted("FMOD mixer thread",700,0));
    assert(!runtime_thread_qos_boosted("FMOD mixer thread",0,0));
    assert(!runtime_thread_qos_boosted("",256,0));
    assert(!runtime_thread_qos_boosted(NULL,256,0));
    assert(!runtime_thread_qos_boosted("main",0,0));
    assert(!runtime_thread_qos_boosted("GXRenderThread",700,0));
    assert(runtime_thread_qos_boosted("main",0,1));
    assert(runtime_thread_qos_boosted("GXRenderThread",700,1));
    assert(!runtime_thread_qos_boosted("EzWorkPool_Type0",256,1));
    assert(!runtime_thread_qos_boosted(NULL,0,1));
    assert(runtime_thread_qos_boosted("EzWorkPool_Type0",256,2));
    assert(runtime_thread_qos_boosted("main",0,2));
}

int main(int argc,char **argv) {
    runtime_start(0); assert(runtime_resolve("bzQExy189ZI#q#q",0)==0);
    runtime_start(1);
    assert(runtime_resolve("bzQExy189ZI#wrong#module",0)==0);
    assert(runtime_resolve("unknown",0)==0);
    assert(runtime_resolve("8zTFvBIAIN8#q#q",1)==0);
    assert(runtime_resolve("f7uOxY9mM1U#p#J",0)==0);
    uint64_t *canary=(uint64_t *)runtime_resolve("f7uOxY9mM1U#p#J",1);
    assert(canary && *canary && !(*canary & 255));
    if (argc>1 && !strcmp(argv[1],"--guard-recursion")) {
        uint64_t guard=0; Acquire acquire=GET(Acquire,"3GPpjQdAMTw#q#q");
        acquire(&guard); acquire(&guard); return 99;
    }
    if (argc>1 && !strcmp(argv[1],"--bad-tls")) {
        static const char data[4]={0};
        runtime_set_libc_tls(data,4,8);
        const uint64_t index[]={2,8};
        GET(TlsAddress,"vNe1w4diLCs#p#J")(index); return 99;
    }
    if (argc>1 && !strcmp(argv[1],"--stack-failure")) {
        GET(GuestCallback,"Ou3iL1abvng#p#J")(); return 99;
    }
    if (argc>1 && !strcmp(argv[1],"--rwlock-lifecycle")) { rw_lifecycle(); return 0; }
    if (argc>1 && !strcmp(argv[1],"--rwlock-concurrency")) { rw_concurrency(); return 0; }
    if (argc>1 && !strcmp(argv[1],"--rwlock-timeouts")) { rw_timeouts(); return 0; }
    libc_support(); posix_mutexes(); wall_time(); exit_handlers(); guards(); mutexes(); direct_memory(); memory_results(); batch_map(); memory_primitives();
    low_allocator(); rw_lifecycle(); rw_concurrency(); rw_timeouts(); save_dir();
    test_save_commit_on_close(); test_save_stale_temp_removed_on_mount(); test_save_open_unmapped();
    test_save_failed_write_keeps_old(); test_save_close_without_write(); test_save_cleanup_spares_open_and_symlinks();
    test_nonsave_write_has_no_temp(); test_audio_downmix(); test_thread_qos_rule();
    puts("PASS: callback lifecycle, guard ABI, mutex errors, shared direct memory, memory primitives, low allocator, resolver scope, save folder");
    return 0;
}
