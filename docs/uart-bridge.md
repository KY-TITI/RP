# UART controller bridge

The Pico sends the processed digital gamepad state to an ESP32-S3 over UART1:

- GP4: TX from the Pico to the ESP32-S3 RX
- GP5: RX from the ESP32-S3 TX
- ESP32-S3 GPIO44: UART RX; GPIO43: UART TX
- Connect the boards' grounds together. Both UARTs use 3.3 V logic.
- Baud rate: 1,000,000; 8 data bits, no parity, 1 stop bit.
- Reports are sent at up to 1 kHz.

On each Pico boot, UART is initialized after TinyUSB starts and controller
reports begin immediately. During the first five seconds, GP2040-CE checks
whether TinyUSB has mounted on a USB host. If mounted, it sends one sleep
command and waits for a valid acknowledgement before stopping UART. If no host
mounts, it sends no control command and continues normal UART reports. If the
sleep acknowledgement is missing, UART remains enabled and controller reports
stay paused. After a sleep acknowledgement, the Pico waits 250 ms before
deinitializing UART.

The sleep command frame is `0xA9`, command `2`, and CRC-8/ATM over the first
two bytes. The ESP32-S3 replies with `0xAA`, acknowledged command `2`, and
CRC-8/ATM over the first two bytes. The ESP32-S3 starts BLE normally on power
up; the sleep command disables BLE and enters Deep sleep with no configured
wake source. Restoring power restarts it. USB mode is detected per boot only,
not by monitoring USB removal.

Each 8-byte report is:

| Byte | Meaning |
| --- | --- |
| 0 | Sync byte `0xA5` |
| 1 | Processed D-pad mask |
| 2-5 | Processed button mask, little-endian |
| 6 | Bit 0: Function button; bit 1: Bluetooth toggle; bit 2: Wi-Fi toggle |
| 7 | CRC-8/ATM over bytes 0-6 (polynomial `0x07`, initial value `0`) |

UART is enabled only when both GP4 and GP5 have the `NONE` action in the active
pin mapping. If either pin is assigned to a button or add-on, the UART bridge
does not start. Changing the mapping requires a restart for the UART to take
effect. On the stock Pico mapping GP4 and GP5 are Right and Left, so those
actions must be unassigned before using the UART bridge.

This report carries digital controls only; analog axes and triggers are not
included. Holding Start (S2, button-mask bit 9) for five seconds asserts the
Bluetooth-toggle flag. Holding Start and Home/Guide (A1, button-mask bit 12)
together for five seconds asserts the Wi-Fi-toggle flag instead. Each flag
remains asserted until its key combination is released; the ESP32-S3 should
toggle that service only on the flag's rising edge.

## WebConfig over the UART link

The ESP32-S3 can proxy HTTP requests to the same WebConfig file/API handlers
without using the Pico's USB RNDIS interface. Requests use a `0xA6` start
byte, method byte (`1` GET, `2` POST), 16-bit little-endian URI length,
16-bit little-endian body length, URI bytes, body bytes, and a 16-bit
little-endian CRC-16/MODBUS over the header and payload. The current maximum
body size is 16 KiB.

Pico replies with `0xA7` and a 32-bit little-endian raw HTTP response length,
followed by `0xA8` chunks. Each chunk is a `0xA8` start byte, one-byte data
length (up to 64), data, and CRC-8/ATM over the start, length, and data. Normal
8-byte controller reports may be interleaved between response chunks.
