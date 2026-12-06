#define _GNU_SOURCE
#include "inkdisplay.h"

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "fbink.h"

typedef struct {
	uint32_t cp;
	uint8_t  attr;
} cell;

typedef struct {
	int  l, t, r, b; /* pixels, r/b exclusive */
	bool valid;
} box;

#define CELL_UNKNOWN 0xFFFFFFFFu /* "shown" value that never matches, forces a redraw */

static struct {
	int         fd;
	FBInkConfig cfg; /* drawing config: no_refresh = true */
	ink_options opt;
	int         rows, cols;
	uint8_t     orig_rota; /* rotation before we changed it */
	bool        rotated;

	/* OpenType rendering (when opt.ot_font is set and loads) */
	bool          ot;
	bool          ot_bold; /* bold font loaded */
	bool          ot_italic, ot_bold_italic;
	FBInkOTConfig otc;
	int           cell_w, cell_h; /* pixels per character cell */
	double        screen_area;    /* area of the character grid, pixels */
	int           view_w, view_h; /* screen size in pixels (current rotation) */
	WFM_MODE_INDEX_T small_wfm, large_wfm;
	int           x0, y0;         /* pixel origin of the grid (leftover space split evenly) */

	/* shared with the main thread, protected by mu */
	pthread_mutex_t mu;
	pthread_cond_t  cv;
	cell           *want;      /* what the terminal wants on screen */
	uint8_t        *dirty_row; /* rows changed since the display thread last looked */
	bool            dirty_any, want_clear, want_bell, quit;
	struct timespec first_change; /* when the oldest not-yet-displayed change happened */
	struct timespec input_time;   /* oldest key press not yet shown on screen */
	bool            ov_active, ov_changed;
	int             ov_r, ov_c, ov_h, ov_w;
	cell           *ov; /* ov_h * ov_w cells */
	bool            input_pending;
	ink_stats       stats;

	/* display thread only */
	pthread_t thr;
	cell     *shown; /* what is currently drawn in the framebuffer */
	cell     *snap;  /* private copy of the rows being drawn */
	uint8_t  *snap_rows;
} S;

/* ---------- small helpers ---------- */

static void now_mono(struct timespec *ts) { clock_gettime(CLOCK_MONOTONIC, ts); }

static double ms_between(const struct timespec *a, const struct timespec *b)
{
	return (double) (b->tv_sec - a->tv_sec) * 1000.0 + (double) (b->tv_nsec - a->tv_nsec) / 1e6;
}

static void add_ms(struct timespec *ts, int ms)
{
	ts->tv_sec += ms / 1000;
	ts->tv_nsec += (long) (ms % 1000) * 1000000L;
	if (ts->tv_nsec >= 1000000000L) {
		ts->tv_sec++;
		ts->tv_nsec -= 1000000000L;
	}
}

static void box_add(box *b, int l, int t, int w, int h)
{
	if (w <= 0 || h <= 0)
		return;
	if (!b->valid) {
		*b = (box){ l, t, l + w, t + h, true };
		return;
	}
	if (l < b->l) b->l = l;
	if (t < b->t) b->t = t;
	if (l + w > b->r) b->r = l + w;
	if (t + h > b->b) b->b = t + h;
}

static size_t utf8_put(char *out, uint32_t cp)
{
	if (cp < 0x80) { out[0] = (char) cp; return 1; }
	if (cp < 0x800) {
		out[0] = (char) (0xC0 | (cp >> 6));
		out[1] = (char) (0x80 | (cp & 0x3F));
		return 2;
	}
	if (cp < 0x10000) {
		out[0] = (char) (0xE0 | (cp >> 12));
		out[1] = (char) (0x80 | ((cp >> 6) & 0x3F));
		out[2] = (char) (0x80 | (cp & 0x3F));
		return 3;
	}
	out[0] = (char) (0xF0 | (cp >> 18));
	out[1] = (char) (0x80 | ((cp >> 12) & 0x3F));
	out[2] = (char) (0x80 | ((cp >> 6) & 0x3F));
	out[3] = (char) (0x80 | (cp & 0x3F));
	return 4;
}

