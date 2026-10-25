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

## Chinese 24-key — 12 codes known, 12 swatches to capture

These are the only Chinese codes present in `SmartPoi_ESP32_Single_Colour_Remote`
(copied from `K8RGBIRREMOTE`). All share on-air second byte `0xF7` / received
`addr 0xEF`.

| Key | TX word | addr | cmd | ~cmd | Nearest K8 action |
|---|---|---|---|---|---|
| ON | 0x00F7C03F | 0xEF | 0x03 | 0xFC | power on / resume (new semantics) |
| OFF | 0x00F740BF | 0xEF | 0x02 | 0xFD | off |
| BRT+ | 0x00F700FF | 0xEF | 0x00 | 0xFF | brightness + (or speed +) |
| BRT− | 0x00F7807F | 0xEF | 0x01 | 0xFE | brightness − (or speed −) |
| R | 0x00F720DF | 0xEF | 0x04 | 0xFB | `SIG_RED` |
| G | 0x00F7A05F | 0xEF | 0x05 | 0xFA | `SIG_GREEN` |
| B | 0x00F7609F | 0xEF | 0x06 | 0xF9 | `SIG_BLUE` |
| W | 0x00F7E01F | 0xEF | 0x07 | 0xF8 | `SIG_WHITE` |
| FLASH | 0x00F7D02F | 0xEF | 0x0B | 0xF4 | `SIG_EXTRA1` (toggle flash) |
| STROBE | 0x00F7F00F | 0xEF | 0x0F | 0xF0 | `SIG_RGBSTROBE` |
| FADE | 0x00F7C837 | 0xEF | 0x13 | 0xEC | `SIG_FADE` |
| SMOOTH | 0x00F7E817 | 0xEF | 0x17 | 0xE8 | `SIG_DEMO` |

Note: `cmd 0x00` (BRT+) is currently swallowed by the `SIG_NONE` guard in
`k8RemotePoll()` — remove that guard when adding Chinese support.

## Capture worksheet — 12 colour-swatch keys

Fill these from the actual remote. Keep the full 32-bit word; derive `addr` and
`cmd` as above and check `~cmd`.

| # | Label on remote | TX word | addr | cmd | ~cmd OK? | Assign to K8 function |
|---|---|---|---|---|---|---|
| SW1 |  |  |  |  |  | yellow |
| SW2 |  |  |  |  |  | cyan |
| SW3 |  |  |  |  |  | magenta |
| SW4 |  |  |  |  |  | strobeplus |
| SW5 |  |  |  |  |  | rainbow |
| SW6 |  |  |  |  |  | halfstrobe |
| SW7 |  |  |  |  |  | grstrobe |
| SW8 |  |  |  |  |  | bgstrobe |
| SW9 |  |  |  |  |  | extra2 (C/M strobe) |
| SW10 |  |  |  |  |  | extra3 (M/Y strobe) |
| SW11 |  |  |  |  |  | extra4 (Y/C strobe) |
| SW12 |  |  |  |  |  | spare |

Swap the assignments after capture so the physical swatch labels match where
possible (yellow/cyan/magenta swatches exist on most of these remotes).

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

// Chinese remote: canonicalise where the action matches; use SIG_CN_* for the
// keys whose semantics differ (ON/OFF/BRT) and for the captured swatches.
static const IrKeyMap cnKeyMap[] = {
    {0xEF, 0x03, SIG_CN_ON},
    {0xEF, 0x02, SIG_CN_OFF},
    {0xEF, 0x00, SIG_CN_BRT_UP},
    {0xEF, 0x01, SIG_CN_BRT_DOWN},
    {0xEF, 0x04, SIG_RED},
    {0xEF, 0x05, SIG_GREEN},
    {0xEF, 0x06, SIG_BLUE},
    {0xEF, 0x07, SIG_WHITE},
    {0xEF, 0x0B, SIG_EXTRA1},
    {0xEF, 0x0F, SIG_RGBSTROBE},
    {0xEF, 0x13, SIG_FADE},
    {0xEF, 0x17, SIG_DEMO},
    // 12 swatch entries go here after capture
    // {0xEF, 0x??, SIG_YELLOW}, ...
};
```

Adding a `SIG_CN_*` block (e.g. `0x80 | cmd`) keeps everything inside `uint8_t`,
so the existing 8-bit recording storage still works.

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