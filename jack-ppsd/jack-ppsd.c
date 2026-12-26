/*
 * jack-ppsd - time a PPS signal on the front headset jack of an Intel NUC7i7BNH
 * and feed it to chrony through a SOCK refclock.
 *
 *   gcc -O2 -Wall -Wextra -o jack-ppsd jack-ppsd.c -lasound -lm
 *
 *   jack-ppsd -s /run/chrony.jack.sock      normal use, 1 pulse per second
 *   jack-ppsd -v -i 0.1 -c right -t 60      bench test with make_timing_wav.py
 *   jack-ppsd -v -i 0.1 -c right -r PREFIX  replay a jack_rec recording
 *
 * Needs the codec model "dell-headset-multi", see verification/REPORT.md.
 *
 * Method: the controller latches system time and audio link time together, so
 * the time of a sample does not depend on software delays. The edge position
 * between samples comes from the phase slope of the edge against an averaged
 * template. The template is normalised to zero phase slope, so the reference
 * point depends on the pulse shape only, not on when the daemon started.
 *
 * Polarity is found from the pulse width: the high part must be the shorter one.
 *
 * The codec's fixed delay is NOT removed. Give it to chrony as "offset".
 */
#include <alsa/asoundlib.h>
#include <complex.h>
#include <errno.h>
#include <getopt.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#define RATE	192000
#define PERIOD	2048
#define RING	(1 << 16)	/* samples kept, 0.34 s */
#define SEG	256		/* samples of slope analysed per edge */
#define PRE	64		/* of which before the edge */
#define BINS	80		/* 750 Hz each, up to 60 kHz */
#define NTS	32		/* timestamp pairs kept */
#define MAXLEARN 64
#define MIN_STEP 0.002		/* smallest usable edge, fraction of full scale */
#define MIN_MATCH 0.98		/* reject edges less like the template than this */
#define PPM_TOL	200e-6		/* pulse spacing tolerance */

enum { RUN_END, RUN_AGAIN };

static const char *dev = "hw:0,0", *ctl_name = "hw:0", *sock_path, *replay;
static double interval = 1.0, max_secs;
static int chan, invert, auto_pol = 1, verbose, learn_n = 16, no_setup;
static volatile sig_atomic_t stop;

static void on_signal(int s) { (void)s; stop = 1; }

static void say(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
	putchar('\n');
	fflush(stdout);
}

/* ---------- chrony SOCK refclock ---------- */

struct sock_sample {		/* chrony refclock_sock.c */
	struct timeval tv;
	double offset;
	int pulse, leap, _pad, magic;
};

static void send_chrony(int64_t t_ns, double frac_ns)
{
	static int fd = -1, failing;
	struct sockaddr_un sa = { .sun_family = AF_UNIX };
	struct sock_sample m = { .pulse = 1, .magic = 0x534f434b };
	int64_t sec = t_ns / 1000000000;

	m.tv.tv_sec = sec;
	m.tv.tv_usec = (t_ns - sec * 1000000000) / 1000;
	/* chrony negates this itself: send how far past the second the clock read */
	m.offset = ((double)(t_ns - sec * 1000000000) + frac_ns) * 1e-9;
	if (fd < 0 && (fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0)) < 0)
		return;
	snprintf(sa.sun_path, sizeof(sa.sun_path), "%s", sock_path);
	if (sendto(fd, &m, sizeof(m), 0, (struct sockaddr *)&sa, sizeof(sa)) != sizeof(m)) {
		if (!failing)
			say("cannot send to %s: %s", sock_path, strerror(errno));
		failing = 1;
	} else if (failing) {
		say("sending to %s again", sock_path);
		failing = 0;
	}
}

/* ---------- edge timing ---------- */

struct pair { int64_t sys_ns, frame; double sub; };	/* audio time = frame/RATE + sub seconds */

static double ring[RING];
static struct pair ts[NTS];
static int64_t total, nts;
static double window[SEG];
static double complex twiddle[BINS][SEG], tmpl[BINS], learnt[MAXLEARN][BINS];
static double weight[BINS];
static int nlearnt, have_tmpl;
static double thr, gmax, gmin;
static int windows, learn_miss;
static int64_t acq_from, blank_until, cand = -1, last_n, learn_last, rise_at, high_len;
static double last_frac;
static int have_last, misses;
static long n_ok, n_bad;
static int64_t last_good_total;
static double st_amp, st_match;		/* sums since the last status line */
static long st_n;
static double last_gap, st_d2;	/* jitter, on the audio clock: chrony steers the system clock */
static long st_nd2;
static double st_peak[2];
static long st_clip;