/* waveform name -> FBInk constant; returns false for an unknown name */
static bool parse_wfm(const char *name, WFM_MODE_INDEX_T *out)
{
	static const struct {
		const char      *name;
		WFM_MODE_INDEX_T wfm;
	} map[] = { { "A2", WFM_A2 },     { "DU", WFM_DU },       { "GL16", WFM_GL16 },
		    { "GC16", WFM_GC16 }, { "REAGL", WFM_REAGL }, { "AUTO", WFM_AUTO } };
	for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++)
		if (strcasecmp(name, map[i].name) == 0) {
			*out = map[i].wfm;
			return true;
		}
	return false;
}

/* A2 and DU only know black and white: they leave ghosting that needs a later cleanup. */
static bool is_fast_wfm(WFM_MODE_INDEX_T w) { return w == WFM_A2 || w == WFM_DU; }

/* ---------- drawing (display thread) ---------- */

/* Which loaded font to use for these attributes (falling back to the closest one available). */
static FONT_STYLE_T ot_style(uint8_t attr)
{
	bool b = (attr & INK_ATTR_BOLD) != 0, i = (attr & INK_ATTR_ITALIC) != 0;
	if (b && i && S.ot_bold_italic)
		return FNT_BOLD_ITALIC;
	if (i && S.ot_italic)
		return FNT_ITALIC;
	if (b && S.ot_bold)
		return FNT_BOLD;
	return FNT_REGULAR;
}

/* A line along the bottom of a run of cells, in the text colour. */
static void draw_underline(int x, int y, int w, int h, bool inverted)
{
	int       t = h / 16 > 1 ? h / 16 : 1;
	FBInkRect u = { (unsigned short) x, (unsigned short) (y + h - 2 * t), (unsigned short) w, (unsigned short) t };
	FBInkConfig fill = S.cfg;
	fill.is_inverted = false;
	fbink_fill_rect_gray(S.fd, &fill, &u, false, inverted ? 0xFF : 0x00);
}

/* Draw one run of same-attribute cells into the framebuffer (no refresh). */
static void draw_run(int row, int c0, int c1, uint8_t attr, const cell *src, box *dirty)
{
	char   buf[4 * 512 + 1];
	size_t n = 0;
	for (int c = c0; c < c1 && n + 4 < sizeof(buf); c++) {
		uint32_t cp = src[c].cp;
		n += utf8_put(buf + n, (cp == 0 || cp < 0x20) ? ' ' : cp);
	}
	buf[n] = '\0';

	FBInkConfig c = S.cfg;
	c.row         = (short int) row;
	c.col         = (short int) c0;
	c.is_inverted = ((attr & INK_ATTR_INVERSE) != 0) != S.opt.dark;
	if (fbink_print(S.fd, buf, &c) < 0)
		return;

	FBInkRect r = fbink_get_last_rect(false);
	if (attr & INK_ATTR_UNDERLINE)
		draw_underline(r.left, r.top, r.width, r.height, c.is_inverted);
	box_add(dirty, r.left, r.top, r.width, r.height);
}

/* OpenType version: fill the run's cells, then draw each non-space segment at its exact cell
 * position (so nothing depends on how FBInk handles spaces or advances between segments). */
