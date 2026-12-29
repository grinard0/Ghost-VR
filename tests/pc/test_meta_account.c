/* The shell's word for a Quest store game Meta's platform turned down (pc/vrtitle/patches/0025, native/pw_meta_account.h):
 * the lines are Venture's own, from The Thrill of the Fight 2 on the console (12-28) and from players' reports. They
 * come through the shell's own forward_fd (fd 2, cut out of the patch's hunk by tests/run.sh), not Wine's trace: hooked to
 * the trace alone, the console's run said nothing (12-29). */
#include "pw_meta_account.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <unistd.h>

static PwMetaAccount meta_account;
static pthread_mutex_t sink_lock = PTHREAD_MUTEX_INITIALIZER;
static uint64_t now_ns(void) { return 7000000000u; }
#define PS5LOG_LOG(...) ((void)0)
#include "forward_fd.inc"

static PwMetaAccount account;
static int line(const char *text, uint64_t ms) { return pw_meta_account_line(&account, text, ms); }
static const char *notice(uint64_t ms) { return pw_meta_account_notice(&account, ms); }
static void again(void) { memset(&account, 0, sizeof(account)); }
#define INIT "     44090.108    88 W [ovrplatform] ovr_PlatformInitializeAndroidAsynchronous request=1 type=0x1ad307b4"
#define OWNS "     44090.115   304 W [ovrplatform] ovr_Entitlement_GetIsViewerEntitled request=2 type=0x186b58b1"
#define USER "     44090.347   304 W [ovrplatform] ovr_User_GetLoggedInUser request=3 type=0x436f345d"

/* the lines as the shell gets them: two writes that cut a line in the middle, then the pipe's end */
static void through_the_shell(void)
{
    static const char first[] = "     44090.100    88 I [launch] ready\n" INIT " err", rest[] = "or=-20001\n" OWNS " error=-20007\r\n";
    PwFdForward forward = { -1, "WINESERVER" };
    int ends[2];

    assert(pipe(ends) == 0);
    assert(write(ends[1], first, sizeof(first) - 1) == (ssize_t)sizeof(first) - 1 && write(ends[1], rest, sizeof(rest) - 1) == (ssize_t)sizeof(rest) - 1);
    close(ends[1]);
    forward.reader = ends[0];
    forward_fd(&forward);
    close(ends[0]);
    assert(meta_account.signed_out && meta_account.at_ms == 7000 && pw_meta_account_notice(&meta_account, 12000));
}

int main(void)
{
    through_the_shell();
    /* nobody signed in: it closes five seconds later */
    assert(!notice(100));
    assert(line("     44089.900   304 I [xr] Frames submitted=1", 900) == 0 && !notice(950));
    assert(line(INIT " error=-20001", 1000) == 1 && line(OWNS " error=-20007", 1007) == 1 && line(USER " error=-20007", 1239) == 1);
    assert(line("     44090.526   304 E [Unity] [Provider] Error retrieving User. Error code: -20007 | Error message: Venture: "
                "Platform is not initialized", 1418) == 0);
    assert(notice(6500) && strstr(notice(6500), "needs your Meta account"));
    /* a game that plays on without an account and is left an hour later */
    assert(notice(61239) && !notice(61240));
    /* one that asks only who owns it (an older Venture's answer) */
    again();
    assert(line(OWNS " error=-20001", 5000) == 1 && strstr(notice(5100), "needs your Meta account"));
    /* signed in: nothing to say, whatever else Meta answers */
    again();
    assert(line(INIT " completed", 1000) == 0 && line(OWNS " completed", 1100) == 0 && line(USER " completed", 1200) == 0);
    assert(line("     44090.9   304 W [ovrplatform] ovr_Achievements_GetAllProgress request=9 type=0x1 error=-20001", 1300) == 0);
    assert(line(USER " error=-20007", 1400) == 0 && !notice(1500));
    /* signed in after a first failure */
    again();
    assert(line(INIT " error=-20001", 1000) == 1 && line(INIT " completed", 2000) == 0 && !notice(2100));
    /* the account doesn't own it */
    again();
    assert(line(INIT " completed", 1000) == 0 && line(OWNS " error=-20002", 1100) == 1);
    assert(strstr(notice(2000), "doesn't own"));
    assert(line(OWNS " completed", 2100) == 0 && !notice(2200));
    puts("meta account: every ending named, the others left alone");
    return 0;
}
