/* PS5XR's VR settings (xr_set.c) when a game reads its controllers before its picture starts: xrSyncActions asks for the
 * settings (buttons, turning) between xrCreateInstance, which has opened the file already, and xrBeginSession. That look
 * put every setting back to its default for the whole run: RESIDENT EVIL 7's Turbo was on at one start and off at the
 * next (12-28), and so was all else on the game's page. */
#include <assert.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "xr_set.h"

static char dir[512];
void ps5xr_log(const char *f, ...) { (void)f; }
const char *cfg_str(const char *k, const char *d) { return !strcmp(k, "vr_dir") ? dir : d; }

static void write_ini(const char *text)
{
    char path[600];
    snprintf(path, sizeof path, "%s/vr.ini", dir);
    FILE *f = fopen(path, "w");
    assert(f && fputs(text, f) >= 0 && !fclose(f));
}

/* One start of the game, a process of its own as on the console. */
static int start(int polls)
{
    assert(set_early(VRSET_QUADS) == 0.0f);         /* xrCreateInstance */
    for (int i = 0; i < polls; i++) {               /* xrSyncActions before xrBeginSession */
        const float *const v = set_values();
        assert(v[VRSET_TURBO] == 0.0f && v[VRSET_MENU] == 1.0f); /* as they come until then */
        assert(set_value(VRSET_TURBO) == 0.0f);
    }
    set_start();                                    /* xrBeginSession */
    const int on = set_value(VRSET_TURBO) == 1.0f && set_values()[VRSET_SHARPEN] == 1.0f;
    for (int k = 0; k < 400; k++)
        set_frame();
    set_stop();
    return on;
}

int main(int argc, char **argv)
{
    assert(argc == 2 && strlen(argv[1]) < sizeof dir);
    strcpy(dir, argv[1]);
    write_ini("turbo = 1\nsharpen = 1\n");
    for (int n = 0; n < 3; n++) /* new, then proven */
        for (int polls = 0; polls < 3; polls++) {
            const pid_t child = fork();
            int how = 0;
            if (!child)
                _exit(start(polls) ? 0 : 1);
            assert(waitpid(child, &how, 0) == child);
            if (!WIFEXITED(how) || WEXITSTATUS(how)) {
                printf("vr settings: start %d, %d looks before the picture: off: FAILED\n", n + 1, polls);
                return 1;
            }
        }
    printf("vr settings: a look before the picture starts leaves them on: all passed\n");
    return 0;
}
