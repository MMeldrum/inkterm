/*
 * inkterm - a low-latency terminal for jailbroken Kindles.
 *
 *   libvterm  interprets the program's output (VT100/xterm escape codes) into a cell grid
 *   inkdisplay  pushes changed cells to the e-ink panel (A2 while typing, GL16 cleanup when idle)
 *
 * Usage (as root on the Kindle):
 *   inkterm [options] [-- command args...]      default command: /bin/sh
 *
 *   -k auto|/dev/input/eventN   read a keyboard directly (e.g. Bluetooth). "auto" finds one
 *                               and keeps looking if it disconnects. Keys are grabbed so the
 *                               Kindle UI doesn't also receive them.
 *   -T FILE                     TrueType/OpenType monospace font to use (e.g. what kterm uses);
 *                               without it, FBInk's built-in bitmap font is used
 *   -B FILE                     bold version of the -T font, for bold text
 *   -I FILE, -J FILE            italic and bold italic versions
 *   -P PT                       size of that font in points (default 8)
 *   -C N                        instead of -P: size the font so N columns fit across the screen's short
 *                               side (same physical size in portrait and landscape; kterm's default is 48)
 *   -s N                        bitmap font scaling (bigger N = bigger text, fewer cells)
 *   -r N                        rotate the screen while running, in quarter turns from the Kindle's
 *                               current orientation: 1 and 3 = the two landscape ways, 2 = upside down
 *                               (restored on exit)
 *   -f N                        FBInk font index
 *   -t TERM                     TERM for the child (default xterm-256color)
 *   -x auto|/dev/input/eventN   touchscreen: two-finger tap opens the menu, taps choose items
 *   -X FIXES                    touch mapping fixes, comma-separated: swap, invx, invy, rot1-3
 *   -D                          log touches (raw and mapped), to calibrate -X
 *   -S FILE                     where the menu saves rotation / text size (read by the launcher)
 *   -d                          dark mode (white text on black)
 *   -n                          no visual bell (by default the screen flashes inverted on Ctrl-G / BEL)
 *   -K LAYOUT                   keyboard layout for -k: us (default), uk (PC), uk-mac (Apple UK)
 *   -c MS                       idle time before the cleanup refresh (default 1500)
 *   -w WFM                      refresh mode for small updates (typing): A2 (default), DU, GL16, GC16, REAGL, AUTO
 *   -W WFM                      refresh mode for large updates (scrolling, redraws): GC16 (default), ...
 *   -l F                        an update is large if it covers at least this fraction of the terminal (0.25)
 *   -g N                        do a full flashing refresh at the next idle once N screens' worth of
 *                               fast (A2) updates have built up, e.g. from scrolling (default 2; 0 = never)
 *   -p                          pause the Kindle framework (cvm) while running (older firmware only;
 *                               the KUAL launcher handles the UI on current firmware)
 *   -F                          just do one full flashing refresh of whatever is on screen, then exit
 *   -M TEXT                     clear the screen, show TEXT in the middle, then exit
 *   -V                          print the version and exit
 *
 * Keys from the controlling terminal (e.g. the SSH session you started it from) are also
 * passed through, which is handy for testing. F11 opens the menu (rotate, text size, refresh,
 * exit); F12 does a full flashing refresh.
 *
 * Examples:
 *   inkterm -k auto -s 2
 *   inkterm -k auto -- mosh you@laptop
 *   inkterm -k auto -- ssh you@laptop        (dropbear's client may be called dbclient)
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <limits.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <pty.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include <vterm.h>

#include "fbink.h"
#include "inkdisplay.h"

#ifndef INKTERM_VERSION
#define INKTERM_VERSION "dev"
#endif

/* ---------- state ---------- */

static VTerm       *vt;
static VTermScreen *vts;
static int          rows, cols;
static VTermPos     cursor;
static int          cursor_visible = 1;
static int          pty_fd         = -1;
static volatile sig_atomic_t stop_flag;

static ink_options opt; /* display options; the menu changes them at runtime */
static pid_t       child_pid;
static const char *state_path; /* -S: where the menu saves rotation / text size */

static struct termios saved_tio;
static int            stdin_is_tty, tty_raw;

/* ---------- rendering: libvterm cell -> inkdisplay cell ---------- */

static int is_dark(const VTermColor *c_in)
{
	VTermColor c = *c_in;
	vterm_screen_convert_color_to_rgb(vts, &c);
	/* perceived luminance, 0-255 */
	int lum = (299 * c.rgb.red + 587 * c.rgb.green + 114 * c.rgb.blue) / 1000;
	return lum < 128;
}

static void render_cell(int row, int col)
{
	VTermScreenCell cell;
	VTermPos        pos = { .row = row, .col = col };
	if (!vterm_screen_get_cell(vts, pos, &cell))
		return;

	uint32_t cp = cell.chars[0];
	if (cp == 0 || cp == (uint32_t) -1)
		cp = ' ';

	/* The panel is black on white. Reverse video, or a dark background colour
	 * (status bars, selections), is shown as inverted cells. */
	int inverse = cell.attrs.reverse ? 1 : 0;
	if (!VTERM_COLOR_IS_DEFAULT_BG(&cell.bg) && is_dark(&cell.bg))
		inverse ^= 1;
	if (cursor_visible && row == cursor.row && col == cursor.col)
		inverse ^= 1;

	uint8_t attr = inverse ? INK_ATTR_INVERSE : 0;
	if (cell.attrs.bold)
		attr |= INK_ATTR_BOLD;
	if (cell.attrs.italic)
		attr |= INK_ATTR_ITALIC;
	if (cell.attrs.underline)
		attr |= INK_ATTR_UNDERLINE;
	ink_put(row, col, cp, attr);
}

static int cb_damage(VTermRect rect, void *user)
{
	(void) user;
	for (int r = rect.start_row; r < rect.end_row; r++)
		for (int c = rect.start_col; c < rect.end_col; c++)
			render_cell(r, c);
	return 1;
}

static int cb_movecursor(VTermPos pos, VTermPos oldpos, int visible, void *user)
{
	(void) user;
	cursor         = pos;
	cursor_visible = visible;
	render_cell(oldpos.row, oldpos.col);
	render_cell(pos.row, pos.col);
	return 1;
}

static int cb_settermprop(VTermProp prop, VTermValue *val, void *user)
{
	(void) user;
	if (prop == VTERM_PROP_CURSORVISIBLE) {
		cursor_visible = val->boolean;
		render_cell(cursor.row, cursor.col);
	}
	return 1;
}

static int visual_bell = 1;
static int cb_bell(void *user)
{
	(void) user;
	if (visual_bell)
		ink_bell();
	return 1;
}

