# Remote IR map — K8 and Chinese 24-key

Both remotes can coexist. The current decoder discards NEC bits 0–15, which is
what makes them collide. Keep the address byte and they are unambiguous.

## Frame identity

Do **not** use the third byte of the `0x00F7xxxx` / `0x00FFxxxx` word directly.
Our ISR accumulates received bits LSB-first, so every on-air byte comes back
bit-reversed. The command byte the firmware sees is `rev8(third byte)`.

| Remote | On-air bytes | `addr` = `(irData >> 8) & 0xFF` | `cmd` = `(irData >> 16) & 0xFF` |
|---|---|---|---|
| K8 | `00 FF cc ~cc` | `0xFF` | `cc` (0x04–0x1B) |
| Chinese 24-key | `00 F7 cc ~cc` | `0xEF` | `cc` (0x00–0x17 so far) |

`~cmd` is in bits 24–31 and must equal `cmd ^ 0xFF`. Sanity-check every capture
against it.

## K8 remote — 24/24 already handled

`TX word` is the value used with IRremote `sendNECMSB(word, 32)`; `cmd` is what
this firmware receives.

| Button | cmd | TX word | addr | ~cmd | Action |
|---|---|---|---|---|---|
| red | 0x08 | 0x00FF10EF | 0xFF | 0xF7 | solid red |
| green | 0x09 | 0x00FF906F | 0xFF | 0xF6 | solid green |
| blue | 0x0A | 0x00FF50AF | 0xFF | 0xF5 | solid blue |
| yellow | 0x0B | 0x00FFD02F | 0xFF | 0xF4 | solid yellow |
| magenta | 0x0C | 0x00FF30CF | 0xFF | 0xF3 | solid magenta |
| cyan | 0x0D | 0x00FFB04F | 0xFF | 0xF2 | solid cyan |
| white | 0x0E | 0x00FF708F | 0xFF | 0xF1 | solid white |
| fade | 0x0F | 0x00FFF00F | 0xFF | 0xF0 | hue fade |
| rgbstrobe | 0x14 | 0x00FF28D7 | 0xFF | 0xEB | R/G/B strobe |
| strobeplus | 0x15 | 0x00FFA857 | 0xFF | 0xEA | 6 pair-strobe cycle |
| rainbow | 0x16 | 0x00FF6897 | 0xFF | 0xE9 | 6-colour rainbow |
| halfstrobe | 0x17 | 0x00FFE817 | 0xFF | 0xE8 | B/R pair |
| grstrobe | 0x18 | 0x00FF18E7 | 0xFF | 0xE7 | G/R pair |
| bgstrobe | 0x19 | 0x00FF9867 | 0xFF | 0xE6 | B/G pair |
| demo | 0x1A | 0x00FF58A7 | 0xFF | 0xE5 | slow 6-colour cycle |
| next | 0x04 | 0x00FF20DF | 0xFF | 0xFB | speed + |
| previous | 0x05 | 0x00FFA05F | 0xFF | 0xFA | speed − |
| on | 0x06 | 0x00FF609F | 0xFF | 0xF9 | start recording |
| off | 0x07 | 0x00FFE01F | 0xFF | 0xF8 | stop/play + LEDs off |
| extra1 | 0x1B | 0x00FFD827 | 0xFF | 0xE4 | toggle flashing |
| extra2 | 0x11 | 0x00FF8877 | 0xFF | 0xEE | cyan–magenta strobe |
| extra3 | 0x10 | 0x00FF08F7 | 0xFF | 0xEF | magenta–yellow strobe |
| extra4 | 0x12 | 0x00FF48B7 | 0xFF | 0xED | yellow–cyan strobe |
| extra5 | 0x13 | 0x00FFC837 | 0xFF | 0xEC | off |

Generator for the K8 words: `word = 0x00FF0000 | (rev8(cmd) << 8) | rev8(cmd ^ 0xFF)`.

## Chinese 24-key — captured button map

All frames use address byte `0xEF`. Confirmed from `code_capture.txt`.

### Control block

