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
The cable is wired 1:1 to the matching MX1.25 connector on the Commander strip carrier.

| Pin | Net |
|---|---|
| 1 | SCL |
| 2 | SDA |
| 3 | VCC (Vio 3.3 V) |
| 4 | GND |
| 5 | V_MOT (5 V) |

Do not connect a rev1 board (pin 1 = V_MOT) to a rev2 carrier with a 1:1 cable: it puts the
motor supply on SCL. J1, J4 and J5 stay unpopulated in the Commander.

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
