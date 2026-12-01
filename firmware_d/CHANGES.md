# What changed in this version

Built and checked with a real RISC-V compiler (GCC 13.2, rv32ec, -O2, ch32fun from GitHub): 0 warnings,
program 11,736 bytes (limit 16,256), RAM 1,596 of 2,048 bytes, estimated worst-case stack use about 250 bytes (leaves about 450 free).
NOT yet flashed or tested on the real board.

## Sensing accuracy
- RMS is now calculated in Q10 (counts x 1024) with a rounded 64-bit square root (was Q6, 16x coarser).
- Display, restart-countdown window and calibration use a 16-cycle (320 ms) average (was 4 cycles).
  Simulated worst case with +-2.2 % clock error and 49.5-50.5 Hz mains: about 1.6 % -> 0.5 % (math only).
- Chip supply voltage (VDD): 10 readings, drop highest and lowest, average 8, then slow smoothing.
- Display filter: median of 3 -> EMA 1/16 -> snap only after 2 blocks in a row -> dead band (0.5 V / 0.04 A).
- C-0 zero-noise capture: 8 waves, averaged as mean-square (correct way to average RMS).
- Calibration display dead band 0.2 V / 0.02 A; trim range up to 16x; rescale uses 32-bit maths only.

## Protection
- Restart-countdown window uses the calm 320 ms value, so one 20 ms spike cannot restart a 5-minute countdown.
- Start check needs BOTH the fast and the calm value inside the window.
- Inrush over-current needs 2 blocks in a row (TRIP_INRUSH_BLOCKS in config.h; set 1 for instant).
- run_ms stops at its maximum instead of wrapping after 49.7 days of continuous running.
- Chip supply below 2.9 V (VDD_MIN_MV) -> E-SE sensor error, relay OFF.

## Flash settings
- Two alternating pages (0x08003F80 and 0x08003FC0) with a save counter: a power cut while saving cannot
  lose calibration. Your existing calibration at 0x08003FC0 is read automatically on first boot.
- ldscript_nvm.ld limits the program to 16256 bytes; a too-big program now FAILS TO LINK
  (tested: "region FLASH overflowed"). Selected by board_build.ldscript in platformio.ini.

## Buttons / UI
- Keypad thresholds match the PCB resistors (10k / 4.3k / 1k): 768 / 410 / 200. OK was being read as Minus before.
- Display refreshes while waiting for a button release; buzzer is forced silent when a beep pattern restarts.
- cpu_irq_save()/cpu_irq_restore() in regs.h restore the exact previous interrupt state.

## Button fix + diagnostic (latest)
- '-' (10k, code 1002) and 'OK' (4.3k, code 4301) were both read as '-' by the old thresholds (OK is ~308, old limit was 255).
  Thresholds are now 768 / 410 / 200 (checked with 1 % resistors and up to 100 ohm contact resistance: every button decodes correctly).
- New KEY_DEBUG switch in config.h: set to 1, build, flash: the display shows the live ADC number of the key pin
  (relay stays OFF). Expected: none 1023, '-' 506..519, 'OK' 303..317, '+' 91..103. Set back to 0 afterwards.

## Keypad variant selector
- Your schematic picture shows R47 10k pull-up, R42 4.7k (Min), R43 2.2k (Menu), Plus direct, C22 100 nF on KEY.
  The codes you read on the board are 10k / 4.3k / 1k. config.h now has KEYPAD_VARIANT:
  1 = 10k / 4.3k / 1k (default), 2 = 4.7k / 2.2k / direct. Both decode correctly (checked with 1 % parts and contact resistance).

## Bench ADC scan page (new)
- Hold '-' while powering on: display shows SCAn, relay stays OFF. Pages: Udd (supply mV), then for the voltage sensor
  dC-V (DC level), Lo-V, Hi-V (lowest / highest sample, 0 or 1023 = clipping), rS-V (AC RMS in hundredths of a count =
  noise when nothing is connected), and the same four for the current sensor (dC-A, Lo-A, Hi-A, rS-A).
  OK = next page, '-' = previous, '+' = reset lowest/highest. Power-cycle to leave.
- Collected only while the page is open, so normal protection is unchanged.
- Checked on the emulated chip with a sine, a noise-only and a clipped signal: DC 512, lo/hi and RMS matched the inputs.
- Program 12,816 bytes (limit 16,256), RAM 1,612 bytes.

## Keypad learning wizard (new): hold '+' while powering on
- Press and HOLD each of 8 states for 1 second: nothing, '-', OK, '+', '-'+OK, '-'+'+', OK+'+', all three.
  The chip averages the readings (they must stay within 3 counts for the whole second), beeps and shows the number.
- It checks that every single button differs from every other state by at least 5 counts, then saves the 8 numbers
  in Flash (the former spare bytes, so old saved settings stay valid). Errors: ErXY = steps X and Y too close,
  Er00 = nothing-pressed too low, Err = flash write failed. Nothing is saved on an error.
- After learning, the keypad is decoded by "closest learned number". Two or three buttons together = ignored, and the
  button left over when you release one of them is ignored until everything is released (also no false long-press).
- Tested with a virtual user on a simulated keypad (ideal run, wrong press at step 4, flash failure, 300 random boards).
  Known limit: '+' (1k) is only about 5 counts away from '-'+'+' (about 85-90), so on a few presses (about 0.2 % in the
  worst-case model, with 0..100 ohm switch resistance) a '+' press is read as a chord and ignored. It never fires a wrong key.
- Program 14,192 bytes (limit 16,256), RAM about 1,624 bytes.