static void draw_run_ot(int row, int c0, int c1, uint8_t attr, const cell *src, box *dirty)
{
	bool      inv = ((attr & INK_ATTR_INVERSE) != 0) != S.opt.dark; /* dark mode swaps the colours */
	int       x   = S.x0 + c0 * S.cell_w;
	int       y   = S.y0 + row * S.cell_h;
	FBInkRect r   = { (unsigned short) x, (unsigned short) y, (unsigned short) ((c1 - c0) * S.cell_w),
			  (unsigned short) S.cell_h };

	FBInkConfig fill = S.cfg; /* no_refresh, not inverted */
	fill.is_inverted = false;
	fbink_fill_rect_gray(S.fd, &fill, &r, false, inv ? 0x00 : 0xFF);

	FBInkConfig pc = S.cfg;
	pc.is_inverted = inv;  /* white glyphs on the black fill */
	pc.is_bgless   = true; /* we already painted the background */
	int c          = c0;
	while (c < c1) {
		while (c < c1 && (src[c].cp == ' ' || src[c].cp == 0))
			c++;
		if (c >= c1)
			break;
		int    start = c;
		char   buf[4 * 512 + 1];
		size_t n = 0;
		while (c < c1 && src[c].cp != ' ' && src[c].cp != 0 && n + 4 < sizeof(buf)) {
			uint32_t cp = src[c].cp;
			n += utf8_put(buf + n, cp < 0x20 ? ' ' : cp);
			c++;
		}
		buf[n] = '\0';
		FBInkOTConfig oc  = S.otc;
		oc.style        = ot_style(attr);
		oc.margins.left = (short int) (S.x0 + start * S.cell_w);
		oc.margins.top  = (short int) y;
		fbink_print_ot(S.fd, buf, &oc, &pc, NULL);
	}
	if (attr & INK_ATTR_UNDERLINE)
		draw_underline(x, y, (c1 - c0) * S.cell_w, S.cell_h, inv);
	box_add(dirty, x, y, (c1 - c0) * S.cell_w, S.cell_h);
}

/* Draw every cell in snap_rows that differs from what's shown. Returns the changed pixel box. */
static box draw_changes(void)
{
	box dirty = { 0 };
	for (int row = 0; row < S.rows; row++) {
		if (!S.snap_rows[row])
			continue;
		const cell *want  = S.snap + (size_t) row * S.cols;
		cell       *shown = S.shown + (size_t) row * S.cols;
		int         c     = 0;
		while (c < S.cols) {
			if (want[c].cp == shown[c].cp && want[c].attr == shown[c].attr) {
				c++;
				continue;
			}
			/* extend the run while cells keep changing and share an attribute */
			int     start = c;
			uint8_t attr  = want[c].attr;
			while (c < S.cols && want[c].attr == attr &&
			       (want[c].cp != shown[c].cp || want[c].attr != shown[c].attr))
				c++;
			if (S.ot)
				draw_run_ot(row, start, c, attr, want, &dirty);
			else
				draw_run(row, start, c, attr, want, &dirty);
			memcpy(shown + start, want + start, sizeof(cell) * (size_t) (c - start));
		}
	}
	return dirty;
}

static void refresh(const box *b, WFM_MODE_INDEX_T wfm, bool flash)
{
	FBInkConfig c  = S.cfg;
	c.no_refresh   = false;
	c.wfm_mode     = wfm;
	c.is_flashing  = flash;
	if (b)
		fbink_refresh(S.fd, (uint32_t) b->t, (uint32_t) b->l, (uint32_t) (b->r - b->l),
			      (uint32_t) (b->b - b->t), &c);
	else
		fbink_refresh(S.fd, 0, 0, 0, 0, &c); /* 0x0 = full screen */
	fbink_wait_for_complete(S.fd, LAST_MARKER);
}