static VTermScreenCallbacks screen_cbs = {
	.bell        = cb_bell,
	.damage      = cb_damage,
	.movecursor  = cb_movecursor,
	.settermprop = cb_settermprop,
};

/* Bytes libvterm generates (key presses, terminal replies) go to the child. */
static void cb_output(const char *s, size_t len, void *user)
{
	(void) user;
	while (len > 0) {
		ssize_t n = write(pty_fd, s, len);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			return;
		}
		s += n;
		len -= (size_t) n;
	}
}

/* ---------- evdev keyboard (Bluetooth etc.) ---------- */

static int  kbd_fd = -1;
static char kbd_path_opt[256];
static int  mod_shift, mod_ctrl, mod_alt;

/* US layout */
static const char key_plain[KEY_MAX + 1] = {
	[KEY_1] = '1', [KEY_2] = '2', [KEY_3] = '3', [KEY_4] = '4', [KEY_5] = '5',
	[KEY_6] = '6', [KEY_7] = '7', [KEY_8] = '8', [KEY_9] = '9', [KEY_0] = '0',
	[KEY_MINUS] = '-', [KEY_EQUAL] = '=', [KEY_Q] = 'q', [KEY_W] = 'w', [KEY_E] = 'e',
	[KEY_R] = 'r', [KEY_T] = 't', [KEY_Y] = 'y', [KEY_U] = 'u', [KEY_I] = 'i',
	[KEY_O] = 'o', [KEY_P] = 'p', [KEY_LEFTBRACE] = '[', [KEY_RIGHTBRACE] = ']',
	[KEY_A] = 'a', [KEY_S] = 's', [KEY_D] = 'd', [KEY_F] = 'f', [KEY_G] = 'g',
	[KEY_H] = 'h', [KEY_J] = 'j', [KEY_K] = 'k', [KEY_L] = 'l', [KEY_SEMICOLON] = ';',
	[KEY_APOSTROPHE] = '\'', [KEY_GRAVE] = '`', [KEY_BACKSLASH] = '\\', [KEY_Z] = 'z',
	[KEY_X] = 'x', [KEY_C] = 'c', [KEY_V] = 'v', [KEY_B] = 'b', [KEY_N] = 'n',
	[KEY_M] = 'm', [KEY_COMMA] = ',', [KEY_DOT] = '.', [KEY_SLASH] = '/',
	[KEY_SPACE] = ' ', [KEY_102ND] = '\\',
};
static const char key_shifted[KEY_MAX + 1] = {
	[KEY_1] = '!', [KEY_2] = '@', [KEY_3] = '#', [KEY_4] = '$', [KEY_5] = '%',
	[KEY_6] = '^', [KEY_7] = '&', [KEY_8] = '*', [KEY_9] = '(', [KEY_0] = ')',
	[KEY_MINUS] = '_', [KEY_EQUAL] = '+', [KEY_LEFTBRACE] = '{', [KEY_RIGHTBRACE] = '}',
	[KEY_SEMICOLON] = ':', [KEY_APOSTROPHE] = '"', [KEY_GRAVE] = '~',
	[KEY_BACKSLASH] = '|', [KEY_COMMA] = '<', [KEY_DOT] = '>', [KEY_SLASH] = '?',
	[KEY_SPACE] = ' ', [KEY_102ND] = '|',
};

/* Active layout: the US tables above, with per-layout overrides. Unicode, so £ € § ¬ work. */
static uint32_t km_plain[KEY_MAX + 1], km_shift[KEY_MAX + 1];
static uint32_t km_alt[KEY_MAX + 1]; /* characters typed with AltGr (PC) or Option (Mac); 0 = none */
static int      km_altgr_is_right_alt;  /* PC layouts: right Alt is AltGr; left Alt stays Meta */
static int      km_option_is_alt;       /* Mac layouts: Alt (Option) + key types km_alt if defined */
static int      mod_altgr;

static int keymap_init(const char *name)
{
	km_altgr_is_right_alt = 0;
	km_option_is_alt      = 0;
	for (int i = 0; i <= KEY_MAX; i++) {
		km_plain[i] = (unsigned char) key_plain[i];
		km_shift[i] = (unsigned char) key_shifted[i];
		km_alt[i]   = 0;
	}
	if (!name || !*name || strcmp(name, "us") == 0)
		return 0;
	if (strcmp(name, "uk") == 0) { /* UK PC (ISO) */
		km_shift[KEY_2]          = '"';
		km_shift[KEY_3]          = 0x00A3; /* £ */
		km_shift[KEY_APOSTROPHE] = '@';
		km_shift[KEY_GRAVE]      = 0x00AC; /* ¬ */
		km_plain[KEY_BACKSLASH]  = '#';    /* the key beside Enter */
		km_shift[KEY_BACKSLASH]  = '~';
		km_plain[KEY_102ND]      = '\\'; /* the key beside left Shift */
		km_shift[KEY_102ND]      = '|';
		km_alt[KEY_4]            = 0x20AC; /* AltGr+4 = € */
		km_altgr_is_right_alt    = 1;
		return 0;
	}
	if (strcmp(name, "uk-mac") == 0) { /* Apple UK (ISO) */
		km_shift[KEY_3]     = 0x00A3; /* £ */
		km_plain[KEY_102ND] = 0x00A7; /* § ± (the key left of 1 on Apple ISO keyboards) */
		km_shift[KEY_102ND] = 0x00B1;
		km_alt[KEY_3]       = '#';    /* Option+3 */
		km_alt[KEY_2]       = 0x20AC; /* Option+2 = € */
		km_option_is_alt    = 1;
		return 0;
	}
	return -1;
}

static int test_bit(const unsigned long *bits, int bit)
{
	return (bits[bit / (8 * sizeof(long))] >> (bit % (8 * sizeof(long)))) & 1;
}

/* A device counts as a keyboard if it has letter keys and a space bar. */
static int looks_like_keyboard(int fd)
{
	unsigned long keys[(KEY_MAX + 1) / (8 * sizeof(long)) + 1];
	memset(keys, 0, sizeof(keys));
	if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keys)), keys) < 0)
		return 0;
	return test_bit(keys, KEY_A) && test_bit(keys, KEY_Z) && test_bit(keys, KEY_SPACE);
}

/* Caps Lock light. While inkterm holds the keyboard exclusively the kernel no longer drives its
 * lights, so inkterm sets the Caps Lock light itself to match its own Caps Lock state. */
