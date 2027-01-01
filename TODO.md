# TODO
Things to fix for the **UHBadge *v2.0.0***

## Critical fixes
- [ ] Fix the alimentation of the board when the USB is connected to a computer (now the out is ~5V instead of 3.3V).

## Hardware improvements
- [ ] The connector of the battery is a `Molex_CLIK-Mate_502494-0270_1x02-1MP_P2.00mm_Horizontal` and is not compatible with most of the batteries. Need to change to a `JST-SH 2 pin` connector.
- [ ] Introduce the `TPS63031` on the `OUT` pin of the `MCP73871` to handle the power supply of the board when the USB is connected, and to handle the battery's power swings.
The battery shouldn't be connected directly both to the `MCP73871` and the 3v3 and GND of the board, because when the USB is connected, the battery will be drained by the `MCP73871` and the 3v3 regulator at the same time, which can cause problems.
- [ ] Replace the e-ink connector from the current `JUSHUO AFC07-S24FCA-00` to a `JUSHUO AFC07-S24ECA-00` (LCSC *C262643*).
- [ ] The `PROG1` has to be connected to GND with a resistor fixed for the maximum recharge current of the battery (1-20kΩ, mA = 1000 / kΩ).
- [ ] The `PROG2` has to be connected to `VBUS` (`VDD` like `CE`).
- [ ] The `PROG3` has to be connected to GND with a resistor fixed for the finished recharge current of the battery (5-100kΩ, mA = 1000 / kΩ).
- [ ] The `THERM` has to be connected to `GND` with 10kΩ.

## Firmware improvements
- [ ] Improve all the functionality of the firmware.

## Minor improvements
- [ ] Change the e-ink display connector to an easier to connect (maybe).
- [ ] Remove the little logos of UHBadge from the name of the project on top of the e-ink display (now are too small to be clearly visible).
- [ ] Add an on/off switch to the board for when the battery is connected.
- [ ] Add to the BOM the e-ink display (https://www.waveshare.com/product/2.9inch-e-paper.htm).