static void *display_main(void *arg)
{
	(void) arg;
	box             ghost        = { 0 }; /* area touched by A2 since the last cleanup */
	bool            has_deadline = false;
	struct timespec deadline;
	unsigned long   cleanups_since_flash = 0;
	double          a2_area              = 0; /* pixels redrawn with A2 since the last full flash */

	for (;;) {
		pthread_mutex_lock(&S.mu);
		bool timed_out = false;
		while (!S.quit && !S.dirty_any && !S.want_clear && !S.want_bell) {
			if (!has_deadline) {
				pthread_cond_wait(&S.cv, &S.mu);
			} else if (pthread_cond_timedwait(&S.cv, &S.mu, &deadline) == ETIMEDOUT) {
				timed_out = true;
				break;
			}
		}
		if (S.quit) {
			pthread_mutex_unlock(&S.mu);
			break;
		}
		bool            bell  = S.want_bell;
		S.want_bell           = false;
		bool            clear = S.want_clear;
		bool            work  = S.dirty_any || clear;
		struct timespec since     = S.first_change;
		struct timespec key_time  = S.input_time;
		bool            ov_update = false;
		bool            had_input = false;
		if (work) {
			had_input       = S.input_pending;
			S.input_pending = false;
			if (clear)
				memset(S.dirty_row, 1, (size_t) S.rows);
			for (int row = 0; row < S.rows; row++) {
				S.snap_rows[row] = S.dirty_row[row];
				if (!S.dirty_row[row])
					continue;
				memcpy(S.snap + (size_t) row * S.cols, S.want + (size_t) row * S.cols,
				       sizeof(cell) * (size_t) S.cols);
				if (S.ov_active && row >= S.ov_r && row < S.ov_r + S.ov_h)
					memcpy(S.snap + (size_t) row * S.cols + S.ov_c, S.ov + (size_t) (row - S.ov_r) * S.ov_w,
					       sizeof(cell) * (size_t) S.ov_w);
			}
			ov_update   = S.ov_changed;
			S.ov_changed = false;
			memset(S.dirty_row, 0, (size_t) S.rows);
			S.dirty_any  = false;
			S.want_clear = false;
		}
		pthread_mutex_unlock(&S.mu);

		if (clear) {
			/* wipe the whole framebuffer, including the margins outside the cell grid
			 * (otherwise whatever the Kindle UI drew there stays visible), then
			 * force every cell to be redrawn and do one full flashing refresh */
			FBInkConfig cls = S.cfg;
			cls.is_inverted  = S.opt.dark; /* black background in dark mode */
			fbink_cls(S.fd, &cls, NULL, false);
			for (size_t i = 0; i < (size_t) S.rows * S.cols; i++)
				S.shown[i].cp = CELL_UNKNOWN;
			draw_changes();
			refresh(NULL, WFM_GC16, true);
			ghost                = (box){ 0 };
			has_deadline         = false;
			cleanups_since_flash = 0;
			a2_area              = 0;
			pthread_mutex_lock(&S.mu);
			S.stats.flashes++;
			pthread_mutex_unlock(&S.mu);
			continue;
		}

		if (bell && !clear) {
			/* invert the whole screen with A2 and back: quick, no full flash */
			static struct timespec last_bell;
			struct timespec        now;
			now_mono(&now);
			if (ms_between(&last_bell, &now) >= 1000) {
				last_bell = now;
				fbink_invert_rect(S.fd, NULL, false);
				refresh(NULL, WFM_A2, false);
				fbink_invert_rect(S.fd, NULL, false);
				refresh(NULL, WFM_A2, false);
				/* A2 over anti-aliased text: queue a cleanup of the whole terminal */
				box_add(&ghost, 0, 0, S.view_w, S.view_h);
				a2_area += S.screen_area;
				now_mono(&deadline);
				add_ms(&deadline, S.opt.idle_cleanup_ms);
				has_deadline = true;
			}
			if (!work)
				continue;
		}

		if (work) {
			box b = draw_changes();
			if (b.valid) {
				double area  = (double) (b.r - b.l) * (double) (b.b - b.t);
				bool   large = S.screen_area > 0 && area >= (double) S.opt.large_fraction * S.screen_area;
				/* menus etc. get the clean greyscale mode, whatever their size */
				WFM_MODE_INDEX_T wfm = (large || ov_update) ? S.large_wfm : S.small_wfm;
				refresh(&b, wfm, false);
				struct timespec done;
				now_mono(&done);
				double lat = ms_between(&since, &done);
				pthread_mutex_lock(&S.mu);
				S.stats.updates++;
				S.stats.avg_ms += (lat - S.stats.avg_ms) / (double) S.stats.updates;
				if (lat > S.stats.max_ms)
					S.stats.max_ms = lat;
				if (had_input) {
					double klat = ms_between(&key_time, &done);
					if (klat >= 0 && klat < 5000) { /* ignore stale or bogus timestamps */
						S.stats.keys++;
						S.stats.key_avg_ms += (klat - S.stats.key_avg_ms) / (double) S.stats.keys;
						if (klat > S.stats.key_max_ms)
							S.stats.key_max_ms = klat;
					}
				}
				pthread_mutex_unlock(&S.mu);

				if (is_fast_wfm(wfm)) {
					/* black & white only: schedule a greyscale cleanup of this area */
					box_add(&ghost, b.l, b.t, b.r - b.l, b.b - b.t);
					a2_area += area;
				}
				if (ghost.valid) {
					now_mono(&deadline);
					add_ms(&deadline, S.opt.idle_cleanup_ms);
					has_deadline = true;
				}
			}
			continue;
		}

		if (timed_out && ghost.valid) {
			cleanups_since_flash++;
			bool full = S.opt.full_flash_every > 0 &&
				    cleanups_since_flash >= (unsigned long) S.opt.full_flash_every;
			/* lots of A2 (scrolling, full-screen redraws) leaves ghosting GL16 can't fully clear */
			if (S.opt.flash_after_screens > 0 && S.screen_area > 0 &&
			    a2_area >= (double) S.opt.flash_after_screens * S.screen_area)
				full = true;
			if (full) {
				refresh(NULL, WFM_GC16, true);
				cleanups_since_flash = 0;
				a2_area              = 0;
			} else {
				refresh(&ghost, WFM_GL16, false);
			}
			pthread_mutex_lock(&S.mu);
			if (full)
				S.stats.flashes++;
			else
				S.stats.cleanups++;
			pthread_mutex_unlock(&S.mu);
			ghost = (box){ 0 };
		}
		has_deadline = false;
	}
	return NULL;
}