static void set_caps_led(int fd, int on)
{
	struct input_event ev[2];
	memset(ev, 0, sizeof(ev));
	ev[0].type  = EV_LED;
	ev[0].code  = LED_CAPSL;
	ev[0].value = on ? 1 : 0;
	ev[1].type  = EV_SYN;
	ev[1].code  = SYN_REPORT;
	if (write(fd, ev, sizeof(ev)) < 0) {
		/* read-only or no LED: nothing to do */
	}
}

static int caps_lock; /* defined here so kbd_opened can reset it */
static void kbd_opened(int fd)
{
	caps_lock = 0; /* start with Caps Lock off, light included */
	set_caps_led(fd, 0);
}

/* Ask for key event timestamps on CLOCK_MONOTONIC, to compare with the display's clock. */
static int kbd_mono_clock;
static void set_mono_clock(int fd)
{
	int clk        = CLOCK_MONOTONIC;
	kbd_mono_clock = ioctl(fd, EVIOCSCLOCKID, &clk) == 0;
}

static int open_keyboard(void)
{
	char path[300];
	if (strcmp(kbd_path_opt, "auto") != 0) {
		int fd = open(kbd_path_opt, O_RDWR | O_NONBLOCK | O_CLOEXEC);
		if (fd < 0)
			fd = open(kbd_path_opt, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		if (fd >= 0) {
			ioctl(fd, EVIOCGRAB, 1);
			set_mono_clock(fd);
			kbd_opened(fd);
		}
		return fd;
	}
	DIR *d = opendir("/dev/input");
	if (!d)
		return -1;
	struct dirent *e;
	int            found = -1;
	while ((e = readdir(d)) && found < 0) {
		if (strncmp(e->d_name, "event", 5) != 0)
			continue;
		snprintf(path, sizeof(path), "/dev/input/%s", e->d_name);
		int fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
		if (fd < 0)
			fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		if (fd < 0)
			continue;
		if (looks_like_keyboard(fd)) {
			ioctl(fd, EVIOCGRAB, 1);
			set_mono_clock(fd);
			kbd_opened(fd);
			found = fd;
			fprintf(stderr, "inkterm: keyboard %s\n", path);
		} else {
			close(fd);
		}
	}
	closedir(d);
	return found;
}

static void close_keyboard(void)
{
	if (kbd_fd >= 0) {
		set_caps_led(kbd_fd, 0); /* leave the light off, as the Kindle doesn't use Caps Lock */
		ioctl(kbd_fd, EVIOCGRAB, 0);
		close(kbd_fd);
		kbd_fd = -1;
	}
	mod_shift = mod_ctrl = mod_alt = 0;
}

/* ---------- menu (F11, or two-finger tap) ---------- */

enum { MI_ROTATE, MI_LARGER, MI_SMALLER, MI_LIGHT_UP, MI_LIGHT_DOWN, MI_DARK, MI_REFRESH, MI_EXIT, MI_CLOSE,
       MENU_N };
static const char *menu_items[MENU_N] = { "Rotate (quarter turn)", "Larger text",  "Smaller text",
					  "Light brighter",        "Light dimmer", "Dark mode",
					  "Full refresh",          "Exit inkterm", "Close menu" };

/* Frontlight, through the Kindle's power daemon (independent of the framework, so it works while
 * the UI is frozen). Returns -1 if unavailable. */
static int powerd_get(const char *prop)
{
	char cmd[96], b[32] = "";
	snprintf(cmd, sizeof(cmd), "lipc-get-prop com.lab126.powerd %s 2>/dev/null", prop);
	FILE *p = popen(cmd, "r");
	if (!p)
		return -1;
	int v = -1;
	if (fgets(b, sizeof(b), p)) {
		char *q = b;
		while (*q && (*q < '0' || *q > '9'))
			q++;
		if (*q)
			v = atoi(q);
	}
	pclose(p);
	return v;
}

static void light_step(int brighter)
{
	int cur = powerd_get("flIntensity");
	if (cur < 0)
		return;
	int max  = powerd_get("flMaxIntensity");
	max      = max > 0 ? max : 24;
	int step = max >= 16 ? 2 : 1;
	int v    = cur + (brighter ? step : -step);
	v        = v < 0 ? 0 : v > max ? max : v;
	char cmd[96];
	snprintf(cmd, sizeof(cmd), "lipc-set-prop com.lab126.powerd flIntensity %d 2>/dev/null", v);
	if (system(cmd) != 0)
		fprintf(stderr, "inkterm: couldn't set the frontlight\n");
}
static int menu_open, menu_sel;
static int menu_r0, menu_c0, menu_h, menu_w; /* where it is, in cells (for touch) */

static void menu_line(uint32_t *cp, uint8_t *at, int w, int line, const char *text, uint8_t attr)
{
	for (int c = 0; c < w; c++) {
		cp[line * w + c] = ' ';
		at[line * w + c] = attr;
	}
	for (int c = 1, i = 0; text[i] && c < w - 1; c++, i++)
		cp[line * w + c] = (unsigned char) text[i];
}

/* Battery percentage (-1 if unknown) and whether it's charging: kernel power_supply first,
 * then the Kindle's powerd. */
static int battery_level(int *charging)
{
	*charging = 0;
	DIR *d = opendir("/sys/class/power_supply");
	struct dirent *e;
	int level = -1;
	while (d && (e = readdir(d)) && level < 0) {
		if (e->d_name[0] == '.')
			continue;
		char path[320];
		snprintf(path, sizeof(path), "/sys/class/power_supply/%s/capacity", e->d_name);
		FILE *f = fopen(path, "r");
		if (!f)
			continue;
		if (fscanf(f, "%d", &level) != 1)
			level = -1;
		fclose(f);
		snprintf(path, sizeof(path), "/sys/class/power_supply/%s/status", e->d_name);
		if ((f = fopen(path, "r"))) {
			char st[32] = "";
			if (fgets(st, sizeof(st), f) && strncmp(st, "Charging", 8) == 0)
				*charging = 1;
			fclose(f);
		}
	}
	if (d)
		closedir(d);
	if (level < 0) {
		FILE *p = popen("lipc-get-prop com.lab126.powerd battLevel 2>/dev/null", "r");
		if (p) {
			char b[32] = "";
			if (fgets(b, sizeof(b), p)) {
				char *q = b;
				while (*q && (*q < '0' || *q > '9'))
					q++;
				if (*q)
					level = atoi(q);
			}
			pclose(p);
		}
	}
	return level >= 0 && level <= 100 ? level : -1;
}

static void menu_draw(void)
{
	int w = 30 < cols ? 30 : cols;
	int h = MENU_N + 4 < rows ? MENU_N + 4 : rows;
	uint32_t cp[34 * 16];
	uint8_t  at[34 * 16];
	char     line[64];
	/* every line of the box starts blank, so nothing uninitialised can show */
	for (int l = 0; l < h; l++)
		menu_line(cp, at, w, l, "", INK_ATTR_INVERSE);
	/* title line: name on the left, battery and time on the right */
	char      status[32] = "";
	int       charging, batt = battery_level(&charging);
	time_t    now        = time(NULL);
	struct tm tm;
	localtime_r(&now, &tm);
	if (batt >= 0)
		snprintf(status, sizeof(status), "%d%%%s  %02d:%02d", batt, charging ? "+" : "", tm.tm_hour, tm.tm_min);
	else
		snprintf(status, sizeof(status), "%02d:%02d", tm.tm_hour, tm.tm_min);
	snprintf(line, sizeof(line), "%-*s%s", w - 2 - (int) strlen(status) > 0 ? w - 2 - (int) strlen(status) : 0,
		 "inkterm " INKTERM_VERSION, status);
	menu_line(cp, at, w, 0, line, INK_ATTR_INVERSE | INK_ATTR_BOLD);
	menu_line(cp, at, w, 1, "", INK_ATTR_INVERSE);
	int light = powerd_get("flIntensity");
	for (int i = 0; i < MENU_N && i + 2 < h - 1; i++) {
		if ((i == MI_LIGHT_UP || i == MI_LIGHT_DOWN) && light >= 0)
			snprintf(line, sizeof(line), "%d  %s (%d)", i + 1, menu_items[i], light);
		else if (i == MI_DARK)
			snprintf(line, sizeof(line), "%d  %s: %s", i + 1, menu_items[i], opt.dark ? "on" : "off");
		else
			snprintf(line, sizeof(line), "%d  %s", i + 1, menu_items[i]);
		menu_line(cp, at, w, i + 2, line, i == menu_sel ? INK_ATTR_BOLD : INK_ATTR_INVERSE);
	}
	menu_line(cp, at, w, h - 1, "Up/Down, Enter. Esc closes", INK_ATTR_INVERSE);
	menu_h  = h;
	menu_w  = w;
	menu_r0 = (rows - h) / 2;
	menu_c0 = (cols - w) / 2;
	ink_overlay_show(menu_r0, menu_c0, h, w, cp, at);
	ink_flush();
}

static void menu_close(void)
{
	menu_open = 0;
	ink_overlay_hide();
	ink_flush();
}

static void save_state(void)
{
	if (!state_path)
		return;
	FILE *f = fopen(state_path, "w");
	if (!f)
		return;
	fprintf(f, "# written by inkterm's menu; used when inkterm is started without explicit settings\n");
	fprintf(f, "STATE_ROT=%u\n", opt.set_rotation ? (unsigned) opt.rotation : 0u);
	fprintf(f, "STATE_DARK=%d\n", opt.dark ? 1 : 0);
	if (opt.ot_font && opt.ot_fit_cols > 0)
		fprintf(f, "STATE_COLS=%d\n", opt.ot_fit_cols);
	else if (opt.ot_font)
		fprintf(f, "STATE_PT=%g\n", (double) (opt.ot_size_pt > 0 ? opt.ot_size_pt : 8.0f));
	else
		fprintf(f, "STATE_SIZE=%u\n", (unsigned) opt.fontmult);
	fclose(f);
}

/* Apply changed display options: reopen the display, resize the terminal (the program gets SIGWINCH). */
static void reconfigure(void)
{
	if (ink_reopen(&opt) != 0) {
		fprintf(stderr, "inkterm: could not reopen the display\n");
		stop_flag = 1;
		return;
	}
	ink_size(&rows, &cols);
	vterm_set_size(vt, rows, cols);
	struct winsize ws = { .ws_row = (unsigned short) rows, .ws_col = (unsigned short) cols };
	ioctl(pty_fd, TIOCSWINSZ, &ws);
	ink_clear();
	for (int r = 0; r < rows; r++)
		for (int c = 0; c < cols; c++)
			render_cell(r, c);
	ink_flush();
	save_state();
	fprintf(stderr, "inkterm: now %d x %d cells\n", cols, rows);
}

static void text_size(int larger)
{
	if (opt.ot_font && opt.ot_fit_cols > 0) {
		int c = opt.ot_fit_cols + (larger ? -4 : 4);
		opt.ot_fit_cols = c < 16 ? 16 : c > 160 ? 160 : c;
	} else if (opt.ot_font) {
		float pt = (opt.ot_size_pt > 0 ? opt.ot_size_pt : 8.0f) + (larger ? 1.0f : -1.0f);
		opt.ot_size_pt = pt < 4 ? 4 : pt > 40 ? 40 : pt;
	} else {
		int m = (opt.fontmult ? opt.fontmult : 2) + (larger ? 1 : -1);
		opt.fontmult = (uint8_t) (m < 1 ? 1 : m > 8 ? 8 : m);
	}
	reconfigure();
}

static void menu_activate(int item)
{
	/* light: stay in the menu so it can be pressed repeatedly */
	if (item == MI_LIGHT_UP || item == MI_LIGHT_DOWN) {
		menu_sel = item;
		light_step(item == MI_LIGHT_UP);
		menu_draw();
		return;
	}
	menu_close();
	switch (item) {
	case MI_ROTATE:
		opt.set_rotation = true;
		opt.rotation     = (uint8_t) ((opt.rotation + 1) & 3);
		reconfigure();
		break;
	case MI_LARGER: text_size(1); break;
	case MI_SMALLER: text_size(0); break;
	case MI_DARK:
		opt.dark = !opt.dark;
		reconfigure();
		break;
	case MI_REFRESH: ink_full_refresh(); break;
	case MI_EXIT: kill(child_pid, SIGHUP); break; /* the shell exits, then so do we */
	default: break;
	}
}

static void menu_toggle(void)
{
	if (menu_open) {
		menu_close();
	} else {
		menu_open = 1;
		menu_sel  = 0;
		menu_draw();
	}
}

/* Keys while the menu is open (they don't reach the program). */
static void menu_key(int code)
{
	switch (code) {
	case KEY_UP: menu_sel = (menu_sel + MENU_N - 1) % MENU_N; menu_draw(); break;
	case KEY_DOWN: case KEY_TAB: menu_sel = (menu_sel + 1) % MENU_N; menu_draw(); break;
	case KEY_ENTER: case KEY_KPENTER: case KEY_SPACE: menu_activate(menu_sel); break;
	case KEY_ESC: case KEY_F11: case KEY_Q: menu_close(); break;
	default:
		if (code >= KEY_1 && code < KEY_1 + MENU_N)
			menu_activate(code - KEY_1);
	}
}

/* Same, for escape sequences arriving on stdin (testing over SSH). Returns 1 if consumed. */
static int menu_stdin(const char *b, size_t n)
{
	if (n == 5 && memcmp(b, "\033[23~", 5) == 0) { /* F11 */
		menu_toggle();
		return 1;
	}
	if (!menu_open)
		return 0;
	if (n == 3 && memcmp(b, "\033[A", 3) == 0) menu_key(KEY_UP);
	else if (n == 3 && memcmp(b, "\033[B", 3) == 0) menu_key(KEY_DOWN);
	else if (n == 1 && (b[0] == '\r' || b[0] == '\n')) menu_key(KEY_ENTER);
	else if (n == 1 && (b[0] == '\033' || b[0] == 'q')) menu_key(KEY_ESC);
	else if (n == 1 && b[0] >= '1' && b[0] < '1' + MENU_N) menu_activate(b[0] - '1');
	return 1; /* anything else is ignored while the menu is open */
}

static void handle_key(int code, int value)
{
	int down = value != 0; /* 1 = press, 2 = auto-repeat, 0 = release */
	switch (code) {
	case KEY_LEFTSHIFT: case KEY_RIGHTSHIFT: mod_shift = down; return;
	case KEY_LEFTCTRL:  case KEY_RIGHTCTRL:  mod_ctrl  = down; return;
	case KEY_RIGHTALT:
		if (km_altgr_is_right_alt) {
			mod_altgr = down;
			return;
		}
		mod_alt = down;
		return;
	case KEY_LEFTALT: mod_alt = down; return;
	case KEY_CAPSLOCK:
		if (value == 1) {
			caps_lock = !caps_lock;
			if (kbd_fd >= 0)
				set_caps_led(kbd_fd, caps_lock);
		}
		return;
	}
	if (!down)
		return;
	if (code == KEY_F11 && !menu_open) {
		menu_toggle();
		return;
	}
	if (menu_open) {
		menu_key(code);
		return;
	}

	VTermModifier mod = VTERM_MOD_NONE;
	if (mod_shift) mod |= VTERM_MOD_SHIFT;
	if (mod_ctrl)  mod |= VTERM_MOD_CTRL;
	if (mod_alt)   mod |= VTERM_MOD_ALT;

	VTermKey k = VTERM_KEY_NONE;
	switch (code) {
	case KEY_ENTER: case KEY_KPENTER: k = VTERM_KEY_ENTER; break;
	case KEY_TAB:       k = VTERM_KEY_TAB; break;
	case KEY_BACKSPACE: k = VTERM_KEY_BACKSPACE; break;
	case KEY_ESC:       k = VTERM_KEY_ESCAPE; break;
	case KEY_UP:        k = VTERM_KEY_UP; break;
	case KEY_DOWN:      k = VTERM_KEY_DOWN; break;
	case KEY_LEFT:      k = VTERM_KEY_LEFT; break;
	case KEY_RIGHT:     k = VTERM_KEY_RIGHT; break;
	case KEY_INSERT:    k = VTERM_KEY_INS; break;
	case KEY_DELETE:    k = VTERM_KEY_DEL; break;
	case KEY_HOME:      k = VTERM_KEY_HOME; break;
	case KEY_END:       k = VTERM_KEY_END; break;
	case KEY_PAGEUP:    k = VTERM_KEY_PAGEUP; break;
	case KEY_PAGEDOWN:  k = VTERM_KEY_PAGEDOWN; break;
	case KEY_F1: case KEY_F2: case KEY_F3: case KEY_F4: case KEY_F5:
	case KEY_F6: case KEY_F7: case KEY_F8: case KEY_F9: case KEY_F10:
		k = VTERM_KEY_FUNCTION(code - KEY_F1 + 1); break;
	case KEY_F12:
		ink_full_refresh(); /* reserved: manual de-ghost */
		return;
	}
	if (k != VTERM_KEY_NONE) {
		vterm_keyboard_key(vt, k, mod);
		return;
	}

	if (code < 0 || code > KEY_MAX || !km_plain[code])
		return;
	/* AltGr (PC) or Option (Mac) characters, e.g. € or # on UK layouts */
	if (km_alt[code] && ((mod_altgr && km_altgr_is_right_alt) || (mod_alt && km_option_is_alt))) {
		vterm_keyboard_unichar(vt, km_alt[code], mod & ~(VTERM_MOD_SHIFT | VTERM_MOD_ALT));
		return;
	}
	uint32_t ch        = km_plain[code];
	int      is_letter = ch >= 'a' && ch <= 'z';
	int      shifted   = mod_shift ^ (is_letter && caps_lock);
	if (shifted)
		ch = is_letter ? ch - 'a' + 'A' : km_shift[code];
	if (!ch)
		return;
	/* The shift is already applied to the character, so don't send it as a modifier too. */
	vterm_keyboard_unichar(vt, ch, mod & ~VTERM_MOD_SHIFT);
}

static int is_modifier(int code)
{
	switch (code) {
	case KEY_LEFTSHIFT: case KEY_RIGHTSHIFT: case KEY_LEFTCTRL: case KEY_RIGHTCTRL:
	case KEY_LEFTALT: case KEY_RIGHTALT: case KEY_CAPSLOCK: case KEY_LEFTMETA: case KEY_RIGHTMETA:
		return 1;
	}
	return 0;
}

static void read_keyboard(void)
{
	struct input_event ev[64];
	for (;;) {
		ssize_t n = read(kbd_fd, ev, sizeof(ev));
		if (n < 0) {
			if (errno == EAGAIN || errno == EINTR)
				return;
			fprintf(stderr, "inkterm: keyboard disconnected\n");
			close_keyboard();
			return;
		}
		for (size_t i = 0; i < (size_t) n / sizeof(ev[0]); i++)
			if (ev[i].type == EV_KEY) {
				if (ev[i].value != 0 && !is_modifier(ev[i].code)) {
					struct timespec t;
					if (kbd_mono_clock) {
						t.tv_sec  = ev[i].input_event_sec;
						t.tv_nsec = (long) ev[i].input_event_usec * 1000L;
					} else {
						clock_gettime(CLOCK_MONOTONIC, &t);
					}
					ink_note_input(&t);
				}
				handle_key(ev[i].code, ev[i].value);
			}
		if ((size_t) n < sizeof(ev))
			return;
	}
}

/* ---------- touchscreen: two-finger tap opens the menu, taps choose items ---------- */

static int  touch_fd = -1;
static char touch_path_opt[256];
static int  t_minx, t_maxx = 1, t_miny, t_maxy = 1;
static int  t_swap, t_invx, t_invy, t_rot_extra, t_debug; /* -X / -D: mapping fixes and logging */

#define TSLOTS 10
static struct {
	int active, x, y;
	int sx, sy; /* where it went down; INT_MIN until known */
} tslot[TSLOTS];
static int tcur; /* current MT slot */
static struct {
	int             on, maxc, moved, lastx, lasty;
	struct timespec start;
} gest;

static int looks_like_touch(int fd)
{
	unsigned long abs[(ABS_MAX + 1) / (8 * sizeof(long)) + 1];
	memset(abs, 0, sizeof(abs));
	if (ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(abs)), abs) < 0)
		return 0;
	return test_bit(abs, ABS_MT_POSITION_X) && test_bit(abs, ABS_MT_POSITION_Y);
}

