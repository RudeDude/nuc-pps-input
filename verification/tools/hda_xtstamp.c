/*
 * hda_xtstamp - does this HDA controller deliver hardware ART cross-timestamps?
 *
 * No wiring needed. Captures audio, discards it, and studies the timestamps.
 *   gcc -O2 -Wall -o hda_xtstamp hda_xtstamp.c -lasound -lm
 *   ./hda_xtstamp [-D hw:0,0] [-r 192000] [-s seconds] [-n reopen_count]
 *
 * T_aud = link position / rate and T_sys are latched together by the controller.
 * avail comes from a separate, earlier read of the DMA position buffer.
 *
 * Linux 6.8 azx_get_sync_time() divides the 24 MHz cycle count within a link
 * frame by the stream rate. Link frames are always 1/48000 s, so above 48 kHz
 * the sub-frame part of T_aud is too small by rate/48000. The "corrected" line
 * undoes that; the first residual line is the driver's value, untouched.
 */
#include <alsa/asoundlib.h>
#include <getopt.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define PERIOD 2048
#define CHK(x) do { int e_ = (x); if (e_ < 0) { \
	fprintf(stderr, "%s: %s\n", #x, snd_strerror(e_)); exit(1); } } while (0)

static int64_t ns(snd_htimestamp_t t) { return (int64_t)t.tv_sec * 1000000000LL + t.tv_nsec; }

static const char *tname(unsigned t)
{
	static const char *n[] = { "COMPAT", "DEFAULT", "LINK", "LINK_ABSOLUTE",
				   "LINK_ESTIMATED", "LINK_SYNCHRONIZED" };
	return t < 6 ? n[t] : "?";
}

/* T_aud in ns with the sub-frame part scaled back up; also returns whole frames */
static double fix_taud(int64_t ta, unsigned rate, int64_t *frames)
{
	int64_t f = (int64_t)((__int128)ta * rate / 1000000000);
	double whole = (double)f * 1e9 / rate;

	*frames = f;
	return whole + (ta - whole) * (rate / 48000);
}

/* least-squares line y(x): returns the slope, sets rms and worst residual */
static double fit(const double *x, const double *y, int n, double *rms, double *worst)
{
	double mx = 0, my = 0, sxx = 0, sxy = 0, ss = 0;

	for (int i = 0; i < n; i++) { mx += x[i] / n; my += y[i] / n; }
	for (int i = 0; i < n; i++) { sxx += (x[i] - mx) * (x[i] - mx); sxy += (x[i] - mx) * (y[i] - my); }
	double b = sxy / sxx;
	*worst = 0;
	for (int i = 0; i < n; i++) {
		double e = y[i] - my - b * (x[i] - mx);
		ss += e * e;
		if (fabs(e) > *worst) *worst = fabs(e);
	}
	*rms = sqrt(ss / n);
	return b;
}

static int run(const char *dev, unsigned rate, int secs, int pass)
{
	snd_pcm_t *pcm;
	snd_pcm_hw_params_t *hw;
	snd_pcm_sw_params_t *sw;
	snd_pcm_status_t *st;
	snd_pcm_uframes_t period = PERIOD, buffer = PERIOD * 4;
	unsigned r = rate;
	int max = (int)((int64_t)secs * rate / PERIOD), n = 0, dropped = 0, other = 0;
	unsigned last_type = 0;
	int64_t total = 0;

	CHK(snd_pcm_open(&pcm, dev, SND_PCM_STREAM_CAPTURE, 0));
	snd_pcm_hw_params_alloca(&hw);
	snd_pcm_sw_params_alloca(&sw);
	snd_pcm_status_alloca(&st);
	CHK(snd_pcm_hw_params_any(pcm, hw));
	CHK(snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED));
	CHK(snd_pcm_hw_params_set_format(pcm, hw, SND_PCM_FORMAT_S32_LE));
	CHK(snd_pcm_hw_params_set_channels(pcm, hw, 2));
	CHK(snd_pcm_hw_params_set_rate_near(pcm, hw, &r, 0));
	CHK(snd_pcm_hw_params_set_period_size_near(pcm, hw, &period, 0));
	CHK(snd_pcm_hw_params_set_buffer_size_near(pcm, hw, &buffer));
	CHK(snd_pcm_hw_params(pcm, hw));
	if (r != rate || period != PERIOD) {
		fprintf(stderr, "got rate %u period %lu, wanted %u/%d\n", r, period, rate, PERIOD);
		exit(1);
	}
	if (pass == 0)
		printf("driver advertises LINK_SYNCHRONIZED: %s\n",
		       snd_pcm_hw_params_supports_audio_ts_type(hw,
			SND_PCM_AUDIO_TSTAMP_TYPE_LINK_SYNCHRONIZED) ? "YES" : "NO");
	CHK(snd_pcm_sw_params_current(pcm, sw));
	CHK(snd_pcm_sw_params_set_tstamp_mode(pcm, sw, SND_PCM_TSTAMP_ENABLE));
	/* RAW, so chrony's slewing does not appear as audio jitter */
	CHK(snd_pcm_sw_params_set_tstamp_type(pcm, sw, SND_PCM_TSTAMP_TYPE_MONOTONIC_RAW));
	CHK(snd_pcm_sw_params(pcm, sw));

	int32_t *buf = malloc(PERIOD * 2 * sizeof(*buf));
	double *x = malloc(max * sizeof(*x)), *y = malloc(max * sizeof(*y)), *d = malloc(max * sizeof(*d));
	double *c = malloc(max * sizeof(*c));
	int64_t s0 = 0, a0 = 0, f0 = 0, step = 0;
	if (!buf || !x || !y || !d || !c)
		exit(1);

	CHK(snd_pcm_start(pcm));
	for (int i = 0; i < max; i++) {
		snd_pcm_sframes_t got = snd_pcm_readi(pcm, buf, PERIOD);
		if (got != PERIOD) {
			fprintf(stderr, "short read or xrun (%ld); pass aborted\n", (long)got);
			break;
		}
		total += got;
		snd_pcm_audio_tstamp_config_t cfg = {
			.type_requested = SND_PCM_AUDIO_TSTAMP_TYPE_LINK_SYNCHRONIZED };
		snd_pcm_audio_tstamp_report_t rep;
		snd_htimestamp_t ts, ta;
		snd_pcm_status_set_audio_htstamp_config(st, &cfg);
		CHK(snd_pcm_status(pcm, st));
		snd_pcm_status_get_htstamp(st, &ts);
		snd_pcm_status_get_audio_htstamp(st, &ta);
		snd_pcm_status_get_audio_htstamp_report(st, &rep);
		last_type = rep.actual_type;
		if (rep.actual_type != SND_PCM_AUDIO_TSTAMP_TYPE_LINK_SYNCHRONIZED) {
			other++;
			continue;
		}
		if (i < 20)		/* let the stream settle */
			continue;
		if (!n) { s0 = ns(ts); a0 = ns(ta); }
		double xs = ns(ta) - a0, ys = ns(ts) - s0;
		if (n && (ys <= y[n - 1] || fabs(ys - xs) > 1e8)) {	/* failed GTSCC read */
			dropped++;
			continue;
		}
		int64_t f;
		c[n] = fix_taud(ns(ta), rate, &f);
		if (!n) f0 = f;
		for (int64_t g = f - f0; g; ) { int64_t t = step % g; step = g; g = t; }	/* gcd */
		x[n] = xs;
		y[n] = ys;
		d[n] = (double)(total + (int64_t)snd_pcm_status_get_avail(st)) * 1e9 / rate - ns(ta);
		n++;
	}
	snd_pcm_close(pcm);

	printf("pass %d: actual_type=%s  samples=%d  dropped=%d  not_synchronized=%d\n",
	       pass, tname(last_type), n, dropped, other);
	if (n < 100) {
		printf("  RESULT: no usable hardware cross-timestamps\n");
		return 1;
	}
	double rms, worst, dmin = d[0], dmax = d[0], dm = 0;
	for (int i = 0; i < n; i++) {
		if (d[i] < dmin) dmin = d[i];
		if (d[i] > dmax) dmax = d[i];
		dm += d[i] / n;
	}
	double b = fit(x, y, n, &rms, &worst);
	printf("  T_sys vs T_aud: residual rms %.0f ns, worst %.0f ns, rate error %+.3f ppm\n",
	       rms, worst, (b - 1) * 1e6);
	if (rate % 48000 == 0) {
		b = fit(c, y, n, &rms, &worst);
		printf("  corrected (sub-frame x%u): residual rms %.0f ns, worst %.0f ns, rate error %+.3f ppm; link position step %lld frames\n",
		       rate / 48000, rms, worst, (b - 1) * 1e6, (long long)step);
	}
	printf("  (frames_read+avail)/fs - T_aud: mean %.3f us, spread %.3f us\n",
	       dm / 1000, (dmax - dmin) / 1000);
	free(buf); free(x); free(y); free(d); free(c);
	return 0;
}

int main(int argc, char **argv)
{
	const char *dev = "hw:0,0";
	int secs = 20, reps = 3, o, bad = 0;
	unsigned rate = 192000;

	while ((o = getopt(argc, argv, "D:r:s:n:")) != -1) {
		if (o == 'D') dev = optarg;
		else if (o == 'r') rate = strtoul(optarg, NULL, 0);
		else if (o == 's') secs = atoi(optarg);
		else if (o == 'n') reps = atoi(optarg);
		else return 2;
	}
	if (secs < 3 || rate < 8000) {
		fprintf(stderr, "need -s >= 3 and -r >= 8000\n");
		return 2;
	}
	for (int i = 0; i < reps; i++)
		bad |= run(dev, rate, secs, i);
	return bad;
}
