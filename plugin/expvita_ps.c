/* expvita_ps: EXP VITA as the Vita's home screen.
 *
 * Adapted from vitaos_ps by Mitchell Vizensky (VitaOS, GPLv3,
 * github.com/hotdog-face/VitaOS), with thanks. A user plugin loaded into
 * SceShell by taiHEN under *main; nothing under *KERNEL:
 *
 *     *main
 *     ur0:tai/expvita_ps.suprx
 *
 * It does two things, each with a file that turns it off:
 *  - When a game started from EXP VITA ends (closed, crashed or quit), EXP
 *    VITA opens again about 1.5 s later instead of leaving the player on
 *    LiveArea. EXP VITA writes ux0:data/EXPVITA/launch.flag just before it
 *    starts a game; a game started from its own bubble ends on LiveArea as
 *    always. Off: ux0:data/EXPVITA/return.off
 *  - About 15 s after the Vita starts, EXP VITA opens, never over an app
 *    that is already running. Off: ux0:data/EXPVITA/boot.off
 *
 * Holding L while the Vita starts skips every plugin, this one included.
 * What happened at the last power-on is in ux0:data/EXPVITA/boot.log. */
#include <taihen.h>
#include <psp2/appmgr.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/threadmgr.h>

#define HOME "EXPV00001"
#define DATA "ux0:data/EXPVITA/"
#define LAUNCH_FLAG DATA "launch.flag"
#define RETURN_OFF DATA "return.off"
#define BOOT_OFF DATA "boot.off"
#define BOOT_LOG DATA "boot.log"
#define TICK_MS 250

static volatile int running = 1;
static SceUID watch_thread = -1, boot_thread = -1;

static int file_exists(const char *p)
{
    SceIoStat st;
    return sceIoGetstat(p, &st) >= 0;
}

static int app_running(const char *tid)
{
    SceUID id = -1;
    return sceAppMgrGetIdByName(&id, tid) >= 0 && id > 0;
}

static int home_installed(void) { return file_exists("ux0:app/" HOME "/eboot.bin"); }

/* The non-system app running, other than EXP VITA: 1 with its title ID and
 * pid. *home is set when EXP VITA itself is running. */
static int running_game(char *tid, SceUID *pid, int *home)
{
    SceInt32 ids[8];
    int n = sceAppMgrGetRunningAppIdListForShell(ids, 8), found = 0;
    *home = 0;
    for (int i = 0; i < n && i < 8; ++i) {
        SceUID p = sceAppMgrGetProcessIdByAppIdForShell(ids[i]);
        char name[32];
        sceClibMemset(name, 0, sizeof(name));
        if (p <= 0 || sceAppMgrGetNameById(p, name) < 0 || !name[0]) continue;
        if (!sceClibStrncmp(name, "NPXS", 4)) continue; /* Settings, Music: not games */
        if (!sceClibStrncmp(name, HOME, 9)) { *home = 1; continue; }
        sceClibStrncpy(tid, name, 15);
        tid[15] = 0;
        *pid = p;
        found = 1;
    }
    return found;
}

/* A game suspended behind LiveArea can be missing from the running list, so
 * a game has ended only when neither its title ID nor its pid resolves. */
static int still_alive(const char *tid, SceUID pid)
{
    char name[32];
    if (app_running(tid)) return 1;
    return pid > 0 && sceAppMgrGetNameById(pid, name) >= 0;
}

/* The first launch after a game exits often only opens the LiveArea page; a
 * second one starts the app. Stops as soon as anything is running. */
static void launch_home(void)
{
    for (int attempt = 0; attempt < 2 && running; ++attempt) {
        if (!app_running(HOME)) sceAppMgrLaunchAppByUri(0xFFFFF, "psgm:play?titleid=" HOME);
        for (int i = 0; i < (attempt ? 20 : 6) && running; ++i) {
            sceKernelDelayThread(TICK_MS * 1000);
            char t[16];
            SceUID p;
            int h;
            if (app_running(HOME) || running_game(t, &p, &h)) return;
        }
    }
}

/* ---------- back to EXP VITA when its game ends ---------- */

static char armed[16];
static SceUID armed_pid;
static int gone_ticks;
static SceUInt64 flag_at;
static int armed_from_home;

