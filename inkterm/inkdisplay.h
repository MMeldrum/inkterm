/*
 * inkdisplay - low-latency e-ink cell display for a terminal, built on FBInk.
 *
 * Strategy (tuned from measurements on a 2022 Kindle):
 *   - Changed cells are drawn into the framebuffer without refreshing, then the
 *     bounding box of everything changed is refreshed ONCE with A2 (~150 ms).
 *     Refresh time didn't depend on area, so one big box beats several small ones.
 *   - While an A2 update is in flight, new changes accumulate and go out together
 *     in the next update (keystroke coalescing).
 *   - After the screen has been idle for a short time, the area touched by A2 is
 *     re-driven with GL16 (~370 ms, no flash) to remove ghosting.
 *   - Every N cleanups (and on ink_clear) a full-screen flashing GC16 refresh resets the panel.
 *
 * Threading: call ink_put / ink_clear / ink_flush from one thread (your terminal's
 * main loop). Drawing and waiting on the panel happen on an internal display thread,
 * so the main loop never blocks on the e-ink controller.
 */
#ifndef INKDISPLAY_H
#define INKDISPLAY_H

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#define INK_ATTR_INVERSE 0x01u
#define INK_ATTR_BOLD      0x02u
#define INK_ATTR_ITALIC    0x04u
#define INK_ATTR_UNDERLINE 0x08u

typedef struct {
	int     idle_cleanup_ms;  /* GL16 cleanup after this much idle time (default 1500).
	                           * A key pressed during a cleanup waits for it (~370 ms), so keep this
	                           * longer than your normal pauses between keystrokes. */
	int     full_flash_every; /* full GC16 flash every N cleanups; 0 = never (default 20) */
	const char *small_wfm;    /* waveform for small updates (typing): A2, DU, GL16, GC16, REAGL or AUTO (default A2) */
	const char *large_wfm;    /* waveform for large updates (scrolling, redraws) (default GC16) */
	float   large_fraction;   /* an update is "large" if it covers at least this fraction of the terminal
	                           * (default 0.25) */
	float   flash_after_screens; /* when the area redrawn with A2 since the last flash adds up to this
	                              * many screens (e.g. scrolling), the idle cleanup is a full flashing
	                              * GC16 instead of GL16. 0 = default (2.0), negative = never. */
	uint8_t font;             /* FBInk bitmap font index; 0 = FBInk's default bitmap font */
	uint8_t fontmult;         /* FBInk bitmap font scaling; 0 = FBInk's default for the screen */
	const char *ot_font;      /* path to a TrueType/OpenType font (monospace!); NULL = use the bitmap font */
	const char *ot_font_bold; /* optional bold version of it, for INK_ATTR_BOLD cells */
	const char *ot_font_italic;      /* optional italic version, for INK_ATTR_ITALIC cells */
	const char *ot_font_bold_italic; /* optional bold italic version */
	float       ot_size_pt;   /* its size in points (default 8) */
	int         ot_fit_cols;  /* if > 0: instead of ot_size_pt, pick the largest pixel size that fits this
	                           * many columns across the screen's SHORT side (so text is the same physical
	                           * size in portrait and landscape). kterm's default is 48. */
	bool    dark;             /* dark mode: white text on black (done in software, any panel) */
	bool    set_rotation;     /* rotate the screen while open (restored by ink_close) */
	uint8_t rotation;         /* quarter turns relative to the orientation at startup:
	                           * 0 = unchanged, 1 = a quarter turn, 2 = half turn, 3 = a quarter turn the other way.
	                           * (Relative, because the Kindle's "upright" isn't framebuffer rotation 0.) */
} ink_options;

typedef struct {
	unsigned long updates;    /* screen updates sent (any refresh mode) */
	double        avg_ms;     /* average time from first change to the update being complete */
	double        max_ms;     /* worst case of the above */
	unsigned long keys;       /* updates that followed a key press (see ink_note_input) */
	double        key_avg_ms; /* average time from the key press to the update being complete */
	double        key_max_ms; /* worst case of the above */
	unsigned long cleanups;   /* GL16 cleanups */
	unsigned long flashes;    /* full GC16 flashes */
} ink_stats;

/* Opens the framebuffer and starts the display thread. Pass NULL for defaults. 0 on success. */
int  ink_open(const ink_options *opt);
/* Grid size in character cells. */
void ink_size(int *rows, int *cols);
/* Screen size in pixels, in the current rotation. */
void ink_view_size(int *w, int *h);
/* Which cell a screen pixel (current rotation) falls in; 0 if inside the grid, -1 if not. */
int  ink_cell_at(int x, int y, int *row, int *col);
/* Set one cell (Unicode codepoint; 0 or ' ' for blank). Out-of-range cells are ignored. */
void ink_put(int row, int col, uint32_t codepoint, uint8_t attr);
/* Read back what a cell is set to (useful for scrolling). */
void ink_get(int row, int col, uint32_t *codepoint, uint8_t *attr);
/* Blank the whole grid and do a full flashing refresh. */
void ink_clear(void);
/* Full flashing GC16 refresh of the current contents (clears accumulated ghosting). */
void ink_full_refresh(void);
/* Overlay: a block of cells (rows x cols at row,col) shown on top of the terminal, e.g. a menu.
 * The terminal underneath keeps updating; hiding the overlay redraws it. cps/attrs: rows*cols. */
void ink_overlay_show(int row, int col, int rows, int cols, const uint32_t *cps, const uint8_t *attrs);
void ink_overlay_hide(void);
/* Close and reopen with new options (rotation, font size, ...), keeping the stats. 0 on success. */
int  ink_reopen(const ink_options *opt);
/* Visual bell: briefly invert the screen (at most about once a second). */
void ink_bell(void);
/* Tell the display thread that a batch of ink_put calls is complete. */
void ink_flush(void);
void ink_get_stats(ink_stats *out);
/* Note that a key was pressed at time t (CLOCK_MONOTONIC). The next screen update is then also
 * measured from the key press, for the keypress-to-screen latency stats. */
void ink_note_input(const struct timespec *t);
/* Stops the display thread (after it finishes the current update) and closes the framebuffer. */
void ink_close(void);

#endif