/* Load an optional extra style of the OT font; false if not given or it fails. */
static bool load_style(const char *path, FONT_STYLE_T style, const char *what)
{
	if (!path || !*path)
		return false;
	if (fbink_add_ot_font(path, style) == 0)
		return true;
	fprintf(stderr, "inkdisplay: could not load %s font %s\n", what, path);
	return false;
}

/* Measure the character cell of the loaded OT font at S.otc's current size: the width difference
 * between 20 and 10 zeros is the advance of 10 characters (side bearings cancel out); one line's
 * box height is the line height. */
static void measure_cell(int *cw, int *ch)
{
	FBInkOTConfig m = S.otc;
	m.compute_only  = true;
	FBInkOTFit f10 = { 0 }, f20 = { 0 };
	fbink_print_ot(S.fd, "0000000000", &m, &S.cfg, &f10);
	fbink_print_ot(S.fd, "00000000000000000000", &m, &S.cfg, &f20);
	*cw = (f20.bbox.width - f10.bbox.width) / 10;
	*ch = f10.bbox.height;
}

/* ---------- public API (main thread) ---------- */

int ink_open(const ink_options *opt)
{
	memset(&S, 0, sizeof(S));
	S.opt = opt ? *opt : (ink_options){ 0 };
	if (S.opt.idle_cleanup_ms <= 0)
		S.opt.idle_cleanup_ms = 1500;
	if (S.opt.flash_after_screens == 0)
		S.opt.flash_after_screens = 2.0f;
	if (S.opt.large_fraction <= 0)
		S.opt.large_fraction = 0.25f;
	S.small_wfm = WFM_A2;
	S.large_wfm = WFM_GC16;
	if (S.opt.small_wfm && !parse_wfm(S.opt.small_wfm, &S.small_wfm))
		fprintf(stderr, "inkdisplay: unknown waveform '%s', using A2 for small updates\n", S.opt.small_wfm);
	if (S.opt.large_wfm && !parse_wfm(S.opt.large_wfm, &S.large_wfm))
		fprintf(stderr, "inkdisplay: unknown waveform '%s', using GC16 for large updates\n", S.opt.large_wfm);
	if (!opt)
		S.opt.full_flash_every = 20;

	S.fd = fbink_open();
	if (S.fd < 0)
		return -1;

	S.cfg.is_quiet   = true;
	S.cfg.no_refresh = true; /* we refresh ourselves, once per batch */
	S.cfg.fontname   = S.opt.font;
	S.cfg.fontmult   = S.opt.fontmult;
	if (fbink_init(S.fd, &S.cfg) < 0) {
		fbink_close(S.fd);
		return -1;
	}

	FBInkState st = { 0 };
	fbink_get_state(&S.cfg, &st);
	S.orig_rota = st.current_rota;
	if (S.opt.set_rotation && (S.opt.rotation & 3) != 0) {
		/* On Kindle the "native" rotation value is used as-is (FBInk's conversion helpers are Kobo-only). */
		uint8_t target = (uint8_t) ((st.current_rota + S.opt.rotation) & 3);
		int     rc = fbink_set_fb_info(S.fd, target, KEEP_CURRENT_BITDEPTH, KEEP_CURRENT_GRAYSCALE, &S.cfg);
		if (rc < 0) {
			fprintf(stderr, "inkdisplay: could not rotate the screen %u -> %u (error %d)\n",
				(unsigned) st.current_rota, (unsigned) target, rc);
		} else {
			fprintf(stderr, "inkdisplay: screen rotation %u -> %u\n", (unsigned) st.current_rota,
				(unsigned) target);
			S.rotated = true;
		}
		fbink_get_state(&S.cfg, &st); /* geometry changed */
	}
	S.rows        = st.max_rows;
	S.cols        = st.max_cols;
	S.screen_area = (double) st.font_w * S.cols * (double) st.font_h * S.rows; /* bitmap grid */
	S.view_w      = (int) st.view_width;
	S.view_h      = (int) st.view_height;
	S.cell_w      = st.font_w; /* bitmap font cell geometry (replaced below for OT fonts) */
	S.cell_h      = st.font_h;
	S.x0          = st.view_hori_origin;
	S.y0          = st.view_vert_origin;

	if (S.opt.ot_font) {
		if (fbink_add_ot_font(S.opt.ot_font, FNT_REGULAR) < 0) {
			fprintf(stderr, "inkdisplay: could not load font %s, using the bitmap font\n", S.opt.ot_font);
		} else {
			int cw = 0, ch = 0;
			if (S.opt.ot_fit_cols > 0) {
				int short_side = (int) (st.view_width < st.view_height ? st.view_width : st.view_height);
				/* advance scales ~linearly with size: estimate from 100px, then step down until it fits */
				S.otc.size_px = 100;
				measure_cell(&cw, &ch);
				int px = cw > 0 ? (short_side * 100) / (S.opt.ot_fit_cols * cw) + 1 : 0;
				for (; px > 6; px--) {
					S.otc.size_px = (unsigned short) px;
					measure_cell(&cw, &ch);
					if (cw > 0 && short_side / cw >= S.opt.ot_fit_cols)
						break;
				}
			} else {
				S.otc.size_pt = S.opt.ot_size_pt > 0 ? S.opt.ot_size_pt : 8.0f;
				measure_cell(&cw, &ch);
			}
			if (cw > 0 && ch > 0 && (int) st.view_width >= cw * 10 && (int) st.view_height >= ch * 4) {
				S.ot     = true;
				S.cell_w = cw;
				S.cell_h = ch;
				S.cols   = (int) st.view_width / cw;
				S.rows   = (int) st.view_height / ch;
				S.screen_area = (double) S.cols * cw * (double) S.rows * ch; /* OT grid */
				S.ot_bold        = load_style(S.opt.ot_font_bold, FNT_BOLD, "bold");
				S.ot_italic      = load_style(S.opt.ot_font_italic, FNT_ITALIC, "italic");
				S.ot_bold_italic = load_style(S.opt.ot_font_bold_italic, FNT_BOLD_ITALIC, "bold italic");
				S.x0     = ((int) st.view_width - S.cols * cw) / 2;
				S.y0     = ((int) st.view_height - S.rows * ch) / 2;
				if (S.otc.size_px)
					fprintf(stderr, "inkdisplay: font %s at %upx: cell %dx%d px\n", S.opt.ot_font,
						(unsigned) S.otc.size_px, cw, ch);
				else
					fprintf(stderr, "inkdisplay: font %s at %.1fpt: cell %dx%d px\n", S.opt.ot_font,
						(double) S.otc.size_pt, cw, ch);
			} else {
				fprintf(stderr, "inkdisplay: couldn't measure font %s (cell %dx%d), using the bitmap font\n",
					S.opt.ot_font, cw, ch);
				fbink_free_ot_fonts();
			}
		}
	}
	if (S.rows <= 0 || S.cols <= 0) {
		fbink_close(S.fd);
		return -1;
	}

	size_t n    = (size_t) S.rows * S.cols;
	S.want      = calloc(n, sizeof(cell));
	S.shown     = calloc(n, sizeof(cell));
	S.snap      = calloc(n, sizeof(cell));
	S.dirty_row = calloc((size_t) S.rows, 1);
	S.snap_rows = calloc((size_t) S.rows, 1);
	S.ov        = calloc(n, sizeof(cell));
	if (!S.want || !S.shown || !S.snap || !S.dirty_row || !S.snap_rows || !S.ov) {
		ink_close();
		return -1;
	}
	for (size_t i = 0; i < n; i++)
		S.shown[i].cp = CELL_UNKNOWN;

	pthread_mutex_init(&S.mu, NULL);
	pthread_condattr_t ca;
	pthread_condattr_init(&ca);
	pthread_condattr_setclock(&ca, CLOCK_MONOTONIC); /* deadlines use CLOCK_MONOTONIC */
	pthread_cond_init(&S.cv, &ca);
	pthread_condattr_destroy(&ca);

	if (pthread_create(&S.thr, NULL, display_main, NULL) != 0) {
		ink_close();
		return -1;
	}
	return 0;
}

