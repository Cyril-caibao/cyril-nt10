/* desktop_shot.c — ring3 probe that triggers live NT10 desktop showcase scenes
 * and serial snapshot export of win32k's software primary surface.
 * Booted as \compat\python.exe by run_desktop_shot.sh. */
typedef unsigned int u32;
typedef unsigned short u16;
typedef unsigned long long u64;

extern u64 R3DesktopShowcase(u32 mode);
extern u64 R3DesktopSnapshot(u32 tag);
extern void r3_display(const u16 *chars, u32 len_bytes);
extern void r3_exit(u32 status) __attribute__((noreturn));

static const u16 s_start[] =
    u"[shot] NT10 desktop showcase 1=Notepad 2=StartMenu 3=FileExplorer\r\n";
static const u16 s_snap[] = u"[shot] snapshot exported\r\n";
static const u16 s_fail_scene[] = u"[shot] showcase FAIL status=1\r\n";
static const u16 s_fail_snap[] = u"[shot] snapshot FAIL status=2\r\n";
static const u16 s_pass[] = u"[shot] DESKTOP_SHOT_PASS\r\n";

int r3_main(void)
{
    u32 mode;
    r3_display(s_start, (u32)(sizeof(s_start) - 2));
    for (mode = 1; mode <= 3; mode++) {
        if (!R3DesktopShowcase(mode)) {
            r3_display(s_fail_scene, (u32)(sizeof(s_fail_scene) - 2));
            r3_exit(1);
        }
        if (!R3DesktopSnapshot(mode)) {
            r3_display(s_fail_snap, (u32)(sizeof(s_fail_snap) - 2));
            r3_exit(2);
        }
        r3_display(s_snap, (u32)(sizeof(s_snap) - 2));
    }
    r3_display(s_pass, (u32)(sizeof(s_pass) - 2));
    r3_exit(0);
    return 0;
}
