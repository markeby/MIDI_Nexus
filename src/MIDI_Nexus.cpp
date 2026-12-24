//#######################################################################
// Module:     MIDI_Nexus.cpp
// Descrption: MIDI interfaces
// Creator:    markeby
// Date:       12/07/2026
//
// The message type helpers and Parse () are adapted from the Arduino MIDI
// Library, Copyright (c) 2016 Francois Best, MIT License.
// See THIRD-PARTY-NOTICES.txt.
//#######################################################################
/**
 * @file MIDI_Nexus.cpp
 * @brief Implementation of MIDI_NEXUS_C.
 * @copyright MIT License.  See the LICENSE and THIRD-PARTY-NOTICES.txt files.
 */
#include <Arduino.h>

#include "UsbMidiHost.hpp"
#include "MIDI_Nexus.h"

/**
 * @brief The USB host used by #MidiNexus.  Idle until MIDI_NEXUS_C::BeginUSB is called.
 */
static UsbMidiHost usbMidi;

//####################################################################################################
/**
 * @brief Find the message type of a status byte.
 * @param [in] stat Status byte.
 * @return The type without its channel number, or #InvalidType for data bytes and undefined codes.
 */
static inline const MIDI_TYPE_E getTypeFromStatusByte (uint8_t stat)
    {
    if ( (stat  < 0x80) || (stat == (uint8_t)MIDI_TYPE_E::UndefinedF4) || (stat == MIDI_TYPE_E::UndefinedFD) )
        return MIDI_TYPE_E::InvalidType;    // Data bytes and undefined.
    if ( stat < 0xf0 )                      // Channel message, remove channel nibble.
       return ((MIDI_TYPE_E)(stat & 0xf0));
    return ((MIDI_TYPE_E)stat);
    }

//####################################################################################################
/**
 * @brief Check whether a message type carries a channel number.
 * @param [in] in Message type.
 * @return True for channel messages.
 */
static inline const bool isChannelMessage (MIDI_TYPE_E in)
    {
    return ((in == NoteOff) || (in == NoteOn) || (in == ControlChange) || (in == AfterTouchPoly) ||
            (in == AfterTouchChannel) || (in == PitchBend) || (in == ProgramChange));
    }


//####################################################################################################
//####################################################################################################
     MIDI_NEXUS_C::MIDI_NEXUS_C () : _LastReadUSB (2), _PendingMessageIndex (0), _PendingMessageExpectedLength (0)
    {
    _MidiDevices[MIDI_E::SER0].DevStream = &Serial1;        // int the 2 serial port devices
    _MidiDevices[MIDI_E::SER1].DevStream = &Serial2;
    for ( int z = MIDI_E::USB0;  z < MIDI_E::LAST;  ++z )   // structure init for each USB possible devices
        _MidiDevices[z].DevStream = &usbMidi;               // update all entries with pointer to single USB interface

    _MidiDevices[MIDI_E::LAST].DevStream = &usbMidi;        // input from unsupported USB ports is read and discarded
    for ( MDEV& mdev : _MidiDevices )
        mdev.Buffer = new uint8_t[MAX_SYS_EX];              // allocate buffer space even for unused ports
    }

//####################################################################################################
bool MIDI_NEXUS_C::BeginUSB (size_t buffer_size)
    {
    usbMidi.OnEvent   (usbEventCB, (void*)this);            // Setup USB connect status routine
    usbMidi.TagCables (true);                               // Enable USB port tagging
    return (!usbMidi.Begin (buffer_size));                  // Start USB subsystem
    }

//#####################################################################
String& MIDI_NEXUS_C::DebugDump (const uint8_t* data, unsigned size, bool ascii)
    {
    static String str;
    String        sstr, cstr;
    char          buffer[8];

    for ( short z = 0;  z < size;  z += 16 )
        {
        if ( z != 0 )
            sstr += "\n";
        for (short zz = 0;  (zz < 16) && ((z + zz) < size);  zz++)
            {
            uint8_t d = data[z + zz];
            sprintf (buffer, "0x%02X ", d);
            sstr += buffer;
            sprintf (buffer, "%c", d);
            cstr += buffer;
            }
        }
    str = sstr;
    if ( ascii )
        str +=  "\n\t\t" + cstr;
    str += "\n";
    return (str);
    }

