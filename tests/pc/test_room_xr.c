/*
 * The room a game is told of, asked the way games ask (xrGetReferenceSpaceBoundsRect; xr_session.c sess_room, xr_room.h;
 * PS5XR hosted with the null PS VR2). The Thrill of the Fight asks every frame until it gets one and does nothing with
 * the player before that, so a headset that has started always has an answer:
 *
 *   still starting    "unavailable" for the first moments, as the outline may be a moment away
 *   an outline        the largest rectangle around the stage's middle inside it, wherever the outline lies in the
 *                     tracker's space, and anew once the outline changes
 *   none              1 x 1 m: seated and standing play, or a firmware whose library isn't known
 *   other spaces      only the stage has bounds
 */
#define main reattach_main
#include "test_reattach.c"
#undef main
#include "xr_room.h"
#include <unistd.h>

extern int g_null_room_n, g_null_room_rc;
extern float g_null_room[];

static XrResult bounds(XrReferenceSpaceType type, XrExtent2Df *b)
{
    b->width = b->height = -1;
    return xrGetReferenceSpaceBoundsRect(ss, type, b);
}

int main(void)
{
    XrExtent2Df b;
    vk_init();
    xr_open(0);
    g_null_room_n = 0, g_null_room_rc = (int)0x8a740020;
    CHECK(bounds(XR_REFERENCE_SPACE_TYPE_STAGE, &b) == XR_SPACE_BOUNDS_UNAVAILABLE && b.width == 0 && b.height == 0, "still starting");
    usleep(XR_ROOM_WAIT_US + 50000);
    sess_room_again();
    CHECK(bounds(XR_REFERENCE_SPACE_TYPE_STAGE, &b) == XR_SUCCESS && b.width == 1 && b.height == 1, "it never starts: %.2f x %.2f",
          (double)b.width, (double)b.height);
    g_null_room_rc = (int)0x8a740021;
    sess_room_again();
    CHECK(bounds(XR_REFERENCE_SPACE_TYPE_STAGE, &b) == XR_SUCCESS && b.width == 1 && b.height == 1, "seated or standing");
    /* 3 x 2 m around the stage's middle, in the tracker's space */
    const xpose st = sess_ref_origin((ps5xr_session *)ss, XR_REFERENCE_SPACE_TYPE_STAGE, 0);
    const float c[4][2] = {{-1.5f, -1}, {1.5f, -1}, {1.5f, 1}, {-1.5f, 1}};
    for (int i = 0; i < 4; i++) {
        const xpose p = xp_mul(st, (xpose){{0, 0, 0, 1}, {c[i][0], 0, c[i][1]}});
        g_null_room[2 * i] = p.p[0], g_null_room[2 * i + 1] = p.p[2];
    }
    g_null_room_n = 4, g_null_room_rc = 0;
    CHECK(bounds(XR_REFERENCE_SPACE_TYPE_STAGE, &b) == XR_SUCCESS && b.width == 1, "asked again at once: the answer kept");
    sess_room_again();
    CHECK(bounds(XR_REFERENCE_SPACE_TYPE_STAGE, &b) == XR_SUCCESS && fabsf(b.width - 3) < .03f && fabsf(b.height - 2) < .03f,
          "drawn: %.2f x %.2f", (double)b.width, (double)b.height);
    CHECK(bounds(XR_REFERENCE_SPACE_TYPE_LOCAL, &b) == XR_SPACE_BOUNDS_UNAVAILABLE && b.width == 0, "LOCAL has none");
    CHECK(bounds(XR_REFERENCE_SPACE_TYPE_VIEW, &b) == XR_SPACE_BOUNDS_UNAVAILABLE && b.width == 0, "VIEW has none");
    XR(xrDestroySession(ss));
    XR(xrDestroyInstance(xi));
    printf("test_room_xr: %s\n", failures ? "FAIL" : "PASS");
    return failures != 0;
}
