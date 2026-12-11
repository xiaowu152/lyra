/* SPDX-License-Identifier: MIT */
/* lyra-store - the component catalogue as an ordinary X window.
 * store.c does the work; this only supplies a display and key events. */
#include "../src/types.h"
#include "../src/fb.h"
#include "../src/xui.h"

int store_run(int kbd);

int main(void) {
    if (xui_open("组件目录", 960, 680, "lyra-store") != 0) return 1;
    store_run(-1);
    xui_close();
    return 0;
}