static int open_touch(void)
{
	char path[300];
	int  fd = -1;
	if (strcmp(touch_path_opt, "auto") != 0) {
		fd = open(touch_path_opt, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	} else {
		DIR *d = opendir("/dev/input");
		struct dirent *e;
		while (d && (e = readdir(d)) && fd < 0) {
			if (strncmp(e->d_name, "event", 5) != 0)
				continue;
			snprintf(path, sizeof(path), "/dev/input/%s", e->d_name);
			int f = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
			if (f < 0)
				continue;
			if (looks_like_touch(f) && !looks_like_keyboard(f)) {
				fd = f;
				fprintf(stderr, "inkterm: touchscreen %s\n", path);
			} else {
				close(f);
			}
		}
		if (d)
			closedir(d);
	}
	if (fd < 0)
		return -1;
	struct input_absinfo ax, ay;
	if (ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &ax) == 0 && ax.maximum > ax.minimum) {
		t_minx = ax.minimum;
		t_maxx = ax.maximum;
	}
	if (ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &ay) == 0 && ay.maximum > ay.minimum) {
		t_miny = ay.minimum;
		t_maxy = ay.maximum;
	}
	/* exclusive: otherwise taps made now would reach the Kindle UI once it resumes */
	ioctl(fd, EVIOCGRAB, 1);
	for (int i = 0; i < TSLOTS; i++)
		tslot[i].active = 0;
	return fd;
}

