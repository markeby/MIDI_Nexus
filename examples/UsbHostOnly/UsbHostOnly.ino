// UsbHostOnly
//
// Uses UsbMidiHost directly, without MidiNexus.  Shows the attached USB
// MIDI devices and prints the raw MIDI bytes they send.
//
// Do not call MidiNexus.BeginUSB () in a sketch like this one.  Only one
// USB host can run at a time.

#include <UsbMidiHost.hpp>

static UsbMidiHost   Usb;
static volatile bool Changed = false;

//#######################################################################
// Runs in the USB task, so only set a flag here
void OnUsbEvent (uint8_t slot, bool connected, void* context)
    {
    Changed = true;
    }

//#######################################################################
void ShowDevices ()
    {
    Serial.printf ("\n%d device(s) attached\n", Usb.ConnectedCount ());
    for ( uint8_t slot = 0;  slot < UsbMidiHost::MAX_DEV;  slot++ )
        {
        UsbMidiHost::INFO_S info;
        if ( Usb.GetInfo (slot, info) )
            Serial.printf ("  slot %d: %s %s (%04X:%04X)\n", slot, info.Mfr, info.Name, info.Vid, info.Pid);
        }
    }

//#######################################################################
void setup ()
    {
    Serial.begin (115200);
    Usb.OnEvent (OnUsbEvent, nullptr);
    if ( !Usb.Begin () )
        Serial.println ("USB host did not start");
    }

//#######################################################################
void loop ()
    {
    if ( Changed )
        {
        Changed = false;
        ShowDevices ();
        }
    while ( Usb.available () )
        Serial.printf ("%02X ", Usb.read ());
    }
