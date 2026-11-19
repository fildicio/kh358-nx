/* Copies the game's native data initializers into DS memory when their
 * module is loaded (see KHDAYS_DATA_INIT in compat/decomp_compat.h). The
 * entries are grouped by the linker between these two markers, in section
 * order ($a < $m < $z); it may pad between them with zeros, which is skipped. */
#include "../../compat/decomp_compat.h"
#include "runtime.h"
#include "window.h"

#include <string.h>

#ifdef KHDAYS_SWITCH
/* GNU ld merges every khdi input section into one contiguous run and bounds it with these
 * (the PC's $a/$z markers below are its linker's alphabetical grouping, which GNU ld has not);
 * the walk is the same, over the whole merged run. */
extern struct khdays_data_init __start_khdi[] __asm__("__start_khdi");
extern struct khdays_data_init __stop_khdi[] __asm__("__stop_khdi");
#define KHDAYS_INIT_FIRST (__start_khdi)
#define KHDAYS_INIT_LAST (__stop_khdi)
#else
#pragma section(".khdi$a", read, write)
#pragma section(".khdi$z", read, write)
__declspec(allocate(".khdi$a")) static struct khdays_data_init first_marker = {0, 0, 0, 0};
__declspec(allocate(".khdi$z")) static struct khdays_data_init last_marker = {0, 0, 0, 0};
#define KHDAYS_INIT_FIRST (&first_marker + 1)
#define KHDAYS_INIT_LAST (&last_marker)
#endif

void khdays_overlay_started(int id);

void khdays_data_init(int module)
{
    if (module >= 0) {
        khdays_overlay_started(module); /* an overlay: FS_StartOverlay (prepare.py HOOKS) */
    }
    for (const struct khdays_data_init *entry = KHDAYS_INIT_FIRST; entry < KHDAYS_INIT_LAST; ++entry) {
        if (entry->address != 0 && entry->module == module) {
            memcpy(KHDAYS_W(entry->address), entry->init, entry->size);
        }
    }
}
