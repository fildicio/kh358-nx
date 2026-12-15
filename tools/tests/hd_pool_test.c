/* hd_pool.h's rule (hd_pool_smart): a full HD block is emptied only when a picture the frame draws has no
 * room, and not again for QUIET syncs after an emptying that still left one without. The 15 Dec session's
 * case: pictures nothing draws had no room at every sync and the block was emptied and refilled every sync
 * (200 ms of copying). tools/tests/hd_pool_test.sh builds it plain (must PASS) and with
 * -DHD_POOL_SABOTAGE_EVERY / -DHD_POOL_SABOTAGE_NOQUIET (each must FAIL). */
#include <stdio.h>

#include "hd_pool.h"

static int failures;
#define CHECK(c)                                                                            \
    do {                                                                                    \
        if (!(c)) {                                                                         \
            if (failures < 20) fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            ++failures;                                                                     \
        }                                                                                   \
    } while (0)

int main(void)
{
    KhdaysHdPool s = {0};
    unsigned sync, empties = 0;
    /* everything fits: never */
    CHECK(!khdays_hd_pool_empty_now(&s, 1, 0, 0));
    /* the session: 40 pictures kept with no room, none drawn: 1000 syncs, no emptying */
    for (sync = 1; sync <= 1000; ++sync) empties += khdays_hd_pool_empty_now(&s, sync, 40, 0);
    CHECK(empties == 0);
    /* a drawn picture has no room: empty at once; the refill placed it (still 0): empty again when it recurs */
    CHECK(khdays_hd_pool_empty_now(&s, 1001, 40, 1));
    khdays_hd_pool_emptied(&s, 1001, 0);
    CHECK(khdays_hd_pool_empty_now(&s, 1002, 40, 1));
    /* the refill could not place it (the block is too small): quiet for 30 syncs, then again */
    khdays_hd_pool_emptied(&s, 1002, 1);
    empties = 0;
    for (sync = 1003; sync < 1002 + KHDAYS_HD_POOL_QUIET_SYNCS; ++sync) empties += khdays_hd_pool_empty_now(&s, sync, 40, 1);
    CHECK(empties == 0);
    CHECK(khdays_hd_pool_empty_now(&s, 1002 + KHDAYS_HD_POOL_QUIET_SYNCS, 40, 1));
    if (failures) {
        fprintf(stderr, "hd_pool_test: %d FAILED\n", failures);
        return 1;
    }
    printf("hd_pool_test: PASS\n");
    return 0;
}
