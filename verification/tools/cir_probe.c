/*
 * cir_probe - learn how the ITE8708 receiver really behaves, by polling it.
 *
 * Run it through cir_probe.sh, which detaches the ite-cir driver first.
 * Uses no interrupts. Registers and values follow Linux 6.8 ite-cir.c/.h.
 *   gcc -O2 -Wall -o cir_probe cir_probe.c
 *   sudo ./cir_probe [io_base] [triggers] [raw_file]
 * raw_file gets every byte with the time it was first seen, for cir_jitter.py.
 */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/io.h>
#include <time.h>

enum { DR = 0, MSTCR = 1, IER = 2, RFSR = 4, RCR = 5, BANKSEL = 7 };	/* low bank */
enum { BDLR = 1, BDHR = 2 };						/* HRAE = 1 */
#define HRAE    0x80
#define FIFOCLR 0x02
#define FIFOTL  0x0c	/* 0x00 selects a 1-byte threshold */
#define RXACT   0x08
#define RXEND   0x10
#define RDWOS   0x20
#define RXEN    0x80
#define RXFBC   0x3f
#define MAXB    4096
#define WINDOW_NS 90000000LL	/* watch 90 ms after each trigger */

static unsigned base = 0x3e0;
static uint8_t rd(int r) { return inb(base + r); }
static void wr(int r, uint8_t v) { outb(v, base + r); }
static int64_t now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC_RAW, &t);
	return t.tv_sec * 1000000000LL + t.tv_nsec;
}
static void idle_rx(void)	/* as it8708_idle_rx() */
{
	wr(RCR, rd(RCR) | RXACT);
	wr(MSTCR, rd(MSTCR) | FIFOCLR);
}

int main(int argc, char **argv)
{
	static uint8_t b[MAXB];
	static int64_t seen[MAXB], gap[MAXB];
	FILE *raw = NULL;
	int want = 10, aligned = 0, streamed = 0, rearmed = 0, done = 0;

	if (argc > 1) base = strtoul(argv[1], NULL, 0);
	if (argc > 2) want = atoi(argv[2]);
	if (want < 1) return 2;
	if (argc > 3 && !(raw = fopen(argv[3], "w"))) { perror(argv[3]); return 1; }
	if (ioperm(base, 8, 1)) {
		fprintf(stderr, "ioperm(0x%x): %s (root needed, lockdown off)\n", base, strerror(errno));
		return 1;
	}
	int ff = 1;
	for (int i = 0; i < 8; i++) {
		uint8_t v = i == DR ? 0xff : rd(i);
		ff &= v == 0xff;
	}
	if (ff) {
		fprintf(stderr, "all registers read 0xff: the PNP device is not activated\n");
		return 1;
	}

	wr(IER, rd(IER) & ~0x87);			/* no interrupts */
	wr(BANKSEL, rd(BANKSEL) | HRAE);
	printf("baud divisor left by driver: %u\n", rd(BDLR) | rd(BDHR) << 8);
	wr(BDLR, 1);
	wr(BDHR, 0);
	wr(BANKSEL, rd(BANKSEL) & ~HRAE);
	wr(MSTCR, rd(MSTCR) & ~(0x30 | FIFOTL | FIFOCLR | 0x01));
	wr(RCR, (rd(RCR) & ~(RXEN | RDWOS | RXEND | RXACT | 0x07)) | 0x01);
	wr(RCR, rd(RCR) | RXEN);
	idle_rx();
	printf("MSTCR=%02x (threshold bits %s)  RCR=%02x\n", rd(MSTCR),
	       (rd(MSTCR) & FIFOTL) ? "NOT ACCEPTED" : "accepted: 1 byte", rd(RCR));
	printf("press a TV remote button %d times, slowly (%d s limit)\n", want, 6 * want);
	fflush(stdout);

	int64_t limit = now() + 6000000000LL * want;
	while (done < want && now() < limit) {
		if (!(rd(RFSR) & RXFBC))
			continue;
		int64_t t0 = now(), tl = t0, prev = t0, tc;
		int n = 0;
		while (now() - t0 < WINDOW_NS && n < MAXB) {
			int c = rd(RFSR) & RXFBC;
			tc = now();
			while (c-- > 0 && n < MAXB) {
				seen[n] = tc; gap[n] = tc - prev;
				b[n++] = rd(DR);
				tl = now();
			}
			prev = tc;
		}
		for (int i = 0; raw && i < n; i++)
			fprintf(raw, "%d %d %02x %lld %lld\n", done, i, b[i], (long long)seen[i], (long long)gap[i]);
		int tail_ff = 0, lead = 0, bits = n * 8;
		for (int i = n - 1; i >= 0 && b[i] == 0xff; i--) tail_ff++;
		/* LSB first; 0 = mark (IR present), as ite_decode_bytes() */
		while (lead < bits && (b[lead / 8] >> (lead % 8) & 1)) lead++;
		int end = lead;
		while (end < bits && !(b[end / 8] >> (end % 8) & 1)) end++;

		printf("#%d: %d bytes in %.1f ms", done + 1, n, (tl - t0) / 1e6);
		if (n > 20)
			printf(" = %.3f us/byte", (tl - t0) / 1e3 / (n - 1));
		printf(", first mark at sample %d, lasts %d samples, trailing 0xff bytes %d\n   ",
		       lead, end - lead, tail_ff);
		for (int i = 0; i < n && i < 24; i++) printf("%02x ", b[i]);
		printf("\n");
		aligned += lead == 0;
		streamed += tail_ff > 20;

		/* wait for the rest of the button press, then test re-arming */
		int64_t q = now(), t1 = q;
		idle_rx();
		while (now() - q < 300000000LL && now() - t1 < 5000000000LL)
			if (rd(RFSR) & RXFBC) { idle_rx(); q = now(); }
		rearmed += now() - q >= 300000000LL;
		done++;
		fflush(stdout);
	}
	wr(RCR, rd(RCR) & ~RXEN);
	idle_rx();
	if (!done) {
		printf("RESULT: no IR seen\n");
		return 1;
	}
	printf("\nRESULT over %d triggers\n", done);
	printf("  first sample is already a mark:        %d  (all = sampling starts on the edge)\n", aligned);
	printf("  kept streaming spaces after the burst: %d  (all = ISR must idle the receiver)\n", streamed);
	printf("  went quiet after idle_rx:              %d  (all = idling works)\n", rearmed);
	return 0;
}