static void return_tick(void)
{
    char tid[16];
    SceUID pid = -1;
    int home;
    if (file_exists(LAUNCH_FLAG)) {
        flag_at = sceKernelGetSystemTimeWide();
        sceIoRemove(LAUNCH_FLAG);
    }
    if (running_game(tid, &pid, &home)) {
        if (sceClibStrncmp(armed, tid, 16)) {
            sceClibMemcpy(armed, tid, sizeof(armed));
            armed_from_home = flag_at && sceKernelGetSystemTimeWide() - flag_at < 90ull * 1000 * 1000;
        }
        armed_pid = pid;
        gone_ticks = 0;
        return;
    }
    if (home) { armed[0] = 0; gone_ticks = 0; return; }
    if (!armed[0]) return;
    if (still_alive(armed, armed_pid)) { gone_ticks = 0; return; }
    /* 1.5 s with nothing running; RetroFlow's PSP launcher hands over to
     * Adrenaline, so that one gets longer. */
    int settle = sceClibStrncmp(armed, "RETROLNCR", 9) ? 6 : 24;
    if (++gone_ticks < settle) return;
    armed[0] = 0;
    gone_ticks = 0;
    if (!armed_from_home || !home_installed() || file_exists(RETURN_OFF)) return;
    launch_home();
}

static int watch(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    while (running) {
        sceKernelDelayThread(TICK_MS * 1000);
        return_tick();
    }
    return sceKernelExitDeleteThread(0);
}

/* ---------- open at power-on ---------- */

static void boot_log(const char *what, const char *tid, int v, int fresh)
{
    char line[96];
    int n = sceClibSnprintf(line, sizeof(line), "%3u s  %s %s %d\n",
                            (unsigned int)(sceKernelGetSystemTimeWide() >> 20), what,
                            tid ? tid : "-", v);
    SceUID fd = sceIoOpen(BOOT_LOG, SCE_O_WRONLY | SCE_O_CREAT | (fresh ? SCE_O_TRUNC : SCE_O_APPEND), 0666);
    if (fd >= 0) {
        sceIoWrite(fd, line, n);
        sceIoClose(fd);
    }
}

static int boot_start(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    boot_log("expvita_ps 1.0 loaded", 0, 0, 1);
    sceKernelDelayThread(15 * 1000 * 1000); /* the shell settles first */
    for (int attempt = 0; attempt < 12 && running; ++attempt) {
        char t[16] = "";
        SceUID p = -1;
        int h = 0;
        if (file_exists(BOOT_OFF)) { boot_log("off in Settings", 0, attempt, 0); break; }
        if (app_running(HOME)) { boot_log("EXP VITA already running", 0, attempt, 0); break; }
        if (running_game(t, &p, &h)) { boot_log("another app is running:", t, attempt, 0); break; }
        if (!home_installed()) { boot_log("EXP VITA is not installed", 0, attempt, 0); break; }
        boot_log("launching", HOME, attempt, 0);
        launch_home();
        if (app_running(HOME)) { boot_log("EXP VITA is up", 0, attempt, 0); break; }
        boot_log("launch did not take (lock screen?)", 0, attempt, 0);
        sceKernelDelayThread(10 * 1000 * 1000);
    }
    return sceKernelExitDeleteThread(0);
}

void _start() __attribute__((weak, alias("module_start")));
int module_start(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    watch_thread = sceKernelCreateThread("expvita_ps", watch, 0x10000100, 0x2000, 0, 0, NULL);
    if (watch_thread >= 0) sceKernelStartThread(watch_thread, 0, NULL);
    boot_thread = sceKernelCreateThread("expvita_boot", boot_start, 0x10000100, 0x4000, 0, 0, NULL);
    if (boot_thread >= 0) sceKernelStartThread(boot_thread, 0, NULL);
    return SCE_KERNEL_START_SUCCESS;
}

int module_stop(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    running = 0;
    SceUInt timeout = 500 * 1000;
    if (watch_thread >= 0) sceKernelWaitThreadEnd(watch_thread, NULL, &timeout);
    timeout = 500 * 1000;
    if (boot_thread >= 0) sceKernelWaitThreadEnd(boot_thread, NULL, &timeout);
    return SCE_KERNEL_STOP_SUCCESS;
}