static double at(int64_t n) { return ring[n & (RING - 1)]; }

static void acquire(int64_t from)
{
	thr = gmax = 0;
	gmin = 1e9;
	windows = 0;
	acq_from = from;
	cand = -1;
	rise_at = high_len = 0;
}

static void forget_shape(void) { nlearnt = have_tmpl = 0; }

static void reset_stream(void)
{
	total = nts = 0;
	acquire(20 * PERIOD);		/* skip the start-up transient */
	blank_until = 0;
	if (!have_tmpl)
		nlearnt = 0;
	have_last = misses = 0;
	last_good_total = 0;
	last_gap = 0;
}

static void init_tables(void)
{
	for (int k = 0; k < SEG; k++) {		/* flat around the edge, tapered ends */
		double e = fmin(k + 0.5, SEG - k - 0.5) / 32;
		window[k] = e < 1 ? 0.5 - 0.5 * cos(M_PI * e) : 1;
	}
	for (int b = 0; b < BINS; b++)
		for (int k = 0; k < SEG; k++)
			twiddle[b][k] = window[k] * cexp(-I * 2 * M_PI * (b + 1) * (k - PRE) / SEG);
}

static double omega(int b) { return 2 * M_PI * (b + 1) / SEG; }

/* weighted phase slope of a against r, as a delay in samples */
static double slope(const double complex *a, const double complex *r, double shift)
{
	double num = 0, den = 0;

	for (int b = 0; b < BINS; b++) {
		double w = omega(b);
		double complex c = a[b] * cexp(I * w * shift) * conj(r[b]);
		num += carg(c) * w * weight[b];
		den += w * w * weight[b];
	}
	return -num / den;
}

static double delay_of(const double complex *x, const double complex *r)
{
	double t = 0;

	for (int i = 0; i < 4; i++)
		t += slope(x, r, t);
	return t;
}

/*
 * Delay of the template's own phase slope, unwrapped because shapes may be lopsided.
 * Weighted towards the steep part of the edge, so AC coupling hardly moves it.
 */
static double own_delay(void)
{
	double num = 0, den = 0, ph = carg(tmpl[0]), top = 0, w[BINS];

	for (int b = 0; b < BINS; b++)
		top = fmax(top, w[b] = weight[b] * omega(b) * omega(b));
	for (int b = 0; b < BINS && w[b] > 1e-3 * top; b++) {
		if (b)
			ph += carg(tmpl[b] * conj(tmpl[b - 1]));
		num += ph * omega(b) * w[b];
		den += omega(b) * omega(b) * w[b];
	}
	return -num / den;
}

/* 1 = same shape as the template */
static double likeness(const double complex *x, double tau)
{
	double complex num = 0;
	double e = 0, r = 0;

	for (int b = 0; b < BINS; b++) {
		num += x[b] * cexp(I * omega(b) * tau) * conj(tmpl[b]);
		e += creal(x[b] * conj(x[b]));
		r += creal(tmpl[b] * conj(tmpl[b]));
	}
	return creal(num) / sqrt(e * r);
}

static void set_weights(void)
{
	for (int b = 0; b < BINS; b++)
		weight[b] = creal(tmpl[b] * conj(tmpl[b]));
}

static double make_template(void)	/* returns the worst likeness of the pulses used */
{
	double tau[MAXLEARN] = { 0 };

	memcpy(tmpl, learnt[0], sizeof(tmpl));
	set_weights();
	for (int it = 0; it < 8; it++) {
		for (int i = 0; i < nlearnt; i++)
			tau[i] = delay_of(learnt[i], tmpl);
		for (int b = 0; b < BINS; b++) {
			double complex s = 0;
			for (int i = 0; i < nlearnt; i++)
				s += learnt[i][b] * cexp(I * omega(b) * tau[i]);
			tmpl[b] = s / nlearnt;
		}
		set_weights();
		double t0 = own_delay();	/* move the reference to zero phase slope */
		for (int b = 0; b < BINS; b++)
			tmpl[b] *= cexp(I * omega(b) * t0);
	}
	double worst = 1;
	for (int i = 0; i < nlearnt; i++)
		worst = fmin(worst, likeness(learnt[i], delay_of(learnt[i], tmpl)));
	return worst;
}

