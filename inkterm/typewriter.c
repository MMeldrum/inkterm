/*
 * typewriter - test harness for inkdisplay.
 * Reads keys from stdin (run it from SSH or with a Bluetooth keyboard attached to the
 * session's terminal) and types them onto the e-ink screen. No shell, no VT parsing:
 * this only measures how fast keystrokes reach the panel.
 *
 * Keys: Enter = new line, Backspace = delete, Ctrl-L = clear screen, Ctrl-D = quit.
 * On exit it prints latency stats (first change -> A2 refresh complete).
 */
#define _GNU_SOURCE
#include "inkdisplay.h"

#include <signal.h>
#include <stdio.h>
#include <termios.h>
#include <unistd.h>

static struct termios saved;
static int            rows, cols, cur_r, cur_c;

static void raw_mode(void)
{
	tcgetattr(STDIN_FILENO, &saved);
	struct termios t = saved;
	t.c_lflag &= (tcflag_t) ~(ICANON | ECHO | ISIG);
	t.c_iflag &= (tcflag_t) ~(IXON | ICRNL);
	t.c_cc[VMIN]  = 1;
	t.c_cc[VTIME] = 0;
	tcsetattr(STDIN_FILENO, TCSANOW, &t);
}

static void restore_mode(void) { tcsetattr(STDIN_FILENO, TCSANOW, &saved); }

static void draw_cursor(bool on)
{
	uint32_t cp;
	uint8_t  attr;
	ink_get(cur_r, cur_c, &cp, &attr);
	ink_put(cur_r, cur_c, cp, on ? INK_ATTR_INVERSE : 0);
}

static void scroll_up(void)
{
	for (int r = 1; r < rows; r++)
		for (int c = 0; c < cols; c++) {
			uint32_t cp;
			uint8_t  attr;
			ink_get(r, c, &cp, &attr);
			ink_put(r - 1, c, cp, attr);
		}
	for (int c = 0; c < cols; c++)
		ink_put(rows - 1, c, ' ', 0);
}

static void newline(void)
{
	cur_c = 0;
	if (++cur_r >= rows) {
		scroll_up();
		cur_r = rows - 1;
	}
}

/* Decode one UTF-8 character starting with byte b0 (reads continuation bytes from stdin). */
static uint32_t read_utf8(unsigned char b0)
{
	int      extra = (b0 >= 0xF0) ? 3 : (b0 >= 0xE0) ? 2 : (b0 >= 0xC0) ? 1 : 0;
	uint32_t cp    = (extra == 3) ? (b0 & 0x07u) : (extra == 2) ? (b0 & 0x0Fu) : (extra == 1) ? (b0 & 0x1Fu) : b0;
	for (int i = 0; i < extra; i++) {
		unsigned char b;
		if (read(STDIN_FILENO, &b, 1) != 1)
			break;
		cp = (cp << 6) | (b & 0x3Fu);
	}
	return cp;
}

int main(void)
{
	ink_options opt = { .idle_cleanup_ms = 1500, .full_flash_every = 20 };
	if (ink_open(&opt) != 0) {
		fprintf(stderr, "ink_open failed (is this running as root on the Kindle?)\n");
		return 1;
	}
	ink_size(&rows, &cols);
	raw_mode();
	ink_clear();
	draw_cursor(true);
	ink_flush();

	unsigned char b;
	while (read(STDIN_FILENO, &b, 1) == 1) {
		if (b == 0x04) /* Ctrl-D */
			break;
		draw_cursor(false);
		if (b == 0x0C) { /* Ctrl-L */
			ink_clear();
			cur_r = cur_c = 0;
		} else if (b == '\r' || b == '\n') {
			newline();
		} else if (b == 0x7F || b == 0x08) {
			if (cur_c > 0)
				ink_put(cur_r, --cur_c, ' ', 0);
		} else if (b == 0x1B) {
			/* ignore escape sequences (arrow keys etc.) in this demo */
		} else if (b >= 0x20) {
			uint32_t cp = (b >= 0x80) ? read_utf8(b) : b;
			ink_put(cur_r, cur_c, cp, 0);
			if (++cur_c >= cols)
				newline();
		}
		draw_cursor(true);
		ink_flush();
	}

	restore_mode();
	ink_stats s;
	ink_get_stats(&s);
	ink_close();
	printf("A2 updates: %lu  avg %.1f ms  max %.1f ms  (change -> panel done)\n", s.updates, s.avg_ms,
	       s.max_ms);
	printf("GL16 cleanups: %lu  GC16 flashes: %lu\n", s.cleanups, s.flashes);
	return 0;
}
