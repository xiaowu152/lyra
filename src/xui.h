/* SPDX-License-Identifier: MIT */
/* xui - the four things a full-screen Lyra page needs in order to become
 * an ordinary X window.
 *
 * store.c, installer.c and the rest draw into g_fb with fill_rect and
 * draw_text.  This layer points g_fb at an XImage, turns X key presses
 * back into Linux input codes (the language those pages already speak)
 * and re-blits the last frame when the server asks for it.
 */
#ifndef LYRA_XUI_H
#define LYRA_XUI_H

/* opens a window, sets g_fb up to draw into it; 0 on success */
int  xui_open(const char *title, int w, int h, const char *res_name);
void xui_flush(void);
/* blocks until a key is pressed; returns a KEY_* code and sets *val to 1 */
int  xui_wait_key(int *val);
/* the printable character of the last key, 0 when there is none */
int  xui_char(void);
void xui_close(void);

#endif