static void close_touch(void)
{
	if (touch_fd >= 0) {
		ioctl(touch_fd, EVIOCGRAB, 0);
		close(touch_fd);
		touch_fd = -1;
	}
}

/* Raw touch coordinates -> cell, through the current rotation (+ any -X fixes). */
static int touch_to_cell(int x, int y, int *row, int *col, double *px, double *py)
{
	double u = (double) (x - t_minx) / (double) (t_maxx - t_minx);
	double v = (double) (y - t_miny) / (double) (t_maxy - t_miny);
	if (t_swap) {
		double t = u;
		u        = v;
		v        = t;
	}
	if (t_invx) u = 1 - u;
	if (t_invy) v = 1 - v;
	/* u,v are in the Kindle's own orientation; turn them like the screen was turned */
	int    q = ((opt.set_rotation ? opt.rotation : 0) + t_rot_extra) & 3;
	double sx, sy;
	switch (q) {
	case 1: sx = v; sy = 1 - u; break;
	case 2: sx = 1 - u; sy = 1 - v; break;
	case 3: sx = 1 - v; sy = u; break;
	default: sx = u; sy = v; break;
	}
	int vw, vh;
	ink_view_size(&vw, &vh);
	*px = sx * vw;
	*py = sy * vh;
	return ink_cell_at((int) *px, (int) *py, row, col);
}