static void learn(int64_t p, const double complex *x)
{
	double gap = (double)(p - learn_last) / RATE, high = (double)high_len / RATE;
	double k = round(gap / interval);

	if (nlearnt) {
		if (k < 1 || fabs(gap - k * interval) > PPM_TOL * k * interval + 20e-6) {
			if (++learn_miss < 3)
				return;		/* probably a click among the pulses */
			nlearnt = 0;		/* or the first one was the click */
		} else {
			last_good_total = total;
		}
	}
	learn_miss = 0;
	learn_last = p;
	memcpy(learnt[nlearnt++], x, sizeof(learnt[0]));
	if (nlearnt < learn_n)
		return;
	if (auto_pol && high > 0.55 * interval) {
		say("signal is high for %.1f ms of %.0f: it arrives inverted, flipping it",
		    high * 1e3, interval * 1e3);
		invert = !invert;
		forget_shape();
		acquire(total + PERIOD);
		return;
	}
	double worst = make_template();
	if (worst < MIN_MATCH) {
		say("the pulses differ too much from each other (%.3f), learning again", worst);
		forget_shape();
		return;
	}
	have_tmpl = 1;
	say("learnt the pulse shape from %d pulses, %s, %.1f ms long", nlearnt,
	    invert ? "inverted" : "not inverted", high * 1e3);
	if (high > 0.45 * interval)
		say("warning: cannot tell the polarity of a near-square wave, use -p");
}

/* system time of sample position n + frac; 0 if it is not bracketed */
static int to_system(int64_t n, double frac, int64_t *ns, double *frac_ns)
{
	for (int64_t i = nts - 1; i > 0 && i > nts - NTS; i--) {
		const struct pair *b = &ts[i % NTS], *a = &ts[(i - 1) % NTS];
		double to_a = ((double)(n - a->frame) + frac) / RATE - a->sub;
		double span = (double)(b->frame - a->frame) / RATE + b->sub - a->sub;
		double sys = (double)(b->sys_ns - a->sys_ns);

		if (to_a < 0)
			continue;
		if (to_a > span || fabs(sys * 1e-9 / span - 1) > 2e-3)
			return 0;			/* no later stamp, or the clock was stepped */
		double d = to_a / span * sys;
		*ns = a->sys_ns + (int64_t)floor(d);
		*frac_ns = d - floor(d);
		return 1;
	}
	return 0;
}

static void status_line(void)
{
	say("pulses: %ld good, %ld rejected; step %.3f of full scale, match %.4f, jitter %.1f ns",
	    n_ok, n_bad, st_amp / st_n, st_match / st_n, st_nd2 ? sqrt(st_d2 / st_nd2 / 6) * 1e9 : 0.0);
	say("levels: left (tip) peak %.1f dBFS, right (ring) peak %.1f dBFS%s",
	    20 * log10(st_peak[0] + 1e-9), 20 * log10(st_peak[1] + 1e-9),
	    st_clip ? "  CLIPPING, turn the signal down" : "");
	st_n = st_nd2 = st_clip = 0;
	st_peak[0] = st_peak[1] = 0;
	st_amp = st_match = st_d2 = 0;
}

static void reject(int64_t p, const char *why, double v)
{
	n_bad++;
	if (verbose)
		say("rejected at sample %lld: %s (%.6g)", (long long)p, why, v);
}

