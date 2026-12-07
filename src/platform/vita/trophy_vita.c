/* The Vita's own trophies (sceNpTrophy) for a homebrew: the pack app0:sce_sys/trophy/NPWR97462_00/TROPHY.TRP
 * (tools/vita_trophies.py, unencrypted, unsigned) is taken only with Rinnegatamante's NoTrpDrm plugin (ux0:tai/config.txt,
 * *main), which leaves out the two signature checks. Without it the context is not made: logged once, nothing else.
 *
 * A thread of its own: after the context, the system's trophy set-up dialog (sceNpTrophySetupDialog: it installs the pack;
 * without it every unlock answered 0x80551612, SETUP_REQUIRED), drawn by the main loop meanwhile (plat_video_present with
 * vita_common_dialog_on); then each unlock waits for the system (its note in the corner). The game only sets a bit
 * (plat_trophy_unlock). */
#include "platform.h"

#include <psp2/common_dialog.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/np/common.h>
#include <psp2/sysmodule.h>
#include <string.h>

/* (the SDK has the stubs, not the header) */
typedef int SceNpTrophyContext;
typedef int SceNpTrophyHandle;
typedef int SceNpTrophyId;
/* (160 bytes, as SceNpCommunicationSignature; a name of our own, because older SDK headers do not have that type) */
typedef struct {
    SceUChar8 data[160];
} TrophySignature;
int sceNpTrophyInit(void *opt);
int sceNpTrophyCreateContext(SceNpTrophyContext *context, const SceNpCommunicationId *id,
                             const TrophySignature *signature, SceUInt64 options);
int sceNpTrophyCreateHandle(SceNpTrophyHandle *handle);
int sceNpTrophyDestroyHandle(SceNpTrophyHandle handle);
int sceNpTrophyUnlockTrophy(SceNpTrophyContext context, SceNpTrophyHandle handle, SceNpTrophyId id, SceNpTrophyId *platinum);
/* (SceCommonDialog's; the SDK has the stubs, not the header) */
typedef struct {
    SceUInt32 sdkVersion;
    SceCommonDialogParam commonParam;
    SceNpTrophyContext context;
    SceUInt32 options;
    SceUInt8 reserved[128];
} SceNpTrophySetupDialogParam;
typedef struct {
    SceInt32 result;
    SceUInt8 reserved[128];
} SceNpTrophySetupDialogResult;
int sceNpTrophySetupDialogInit(const SceNpTrophySetupDialogParam *param);
SceCommonDialogStatus sceNpTrophySetupDialogGetStatus(void);
int sceNpTrophySetupDialogGetResult(SceNpTrophySetupDialogResult *result);
int sceNpTrophySetupDialogTerm(void);

volatile int vita_common_dialog_on;     /* (plat_vita_gl.c: the frame then lets the system draw its dialog) */

static int setup_dialog(SceNpTrophyContext ctx)
{
    SceNpTrophySetupDialogParam p;
    memset(&p, 0, sizeof p);
    _sceCommonDialogSetMagicNumber(&p.commonParam);
    p.sdkVersion = PSP2_SDK_VERSION;
    p.context = ctx;
    vita_common_dialog_on = 1;
    int r = sceNpTrophySetupDialogInit(&p);
    if (r < 0) {
        vita_common_dialog_on = 0;
        return r;
    }
    while (sceNpTrophySetupDialogGetStatus() != SCE_COMMON_DIALOG_STATUS_FINISHED) sceKernelDelayThread(20000);
    SceNpTrophySetupDialogResult res;
    memset(&res, 0, sizeof res);
    sceNpTrophySetupDialogGetResult(&res);
    sceNpTrophySetupDialogTerm();
    vita_common_dialog_on = 0;
    return res.result;
}

#define COMM_ID "NPWR97462"     /* (tools/vita_trophies.py's) */
#define TROPHIES 128

static volatile unsigned long long pending[TROPHIES / 64];
static SceUID wake = -1;
static int started;

static int trophy_main(SceSize args, void *argp)
{
    (void)args; (void)argp;
    const int me = plat_watch_me("trophies");
    plat_crumb_of(me, "loading the trophy module");
    int r = sceSysmoduleLoadModule(SCE_SYSMODULE_NP_TROPHY);
    SceNpTrophyContext ctx = -1;
    if (r >= 0) r = sceNpTrophyInit(NULL);
    if (r >= 0) {
        SceNpCommunicationId id;
        TrophySignature sig;
        memset(&id, 0, sizeof id);
        memset(&sig, 0, sizeof sig);
        memcpy(id.data, COMM_ID, 9);
        plat_crumb_of(me, "creating the trophy context");
        r = sceNpTrophyCreateContext(&ctx, &id, &sig, 0);
    }
    if (r >= 0) {
        plat_crumb_of(me, "the set-up dialog");
        int d = setup_dialog(ctx);
        plat_crumb_of(me, "the set-up dialog done");
        plat_log(PLAT_LOG_INFO, "trophies: set-up dialog 0x%08x", (unsigned)d);
    }
    if (r < 0) {
        plat_log(PLAT_LOG_WARN, "trophies: off (0x%08x; the NoTrpDrm plugin in ux0:tai/config.txt?)", (unsigned)r);
        return sceKernelExitDeleteThread(0);
    }
    plat_log(PLAT_LOG_INFO, "trophies: ready (%s)", COMM_ID);
    for (;;) {
        plat_crumb_of(me, "waiting for a trophy to give");
        sceKernelWaitSema(wake, 1, NULL);
        plat_crumb_of(me, "giving a trophy");
        unsigned long long p[TROPHIES / 64];
        for (int w = 0; w < TROPHIES / 64; w++) p[w] = __atomic_exchange_n(&pending[w], 0ull, __ATOMIC_ACQ_REL);
        for (int i = 0; i < TROPHIES; i++) {
            if (!(p[i / 64] >> (i % 64) & 1)) continue;
            SceNpTrophyHandle h = -1;
            SceNpTrophyId plat = -1;
            r = sceNpTrophyCreateHandle(&h);
            if (r >= 0) r = sceNpTrophyUnlockTrophy(ctx, h, i, &plat);
            if (h >= 0) sceNpTrophyDestroyHandle(h);
            plat_log(PLAT_LOG_INFO, "trophy %d: 0x%08x%s", i, (unsigned)r, plat >= 0 ? " (and the platinum)" : "");
        }
    }
    return 0;
}

void plat_trophy_unlock(int id)
{
    if (id >= TROPHIES) return;                 /* (below 0: only the set-up, for a test of the pack) */
    if (!started) {
        started = 1;
        wake = sceKernelCreateSema("lotr_trophy", 0, 0, 64, NULL);
        SceUID t = sceKernelCreateThread("lotr_trophy", trophy_main, 0x10000100, 0x10000, 0, 0, NULL);   /* (the default priority) */
        int r = t >= 0 ? sceKernelStartThread(t, 0, NULL) : t;
        if (wake < 0 || r < 0) {
            plat_log(PLAT_LOG_WARN, "trophies: no thread (semaphore 0x%08x, thread 0x%08x)", (unsigned)wake, (unsigned)r);
            return;
        }
    }
    if (id < 0) return;
    __atomic_or_fetch(&pending[id / 64], 1ull << (id % 64), __ATOMIC_ACQ_REL);
    if (wake >= 0) sceKernelSignalSema(wake, 1);
}