void ink_size(int *rows, int *cols)
{
	if (rows) *rows = S.rows;
	if (cols) *cols = S.cols;
}

void ink_view_size(int *w, int *h)
{
	if (w) *w = S.view_w;
	if (h) *h = S.view_h;
}

int ink_cell_at(int x, int y, int *row, int *col)
{
	if (S.cell_w <= 0 || S.cell_h <= 0 || x < S.x0 || y < S.y0)
		return -1;
	int c = (x - S.x0) / S.cell_w, r = (y - S.y0) / S.cell_h;
	if (r >= S.rows || c >= S.cols)
		return -1;
	*row = r;
	*col = c;
	return 0;
}

void ink_put(int row, int col, uint32_t cp, uint8_t attr)
{
	if (row < 0 || col < 0 || row >= S.rows || col >= S.cols)
		return;
	if (cp < 0x20)
		cp = ' ';
	pthread_mutex_lock(&S.mu);
	cell *c = S.want + (size_t) row * S.cols + col;
	if (c->cp != cp || c->attr != attr) {
		c->cp   = cp;
		c->attr = attr;
		S.dirty_row[row] = 1;
		if (!S.dirty_any) {
			S.dirty_any = true;
			now_mono(&S.first_change);
		}
	}
	pthread_mutex_unlock(&S.mu);
}