static void edge(int64_t p)
{
	double complex x[BINS];
	double lo = 0, hi = 0;

	for (int b = 0; b < BINS; b++) {
		x[b] = 0;
		for (int k = 0; k < SEG; k++)
			x[b] += twiddle[b][k] * (at(p - PRE + k + 1) - at(p - PRE + k));
		x[b] /= omega(b);	/* undo the differencing: best weights for white noise */
	}
	for (int k = 0; k < 16; k++) {
		lo += at(p - 40 + k) / 16;
		hi += at(p + 40 + k) / 16;
	}
	if (!have_tmpl) {
		learn(p, x);
		return;
	}

	double tau = delay_of(x, tmpl);
	double match = likeness(x, tau);
	if (match < MIN_MATCH) {
		reject(p, "shape does not match", match);
		return;
	}

	int64_t n = p;				/* slope sample k sits at p - PRE + k + 0.5 */
	double frac = tau + 0.5;
	if (have_last) {
		double gap = ((double)(n - last_n) + frac - last_frac) / RATE;
		double k = round(gap / interval);
		if (k < 1 || fabs(gap - k * interval) > PPM_TOL * k * interval + 10e-6) {
			reject(p, "wrong spacing in seconds", gap);
			if (++misses >= 5)
				have_last = 0;	/* the reference itself may be the odd one */
			return;
		}
		if (k == 1 && last_gap > 0) {
			st_d2 += (gap - last_gap) * (gap - last_gap);
			st_nd2++;
		}
		last_gap = k == 1 ? gap : 0;
	}
	last_n = n;
	last_frac = frac;
	misses = 0;
	if (!have_last) {
		have_last = 1;
		return;
	}

	int64_t ns;
	double fns;
	if (!to_system(n, frac, &ns, &fns)) {
		reject(p, "no usable timestamp", 0);
		return;
	}
	n_ok++;
	last_good_total = total;
	st_n++;
	st_amp += hi - lo;
	st_match += match;
	if (verbose)
		say("edge %lld %.4f sys %lld.%03d step %.4f match %.5f", (long long)n, frac,
		    (long long)ns, (int)(fns * 1000), hi - lo, match);
	if (sock_path)
		send_chrony(ns, fns);
	if (st_n >= 60 / (interval < 1 ? interval : 1) / (interval < 1 ? 6 : 1))
		status_line();
}

/* look for edges in the samples added since position "from" */
static void scan(int64_t from)
{
	int64_t hold = (int64_t)(0.7 * interval * RATE);

	for (int64_t n = from; n < total; n++) {
		if (n < acq_from + 8)
			continue;
		double g = at(n) - at(n - 4);
		if (thr == 0) {				/* measure the edge size first */
			if (g > gmax) gmax = g;
			if (n - acq_from > (int64_t)(1.1 * interval * RATE)) {
				/* the pulse is in every window, a click only in some */
				gmin = fmin(gmin, gmax);
				gmax = 0;
				acq_from = n;
				if (++windows == 3) {
					if (gmin > MIN_STEP)
						thr = gmin / 2;
					gmin = 1e9;
					windows = 0;
					blank_until = n;
				}
			}
			continue;
		}
		if (rise_at && g < -thr) {		/* end of the high part */
			high_len = n - rise_at;
			rise_at = 0;
		}
		if (cand < 0 && n >= blank_until && g > thr)
			cand = rise_at = n;
		if (cand >= 0 && n == cand + SEG) {	/* enough samples after the edge */
			int64_t p = cand - 8;
			for (int64_t m = cand - 8; m < cand + 24; m++)
				if (at(m + 1) - at(m) > at(p + 1) - at(p))
					p = m;
			edge(p);
			if (thr != 0)
				blank_until = cand + hold;
			cand = -1;
		}
	}
}

static void add_block(const int32_t *buf)
{
	int64_t from = total;

	for (int i = 0; i < PERIOD; i++, total++)
		ring[total & (RING - 1)] = (invert ? -1.0 : 1.0) * buf[2 * i + chan] / 2147483648.0;
	if (from >= 20 * PERIOD)		/* skip the start-up transient */
		for (int i = 0; i < 2 * PERIOD; i++) {
			double v = fabs(buf[i] / 2147483648.0);
			st_peak[i & 1] = fmax(st_peak[i & 1], v);
			st_clip += v > 0.98;
		}
	/* scan() looks SEG samples back at most, far less than RING */
	scan(from);
}

static void add_pair(int64_t sys_ns, int64_t frame, double sub)
{
	struct pair *p = &ts[nts++ % NTS];
	p->sys_ns = sys_ns; p->frame = frame; p->sub = sub;
}

/* ---------- replay ---------- */

static int run_replay(void)
{
	static int32_t buf[PERIOD * 2];
	char name[512];
	long long fr, sys;
	double ta;

	snprintf(name, sizeof(name), "%s.s32", replay);
	FILE *a = fopen(name, "rb");
	snprintf(name, sizeof(name), "%s.ts", replay);
	FILE *t = fopen(name, "r");
	if (!a || !t) { perror(name); exit(1); }
	reset_stream();
	while (fread(buf, 8, PERIOD, a) == PERIOD && fscanf(t, "%lld %lld %lf", &fr, &sys, &ta) == 3) {
		int64_t f = (int64_t)floor(ta * RATE * 1e-9);
		add_pair(sys, f, ta * 1e-9 - (double)f / RATE);
		add_block(buf);
	}
	fclose(a);
	fclose(t);
	return RUN_END;
}

