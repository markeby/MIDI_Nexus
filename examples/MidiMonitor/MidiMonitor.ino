// MidiMonitor
//
// Prints every MIDI message that arrives on the two serial ports and on
// the ports of the attached USB MIDI device.

#include <MIDI_Nexus.h>

static const char* PortNames[] = { "SER0", "SER1", "USB0", "USB1", "USB2", "USB3", "USB4", "USB5", "USB6", "USB7" };

//#######################################################################
void ShowMessage (uint8_t* buffer, int length, void* context)
    {
    Serial.printf ("%s: %s", (const char*)context, MidiNexus.DebugDump (buffer, length).c_str ());
    }

//#######################################################################
void setup ()
    {
    Serial.begin (115200);

    // Port, RX pin, TX pin.  Change the pins to match your wiring.
    MidiNexus.BeginSerial (0, 18, 17);
    MidiNexus.BeginSerial (1, 16, 15);

    for ( int port = MIDI_E::SER0;  port < MIDI_E::LAST;  port++ )
        MidiNexus.AssignParser ((MIDI_E)port, ShowMessage, (void*)PortNames[port]);

    if ( MidiNexus.BeginUSB () )
        Serial.println ("USB host did not start");
    }

//#######################################################################
void loop ()
    {
    MidiNexus.Process ();
    }