| Key | cmd | Requested behaviour |
|---|---|---|
| ON | 0x03 | start recording (same as K8 On) |
| OFF | 0x02 | stop recording / playback (same as K8 Off) |
| BRT+ | 0x00 | speed + while flashing, otherwise brightness + |
| BRT− | 0x01 | speed − while flashing, otherwise brightness − |
| R | 0x04 | red |
| G | 0x05 | green |
| B | 0x06 | blue |
| W | 0x07 | white |
| FLASH | 0x0B | toggle flashing of current colour (K8 `extra1`) |
| STROBE | 0x0F | not specified in the capture notes (K8 `rgbstrobe` for now) |
| FADE | 0x13 | hue fade |
| SMOOTH | 0x17 | **LEDs off** (not demo) |

### Captured colour swatches — 11 of 12

| # | Requested mapping | cmd | TX word | Complement | Status |
|---|---|---|---|---|---|
| SW1 | rgbstrobe | 0x08 | 0x00F710EF | OK | confirmed |
| SW2 | rainbow | 0x09 | 0x00F7906F | — | cmd confirmed; tx corrected from two BAD reads |
| SW3 | halfstrobe | 0x0A | 0x00F750AF | OK | confirmed on recapture |
| SW4 | bgstrobe | 0x0C | 0x00F730CF | OK | confirmed |
| SW5 | grstrobe | 0x0D | 0x00F7B04F | OK | confirmed |
| SW6 | demo | 0x0E | 0x00F7708F | OK | confirmed |
| SW7 | cyan–magenta strobe | 0x10 | 0x00F708F7 | OK | confirmed on recapture |
| SW8 | magenta–yellow strobe | 0x11 | 0x00F78877 | OK | confirmed |
| SW9 | yellow–cyan strobe | 0x12 | 0x00F748B7 | OK | confirmed |
| SW10 | yellow | 0x14 | 0x00F728D7 | OK | confirmed |
| SW11 | cyan | 0x15 | 0x00F7A857 | OK | confirmed |
| SW12 | magenta | 0x16 | 0x00F76897 | OK | confirmed |

Dispatch is on the **command byte**, so occasional `~cmd` bit errors in a
read do not affect operation. The TX words above are the clean values.

The three `BAD` entries only have a bit error in the `~cmd` byte; the command
byte itself is stable and is all the receiver dispatches on. Recapture them to
confirm the `tx` word before using it for transmission.

### Brightness / speed behaviour (from the notes)

- 8 brightness levels, default level **4** (half).
- Minimum brightness is **20**.
- `BRT+` / `BRT−` and the K8 `next` / `previous` buttons:
  - while flashing (`flashy` or `flashThreeWay`) adjust the flash `interval`;
  - otherwise step brightness up/down one level.
- Suggested linear table (level 1..8):
  `{20, 54, 87, 121, 154, 188, 221, 255}` — default level 4 = 121.
  Three presses from half to minimum, four to maximum.

## C dispatch tables