/* ---------- live capture ---------- */

static int cset(snd_ctl_t *ctl, const char *name, long v, const char *item)
{
	snd_ctl_elem_info_t *info;
	snd_ctl_elem_value_t *val;
	int e;

	snd_ctl_elem_info_alloca(&info);
	snd_ctl_elem_value_alloca(&val);
	snd_ctl_elem_info_set_interface(info, SND_CTL_ELEM_IFACE_MIXER);
	snd_ctl_elem_info_set_name(info, name);
	if ((e = snd_ctl_elem_info(ctl, info)) < 0)
		return e;
	snd_ctl_elem_value_set_interface(val, SND_CTL_ELEM_IFACE_MIXER);
	snd_ctl_elem_value_set_name(val, name);
	if (item) {
		unsigned n = snd_ctl_elem_info_get_items(info), i;
		for (i = 0; i < n; i++) {
			snd_ctl_elem_info_set_item(info, i);
			if (snd_ctl_elem_info(ctl, info) >= 0 &&
			    !strcmp(snd_ctl_elem_info_get_item_name(info), item))
				break;
		}
		if (i == n)
			return -ENOENT;
		v = i;
	}
	for (unsigned i = 0; i < snd_ctl_elem_info_get_count(info); i++)
		switch (snd_ctl_elem_info_get_type(info)) {
		case SND_CTL_ELEM_TYPE_BOOLEAN: snd_ctl_elem_value_set_boolean(val, i, v); break;
		case SND_CTL_ELEM_TYPE_INTEGER: snd_ctl_elem_value_set_integer(val, i, v); break;
		case SND_CTL_ELEM_TYPE_ENUMERATED: snd_ctl_elem_value_set_enumerated(val, i, v); break;
		default: return -EINVAL;
		}
	return snd_ctl_elem_write(ctl, val);
}

/* 1 plugged in, 0 not, <0 error */
static int jack_in(snd_ctl_t *ctl)
{
	snd_ctl_elem_value_t *val;
	int e;

	snd_ctl_elem_value_alloca(&val);
	snd_ctl_elem_value_set_interface(val, SND_CTL_ELEM_IFACE_CARD);
	snd_ctl_elem_value_set_name(val, "Headphone Mic Jack");
	e = snd_ctl_elem_read(ctl, val);
	return e < 0 ? e : snd_ctl_elem_value_get_boolean(val, 0);
}

static int source_is(snd_ctl_t *ctl, const char *item)
{
	snd_ctl_elem_info_t *info;
	snd_ctl_elem_value_t *val;

	snd_ctl_elem_info_alloca(&info);
	snd_ctl_elem_value_alloca(&val);
	snd_ctl_elem_value_set_interface(val, SND_CTL_ELEM_IFACE_MIXER);
	snd_ctl_elem_value_set_name(val, "Capture Source");
	if (snd_ctl_elem_read(ctl, val) < 0)
		return 0;
	snd_ctl_elem_info_set_interface(info, SND_CTL_ELEM_IFACE_MIXER);
	snd_ctl_elem_info_set_name(info, "Capture Source");
	snd_ctl_elem_info_set_item(info, snd_ctl_elem_value_get_enumerated(val, 0));
	return snd_ctl_elem_info(ctl, info) >= 0 &&
	       !strcmp(snd_ctl_elem_info_get_item_name(info), item);
}