void ink_get(int row, int col, uint32_t *cp, uint8_t *attr)
{
	if (row < 0 || col < 0 || row >= S.rows || col >= S.cols)
		return;
	pthread_mutex_lock(&S.mu);
	cell c = S.want[(size_t) row * S.cols + col];
	pthread_mutex_unlock(&S.mu);
	if (cp) *cp = c.cp;
	if (attr) *attr = c.attr;
}

void ink_clear(void)
{
	pthread_mutex_lock(&S.mu);
	for (size_t i = 0; i < (size_t) S.rows * S.cols; i++)
		S.want[i] = (cell){ ' ', 0 };
	S.want_clear = true;
	now_mono(&S.first_change);
	pthread_cond_signal(&S.cv);
	pthread_mutex_unlock(&S.mu);
}

static void mark_rows_dirty(int r0, int n)
{
	for (int r = r0; r < r0 + n && r < S.rows; r++)
		if (r >= 0)
			S.dirty_row[r] = 1;
	if (!S.dirty_any) {
		S.dirty_any = true;
		now_mono(&S.first_change);
	}
}

void ink_overlay_show(int row, int col, int rows, int cols, const uint32_t *cps, const uint8_t *attrs)
{
	if (rows <= 0 || cols <= 0 || row < 0 || col < 0 || row + rows > S.rows || col + cols > S.cols)
		return;
	pthread_mutex_lock(&S.mu);
	if (S.ov_active)
		mark_rows_dirty(S.ov_r, S.ov_h);
	S.ov_r = row;
	S.ov_c = col;
	S.ov_h = rows;
	S.ov_w = cols;
	for (int i = 0; i < rows * cols; i++)
		S.ov[i] = (cell){ cps[i] < 0x20 ? ' ' : cps[i], attrs[i] };
	S.ov_active  = true;
	S.ov_changed = true;
	mark_rows_dirty(row, rows);
	pthread_cond_signal(&S.cv);
	pthread_mutex_unlock(&S.mu);
}