static void menu_tap(int x, int y)
{
	int    row = -1, col = -1;
	double px, py;
	int    inside = touch_to_cell(x, y, &row, &col, &px, &py) == 0;
	if (t_debug)
		fprintf(stderr, "inkterm: tap raw %d,%d -> screen %.0f,%.0f -> cell row %d col %d\n", x, y, px, py,
			row, col);
	if (!menu_open)
		return;
	if (inside && row >= menu_r0 && row < menu_r0 + menu_h && col >= menu_c0 && col < menu_c0 + menu_w) {
		int item = row - menu_r0 - 2;
		if (item >= 0 && item < MENU_N)
			menu_activate(item);
		return; /* title or hint line: ignore */
	}
	menu_close(); /* tap outside the menu */
}

/* One evdev event from the touchscreen (multitouch protocol B). */
static void touch_event(const struct input_event *e)
{
	if (e->type == EV_ABS) {
		switch (e->code) {
		case ABS_MT_SLOT: tcur = e->value >= 0 && e->value < TSLOTS ? e->value : 0; break;
		case ABS_MT_TRACKING_ID:
			if (e->value >= 0) {
				tslot[tcur].active = 1;
				tslot[tcur].sx = tslot[tcur].sy = INT_MIN;
			} else {
				tslot[tcur].active = 0;
			}
			break;
		case ABS_MT_POSITION_X: tslot[tcur].x = e->value; break;
		case ABS_MT_POSITION_Y: tslot[tcur].y = e->value; break;
		}
		return;
	}
	if (e->type != EV_SYN || e->code != SYN_REPORT)
		return;

	/* end of a frame: look at all contacts */
	int count = 0;
	int slop  = (t_maxx - t_minx) / 25; /* moving more than 4% of the width isn't a tap */
	for (int i = 0; i < TSLOTS; i++) {
		if (!tslot[i].active)
			continue;
		count++;
		if (tslot[i].sx == INT_MIN) {
			tslot[i].sx = tslot[i].x;
			tslot[i].sy = tslot[i].y;
		}
		if (abs(tslot[i].x - tslot[i].sx) > slop || abs(tslot[i].y - tslot[i].sy) > slop)
			gest.moved = 1;
		gest.lastx = tslot[i].x;
		gest.lasty = tslot[i].y;
	}
	if (!gest.on && count > 0) {
		gest.on    = 1;
		gest.maxc  = 0;
		gest.moved = 0;
		clock_gettime(CLOCK_MONOTONIC, &gest.start);
	}
	if (gest.on && count > gest.maxc)
		gest.maxc = count;
	if (gest.on && count == 0) {
		struct timespec now;
		clock_gettime(CLOCK_MONOTONIC, &now);
		double ms = (double) (now.tv_sec - gest.start.tv_sec) * 1000.0 +
			    (double) (now.tv_nsec - gest.start.tv_nsec) / 1e6;
		gest.on = 0;
		if (t_debug)
			fprintf(stderr, "inkterm: touch gesture: %d finger(s), %.0f ms, %s\n", gest.maxc, ms,
				gest.moved ? "moved" : "still");
		if (gest.moved || ms > 700)
			return;
		if (gest.maxc == 2)
			menu_toggle();
		else if (gest.maxc == 1)
			menu_tap(gest.lastx, gest.lasty);
	}
}