```c
typedef struct {
    uint8_t addr;   // (irData >> 8) & 0xFF
    uint8_t cmd;    // (irData >> 16) & 0xFF
    uint8_t sig;    // canonical action
} IrKeyMap;

static const IrKeyMap k8KeyMap[] = {
    {0xFF, 0x08, SIG_RED},       {0xFF, 0x09, SIG_GREEN},
    {0xFF, 0x0A, SIG_BLUE},      {0xFF, 0x0B, SIG_YELLOW},
    {0xFF, 0x0C, SIG_MAGENTA},   {0xFF, 0x0D, SIG_CYAN},
    {0xFF, 0x0E, SIG_WHITE},     {0xFF, 0x0F, SIG_FADE},
    {0xFF, 0x14, SIG_RGBSTROBE}, {0xFF, 0x15, SIG_STROBEPLUS},
    {0xFF, 0x16, SIG_RAINBOW},   {0xFF, 0x17, SIG_HALFSTROBE},
    {0xFF, 0x18, SIG_GRSTROBE},  {0xFF, 0x19, SIG_BGSTROBE},
    {0xFF, 0x1A, SIG_DEMO},      {0xFF, 0x04, SIG_NEXT},
    {0xFF, 0x05, SIG_PREVIOUS},  {0xFF, 0x06, SIG_ON},
    {0xFF, 0x07, SIG_OFF},       {0xFF, 0x1B, SIG_EXTRA1},
    {0xFF, 0x11, SIG_EXTRA2},    {0xFF, 0x10, SIG_EXTRA3},
    {0xFF, 0x12, SIG_EXTRA4},    {0xFF, 0x13, SIG_EXTRA5},
};

// Chinese remote: every key maps onto an existing K8Signal.  ON/OFF keep the
// K8 record semantics, and BRT+/BRT- use the dual speed/brightness path.
static const IrKeyMap cnKeyMap[] = {
    // Control block (dual speed/brightness is handled in applySignal)
    {0xEF,0x03,SIG_ON},           // ON
    {0xEF,0x02,SIG_OFF},          // OFF
    {0xEF,0x00,SIG_NEXT},         // BRT+
    {0xEF,0x01,SIG_PREVIOUS},     // BRT-
    {0xEF,0x04,SIG_RED},
    {0xEF,0x05,SIG_GREEN},
    {0xEF,0x06,SIG_BLUE},
    {0xEF,0x07,SIG_WHITE},
    {0xEF,0x0B,SIG_EXTRA1},       // FLASH
    {0xEF,0x0F,SIG_RGBSTROBE},    // STROBE (unspecified in notes)
    {0xEF,0x13,SIG_FADE},
    {0xEF,0x17,SIG_EXTRA5},       // SMOOTH = LEDs off

    // Captured colour swatches (11 of 12)
    {0xEF,0x08,SIG_RGBSTROBE},    // SW1
    {0xEF,0x09,SIG_RAINBOW},      // SW2
    {0xEF,0x0A,SIG_HALFSTROBE},   // SW3
    {0xEF,0x0C,SIG_BGSTROBE},     // SW4
    {0xEF,0x0D,SIG_GRSTROBE},     // SW5
    {0xEF,0x0E,SIG_DEMO},         // SW6
    {0xEF,0x10,SIG_EXTRA2},       // SW7 cyan-magenta
    {0xEF,0x11,SIG_EXTRA3},       // SW8 magenta-yellow
    {0xEF,0x12,SIG_EXTRA4},       // SW9 yellow-cyan
    {0xEF,0x14,SIG_YELLOW},       // SW10
    {0xEF,0x15,SIG_CYAN},         // SW11
    {0xEF,0x16,SIG_MAGENTA},      // SW12
};
```

Every Chinese key maps onto an existing `K8Signal`, so no extra enum values are
needed and the 8-bit recording storage is unchanged.  The dual speed/brightness
behaviour of BRT+/BRT- is implemented in `applySignal()` (same path as K8
Next/Previous).

## Capture procedure

The ready-made ESP8266 capture tool is at
`/mnt/Storage/Documents/PROGRAMMING/PlatformIO/Projects/IR_Decoder` (same
D1 mini, receiver on D5/GPIO14). It prints `raw`, `tx`, `addr`, `cmd`, `~cmd`
and a worksheet row for every unknown Chinese code.

1. Add a raw dump at the 32-bit completion in `src/K8Remote.c`:
   ```c
   volatile uint32_t k8IrLastData;
   ...
   k8IrLastData = irData;
   DBG_PRINT("[IR] raw=%08lX addr=%02X cmd=%02X\n", (unsigned long)irData,
             (unsigned)((irData >> 8) & 0xFF), (unsigned)((irData >> 16) & 0xFF));
   ```
2. Press each of the 24 keys once, slowly, a few times to confirm stability.
3. Record the full word in the worksheet; verify `addr == 0xEF` and
   `~cmd == cmd ^ 0xFF`.
4. Watch for NEC repeat frames on long presses — they are currently ignored.
   If BRT+/− is to ramp, repeats must be handled.
5. If any swatch key reports `addr == 0xFF`, it collides with a K8 code; note
   that key separately rather than changing the architecture.