/* EXP VITA Updater (EXPV00002): installs an EXP VITA update while EXP VITA
 * is closed. Adapted from the VitaOS Updater (Mitchell Vizensky, GPLv3).
 *
 * An app cannot install over itself while it runs, so EXP VITA downloads the
 * update, unpacks it to ux0:data/EXPVITA/update/pkg (head.bin written, ready
 * for the system's installer) and opens this app. This app waits for EXP
 * VITA to close, installs the folder with the promoter (as VitaShell does),
 * writes how it went to ux0:data/EXPVITA/update/result.txt and opens EXP
 * VITA again. With nothing to install it says so and opens EXP VITA. */
#include <psp2/appmgr.h>
#include <psp2/ctrl.h>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/promoterutil.h>
#include <psp2/sysmodule.h>
#include <vita2d.h>

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define HOME "EXPV00001"
#define DIR "ux0:data/EXPVITA/update"
#define PKG DIR "/pkg"
#define PKG_PROMOTER "ux0:data/EXPVITA/update/pkg" /* the installer wants no "ux0:/" */
#define RESULT DIR "/result.txt"

static vita2d_pgf *font;
static char line1[96] = "Atualizando o EXP VITA", line2[160] = "Nao desligue o PS Vita.";

static void frame(void)
{
    vita2d_start_drawing();
    vita2d_set_clear_color(RGBA8(8, 18, 40, 255));
    vita2d_clear_screen();
    vita2d_pgf_draw_text(font, 60, 250, RGBA8(255, 255, 255, 255), 1.6f, line1);
    vita2d_pgf_draw_text(font, 60, 300, RGBA8(170, 190, 225, 255), 1.0f, line2);
    vita2d_end_drawing();
    vita2d_swap_buffers();
}

static void say(const char *a, const char *b)
{
    snprintf(line1, sizeof(line1), "%s", a);
    snprintf(line2, sizeof(line2), "%s", b);
    for (int i = 0; i < 3; ++i) frame();
}

static int exists(const char *p)
{
    SceIoStat st;
    return sceIoGetstat(p, &st) >= 0;
}

static void remove_tree(const char *dir)
{
    SceUID d = sceIoDopen(dir);
    if (d >= 0) {
        SceIoDirent e;
        char p[512];
        for (;;) {
            memset(&e, 0, sizeof(e));
            if (sceIoDread(d, &e) <= 0) break;
            snprintf(p, sizeof(p), "%s/%s", dir, e.d_name);
            if (SCE_S_ISDIR(e.d_stat.st_mode)) remove_tree(p);
            else sceIoRemove(p);
        }
        sceIoDclose(d);
    }
    sceIoRmdir(dir);
}

static void write_result(const char *text)
{
    SceUID fd = sceIoOpen(RESULT, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    if (fd >= 0) {
        sceIoWrite(fd, text, strlen(text));
        sceIoClose(fd);
    }
}

static int home_running(void)
{
    SceUID id = -1;
    return sceAppMgrGetIdByName(&id, HOME) >= 0 && id > 0;
}

/* The system's package installer, loaded and called exactly as EXP VITA
 * does it (source/platform/platform_vita.cpp), which is how VitaShell does it. */
static int load_paf(void)
{
    static uint32_t argp[] = {0x180000, 0xFFFFFFFF, 0xFFFFFFFF, 1, 0xFFFFFFFF, 0xFFFFFFFF};
    int result = -1;
    SceSysmoduleOpt option;
    memset(&option, 0, sizeof(option));
    option.flags = sizeof(option);
    option.result = &result;
    option.unused[0] = -1;
    option.unused[1] = -1;
    return sceSysmoduleLoadModuleInternalWithArg(SCE_SYSMODULE_INTERNAL_PAF, sizeof(argp), argp, &option);
}

static void unload_paf(void)
{
    SceSysmoduleOpt option;
    memset(&option, 0, sizeof(option));
    sceSysmoduleUnloadModuleInternalWithArg(SCE_SYSMODULE_INTERNAL_PAF, 0, NULL, &option);
}

static int promote(const char *folder)
{
    int code = load_paf();
    if (code < 0) return code;
    code = sceSysmoduleLoadModuleInternal(SCE_SYSMODULE_INTERNAL_PROMOTER_UTIL);
    if (code < 0) {
        unload_paf();
        return code;
    }
    code = scePromoterUtilityInit();
    if (code < 0) {
        sceSysmoduleUnloadModuleInternal(SCE_SYSMODULE_INTERNAL_PROMOTER_UTIL);
        unload_paf();
        return code;
    }
    code = scePromoterUtilityPromotePkgWithRif(folder, 1);
    scePromoterUtilityExit();
    sceSysmoduleUnloadModuleInternal(SCE_SYSMODULE_INTERNAL_PROMOTER_UTIL);
    unload_paf();
    return code;
}

int main(void)
{
    vita2d_init();
    font = vita2d_load_default_pgf();
    say("Atualizando o EXP VITA", "Esperando o EXP VITA fechar...");

    for (int i = 0; i < 50 && home_running(); ++i) sceKernelDelayThread(200 * 1000);

    if (home_running()) {
        write_result("erro: o EXP VITA nao fechou");
        say("O EXP VITA ainda esta aberto", "Feche o EXP VITA e abra o atualizador de novo.");
        sceKernelDelayThread(4 * 1000 * 1000);
    } else if (!exists(PKG "/sce_sys/param.sfo")) {
        write_result("nada para instalar");
        say("Nada para atualizar", "Abrindo o EXP VITA...");
        sceKernelDelayThread(1500 * 1000);
    } else {
        say("Atualizando o EXP VITA", "Nao desligue o PS Vita. Leva alguns segundos.");
        const int code = promote(PKG_PROMOTER);
        char text[64];
        if (code >= 0) {
            write_result("ok");
            say("EXP VITA atualizado", "Abrindo o EXP VITA...");
        } else {
            snprintf(text, sizeof(text), "erro 0x%08X", (unsigned)code);
            write_result(text);
            say("A atualizacao nao foi instalada", text);
            sceKernelDelayThread(4 * 1000 * 1000);
        }
        remove_tree(PKG); /* the promoter moved what it took; the rest goes */
    }

    if (exists("ux0:app/" HOME "/eboot.bin")) {
        sceAppMgrLaunchAppByUri(0xFFFFF, "psgm:play?titleid=" HOME);
    }
    sceKernelDelayThread(500 * 1000);
    vita2d_free_pgf(font);
    vita2d_fini();
    sceKernelExitProcess(0);
    return 0;
}
