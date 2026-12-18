/* Host fixture for actual native view-readiness and time-refresh gates.
 * Source extraction is performed by test-native-view-readiness.py.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define NQ_NATIVE_3DFX_ENGINE 1
#define SIGNONS 4
#define MAX_MAP_NODES 8
#define MAX_MAP_LEAFS 8
#define MAX_MAP_FACES 8
#define MAX_MAP_PLANES 8
#define mod_brush 1
#define R_NATIVE_LIFE_OK 0
#define R_NATIVE_LIFE_NOT_ATTACHED 2

typedef struct { int marker; } mnode_t;
typedef struct { int contents; } mleaf_t;
typedef struct { int marker; } msurface_t;
typedef struct { int marker; } mplane_t;
typedef struct { int marker; } mtexinfo_t;
typedef struct { int marker; } texture_t;

typedef struct model_s {
    int type;
    int numnodes, numleafs, numsurfaces, numplanes;
    int nummarksurfaces, numtexinfo, numtextures;
    mnode_t *nodes;
    mleaf_t *leafs;
    msurface_t *surfaces;
    mplane_t *planes;
    mtexinfo_t *texinfo;
    texture_t **textures;
    msurface_t **marksurfaces;
} model_t;

typedef struct { model_t *worldmodel; } client_state_t;
typedef struct { int signon; } client_static_t;
typedef struct { model_t *model; } entity_t;
typedef struct vrect_s {
    int x, y, width, height;
    struct vrect_s *pnext;
} vrect_t;
typedef struct {
    float viewangles[3];
    vrect_t vrect;
} refdef_t;

static client_state_t cl;
static client_static_t cls;
static entity_t cl_entities[1];
static model_t world;
static mnode_t nodes[1];
static mleaf_t leafs[2];
static msurface_t surfaces[1];
static mplane_t planes[1];
static mtexinfo_t texinfo[1];
static texture_t texture;
static texture_t *textures[1];
static mleaf_t *r_viewleaf;
static refdef_t r_refdef;
static int native_active;
static unsigned render_calls;
static unsigned dispatch_calls;
static unsigned begin_frame_calls;
static unsigned gpu_marks;
static unsigned callbacks;
static unsigned software_fallbacks;
static unsigned locks, unlocks, vid_updates, messages;
static unsigned recovered_after_unlock;
static int fail_view;
static unsigned checks;
static float fake_time;

int R_NativeFrameCanDispatchView(void);

#define CHECK(expression) do { \
    if (!(expression)) { \
        fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, \
                __LINE__, #expression); \
        return 1; \
    } \
    ++checks; \
} while (0)

static int R_NativeFrameIsActive(void)
{
    return native_active;
}

static int R_NativeEngineDispatchFrame(void)
{
    ++dispatch_calls;
    if (!native_active) return R_NATIVE_LIFE_NOT_ATTACHED;
    ++begin_frame_calls;
    ++gpu_marks;
    ++callbacks;
    return R_NATIVE_LIFE_OK;
}

static void Con_Printf(const char *format, ...)
{
    (void)format;
    ++messages;
}

static float Sys_FloatTime(void)
{
    fake_time += 1.0f;
    return fake_time;
}

static void VID_LockBuffer(void) { ++locks; }
static void VID_UnlockBuffer(void) { ++unlocks; }
static int R_NativeFrameRecoverFailedView(void)
{
    if (!fail_view) return 0;
    recovered_after_unlock = render_calls && locks == unlocks;
    native_active = 0;
    return 1;
}

static void VID_Update(vrect_t *rect)
{
    (void)rect;
    ++vid_updates;
}

static void dispatch_native_view(void)
{
    /* PRODUCTION_DISPATCH_GATE_INSERTED_HERE */
    (void)R_NativeEngineDispatchFrame();
}

static void R_RenderView(void)
{
    ++render_calls;
    dispatch_native_view();
    if (!native_active) ++software_fallbacks;
}

/* PRODUCTION_FUNCTIONS_INSERTED_HERE */

static void reset_counts(void)
{
    render_calls = dispatch_calls = begin_frame_calls = gpu_marks = 0;
    callbacks = software_fallbacks = 0;
    locks = unlocks = vid_updates = messages = 0;
    recovered_after_unlock = 0;
    fake_time = 0.0f;
}