static void read_touch(void)
{
	struct input_event ev[64];
	for (;;) {
		ssize_t n = read(touch_fd, ev, sizeof(ev));
		if (n < 0) {
			if (errno == EAGAIN || errno == EINTR)
				return;
			close_touch();
			return;
		}
		for (size_t i = 0; i < (size_t) n / sizeof(ev[0]); i++)
			touch_event(&ev[i]);
		if ((size_t) n < sizeof(ev))
			return;
	}
}

/* -X: comma-separated mapping fixes: swap, invx, invy, rot1, rot2, rot3 */
static void parse_touch_opts(const char *o)
{
	t_swap      = strstr(o, "swap") != NULL;
	t_invx      = strstr(o, "invx") != NULL;
	t_invy      = strstr(o, "invy") != NULL;
	t_rot_extra = strstr(o, "rot1") ? 1 : strstr(o, "rot2") ? 2 : strstr(o, "rot3") ? 3 : 0;
}

/* ---------- optional: pause the Kindle framework ---------- */

static int framework_paused;
static void pause_framework(void)
{
	if (system("pidof cvm >/dev/null 2>&1") == 0 && system("killall -STOP cvm") == 0)
		framework_paused = 1;
	else
		fprintf(stderr, "inkterm: no 'cvm' process found, not pausing the framework\n");
}
static void resume_framework(void)
{
	if (framework_paused && system("killall -CONT cvm") == 0)
		framework_paused = 0;
}

/* ---------- main ---------- */

static volatile sig_atomic_t stop_signal; /* which signal stopped us, for the log */
static void on_signal(int sig)
{
	stop_signal = sig;
	stop_flag   = 1;
}

/* -F: one full GC16 flash of the current framebuffer contents (used by the launcher on exit) */
static int flash_only(void)
{
	int fd = fbink_open();
	if (fd < 0)
		return 1;
	FBInkConfig c = { 0 };
	c.is_quiet    = true;
	if (fbink_init(fd, &c) < 0) {
		fbink_close(fd);
		return 1;
	}
	c.wfm_mode    = WFM_GC16;
	c.is_flashing = true;
	fbink_refresh(fd, 0, 0, 0, 0, &c);
	fbink_wait_for_complete(fd, LAST_MARKER);
	fbink_close(fd);
	return 0;
}

/* -M: clear the screen and show a centred message (used by the launcher while the Kindle UI restarts) */
static int show_message(const char *text)
{
	int fd = fbink_open();
	if (fd < 0)
		return 1;
	FBInkConfig c = { 0 };
	c.is_quiet    = true;
	if (fbink_init(fd, &c) < 0) {
		fbink_close(fd);
		return 1;
	}
	c.no_refresh = true;
	fbink_cls(fd, &c, NULL, false);
	c.is_centered = true;
	c.is_halfway  = true;
	c.fontmult    = 3;
	fbink_print(fd, text, &c);
	c.no_refresh  = false;
	c.wfm_mode    = WFM_GC16;
	c.is_flashing = true;
	fbink_refresh(fd, 0, 0, 0, 0, &c);
	fbink_wait_for_complete(fd, LAST_MARKER);
	fbink_close(fd);
	return 0;
}

static void usage(void)
{
	fprintf(stderr, "usage: inkterm [-k auto|/dev/input/eventN] [-T font.ttf] [-B bold.ttf] [-I italic.ttf] [-J bolditalic.ttf] [-P points | -C cols] [-s scale] [-r 0-3] [-f font] [-t TERM] [-K us|uk|uk-mac] [-d] [-n] [-S statefile] [-x auto] [-X fixes] [-D] [-c idle_ms] [-w wfm] [-W wfm] [-l fraction] [-g screens] [-p] [-F] [-M text] [-V] "
			"[-- command args...]\n");
}