//####################################################################################################
void MIDI_NEXUS_C::BeginSerial (int which, int8_t rxpin, int8_t txpin, unsigned long baud)
    {
    switch ( which )
        {
        case 0:
            Serial1.begin (baud, SERIAL_8N1, rxpin, txpin);    // Start serial port
            break;
        case 1:
            Serial2.begin (baud, SERIAL_8N1, rxpin, txpin);    // Start serial port
            break;
        default:
            return;
            break;
        }
    }

//####################################################################################################
void MIDI_NEXUS_C::usbEventCB (uint8_t slot, bool connected, void* context)
    {
    MIDI_NEXUS_C* self = (MIDI_NEXUS_C*)context;
    self->_ConnectedUSB = connected;
    UsbMidiHost::INFO_S i;
    if ( connected && usbMidi.GetInfo (slot, i) )
        printf ("\t!!! USB %d connected: %04X:%04X hub port %d \"%s\"\n", i.Slot, i.Vid, i.Pid, i.Port, i.Name);
    else if ( !connected )
       printf ("\t!!! USB %d disconnected\n", slot);
    }

//####################################################################################################
bool MIDI_NEXUS_C::AssignParser (MIDI_E index, MidiCb mcb, void* context)
    {
    if ( (index >= MIDI_E::LAST) || (mcb == nullptr) )  // validate parameters
        return (true);                                  //error
    MDEV&    mdev = _MidiDevices[index];
    mdev.Callback = mcb;
    mdev.Context  = context;
    return (false);
    }

//####################################################################################################
bool MIDI_NEXUS_C::AssignError (MIDI_E index, ErrCb ecb, void* context)
    {
    if ( index >= MIDI_E::LAST )                        // validate parameters
        return (true);                                  //error
    MDEV&    mdev = _MidiDevices[index];
    mdev.ErrorCallback = ecb;
    return (false);
    }