static void make_valid_world(void)
{
    memset(&world, 0, sizeof(world));
    world.type = mod_brush;
    world.numnodes = world.numleafs = world.numsurfaces = 1;
    world.numplanes = world.numtexinfo = world.numtextures = 1;
    world.nodes = nodes;
    world.leafs = leafs;
    world.surfaces = surfaces;
    world.planes = planes;
    world.texinfo = texinfo;
    textures[0] = &texture;
    world.textures = textures;
    world.nummarksurfaces = 0;
    world.marksurfaces = NULL;
    cl.worldmodel = &world;
    cl_entities[0].model = &world;
}

int main(void)
{
    native_active = 1;
    cls.signon = 0;
    cl.worldmodel = NULL;
    cl_entities[0].model = NULL;
    r_viewleaf = &leafs[1]; /* could be a retired map's leaf */
    reset_counts();
    CHECK(!R_NativeFrameCanDispatchView());
    R_TimeRefresh_f();
    CHECK(messages == 1);
    CHECK(render_calls == 0);
    CHECK(dispatch_calls == 0);
    CHECK(begin_frame_calls == 0);
    CHECK(gpu_marks == 0);
    CHECK(callbacks == 0);
    dispatch_native_view();
    CHECK(dispatch_calls == 0);
    CHECK(begin_frame_calls == 0);
    CHECK(gpu_marks == 0);
    CHECK(callbacks == 0);

    /* A signed-on client still cannot dispatch a structurally invalid world. */
    cls.signon = SIGNONS;
    make_valid_world();
    world.numsurfaces = 0;
    reset_counts();
    CHECK(!R_NativeFrameCanDispatchView());
    R_TimeRefresh_f();
    CHECK(messages == 1);
    CHECK(render_calls == 0);
    CHECK(dispatch_calls == 0);
    CHECK(begin_frame_calls == 0);
    CHECK(gpu_marks == 0);
    CHECK(callbacks == 0);
    dispatch_native_view();
    CHECK(dispatch_calls == 0);
    CHECK(begin_frame_calls == 0);
    CHECK(gpu_marks == 0);
    CHECK(callbacks == 0);

    /* Map identity mismatch is also rejected before lifecycle dispatch. */
    make_valid_world();
    cl_entities[0].model = NULL;
    CHECK(!R_NativeFrameCanDispatchView());
    reset_counts();
    dispatch_native_view();
    CHECK(dispatch_calls == 0);
    CHECK(begin_frame_calls == 0);
    CHECK(gpu_marks == 0);
    CHECK(callbacks == 0);

    /* The first valid view can enter dispatch before a leaf is cached. */
    make_valid_world();
    cls.signon = SIGNONS;
    r_viewleaf = NULL;
    CHECK(R_NativeFrameCanDispatchView());
    reset_counts();
    R_TimeRefresh_f();
    CHECK(render_calls == 128 && dispatch_calls == 128);
    CHECK(begin_frame_calls == 128 && gpu_marks == 128);
    CHECK(callbacks == 128);
    CHECK(locks == 128 && unlocks == 128 && vid_updates == 128);

    /* A fault discards the pending display and preserves the original yaw. */
    reset_counts();
    fail_view = 1;
    r_refdef.viewangles[1] = 23.25f;
    R_TimeRefresh_f();
    CHECK(render_calls == 1 && recovered_after_unlock);
    CHECK(vid_updates == 0 && messages == 0);
    CHECK(r_refdef.viewangles[1] == 23.25f);
    fail_view = 0;

    /* Inactive native support still routes to the pre-existing software path. */
    native_active = 0;
    cls.signon = 0;
    cl.worldmodel = NULL;
    cl_entities[0].model = NULL;
    r_viewleaf = NULL;
    CHECK(R_NativeFrameCanDispatchView());
    reset_counts();
    R_TimeRefresh_f();
    CHECK(render_calls == 128 && dispatch_calls == 128);
    CHECK(begin_frame_calls == 0 && gpu_marks == 0 && callbacks == 0);
    CHECK(software_fallbacks == 128);

    printf("NATIVE_VIEW_READINESS_PASS CHECKS=%u\n", checks);
    return 0;
}