void ink_overlay_hide(void)
{
	pthread_mutex_lock(&S.mu);
	if (S.ov_active) {
		S.ov_active  = false;
		S.ov_changed = true;
		mark_rows_dirty(S.ov_r, S.ov_h);
		pthread_cond_signal(&S.cv);
	}
	pthread_mutex_unlock(&S.mu);
}

int ink_reopen(const ink_options *opt)
{
	ink_stats st;
	ink_get_stats(&st);
	ink_close();
	int rc = ink_open(opt);
	if (rc == 0) {
		pthread_mutex_lock(&S.mu);
		S.stats = st;
		pthread_mutex_unlock(&S.mu);
	}
	return rc;
}

void ink_bell(void)
{
	pthread_mutex_lock(&S.mu);
	S.want_bell = true;
	pthread_cond_signal(&S.cv);
	pthread_mutex_unlock(&S.mu);
}

void ink_full_refresh(void)
{
	pthread_mutex_lock(&S.mu);
	S.want_clear = true; /* same path as ink_clear, minus the blanking */
	now_mono(&S.first_change);
	pthread_cond_signal(&S.cv);
	pthread_mutex_unlock(&S.mu);
}

void ink_flush(void)
{
	pthread_mutex_lock(&S.mu);
	if (S.dirty_any)
		pthread_cond_signal(&S.cv);
	pthread_mutex_unlock(&S.mu);
}

void ink_note_input(const struct timespec *t)
{
	pthread_mutex_lock(&S.mu);
	if (!S.input_pending) { /* keep the oldest unshown key press */
		S.input_time    = *t;
		S.input_pending = true;
	}
	pthread_mutex_unlock(&S.mu);
}

void ink_get_stats(ink_stats *out)
{
	pthread_mutex_lock(&S.mu);
	*out = S.stats;
	pthread_mutex_unlock(&S.mu);
}

void ink_close(void)
{
	if (S.thr) {
		pthread_mutex_lock(&S.mu);
		S.quit = true;
		pthread_cond_signal(&S.cv);
		pthread_mutex_unlock(&S.mu);
		pthread_join(S.thr, NULL);
		S.thr = 0;
	}
	if (S.ot) {
		fbink_free_ot_fonts();
		S.ot      = false;
		S.ot_bold = S.ot_italic = S.ot_bold_italic = false;
	}
	if (S.fd > 0) {
		if (S.rotated) {
			int rc = fbink_set_fb_info(S.fd, S.orig_rota, KEEP_CURRENT_BITDEPTH, KEEP_CURRENT_GRAYSCALE, &S.cfg);
			if (rc < 0)
				fprintf(stderr, "inkdisplay: could not restore screen rotation %u (error %d)\n",
					(unsigned) S.orig_rota, rc);
			S.rotated = false;
		}
		fbink_close(S.fd);
	}
	free(S.want);
	free(S.shown);
	free(S.snap);
	free(S.dirty_row);
	free(S.snap_rows);
	free(S.ov);
	S.ov = NULL;
	S.want = S.shown = S.snap = NULL;
	S.dirty_row = S.snap_rows = NULL;
	S.fd = -1;
}