static snd_pcm_t *open_pcm(void)
{
	snd_pcm_t *pcm;
	snd_pcm_hw_params_t *hw;
	snd_pcm_sw_params_t *sw;
	const char *what = "open";
	static unsigned failed;			/* opens in a row */

	/* Without NONBLOCK this would wait, silently, while another program has the device. */
	int e = snd_pcm_open(&pcm, dev, SND_PCM_STREAM_CAPTURE, SND_PCM_NONBLOCK);

	if (e < 0) {
		if (failed++ % 12 == 0)		/* the callers retry every 5 s: log once a minute */
			say("cannot open %s: %s, still trying", dev, snd_strerror(e));
		return NULL;
	}
	if (failed)
		say("opened %s after %u failed tries", dev, failed);
	failed = 0;
	snd_pcm_hw_params_alloca(&hw);
	snd_pcm_sw_params_alloca(&sw);
#define TRY(x) if (what = #x, (e = (x)) < 0) goto fail
	TRY(snd_pcm_nonblock(pcm, 0));		/* but reads should wait */
	TRY(snd_pcm_hw_params_any(pcm, hw));
	TRY(snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED));
	TRY(snd_pcm_hw_params_set_format(pcm, hw, SND_PCM_FORMAT_S32_LE));
	TRY(snd_pcm_hw_params_set_channels(pcm, hw, 2));
	TRY(snd_pcm_hw_params_set_rate(pcm, hw, RATE, 0));
	TRY(snd_pcm_hw_params_set_period_size(pcm, hw, PERIOD, 0));
	TRY(snd_pcm_hw_params_set_buffer_size(pcm, hw, PERIOD * 16));
	TRY(snd_pcm_hw_params(pcm, hw));
	TRY(snd_pcm_sw_params_current(pcm, sw));
	TRY(snd_pcm_sw_params_set_tstamp_mode(pcm, sw, SND_PCM_TSTAMP_ENABLE));
	/* system time, because that is what chrony steers and compares */
	TRY(snd_pcm_sw_params_set_tstamp_type(pcm, sw, SND_PCM_TSTAMP_TYPE_GETTIMEOFDAY));
	TRY(snd_pcm_sw_params(pcm, sw));
	TRY(snd_pcm_start(pcm));
	return pcm;
fail:
	say("%s: %s", what, snd_strerror(e));
	snd_pcm_close(pcm);
	return NULL;
}

/* Connect the jack to the converter. The order matters, see REPORT.md finding 2. */
static int engage(snd_ctl_t *ctl)
{
	static int32_t buf[PERIOD * 2];
	int e, told = 0;

	if ((e = cset(ctl, "Capture Source", 0, "Internal Mic")) < 0) {
		say("no switchable input (%s): is the codec model dell-headset-multi?", snd_strerror(e));
		return -1;
	}
	snd_pcm_t *pcm = open_pcm();		/* clears a stale stream number */
	if (!pcm)
		return -1;
	for (int i = 0; i < 4; i++)
		snd_pcm_readi(pcm, buf, PERIOD);
	snd_pcm_close(pcm);

	while (!stop && (e = jack_in(ctl)) == 0) {
		if (!told++)
			say("waiting for a plug in the headset jack");
		sleep(1);
	}
	if (stop || e < 0)
		return -1;
	sleep(told ? 3 : 0);
	if ((e = cset(ctl, "Capture Source", 0, "Headset Mic")) < 0)
		goto bad;
	sleep(3);
	if ((e = cset(ctl, "Capture Source", 0, "Headphone Mic")) < 0 ||
	    (e = cset(ctl, "Headphone Mic Boost Volume", 0, NULL)) < 0 ||
	    (e = cset(ctl, "Capture Volume", 23, NULL)) < 0 ||	/* 0 dB */
	    (e = cset(ctl, "Capture Switch", 1, NULL)) < 0)
		goto bad;
	sleep(1);
	return 0;
bad:
	say("mixer: %s", snd_strerror(e));
	return -1;
}

