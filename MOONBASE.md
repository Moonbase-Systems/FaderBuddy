# FaderBuddy 100mm in Moonbase Commander

This fork (Moonbase-Systems/FaderBuddy, branch `moonbase`) carries the 100 mm FaderBuddy
(`electronics/fader_buddy_100mm.*`) used in the Moonbase Commander strips with the
Behringer MF100T / Soundwell SM10001NKA0X-HA1 fader.

| Revision | Where | J3 |
|---|---|---|
| rev1 (`100mm v0.1`) | upstream PR scottbez1/FaderBuddy#13, Me-Phew/FaderBuddy `dev/100mm` | 2.54 mm right-angle header (or JST XH soldered in), pin 1 = V_MOT |
| rev2 | this fork, tag `100mm/rev2` | MX1.25 right-angle, pin 1 = SCL |

## J3 (rev2)

Molex PicoBlade 53048-0510 footprint, populated with CJT A1251WR-5P (LCSC C225100).
Cable housing A1251H-5P (C338943) or Molex 51021-0500, contacts A1251-TP (C338954).
The ready-made cable XFCN XF-P000190 (LCSC C5454598, plugs on the same side) is reversed, pin 1 to pin 5,
so the Commander strip carrier has its MX1.25 connector in the reverse order (carrier pin k = rev2 pin 6-k).

| Pin | Net |
|---|---|
| 1 | SCL |
| 2 | SDA |
| 3 | VCC (Vio 3.3 V) |
| 4 | GND |
| 5 | V_MOT (5 V) |

Do not connect a rev1 board (pin 1 = V_MOT) to the Commander carrier: with the reversed cable
V_MOT lands on the carrier's SCL pin. J1, J4 and J5 stay unpopulated in the Commander.

## I2C

Firmware 2.0 puts every register access in the frame of the Commander buses (CRC-16, sequence
number, safe repeats): `firmware/src/shared/i2c_frame.h`. The format is described in
[moonbase-commander-protocol](https://github.com/Moonbase-Systems/moonbase-commander-protocol/blob/main/docs/fader-buddy.md).
`firmware/test/i2c_frame/vectors.txt` holds frames made by the bus library of the Commander; the
tests here answer them with the real firmware.

Three accesses stay without a frame and without a CRC on purpose: reading `REG_VERSION`, reading
`REG_FW_VERSION` and entering the bootloader. The original FaderBuddy firmware (scottbez1/FaderBuddy)
is not ours and has no CRC there. A host has to recognise a fader that runs it and put our firmware
on it over I2C. Do not move these accesses into the frame.

## Board

1.6 mm FR-4, HASL lead-free, JLCPCB assembly (J3 is hand-soldered THT).

## Production package

`.github/workflows/moonbase-electronics.yml` runs `ci/moonbase/export_module.py`
(adapted from moonbase-commander `tools/electronics/export_module.py`): ERC, DRC with
schematic parity, Fabrication Toolkit (gerber/drill zip, BOM, CPL, IPC netlist) and PDFs,
with `${RELEASE_VERSION}`, `${COMMIT_HASH}` and `${COMMIT_DATE}` stamped from git.
Pushes and pull requests upload an artifact. A tag `100mm/rev<N>` requires a clean DRC and
publishes a GitHub release. Locally:

```sh
git clone --depth 1 -b v5.3.0 https://github.com/bennymeg/Fabrication-Toolkit .ft
python3 ci/moonbase/export_module.py electronics --project fader_buddy_100mm --module 100mm --out build --ft .ft
```