int main(int argc, char **argv)
{
	opt                 = (ink_options){ .idle_cleanup_ms = 1500, .full_flash_every = 20 };
	const char *term    = "xterm-256color";
	int         pause_fw = 0;
	const char *keymap_name = "us";
	int         c;
	while ((c = getopt(argc, argv, "dDx:X:nS:k:K:T:B:I:J:P:C:s:r:f:t:c:w:W:l:g:pFM:Vh")) != -1) {
		switch (c) {
		case 'k': snprintf(kbd_path_opt, sizeof(kbd_path_opt), "%s", optarg); break;
		case 'K': keymap_name = optarg; break;
		case 'n': visual_bell = 0; break;
		case 'd': opt.dark = true; break;
		case 'S': state_path = optarg; break;
		case 'x': snprintf(touch_path_opt, sizeof(touch_path_opt), "%s", optarg); break;
		case 'X': parse_touch_opts(optarg); break;
		case 'D': t_debug = 1; break;
		case 'T': opt.ot_font = optarg; break;
		case 'B': opt.ot_font_bold = optarg; break;
		case 'I': opt.ot_font_italic = optarg; break;
		case 'J': opt.ot_font_bold_italic = optarg; break;
		case 'P': opt.ot_size_pt = (float) atof(optarg); break;
		case 'C': opt.ot_fit_cols = atoi(optarg); break;
		case 's': opt.fontmult = (uint8_t) atoi(optarg); break;
		case 'r':
			if (optarg[0] < '0' || optarg[0] > '3' || optarg[1]) {
				usage();
				return 2;
			}
			opt.set_rotation = true;
			opt.rotation     = (uint8_t) (optarg[0] - '0');
			break;
		case 'f': opt.font = (uint8_t) atoi(optarg); break;
		case 't': term = optarg; break;
		case 'c': opt.idle_cleanup_ms = atoi(optarg); break;
		case 'w': opt.small_wfm = optarg; break;
		case 'W': opt.large_wfm = optarg; break;
		case 'l': opt.large_fraction = (float) atof(optarg); break;
		case 'g': {
			float g = (float) atof(optarg);
			opt.flash_after_screens = g > 0 ? g : -1.0f;
			break;
		}
		case 'p': pause_fw = 1; break;
		case 'F': return flash_only();
		case 'M': return show_message(optarg);
		case 'V': printf("inkterm %s\n", INKTERM_VERSION); return 0;
		default: usage(); return 2;
		}
	}
	if (keymap_init(keymap_name) != 0) {
		fprintf(stderr, "inkterm: unknown keyboard layout '%s' (us, uk, uk-mac), using us\n", keymap_name);
		keymap_init("us");
	}
	char *default_cmd[] = { "/bin/sh", NULL };
	char **cmd = (optind < argc) ? argv + optind : default_cmd;

	fprintf(stderr, "inkterm %s starting\n", INKTERM_VERSION);
	if (ink_open(&opt) != 0) {
		fprintf(stderr, "inkterm: could not open the e-ink framebuffer (run as root on the Kindle)\n");
		return 1;
	}
	ink_size(&rows, &cols);
	fprintf(stderr, "inkterm: %d x %d cells\n", cols, rows);

	struct winsize ws = { .ws_row = (unsigned short) rows, .ws_col = (unsigned short) cols };
	pid_t          child = forkpty(&pty_fd, NULL, NULL, &ws);
	child_pid            = child;
	if (child < 0) {
		perror("inkterm: forkpty");
		ink_close();
		return 1;
	}
	if (child == 0) {
		setenv("TERM", term, 1);
		execvp(cmd[0], cmd);
		perror("inkterm: exec");
		_exit(127);
	}

	vt = vterm_new(rows, cols);
	vterm_set_utf8(vt, 1);
	vterm_output_set_callback(vt, cb_output, NULL);
	vts = vterm_obtain_screen(vt);
	vterm_screen_set_callbacks(vts, &screen_cbs, NULL);
	vterm_screen_enable_altscreen(vts, 1);
	vterm_screen_reset(vts, 1);

	/* Ctrl+C belongs to the program in the terminal, never to inkterm itself: ignore SIGINT here
	 * (set after forkpty, so the shell and its programs still get it normally). */
	signal(SIGINT, SIG_IGN);
	signal(SIGTERM, on_signal);
	signal(SIGHUP, on_signal);
	signal(SIGPIPE, SIG_IGN);

	stdin_is_tty = isatty(STDIN_FILENO);
	if (stdin_is_tty) {
		tcgetattr(STDIN_FILENO, &saved_tio);
		struct termios t = saved_tio;
		cfmakeraw(&t);
		tcsetattr(STDIN_FILENO, TCSANOW, &t);
		tty_raw = 1;
	}
	if (kbd_path_opt[0])
		kbd_fd = open_keyboard();
	if (touch_path_opt[0]) {
		touch_fd = open_touch();
		if (touch_fd < 0)
			fprintf(stderr, "inkterm: no touchscreen found (two-finger menu unavailable; F11 still works)\n");
		else
			fprintf(stderr, "inkterm: touch range x %d-%d, y %d-%d\n", t_minx, t_maxx, t_miny, t_maxy);
	}
	if (pause_fw)
		pause_framework();

	ink_clear();
	for (int r = 0; r < rows; r++)
		for (int col = 0; col < cols; col++)
			render_cell(r, col);
	ink_flush();

	char buf[8192];
	while (!stop_flag) {
		struct pollfd pfd[4];
		int           n = 0, i_pty, i_stdin = -1, i_kbd = -1, i_touch = -1;
		pfd[i_pty = n++] = (struct pollfd){ .fd = pty_fd, .events = POLLIN };
		if (stdin_is_tty)
			pfd[i_stdin = n++] = (struct pollfd){ .fd = STDIN_FILENO, .events = POLLIN };
		if (kbd_fd >= 0)
			pfd[i_kbd = n++] = (struct pollfd){ .fd = kbd_fd, .events = POLLIN };
		if (touch_fd >= 0)
			pfd[i_touch = n++] = (struct pollfd){ .fd = touch_fd, .events = POLLIN };

		/* with no keyboard attached, wake every 2 s to look for one */
		int timeout = (kbd_path_opt[0] && kbd_fd < 0) ? 2000 : -1;
		int pr      = poll(pfd, (nfds_t) n, timeout);
		if (pr < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		if (pr == 0) {
			kbd_fd = open_keyboard();
			continue;
		}

		if (pfd[i_pty].revents & (POLLIN | POLLHUP | POLLERR)) {
			ssize_t len = read(pty_fd, buf, sizeof(buf));
			if (len <= 0) {
				if (len < 0 && (errno == EINTR || errno == EAGAIN))
					continue;
				break; /* child exited */
			}
			vterm_input_write(vt, buf, (size_t) len);
		}
		if (i_stdin >= 0 && (pfd[i_stdin].revents & POLLIN)) {
			/* pass-through from the controlling terminal (e.g. your SSH session) */
			ssize_t len = read(STDIN_FILENO, buf, sizeof(buf));
			if (len <= 0)
				stdin_is_tty = 0;
			else {
				struct timespec t;
				clock_gettime(CLOCK_MONOTONIC, &t);
				if (!menu_stdin(buf, (size_t) len)) {
					ink_note_input(&t);
					cb_output(buf, (size_t) len, NULL);
				}
			}
		}
		if (i_kbd >= 0 && (pfd[i_kbd].revents & (POLLIN | POLLHUP | POLLERR)))
			read_keyboard();
		if (i_touch >= 0 && (pfd[i_touch].revents & (POLLIN | POLLHUP | POLLERR)))
			read_touch();

		vterm_screen_flush_damage(vts);
		ink_flush();
	}

	if (tty_raw)
		tcsetattr(STDIN_FILENO, TCSANOW, &saved_tio);
	close_keyboard();
	close_touch();
	resume_framework();
	/* say why we stopped: the program in the terminal ended, or we were told to stop */
	int   wst  = 0;
	pid_t done = waitpid(child, &wst, WNOHANG);
	if (stop_signal)
		fprintf(stderr, "inkterm: stopping on signal %d\n", (int) stop_signal);
	if (done == child && WIFEXITED(wst))
		fprintf(stderr, "inkterm: %s exited with status %d\n", cmd[0], WEXITSTATUS(wst));
	else if (done == child && WIFSIGNALED(wst))
		fprintf(stderr, "inkterm: %s was killed by signal %d\n", cmd[0], WTERMSIG(wst));
	else if (!stop_signal)
		fprintf(stderr, "inkterm: the terminal closed (%s still running)\n", cmd[0]);
	if (done != child) {
		kill(child, SIGHUP);
		waitpid(child, NULL, WNOHANG);
	}

	ink_stats s;
	ink_get_stats(&s);
	ink_close();
	vterm_free(vt);
	fprintf(stderr, "inkterm: %lu screen updates, avg %.1f ms, max %.1f ms (change -> screen done)\n", s.updates,
		s.avg_ms, s.max_ms);
	if (s.keys)
		fprintf(stderr, "inkterm: typing latency: %lu keys, avg %.0f ms, worst %.0f ms (key press -> screen done)\n",
			s.keys, s.key_avg_ms, s.key_max_ms);
	else
		fprintf(stderr, "inkterm: typing latency: no key presses measured\n");
	return 0;
}