//####################################################################################################
void MIDI_NEXUS_C::Parse (MDEV& mdev)
    {
    _LastError  = 0;                        // clear the ErrorParse bit

    // Parsing algorithm:
    // Get a byte from the stream buffer.
    // If there is no pending message to be recomposed, start a new one.
    //  - Find type and channel (if pertinent)
    //  - Look for other bytes in buffer, call parser recursively,
    //    until the message is assembled or the buffer is empty.
    // Else, add the extracted byte to the pending message, and check validity.
    // When the message is done, store it.
    const byte extracted = mdev.DevStream->read ();

    if ( _PendingMessageIndex == 0 )
        {
        mdev.Buffer[0] = extracted; // Start a new pending message
        const MIDI_TYPE_E current = getTypeFromStatusByte (extracted);
        switch ( current )
            {
            // 1 byte messages
            case MIDI_TYPE_E::Start:
            case MIDI_TYPE_E::Continue:
            case MIDI_TYPE_E::Stop:
            case MIDI_TYPE_E::Clock:
            case MIDI_TYPE_E::ActiveSensing:
            case MIDI_TYPE_E::SystemReset:
            case MIDI_TYPE_E::TuneRequest:
                if ( mdev.Callback != nullptr )
                    mdev.Callback (mdev.Buffer, 1, mdev.Context);    // Handle the message type directly here.
                ResetInput ();
                return;
                break;

            // 2 bytes messages
            case MIDI_TYPE_E::ProgramChange:
            case MIDI_TYPE_E::AfterTouchChannel:
            case MIDI_TYPE_E::TimeCodeQuarterFrame:
            case MIDI_TYPE_E::SongSelect:
            case MIDI_TYPE_E::UsbSelect:
                _PendingMessageExpectedLength = 2;
                break;

            // 3 bytes messages
            case MIDI_TYPE_E::NoteOn:
            case MIDI_TYPE_E::NoteOff:
            case MIDI_TYPE_E::ControlChange:
            case MIDI_TYPE_E::PitchBend:
            case MIDI_TYPE_E::AfterTouchPoly:
            case MIDI_TYPE_E::SongPosition:
                _PendingMessageExpectedLength = 3;
                break;

            case MIDI_TYPE_E::SystemExclusive:
                _PendingMessageExpectedLength = MAX_SYS_EX; // The message can be any length up to MAX_SYS_EX
                break;

            case MIDI_TYPE_E::InvalidType:
            default:                    // This is an error
                _LastError |= 1;        // set the ErrorParse bit
                if ( mdev.ErrorCallback != nullptr )
                    mdev.ErrorCallback (_LastError);

                ResetInput ();
                return;
                break;
            }

        if ( _PendingMessageIndex >= (_PendingMessageExpectedLength - 1) )
            {
            // Reception complete
            if ( mdev.Callback != nullptr )
                mdev.Callback (mdev.Buffer, _PendingMessageExpectedLength, mdev.Context);
            ResetInput ();
            }
        else
            _PendingMessageIndex++;     // Waiting for more data

        return;
        }
    else
        {
        mdev.Buffer[_PendingMessageIndex] = extracted;  // Add extracted data byte to pending message
        // now we test if this is a status byte
        if ( extracted >= 0x80 )
            {
            // Reception of status bytes in the middle of an uncompleted message
            switch ( extracted )
                {
                case MIDI_TYPE_E::SystemExclusiveEnd:
                    if ( mdev.Buffer[0] == MIDI_TYPE_E::SystemExclusive )
                        {
                        if ( mdev.Callback != nullptr )
                            mdev.Callback (mdev.Buffer, _PendingMessageIndex + 1, mdev.Context);
                        ResetInput ();
                        return;
                        }
                    else
                        {
                        // Error if we recieve a status byte when not expecting
                        _LastError |= 2;     // set the error bit
                        if ( mdev.ErrorCallback != nullptr )
                            mdev.ErrorCallback (_LastError);

                        ResetInput ();
                        return;
                        }

                default:
                    break;
                }
            }

        // Now we are going to check if we have reached the end of the message
        if ( _PendingMessageIndex >= (_PendingMessageExpectedLength - 1) )
            {
            switch ( mdev.Buffer[0] )
                {
                case MIDI_TYPE_E::SystemExclusive:
                    _LastError |= 4;     // set the error bit for SysEx overflow
                    if ( mdev.ErrorCallback != nullptr )
                        mdev.ErrorCallback (_LastError);
                    break;

                case MIDI_TYPE_E::UsbSelect:
                    _LastReadUSB = extracted + USB0;      // offset by the 2 serial ports first
                    if ( _LastReadUSB > LAST )
                        _LastReadUSB = LAST;              // not one of our ports so discard
                    break;
                default:
                    if ( mdev.Callback != nullptr )
                        mdev.Callback (mdev.Buffer, _PendingMessageIndex + 1, mdev.Context);
                    break;
                }
            ResetInput ();
            }
        else
            _PendingMessageIndex++;     // Waiting for more data
        }
    }

//####################################################################################################
bool MIDI_NEXUS_C::Write (MIDI_E cable, const uint8_t *buf, size_t n)
    {
    switch ( cable )
        {
        case USB0:
        case USB1:
        case USB2:
        case USB3:
        case USB4:
        case USB5:
        case USB6:
        case USB7:
            usbMidi.WriteSelectCable (cable - USB0);
            if ( usbMidi.write (buf,  n) == n )
                return (false);
            break;
        case SER0:
        case SER1:
            if ( _MidiDevices[cable].DevStream->write (buf, n) == n )
                return (false);
            break;
        default:
            break;
        }
    return (true);
    }

//####################################################################################################
void MIDI_NEXUS_C::Process ()
    {
    if ( _MidiDevices[0].DevStream != nullptr )
        {
        while ( Serial1.available () )
            Parse (_MidiDevices[0]);
        }

    if ( _MidiDevices[1].DevStream != nullptr )
        {
        while ( Serial2.available () )
            Parse (_MidiDevices[1]);
        }

    while ( _ConnectedUSB && usbMidi.available () )
        {
        Parse (_MidiDevices[_LastReadUSB]);
        }
    }

//####################################################################################################
MIDI_NEXUS_C    MidiNexus;

