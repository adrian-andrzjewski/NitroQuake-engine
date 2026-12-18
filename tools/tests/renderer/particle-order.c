/* SPDX-License-Identifier: GPL-2.0-or-later
 * Observe pre-step presentation and list ownership in the actual C traversal.
 * Host pointer layout and draw stubs are not a DOS or graphics qualification.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
typedef float vec3_t[3];
typedef unsigned char byte;
/* ACTUAL_PARTICLE_TYPES */
/* ACTUAL_PARTICLE_RAMPS */
#ifdef PARTICLE_DOS_OBSERVER
typedef int qboolean;
typedef char particle_layout_check[(sizeof(void *)==4 && sizeof(particle_t)==40 &&
    offsetof(particle_t,org)==0 && offsetof(particle_t,color)==12 &&
    offsetof(particle_t,type)==13 && offsetof(particle_t,next)==16 &&
    offsetof(particle_t,vel)==20 && offsetof(particle_t,ramp)==32 &&
    offsetof(particle_t,die)==36)?1:-1];
unsigned short original_cw;
static int use_assembly;
static unsigned short control_word(void)
{
    unsigned short word;
    __asm__ __volatile__("fnstcw %0" : "=m" (word));
    return word;
}
static unsigned short stack_top(void)
{
    unsigned short word;
    __asm__ __volatile__("fnstsw %0" : "=a" (word));
    return word & 0x3800;
}
static void set_control(unsigned short word)
{
    __asm__ __volatile__("fnclex\n\tfldcw %0" : : "m" (word));
}
/* Separate translation unit: callers retain normal fallthrough code, while
 * the audited failure owner restores the environment and terminates via exit. */
void observer_fail(const char *expression, int line);
#undef assert
#define assert(test) ((test)?(void)0:observer_fail(#test,__LINE__))
#define PARTICLE_DRAW_LINKAGE
#else
#define PARTICLE_DRAW_LINKAGE static
#endif
particle_t nodes[14], *active_particles, *free_particles;
struct { double time, oldtime; } cl;
struct { float value; } sv_gravity;
float vright[3]={1,2,3},vup[3]={4,5,6},vpn[3]={7,8,9};
float xscaleshrink=2,yscaleshrink=4,r_pright[3],r_pup[3],r_ppn[3];
/* A frame flag is stable within traversal. Each value gets its own host image;
 * the later target-object comparison retains the real runtime global. */
#define bench486_profile_frame_active PROFILE_ACTIVE
int ticks, rng_calls;
unsigned long bench486_particle_count,bench486_gib_trail_particles;
double bench486_particle_seconds;
static int phase, event_count, begin_count, end_count;
static const int expected_ids[2][9]={{1,2,4,5,6,7,8,9,11},{1,2,4,5,6,7,8,9,-1}};

#define VectorScale(a,s,b) do { (b)[0]=(a)[0]*(s); (b)[1]=(a)[1]*(s); (b)[2]=(a)[2]*(s); } while(0)
#define VectorCopy(a,b) do { (b)[0]=(a)[0]; (b)[1]=(a)[1]; (b)[2]=(a)[2]; } while(0)
#ifdef PROFILE486
static double Sys_FloatTime(void) { return ticks++*0.25; }
#endif
int rand(void) { ++rng_calls; return 0; }
static void D_StartParticles(void) { assert(begin_count==end_count); ++begin_count; }
static void D_EndParticles(void) { assert(begin_count==end_count+1); ++end_count; }
static void check_position(int id, int advanced)
{
    assert(nodes[id].org[2]==(advanced?2.0f:0.0f));
#ifdef ASM486_GIB_TRAIL_SKIP_ZERO_XY
    if (nodes[id].type==pt_grav) {
        assert(nodes[id].org[0]==0 && nodes[id].org[1]==0); return;
    }
#endif
    assert(nodes[id].org[0]==(advanced?1.0f:0.0f));
    assert(nodes[id].org[1]==(advanced?-0.5f:0.0f));
}
PARTICLE_DRAW_LINKAGE void D_DrawParticle(particle_t *p)
{
    int id=(int)(p-nodes);
    assert(phase<2 && event_count<(phase?8:9));
    assert(id==expected_ids[phase][event_count]);
    assert(begin_count==end_count+1);
    check_position(id,phase!=0);
    if (!phase) {
        /* The previous particle has advanced already; the current one has not.
         * Its expired successor is still linked until the walker reaches it. */
        assert(p->color==(byte)(128+id) && p->ramp==(id==11?5.5f:1.0f));
        if (event_count) check_position(expected_ids[0][event_count-1],1);
        if (id==2) assert(p->next==&nodes[3] && free_particles==&nodes[0]);
        if (id==4) assert(free_particles==&nodes[3]);
        if (id==11) assert(free_particles==&nodes[10]);
    }
    ++event_count;
}

