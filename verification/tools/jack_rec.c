/*
 * jack_rec - record audio plus corrected hardware cross-timestamps.
 *   gcc -O2 -Wall -o jack_rec jack_rec.c -lasound
 *   ./jack_rec PREFIX SECONDS OPENS     (192 kHz, stereo, S32, hw:0,0)
 * Each open writes PREFIX-NN.s32 (interleaved samples from stream start) and
 * PREFIX-NN.ts: "frames_read T_sys_ns T_aud_ns" once per period. T_sys is
 * CLOCK_MONOTONIC_RAW. T_aud has the sub-frame scaling fixed, see hda_xtstamp.c.
 */
#include <alsa/asoundlib.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define RATE 192000
#define PERIOD 2048
#define CHK(x) do { int e_ = (x); if (e_ < 0) { \
	fprintf(stderr, "%s: %s\n", #x, snd_strerror(e_)); exit(1); } } while (0)

static int64_t ns(snd_htimestamp_t t) { return (int64_t)t.tv_sec * 1000000000LL + t.tv_nsec; }

static void one(const char *prefix, int secs, int k)
{
	static int32_t buf[PERIOD * 2];
	char name[512];
	snd_pcm_t *pcm;
	snd_pcm_hw_params_t *hw;
	snd_pcm_sw_params_t *sw;
	snd_pcm_status_t *st;
	int64_t total = 0;

	snprintf(name, sizeof(name), "%s-%02d.s32", prefix, k);
	FILE *a = fopen(name, "wb");
	snprintf(name, sizeof(name), "%s-%02d.ts", prefix, k);
	FILE *t = fopen(name, "w");
	if (!a || !t) { perror(name); exit(1); }

	CHK(snd_pcm_open(&pcm, "hw:0,0", SND_PCM_STREAM_CAPTURE, 0));
	snd_pcm_hw_params_alloca(&hw);
	snd_pcm_sw_params_alloca(&sw);
	snd_pcm_status_alloca(&st);
	CHK(snd_pcm_hw_params_any(pcm, hw));
	CHK(snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED));
	CHK(snd_pcm_hw_params_set_format(pcm, hw, SND_PCM_FORMAT_S32_LE));
	CHK(snd_pcm_hw_params_set_channels(pcm, hw, 2));
	CHK(snd_pcm_hw_params_set_rate(pcm, hw, RATE, 0));
	CHK(snd_pcm_hw_params_set_period_size(pcm, hw, PERIOD, 0));
	CHK(snd_pcm_hw_params_set_buffer_size(pcm, hw, PERIOD * 16));
	CHK(snd_pcm_hw_params(pcm, hw));
	CHK(snd_pcm_sw_params_current(pcm, sw));
	CHK(snd_pcm_sw_params_set_tstamp_mode(pcm, sw, SND_PCM_TSTAMP_ENABLE));
	CHK(snd_pcm_sw_params_set_tstamp_type(pcm, sw, SND_PCM_TSTAMP_TYPE_MONOTONIC_RAW));
	CHK(snd_pcm_sw_params(pcm, sw));
	CHK(snd_pcm_start(pcm));
	while (total < (int64_t)secs * RATE) {
		snd_pcm_sframes_t got = snd_pcm_readi(pcm, buf, PERIOD);
		if (got != PERIOD) { fprintf(stderr, "open %d: xrun or short read\n", k); exit(1); }
		if (fwrite(buf, 8, PERIOD, a) != PERIOD) { perror("write"); exit(1); }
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
		if (rep.actual_type != SND_PCM_AUDIO_TSTAMP_TYPE_LINK_SYNCHRONIZED)
			continue;
		int64_t f = (int64_t)((__int128)ns(ta) * RATE / 1000000000);
		double whole = (double)f * 1e9 / RATE;
		fprintf(t, "%lld %lld %.1f\n", (long long)total, (long long)ns(ts),
			whole + (ns(ta) - whole) * (RATE / 48000));
	}
	snd_pcm_close(pcm);
	if (fclose(a) || fclose(t)) { perror("close"); exit(1); }
}

int main(int argc, char **argv)
{
	if (argc != 4) return 2;
	for (int k = 0; k < atoi(argv[3]); k++)
		one(argv[1], atoi(argv[2]), k);
	return 0;
}
