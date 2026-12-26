# Infrared receiver (`ITE8708` CIR / IRQ 11) PPS input

Full plan for feeding a GNSS 1PPS signal—specifically targeting the **SparkFun GPS Breakout - NEO-M9N, SMA (Qwiic)** ([GPS-17285](https://www.sparkfun.com/sparkfun-gps-breakout-neo-m9n-sma-qwiic.html), u-blox NEO-M9N: 30 ns RMS / 60 ns 99% `TIMEPULSE`, native 3.3 V CMOS `PPS` header pin, USB-C CDC-ACM `1546:01a9`)—into the NUC7i7BNH's onboard consumer-infrared receiver (`ITE8708`, PNP `00:01`, I/O `0x3e0–0x3e7`, IRQ 11) using a custom DKMS kernel module (`pps-ite-cir`) that exposes `/dev/ppsN` directly to `chrony`.

Two physical coupling options are covered—both work with the exact same `pps-ite-cir` kernel module:

- **Option A — Direct baseband rework (Recommended for lowest jitter, ~5–15 µs, $1–$2):** Disconnect the front-panel 3-pin optical IR receiver's output leg and wire a conditioned baseband 1PPS pulse directly into the `ITE8708` CIR trace. Eliminates optical demodulator latency/jitter and ambient stray IR triggers.
- **Option B — Non-invasive 38 kHz shrouded optical emitter (Zero NUC mods, ~$2–$5):** Place a 1PPS-gated 38 kHz IR LED shrouded in black tape directly over the front-panel IR window. Higher jitter (~15–40 µs + ~200 µs fixed demodulator delay), but requires no soldering on the NUC and lets you bring up and validate `pps-ite-cir` end-to-end before touching the motherboard.

Statements follow the repository's provenance convention:

- **Measured here.** Verified on this NUC7i7BNH (`Linux 6.8.0-151-generic`) from PNP sysfs, `/proc/interrupts`, `/sys/module/ite_cir`, and DKMS/Secure Boot status.
- **Published.** Intel TPS J59951-008 (section 2.2.4.8, Figure 9 item E, Figure 15, Table 3 item J), standard 3-pin demodulating IR receiver behavior (Vishay TSOP38xxx class), and Linux 6.8 `drivers/media/rc/ite-cir.c` / `ite-cir.h`.
- **Not tried here.** Neither circuit nor `pps-ite-cir` has been built or measured on this host yet.

---

## Hardware context on this NUC

**Measured (2026-12-03).**
- **ACPI / PNP device:** `ITE8708` at `\_SB_.PCI0.LPCB.CIR_` (`_STA = 15`), PNP `00:01`, I/O `0x3e0–0x3e7` (8 bytes), IO-APIC edge **IRQ 11**, DMA disabled.
- **Stock driver:** `ite_cir` (`/dev/lirc0`, `sample_period = 8680` ns = 115.2 kHz = 8.680 µs/bit, `[rc-6]` and `[lirc]` protocols enabled).
- **Ambient noise:** IRQ 11 fired 513 times over 8.74 days with `/dev/lirc0` closed, confirming the exposed front-panel optical sensor receives stray ambient triggers.
- **Host build readiness:** `CONFIG_PPS=y` is built in, `gcc`/`make`/`linux-headers-6.8.0-151-generic` and `dkms` are installed, and Secure Boot is disabled (`CONFIG_MODULE_SIG_FORCE` unset).

**Published (`ITE8708` CIR hardware behavior).**
- The CIR block sits inside the LPC-attached embedded controller (`IT8987E-VG`). IRQ 11 reaches the PCH I/O APIC over the 33 MHz LPC serialized IRQ (`SERIRQ`) frame (~1–3 µs hop).
- Unlike a GPIO or UART DCD pin, `ITE8708` does **not** raise IRQ 11 immediately on a pin edge. It samples the demodulated digital input every `sample_period` (8.680 µs default), packs **8 samples per byte** (69.44 µs/byte) into a 32-byte RX FIFO, and raises IRQ 11 when the FIFO reaches its trigger threshold (`RXFTL`).
- Stock `ite-cir` sets `RXFTL = 17` bytes (~1.18 ms buffering). Setting `RXFTL = 1` byte in `pps-ite-cir` and subtracting the exact bit-position offset inside the first FIFO byte removes the fixed FIFO fill lag, leaving only LPC `SERIRQ` + x86 IRQ latency + ±`sample_period/2` quantization.

---

### Target receiver notes: SparkFun NEO-M9N (`GPS-17285`)

- **3.3 V CMOS `PPS` header pin:** Driven directly by the NEO-M9N at 3.3 V (with a blue PPS indicator LED on the breakout). Not 5 V tolerant, and matches the NUC's 3.3 V CIR/logic levels natively.
- **USB-C data + power:** Plugs into a NUC USB port for power and `gpsd` NMEA/UBX (`1546:01a9`, `/dev/ttyACM*`), while `PPS`, `3V3`, and `GND` are broken out on the 0.1-inch header.
- **Software-configurable `TIMEPULSE` (`UBX-CFG-VALSET`):** Unlike older M8 modules (`UBX-CFG-TP5`), the M9N configures its timepulse via `CFG-TP-*` key-value items (`ubxtool`):
  - **`CFG-TP-LEN_LOCK_TP1` (`0x40050005`):** Pulse width when locked (default 100 ms; setting this to **`1000` µs = 1 ms** eliminates the RC pulse-shortener in Option B and minimizes FIFO bytes drained per pulse in Option A).
  - **`CFG-TP-POL_TP1` (`0x1005000b`):** Pulse polarity (`1` = rising edge / active-high default; `0` = falling edge / active-low). Keeping active-high with the Option A open-drain MOSFET below is still recommended so the NEO-M9N cannot back-power the NUC's EC pin if power states differ.

---

## Pre-wiring bench verification (for Option A)

Intel TPS J59951-008 places the filtered IR receiver on the **bottom front edge of the NUC7i7BNB board** (Table 3 item J, Figure 9 item E, Figure 15), with no published schematic or pinout. Before doing any SMD rework:

1. **Locate the 3-pin optical IR receiver module** on the bottom front edge (directly behind the small translucent front-panel IR window).
2. **Identify all three pads with a multimeter / oscilloscope (board powered on):**
   - **`GND`:** 0 Ω continuity to chassis ground / USB shield.
   - **`VCC`:** Steady +3.3 V (likely standby or main 3.3 V rail).
   - **`OUT` (CIR input to EC):** Idle-HIGH (~3.3 V via pull-up); pulses LOW to 0 V when aimed at any standard TV remote control (verify on an oscilloscope or watch `/proc/interrupts` IRQ 11 increment).
3. **Verify pull-up after isolating `OUT`:** Once you lift the sensor's `OUT` pin (or desolder the sensor), check whether the motherboard pad still reads ~3.3 V idle (indicating an onboard pull-up resistor) or floats (requiring the external 10 kΩ pull-up shown below).

---

## Hardware needed and wiring diagrams

### Option A: Direct baseband open-drain injector (Recommended, ~$1–$2)

Because a standard 3-pin filtered IR receiver module outputs an **active-low, open-collector/pull-up baseband digital signal** (idle HIGH = 3.3 V, pulse LOW = 0 V), an open-drain N-MOSFET inverter matches its electrical interface directly and safely translates either a 3.3 V or 5 V GNSS 1PPS output without risking over-voltage on the EC pin.

#### Parts list (Option A)
- **Q1:** 1× `2N7002` (SMD) or `BS170` / `2N7000` (TO-92 through-hole) logic-level N-channel MOSFET (alternatively `2N3904` NPN + 10 kΩ base resistor).
- **R1:** 1× 10 kΩ pull-down on MOSFET gate (keeps `CIR_IN` idle-HIGH if GNSS is unplugged).
- **R2:** 1× 10 kΩ pull-up to the IR module's `3.3 V` pad (omit if motherboard already has a pull-up on the lifted `CIR_IN` pad).
- **R3:** 1× 1 kΩ series protection resistor into the motherboard's `CIR_IN` pad.
- **Wire & mechanical:** Thin 30 AWG wire-wrap/silicone wire, Kapton tape / small dab of hot glue or epoxy for strain relief so the SMD pad cannot lift, and a 2-pin connector routed out the chassis.

#### Wiring diagram (Option A — SparkFun NEO-M9N 3.3 V active-high `PPS` → Active-low `CIR_IN`)

```text
SparkFun NEO-M9N (GPS-17285)          Interface Circuit (~$1-$2)              NUC7i7BNB Front-Bottom IR Pads
----------------------------          --------------------------              ------------------------------
                                                                              (Original 3-pin IR module removed
                                      +3.3 V (from IR VCC pad)                 or its OUT leg lifted)
                                                |
                                             [R2: 10k]*
                                                |
                                                +-----[R3: 1k]--------------> CIR_IN pad (former IR sensor OUT)
                                                |
                                              Drain
Header PPS (3.3V CMOS) ---+-----------------> Gate   Q1 (2N7002 / BS170)
                          |                   Source
                       [R1: 10k]                |
                          |                     |
Header GND ---------------+---------------------+---------------------------> IR GND pad

* Omit R2 if the lifted CIR_IN motherboard pad already measures +3.3 V via an onboard pull-up.
  Recommended NEO-M9N config: CFG-TP-POL_TP1 = 1 (active-high), CFG-TP-LEN_LOCK_TP1 = 1000 (1 ms).
  When PPS = LOW  (idle):  Q1 OFF -> CIR_IN pulled HIGH (3.3 V, idle).
  When PPS = HIGH (pulse): Q1 ON  -> CIR_IN pulled LOW  (0 V, active baseband mark).
```

#### Rework instructions (Option A)
1. Power down, unplug DC power, and remove the bottom cover and motherboard per Intel's NUC7i7BNH integration guide.
2. Either gently lift **only the `OUT` leg** of the 3-pin IR receiver (keeping it mechanically anchored and reversible) or desolder the 3-pin IR receiver cleanly with hot air/wick.
3. Solder a short 30 AWG lead to the `CIR_IN` pad and a ground lead to the `GND` pad (and `VCC` if using `R2`), immediately tacking the wires down to the PCB with Kapton tape + strain-relief adhesive so mechanical stress never reaches the pads.
4. Connect the small MOSFET board inside the chassis (or inline on the cable) and route the 2-wire GNSS `1PPS`/`GND` pigtail cleanly out a rear/bottom gap.

---

### Option B: Non-invasive 38 kHz shrouded optical emitter (Zero NUC mods, ~$2–$5)

Lets you test the entire `pps-ite-cir` driver and `chrony` pipeline without opening the NUC. A 38 kHz CMOS oscillator drives a 940 nm IR LED gated by a shortened ~1 ms 1PPS burst, taped directly over the front-panel IR window inside an opaque shroud (which also blocks ambient stray IR).

#### Why shorten the 1PPS burst to ~1 ms?
Demodulating IR receivers (TSOP38xxx class) use automatic gain control (AGC) designed for remote-control bursts of ~0.5–2 ms; a continuous 100 ms 38 kHz tone can desensitize the AGC or trigger early dropout. A simple passive RC high-pass differentiator on the 1PPS edge generates a clean ~1 ms gate pulse on every rising 1PPS edge.

#### Parts list (Option B)
- **U1:** 1× `LMC555` / `TLC555` CMOS timer (runs cleanly from the SparkFun board's `3V3` pin) configured as a ~38 kHz astable oscillator (`f ≈ 1.44 / ((R1 + 2·R2) · C1)`).
  - With `R1 = 1 kΩ`, `R2 = 18 kΩ`, `C1 = 1 nF` (NP0/C0G ceramic): `f ≈ 38.9 kHz` (or use a 20 kΩ trimpot for `R2` to dial in 38.0 kHz on a scope).
- **Pulse width (no extra RC parts needed with NEO-M9N):** Configure the NEO-M9N's `CFG-TP-LEN_LOCK_TP1` (`0x40050005`) to **`1000` µs (1 ms)** via `UBX-CFG-VALSET` (`ubxtool`) and wire SparkFun `PPS` directly to `U1 RESET#`! *(If keeping the default 100 ms pulse width instead, insert a 0.1 µF cap + 10 kΩ pull-down + `1N4148` clamp diode in front of `U1 RESET#` to differentiate the rising edge into a ~1 ms burst.)*
- **D2:** 1× 940 nm IR LED (e.g., `TSAL6200` or generic 5 mm 940 nm IR LED).
- **R4:** 1× 470 Ω–1 kΩ current-limiting resistor (~2–4 mA LED current at 3.3 V—intentionally low because the LED sits millimeters from the receiver; excessive brightness saturates the optical front end and worsens jitter).
- **Shroud:** Black heat-shrink tubing or black electrical tape sealing the LED tightly against the front-panel IR window.

#### Wiring diagram (Option B — SparkFun NEO-M9N 1 ms `PPS` → 38 kHz IR LED)

```text
SparkFun NEO-M9N Header 3V3 (3.3 V)
  |
  +----------+-------------------------+-----> U1 (LMC555) Pin 8 (VCC)
  |          |                         |
[0.1uF]   [R1: 1k]                     |
  |          |                         |
 GND         +---> U1 Pin 7 (DISCH)    |
             |                         |
          [R2: 18k]                    |
             |                         |
             +---> U1 Pin 6 (THR)      |
             +---> U1 Pin 2 (TRIG)     |
             |                         |
          [C1: 1nF C0G]                |
             |                         |
            GND                        |
                                       |
SparkFun Header PPS -------------------+-----> U1 Pin 4 (RESET#)
(3.3V, CFG-TP-LEN_LOCK_TP1 = 1000 us)          U1 Pin 1 -> SparkFun Header GND

U1 Pin 3 (OUT, 38 kHz burst) ---[R4: 680R]---> [D2: 940 nm IR LED] ---> GND
                                                    │
                                      (shrouded & taped to NUC front IR window)
```

---

## Software design: `pps-ite-cir` custom kernel module

### Why a custom kernel module is needed
Stock `ite-cir` (`drivers/media/rc/ite-cir.c`):
1. Sets the `ITE8708` RX FIFO interrupt trigger (`RXFTL`) to **17 bytes** (~1.18 ms delay before IRQ 11 fires).
2. Delivers pulse/space durations through `rc-core` / `/dev/lirc0` to userspace with scheduling jitter and no Linux PPS device (`/dev/ppsN`).

### Recommended implementation: Fork mainline `ite-cir.c` + `ite-cir.h` via DKMS
Rather than guessing `ITE8708` I/O register offsets from scratch, copy `drivers/media/rc/ite-cir.c` and `drivers/media/rc/ite-cir.h` from the matching Ubuntu Linux 6.8 kernel source (`apt source linux-image-unsigned-$(uname -r)` or kernel.org `v6.8`), strip out the `rc-core`/TX code (or guard it behind a `pps_mode=1` parameter), and keep the exact `"ITE8708"` model initialization table (`ite_dev_params` for `ITE8708`).

### Module specification

1. **Binding and resource ownership:**
   - Blacklist stock `ite_cir` in `/etc/modprobe.d/blacklist-ite-cir.conf` (`blacklist ite_cir`).
   - Register a `struct pnp_driver` matching `pnp_device_id` `"ITE8708"` (`00:01`).
   - Claim the 8-byte I/O window (`0x3e0–0x3e7`) with `request_region()` and **IRQ 11** with `request_irq(irq, pps_ite_isr, IRQF_NO_THREAD, "pps-ite-cir", dev)` so timestamping runs in the hard-IRQ top half with no threaded-IRQ wakeup delay.
2. **Linux PPS registration (`<linux/pps_kernel.h>`, `CONFIG_PPS=y` built in):**
   ```c
   static struct pps_source_info pps_info = {
       .name       = "pps-ite-cir",
       .path       = "pnp:ITE8708",
       .mode       = PPS_CAPTUREASSERT | PPS_OFFSETASSERT |
                     PPS_CANWAIT | PPS_TSFMT_TSPEC,
       .owner      = THIS_MODULE,
   };
   dev->pps = pps_register_source(&pps_info, PPS_CAPTUREASSERT | PPS_OFFSETASSERT);
   ```
3. **Hardware configuration (`ITE8708` registers):**
   - Run the existing `ite-cir.c` `"ITE8708"` hardware init and demodulated/baseband RX enable path.
   - Override the **RX FIFO trigger level (`RXFTL`) to 1 byte** (minimum hardware trigger, instead of stock 17 bytes) so IRQ 11 asserts as soon as the first 8-sample byte completes (~69.44 µs at default `sample_period = 8680` ns).
   - Expose two module parameters:
     - `sample_period` (default `8680` ns = 115.2 kHz; optionally test smaller baud divisors such as `4340` ns or `2170` ns once basic capture works to cut quantization noise in half/quarter).
     - `blank_ms` (default `700` ms): post-assert holdoff window so a 1–100 ms PPS pulse produces exactly **one** `PPS_CAPTUREASSERT` event per second while continuing to drain the FIFO cleanly.
4. **Top-half ISR with bit-position offset subtraction:**
   ```c
   static irqreturn_t pps_ite_isr(int irq, void *data)
   {
       struct pps_ite_dev *dev = data;
       struct pps_event_time ts;
       u8 buf[32];
       int iflags, n, i, bit, first_bit = -1;
       u64 now_ns;

       /* 1. Capture kernel timestamp immediately on IRQ entry */
       pps_get_ts(&ts);

       iflags = dev->get_irq_causes(dev);
       if (!(iflags & (ITE_IRQ_RX_FIFO | ITE_IRQ_RX_FIFO_OVERRUN)))
           return IRQ_NONE;

       /* 2. Always drain FIFO so hardware never stalls in overrun */
       n = dev->get_rx_bytes(dev, buf, sizeof(buf));
       if (n <= 0)
           return IRQ_HANDLED;

       /* 3. Blanking window: ignore remainder of current pulse */
       now_ns = ktime_get_ns();
       if (now_ns - dev->last_assert_ns < (u64)blank_ms * NSEC_PER_MSEC)
           return IRQ_HANDLED;

       /* 4. Locate first active sample bit in chronological order
        *    (match the exact bit-order convention in ite_decode_bytes()
        *    from drivers/media/rc/ite-cir.c: LSB-first vs MSB-first!) */
       for (i = 0; i < n && first_bit < 0; i++) {
           if (buf[i] == 0)
               continue;
           for (bit = 0; bit < 8; bit++) {
               /* Example for LSB-first sampling; verify against ite_decode_bytes() */
               if (buf[i] & (1U << bit)) {
                   first_bit = i * 8 + bit;
                   break;
               }
           }
       }
       if (first_bit < 0)
           return IRQ_HANDLED;

       /* 5. Subtract FIFO fill time from first active bit to end of last byte */
       {
           s64 fill_ns = (s64)((n * 8) - first_bit) * (s64)dev->sample_period;
           struct pps_ktime sub = {
               .sec  = fill_ns / NSEC_PER_SEC,
               .nsec = fill_ns % NSEC_PER_SEC,
           };
           pps_sub_ts(&ts, sub);
       }

       /* 6. Record holdoff and emit PPS assert event */
       dev->last_assert_ns = now_ns;
       pps_event(dev->pps, &ts, PPS_CAPTUREASSERT, NULL);
       return IRQ_HANDLED;
   }
   ```
   **Critical verification check:** Confirm in `ite_decode_bytes()` (`drivers/media/rc/ite-cir.c`) whether `ITE8708` shifts incoming samples into each byte **LSB-first or MSB-first** and whether active-low marks appear as `1` bits or `0` bits in `buf[]`. Getting bit order backwards adds up to 69 µs of sawtooth jitter instead of canceling it—immediately visible in `chrony` `refclocks.log` as a 69.4 µs sawtooth!

### DKMS packaging

Create `/usr/src/pps-ite-cir-0.1/dkms.conf` (matching the existing `ax_usb_nic/4.1.0` DKMS setup on this host):

```ini
PACKAGE_NAME="pps-ite-cir"
PACKAGE_VERSION="0.1"
BUILT_MODULE_NAME[0]="pps-ite-cir"
DEST_MODULE_LOCATION[0]="/updates/dkms"
AUTOINSTALL="yes"
```

Install with:
```bash
sudo dkms add -m pps-ite-cir -v 0.1
sudo dkms build -m pps-ite-cir -v 0.1
sudo dkms install -m pps-ite-cir -v 0.1
```

### Host tuning and `chrony` integration

1. **Keep IRQ 11 on the quieter physical core.** There is no spare core to dedicate: this CPU has two, shared by hyperthread pairs CPU 0+2 and CPU 1+3 (`thread_siblings_list`, 2026-12-26). Interrupt placement also changes between boots: `xhci_hcd` and `eno1` were on CPU 0 and 1 on 2026-12-03, and on CPU 1 and 2 on 2026-12-26. Check first, then put both busy interrupts on one core and IRQ 11 on the other:
   ```bash
   grep -E 'xhci_hcd|eno1|ite-cir' /proc/interrupts
   echo 0 | sudo tee /proc/irq/<xhci_hcd irq>/smp_affinity_list
   echo 0 | sudo tee /proc/irq/<eno1 irq>/smp_affinity_list
   echo 3 | sudo tee /proc/irq/11/smp_affinity_list
   ```
   These settings are lost at reboot, and IRQ numbers other than 11 can change.
2. **Optional C-state cap** (add `intel_idle.max_cstate=1` to `GRUB_CMDLINE_LINUX_DEFAULT` if deep sleep wakeups add >10 µs tail jitter).
3. **Verify raw PPS events:**
   ```bash
   sudo ppstest /dev/pps0
   ```
   Confirm exactly 1 assert per second with stable fractional seconds.
4. **Calibrate and enable in `/etc/chrony/chrony.conf`:**
   ```text
   # Step 1: Calibration & jitter measurement against local Stratum 1 LAN server
   refclock PPS /dev/pps0 refid CIR poll 4 filter 4 offset 0.0 precision 1e-5 noselect

   # Step 2: Production (after entering measured fixed LPC/optical offset)
   # refclock PPS /dev/pps0 refid CIR poll 4 filter 4 offset <calibrated_sec> precision 1e-5 lock GPS0
   ```

---

## Phased bring-up plan (lowest risk first)

1. **Phase 1 — Optical smoke test with stock `ite-cir`:** Build Option B (38 kHz LED shrouded over the front IR window) and run `mode2 -d /dev/lirc0` to confirm 1 Hz pulses arrive cleanly with zero stray ambient triggers.
2. **Phase 2 — Bring up `pps-ite-cir` DKMS module:** Blacklist `ite_cir`, load `pps-ite-cir`, confirm `/dev/pps0` with `ppstest`, verify bit-order subtraction (no 69 µs sawtooth), and log jitter in `chrony` (`noselect`) against `ntp.donrude.com`.
3. **Phase 3 — Optional Option A baseband rework:** If optical demodulator jitter (~15–40 µs) is larger than desired, lift the IR receiver's `OUT` leg and connect Option A's open-drain MOSFET circuit to drop to ~5–15 µs jitter.

---

## Risks and limitations

- **Undocumented board layout (Option A):** No J31145-310 schematic exists; SMD rework on the front-bottom IR sensor carries physical risk to the PCB pads if not carefully strain-relieved.
- **LPC `SERIRQ` + CPU IRQ jitter floor:** Unlike a hardware register latch (I210-T1 SDP or I219-V `ptp0`), IRQ 11 traverses the LPC bus and relies on CPU interrupt entry latency (~5–15 µs typical; tightenable with IRQ pinning and C-state caps).
- **Out-of-tree DKMS maintenance:** Minor kernel API changes across future Ubuntu HWE major kernel bumps (e.g., `struct pnp_driver` or `pps_event` signatures) may require occasional small updates to `pps-ite-cir`.