/* ACTUAL_PARTICLE_FUNCTION */
#ifdef PARTICLE_DOS_OBSERVER
/* ACTUAL_PARTICLE_ASM_ADAPTER */
#endif

static void chain(particle_t *head, const int *ids, int count)
{
    int i;
    for (i=0;i<count;++i) { assert(head==&nodes[ids[i]]); head=head->next; }
    assert(!head);
}
static void run_frame(int frame, int expected_events)
{
    phase=frame; event_count=0;
#ifdef PARTICLE_DOS_OBSERVER
    {
        unsigned short cw=control_word(),top=stack_top();
        if (use_assembly) R_DrawParticles_ASMObserver();
        else R_DrawParticles_C();
        assert(control_word()==cw && stack_top()==top);
    }
#else
    R_DrawParticles_C();
#endif
    assert(event_count==expected_events && begin_count==frame+1 && end_count==frame+1);
    assert(!rng_calls);
}
static void scenario(int profile, float gravity)
{
    static const byte types[12]={pt_static,pt_static,pt_grav,pt_static,pt_slowgrav,
        pt_fire,pt_explode,pt_explode2,pt_blob,pt_blob2,pt_static,pt_fire};
    static const int active1[9]={1,2,4,5,6,7,8,9,11};
    static const int free1[5]={10,3,0,12,13};
    static const int active2[8]={1,2,4,5,6,7,8,9};
    static const int free2[6]={11,10,3,0,12,13};
    static const int free3[14]={9,8,7,6,5,4,2,1,11,10,3,0,12,13};
    int i;
    memset(nodes,0,sizeof(nodes));
    begin_count=end_count=ticks=rng_calls=0;
    assert(profile==PROFILE_ACTIVE);
    bench486_particle_count=bench486_gib_trail_particles=0;
    bench486_particle_seconds=0;
    for (i=0;i<14;++i) {
        nodes[i].next=(i==11 || i==13)?0:&nodes[i+1];
        nodes[i].type=i<12?types[i]:pt_static;
        nodes[i].color=(byte)(128+i); nodes[i].die=2; nodes[i].ramp=1;
        nodes[i].vel[0]=8; nodes[i].vel[1]=-4; nodes[i].vel[2]=16;
    }
#ifdef ASM486_GIB_TRAIL_SKIP_ZERO_XY
    nodes[2].vel[0]=nodes[2].vel[1]=0;
#endif
    nodes[0].die=nodes[3].die=nodes[10].die=0;
    nodes[11].die=1; nodes[11].ramp=5.5f;
    active_particles=&nodes[0]; free_particles=&nodes[12];
    cl.time=1; cl.oldtime=0.875; sv_gravity.value=gravity;
    run_frame(0,9);
    chain(active_particles,active1,9); chain(free_particles,free1,5);
    for (i=0;i<9;++i) check_position(active1[i],1);
    /* Exactly representable inputs keep the non-default rounding oracle exact.
     * Gravity 800 is tested separately with nearest rounding and PC=53. */
    gravity=gravity?5.0f:0.0f;
    assert(nodes[2].vel[2]==16-gravity && nodes[4].vel[2]==16-gravity);
    assert(nodes[5].vel[2]==16+gravity && nodes[5].ramp==1.625f && nodes[5].color==0x6b);
    assert(nodes[6].vel[0]==12 && nodes[6].vel[1]==-6 && nodes[6].vel[2]==24-gravity);
    assert(nodes[6].ramp==2.25f && nodes[6].color==0x6b);
    assert(nodes[7].vel[0]==7 && nodes[7].vel[1]==-3.5f && nodes[7].vel[2]==14-gravity);
    assert(nodes[7].ramp==2.875f && nodes[7].color==0x6d);
    assert(nodes[8].vel[0]==12 && nodes[8].vel[1]==-6 && nodes[8].vel[2]==24-gravity);
    assert(nodes[9].vel[0]==4 && nodes[9].vel[1]==-2 && nodes[9].vel[2]==16-gravity);
    assert(nodes[11].die==-1 && nodes[11].color==139 && nodes[11].ramp==6.125f);
    /* A ramp death is recycled on the following call, including zero-dt calls. */
    cl.oldtime=cl.time; run_frame(1,8);
    chain(active_particles,active2,8); chain(free_particles,free2,6);
    cl.time=cl.oldtime=3; run_frame(2,0);
    chain(active_particles,0,0); chain(free_particles,free3,14);
    assert(r_pright[0]==2 && r_pup[0]==16 && r_ppn[0]==7);
    /* Both paths bracket an empty list; only ASM refreshes projection then. */
    vright[0]=10; vup[0]=20; vpn[0]=30;
    run_frame(3,0);
#ifdef PARTICLE_DOS_OBSERVER
    if (use_assembly) assert(r_pright[0]==20 && r_pup[0]==80 && r_ppn[0]==30);
    else
#endif
        assert(r_pright[0]==2 && r_pup[0]==16 && r_ppn[0]==7);
    vright[0]=1; vup[0]=4; vpn[0]=7;
#ifdef PROFILE486
    assert(ticks==(profile?8:0));
    assert(bench486_particle_count==(unsigned long)(profile?17:0));
    assert(bench486_gib_trail_particles==(unsigned long)(profile?2:0));
    assert(bench486_particle_seconds==(profile?1.0:0.0));
#else
    assert(!ticks && !bench486_particle_count && !bench486_gib_trail_particles);
#endif
}
int main(void)
{
#ifdef PARTICLE_DOS_OBSERVER
    static const unsigned short precision[3]={0,0x200,0x300};
    int path,pc,rc,cases=0;
    unsigned short top=stack_top();
    original_cw=control_word();
    puts("PARTICLE_OBSERVER_VERSION=1 CPU=I486 RENDERING=NONE");
    for (path=0;path<2;++path) {
        use_assembly=path;
        for (pc=0;pc<3;++pc) for (rc=0;rc<4;++rc) {
            unsigned short word=(original_cw & ~0xf00) | precision[pc] | (rc<<10);
            set_control(word);
            scenario(PROFILE_ACTIVE,0); scenario(PROFILE_ACTIVE,0);
            assert(control_word()==word && stack_top()==top);
            printf("PARTICLE_CASE PATH=%s PC=%u RC=%d SEQUENCES=2 FRAMES=8 PASS\n",
                path?"ASM":"C",pc==0?24:pc==1?53:64,rc);
            ++cases;
        }
        set_control((original_cw & ~0xf00) | 0x200);
        scenario(PROFILE_ACTIVE,800); scenario(PROFILE_ACTIVE,800);
        assert(stack_top()==top);
        printf("PARTICLE_GRAVITY PATH=%s VALUE=800 PC=53 RC=0 PASS\n",path?"ASM":"C");
    }
    set_control(original_cw);
    assert(control_word()==original_cw && stack_top()==top);
    printf("PARTICLE_DOS=PASS CASES=%d SEQUENCES=52 FRAMES=208 X87=RESTORED LAYOUT=40\n",cases);
#else
    scenario(PROFILE_ACTIVE,800); scenario(PROFILE_ACTIVE,800);
    puts("Particle order PASS: eight types, pre-step emissions, expiry/free-list order, deferred ramp death, zero-dt/empty/profile controls");
#endif
    return 0;
}