static int run_live(snd_ctl_t *ctl)
{
	static int32_t buf[PERIOD * 2];
	static double secs;
	snd_pcm_status_t *st;
	int64_t blocks = 0;
	int ret = RUN_AGAIN, bad_ts = 0;

	if (!no_setup && engage(ctl) < 0) {
		if (!stop)
			sleep(5);
		return stop ? RUN_END : RUN_AGAIN;
	}
	snd_pcm_t *pcm = open_pcm();
	if (!pcm) {
		sleep(5);
		return stop ? RUN_END : RUN_AGAIN;
	}
	snd_pcm_status_alloca(&st);
	reset_stream();
	say("listening on %s, %s channel", dev, chan ? "right (ring)" : "left (tip)");
	while (!stop) {
		snd_pcm_sframes_t got = snd_pcm_readi(pcm, buf, PERIOD);
		if (got != PERIOD) {
			if (!stop)
				say("capture stopped (%s), restarting", got < 0 ? snd_strerror(got) : "short read");
			break;
		}
		snd_pcm_audio_tstamp_config_t cfg = {
			.type_requested = SND_PCM_AUDIO_TSTAMP_TYPE_LINK_SYNCHRONIZED };
		snd_pcm_audio_tstamp_report_t rep;
		snd_htimestamp_t s, a;
		snd_pcm_status_set_audio_htstamp_config(st, &cfg);
		if (snd_pcm_status(pcm, st) < 0)
			break;
		snd_pcm_status_get_htstamp(st, &s);
		snd_pcm_status_get_audio_htstamp(st, &a);
		snd_pcm_status_get_audio_htstamp_report(st, &rep);
		if (rep.actual_type == SND_PCM_AUDIO_TSTAMP_TYPE_LINK_SYNCHRONIZED) {
			/* undo the driver's sub-frame scaling, REPORT.md finding 1 */
			__int128 v = ((__int128)a.tv_sec * 1000000000 + a.tv_nsec) * RATE;
			int64_t f = (int64_t)(v / 1000000000);
			double sub = (double)(v - (__int128)f * 1000000000) * 1e-9 / RATE;
			add_pair((int64_t)s.tv_sec * 1000000000 + s.tv_nsec, f, sub * (RATE / 48000));
			bad_ts = 0;
		} else if (++bad_ts == 100) {
			say("no hardware timestamps from this device, giving up");
			ret = RUN_END;
			break;
		}
		add_block(buf);
		secs += (double)PERIOD / RATE;
		if (max_secs > 0 && secs >= max_secs) {
			ret = RUN_END;
			break;
		}
		if (++blocks % 188)			/* about every 2 s */
			continue;
		if (!no_setup && jack_in(ctl) != 1) {
			say("plug removed");
			break;
		}
		if (!no_setup && !source_is(ctl, "Headphone Mic")) {
			say("another program changed the input, setting it up again");
			break;
		}
		if (total - last_good_total > 60LL * RATE) {
			say("no good pulse for 60 s, starting again");
			forget_shape();
			break;
		}
	}
	snd_pcm_close(pcm);
	return stop ? RUN_END : ret;
}

int main(int argc, char **argv)
{
	int o;

	while ((o = getopt(argc, argv, "D:C:c:i:l:np:r:s:t:v")) != -1)
		switch (o) {
		case 'D': dev = optarg; break;
		case 'C': ctl_name = optarg; break;
		case 'c': chan = optarg[0] == 'r'; break;
		case 'i': interval = atof(optarg); break;
		case 'p': auto_pol = optarg[0] == 'a'; invert = optarg[0] == 'n'; break;
		case 'l': learn_n = atoi(optarg); break;
		case 'n': no_setup = 1; break;
		case 'r': replay = optarg; break;
		case 's': sock_path = optarg; break;
		case 't': max_secs = atof(optarg); break;
		case 'v': verbose = 1; break;
		default:
			fprintf(stderr, "usage: %s [-s chrony.sock] [-c left|right] [-i seconds] [-p auto|pos|neg] [-l learn]"
				" [-D pcm] [-C ctl] [-n] [-r replay] [-t seconds] [-v]\n", argv[0]);
			return 2;
		}
	if (interval < 0.05 || interval > 10 || learn_n < 4 || learn_n > MAXLEARN) {
		fprintf(stderr, "need 0.05 <= interval <= 10 and 4 <= learn <= %d\n", MAXLEARN);
		return 2;
	}
	if (sock_path && interval != 1.0) {
		fprintf(stderr, "chrony output needs one pulse per second\n");
		return 2;
	}
	init_tables();
	if (replay) {
		run_replay();
	} else {
		struct sigaction sa = { .sa_handler = on_signal };	/* no SA_RESTART */
		snd_ctl_t *ctl;
		int e;
		sigaction(SIGINT, &sa, NULL);
		sigaction(SIGTERM, &sa, NULL);
		if ((e = snd_ctl_open(&ctl, ctl_name, 0)) < 0) {
			say("%s: %s", ctl_name, snd_strerror(e));
			return 1;
		}
		while (run_live(ctl) == RUN_AGAIN)
			;
		if (!no_setup) {			/* leave the input muted */
			cset(ctl, "Capture Switch", 0, NULL);
			cset(ctl, "Capture Volume", 0, NULL);
			cset(ctl, "Capture Source", 0, "Internal Mic");
		}
		snd_ctl_close(ctl);
	}
	if (st_n)
		status_line();
	else
		say("no pulses timed; levels: left (tip) %.1f dBFS, right (ring) %.1f dBFS%s",
		    20 * log10(st_peak[0] + 1e-9), 20 * log10(st_peak[1] + 1e-9), st_clip ? "  CLIPPING" : "");
	return 0;
}
