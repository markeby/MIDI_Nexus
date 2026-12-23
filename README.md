# MIDI_Nexus

An Arduino library that puts two serial MIDI ports and a USB MIDI device behind one interface on the ESP32. The USB side runs as a **host**, so you can plug in a keyboard, a controller or a multi-port MIDI interface directly.

- 2 serial MIDI ports (31250 baud)
- Up to 8 ports ("cables") on one attached USB MIDI device
- A callback for each port, called with complete MIDI messages
- SysEx messages up to 256 bytes

## Requirements

| | |
|---|---|
| Boards | ESP32-S3 or ESP32-P4 with USB OTG. The ESP32-S2 may work but is untested. The original ESP32 and the C3 have no USB host. |
| Core | [Arduino core for ESP32](https://github.com/espressif/arduino-esp32) 3.3.5 or later |
| Libraries | None |

The USB connector must supply 5 V to the attached device. Use a different port for the serial monitor and uploads.

## Installation

Download the repository as a ZIP file and choose **Sketch > Include Library > Add .ZIP Library** in the Arduino IDE, or clone it into your `libraries` folder:

```
git clone https://github.com/markeby/MIDI_Nexus.git
```

## Quick start

```cpp
#include <MIDI_Nexus.h>

void OnMidi (uint8_t* buffer, int length, void* context)
    {
    Serial.print (MidiNexus.DebugDump (buffer, length));
    }

void setup ()
    {
    Serial.begin (115200);
    MidiNexus.AssignParser (MIDI_E::USB0, OnMidi, nullptr);
    }

void loop ()
    {
    MidiNexus.Process ();
    }
```

The library creates the `MidiNexus` object for you. The buffer passed to your callback is reused, so copy anything you need to keep. The [MidiMonitor](examples/MidiMonitor/MidiMonitor.ino) example listens on all ports.

## Ports

| Name | Port |
|---|---|
| `SER0` | `Serial1`, started with `BeginSerial (0, rx, tx)` |
| `SER1` | `Serial2`, started with `BeginSerial (1, rx, tx)` |
| `USB0` to `USB7` | Ports 1 to 8 of the attached USB MIDI device |

The USB side starts by itself. A serial port stays off until you call `BeginSerial ()` for it in `setup ()`, for example:

```cpp
MidiNexus.BeginSerial (0, 18, 17);      // SER0 on RX 18, TX 17
```

## Functions

| Function | Purpose |
|---|---|
| `BeginSerial (which, rx, tx, baud)` | Start serial port 0 or 1 on these pins. `baud` is optional and defaults to 31250. |
| `AssignParser (port, callback, context)` | Set the function that receives messages from a port. `context` is handed back to it. |
| `AssignError (port, callback, context)` | Set the function that receives errors: 1 = unexpected data, 2 = misplaced end of SysEx, 4 = SysEx too long. `context` is not used. |
| `Process ()` | Read all ports and call the callbacks. Call it on every pass of `loop ()`. |
| `Write (port, buffer, count)` | Send bytes to a port. |
| `IsConnectedUSB ()` | True when a USB MIDI device is attached. |
| `SetReadIndexUSB (port)` | Set the USB port assumed until the device identifies one. |
| `DebugDump (buffer, count, ascii)` | Return the bytes as hexadecimal text. |

`AssignParser`, `AssignError` and `Write` return **`true` on failure** and `false` on success.

## Limitations

- Only the first USB MIDI device is supported. Input from a second device on a hub is ignored.
- Running status is not decoded on the serial ports. Each message needs its own status byte.
- A real-time byte, such as Clock, that arrives in the middle of another message corrupts that message.
- All ports share one message parser, so partial messages arriving on two ports at once can be mixed together.

## License

MIT. See [LICENSE](LICENSE).

The message parser is adapted from the [Arduino MIDI Library](https://github.com/FortySevenEffects/arduino_midi_library) by Francois Best, also MIT. See [THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt).
