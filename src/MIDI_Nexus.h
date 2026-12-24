//#######################################################################
// Module:     MIDI_Nexus.h
// Descrption: MIDI interfaces
// Creator:    markeby
// Date:       12/07/2026
//#######################################################################
/**
 * @file MIDI_Nexus.h
 * @brief One interface for two serial MIDI ports and the ports of a USB MIDI device.
 * @details Include this file to use the global #MidiNexus object.  To run the
 *          USB host without it, include UsbMidiHost.hpp instead.
 * @author Mark Ebersole (markeby)
 * @date 2026-12-10
 * @copyright MIT License.  See the LICENSE file.
 */
#pragma once

#include <Arduino.h>

/// Maximum size in bytes of a SysEx message, including the F0 and F7 bytes.
#define MAX_SYS_EX      256

/**
 * @enum MIDI_E
 * @brief Names of the MIDI ports.
 * @details The USB names are the ports, or "cables", of the first attached USB MIDI device.
 */
enum MIDI_E : uint32_t
    {
    SER0 = 0,       ///< Serial port 0, on Serial1
    SER1,           ///< Serial port 1, on Serial2
    USB0,           ///< USB MIDI port 1
    USB1,           ///< USB MIDI port 2
    USB2,           ///< USB MIDI port 3
    USB3,           ///< USB MIDI port 4
    USB4,           ///< USB MIDI port 5
    USB5,           ///< USB MIDI port 6
    USB6,           ///< USB MIDI port 7
    USB7,           ///< USB MIDI port 8
    LAST            ///< Number of ports.  Not a port itself.
    };

/**
 * @enum MIDI_TYPE_E
 * @brief MIDI status bytes, with the channel number removed from channel messages.
 * @details Adapted from the Arduino MIDI Library, Copyright (c) 2016
 *          Francois Best, MIT License.  See THIRD-PARTY-NOTICES.txt.
 */
enum MIDI_TYPE_E : uint8_t
    {
    InvalidType           = 0x00,    ///< For notifying errors
    NoteOff               = 0x80,    ///< Channel Message - Note Off
    NoteOn                = 0x90,    ///< Channel Message - Note On
    AfterTouchPoly        = 0xA0,    ///< Channel Message - Polyphonic AfterTouch
    ControlChange         = 0xB0,    ///< Channel Message - Control Change / Channel Mode
    ProgramChange         = 0xC0,    ///< Channel Message - Program Change
    AfterTouchChannel     = 0xD0,    ///< Channel Message - Channel (monophonic) AfterTouch
    PitchBend             = 0xE0,    ///< Channel Message - Pitch Bend
    SystemExclusive       = 0xF0,    ///< System Exclusive
    TimeCodeQuarterFrame  = 0xF1,    ///< System Common - MIDI Time Code Quarter Frame
    SongPosition          = 0xF2,    ///< System Common - Song Position Pointer
    SongSelect            = 0xF3,    ///< System Common - Song Select
    UndefinedF4           = 0xF4,    ///< Not defined by MIDI, treated as an error
    UsbSelect             = 0xF5,    ///< Port select.  The next byte is the port the following data belongs to
    TuneRequest           = 0xF6,    ///< System Common - Tune Request
    SystemExclusiveEnd    = 0xF7,    ///< System Exclusive End
    Clock                 = 0xF8,    ///< System Real Time - Timing Clock
    UndefinedF9           = 0xF9,    ///< Not defined by MIDI, treated as an error
    Start                 = 0xFA,    ///< System Real Time - Start
    Continue              = 0xFB,    ///< System Real Time - Continue
    Stop                  = 0xFC,    ///< System Real Time - Stop
    UndefinedFD           = 0xFD,    ///< Not defined by MIDI, treated as an error
    ActiveSensing         = 0xFE,    ///< System Real Time - Active Sensing
    SystemReset           = 0xFF,    ///< System Real Time - System Reset
    };

//########################################################
// -----------------------------------------------------------------------------
// Aliasing

/**
 * @brief Function that receives errors from a port.
 * @param [in] err Error bits: 1 = unexpected data byte, 2 = end of SysEx
 *             without a start, 4 = SysEx longer than #MAX_SYS_EX.
 */
using ErrCb  = void (*)(int8_t err);

/**
 * @brief Function that receives complete MIDI messages from a port.
 * @param [in] buffer Message bytes, starting with the status byte.  The buffer
 *             is reused, so copy anything that must be kept.
 * @param [in] length Number of bytes in the message.
 * @param [in] context Pointer that was given to MIDI_NEXUS_C::AssignParser.
 */
using MidiCb = void (*)(uint8_t* buffer, int length, void* context);

//########################################################
/**
 * @class MIDI_NEXUS_C
 * @brief Routes MIDI messages between the sketch and the serial and USB ports.
 * @details The library creates one object of this class, #MidiNexus.  In setup ()
 *          assign a callback to each port with AssignParser, then start the
 *          hardware with BeginUSB and BeginSerial.  Call Process on every pass
 *          of loop ().
 * @warning The functions that return a bool return true on failure, except IsConnectedUSB.
 * @note All ports share one parser state, so partial messages that arrive on two
 *       ports at the same time can be mixed.  Running status is not decoded.
 */
class MIDI_NEXUS_C
    {
private:
    /**
     * @struct MDEV
     * @brief Everything known about one port.
     */
    struct MDEV
        {
        Stream*     DevStream = nullptr;                ///< Stream that supplies and accepts the port's data
        MidiCb      Callback = nullptr;                 ///< User function for received messages.  Messages are dropped when not set.
        ErrCb       ErrorCallback = nullptr;            ///< User function for errors.  Errors are ignored when not set.
        void*       Context = nullptr;                  ///< User pointer handed to Callback
        uint8_t*    Buffer = nullptr;                   ///< Message being received, #MAX_SYS_EX bytes.  Overwritten by each message.
        };

    bool            _ConnectedUSB = false;              ///< True while a USB MIDI device is attached
    uint32_t        _LastReadUSB;                       ///< Port that USB data currently belongs to, as a #MIDI_E value
    unsigned        _PendingMessageIndex;               ///< Position of the next byte in the message, 0 when waiting for a new one
    unsigned        _PendingMessageExpectedLength;      ///< Number of bytes in the message being received
    MDEV            _MidiDevices[MIDI_E::LAST + 1];     ///< Port table.  The extra last entry discards input from unsupported USB ports
    int8_t          _LastError;                         ///< Error bits from the last call to Parse.  See #ErrCb.

    /**
     * @brief Take one byte from a port and add it to the message being received.
     * @details Calls the port's callback when the message is complete.  A port
     *          select from the USB host changes #_LastReadUSB instead.
     * @param [in,out] mdev Port to read from.
     */
    void Parse (MDEV& mdev);

    /**
     * @brief Forget the current message and get ready for a new one.
     */
    void ResetInput ()  { _PendingMessageIndex = 0; _PendingMessageExpectedLength = 0; }

    /**
     * @brief Called by the USB host when a device is attached or removed.
     * @details Runs in the USB client task, not in loop ().
     * @param [in] slot Device slot in the USB host.
     * @param [in] connected True when attached, false when removed.
     * @param [in] context Pointer to the MIDI_NEXUS_C object.
     */
    static void usbEventCB (uint8_t slot, bool connected, void* context);

public:
    /**
     * @brief Set up the port table.  No hardware is started.
     */
            MIDI_NEXUS_C ();

    /**
     * @brief Convert MIDI data to hexadecimal text, 16 bytes to a line.
     * @param [in] data Bytes to convert.
     * @param [in] size Number of bytes.
     * @param [in] ascii True to add the same bytes as characters after the hexadecimal.
     * @return Reference to the text, which ends with a new line.  It is
     *         overwritten by the next call.
     */
    String& DebugDump (const uint8_t* data, unsigned size, bool ascii = false);

    /**
     * @brief Start the USB host.  Call this from setup () to use the
     *        USB ports.  USB is left alone when it is not called, so a
     *        sketch can run its own UsbMidiHost instead.
     *        Assign the callbacks first so that nothing is missed.
     * @param [in] buffer_size Size of the USB receive buffer in bytes.
     * @return True if the USB host could not be started, for example because
     *         another UsbMidiHost is already running.
     */
    bool BeginUSB (size_t buffer_size = 4096);

    /**
     * @brief Start one of the 2 serial ports on the given pins.
     * @param [in] which Port number, 0 for #SER0 or 1 for #SER1.  Anything else is ignored.
     * @param [in] rxpin Receive GPIO pin.
     * @param [in] txpin Transmit GPIO pin.
     * @param [in] baud Baud rate if not the MIDI default.
     */
    void BeginSerial (int which, int8_t rxpin, int8_t txpin, unsigned long baud = 31250);

    /**
     * @brief Set the function that receives messages from a port.
     * @param [in] index Port to assign.
     * @param [in] mcb Function to call with each complete message.
     * @param [in] context Pointer handed back to the function, often the
     *             object that handles the message.  May be nullptr.
     * @return True if index is not a port or mcb is nullptr.
     */
    bool AssignParser (MIDI_E index, MidiCb mcb, void* context);

    /**
     * @brief Set the function that receives errors from a port.
     * @param [in] index Port to assign.
     * @param [in] ecb Function to call on an error, or nullptr for none.
     * @param [in] context Not used.
     * @return True if index is not a port.
     */
    bool AssignError (MIDI_E index, ErrCb ecb, void* context);

    /**
     * @brief Read all ports and call the callbacks for the messages received.
     * @details Call this on every pass of loop ().  The callbacks run inside this call.
     */
    void Process ();

    /**
     * @brief Send MIDI data to a port.
     * @param [in] index Port to send to.
     * @param [in] buf Bytes to send.
     * @param [in] n Number of bytes to send.
     * @return True if index is not a port, no USB device is attached, or not
     *         all bytes were accepted.
     */
    bool Write (MIDI_E index, const uint8_t* buf, size_t n);

    /**
     * @brief Set the USB port that received data belongs to until the USB host
     *        identifies one.
     * @details The host identifies the port before the first message, so this is
     *          only a starting value.  The default is #USB0.
     * @param [in] usb_index One of the USB ports.  It is not checked.
     */
    void SetReadIndexUSB (MIDI_E usb_index)     { _LastReadUSB = (uint32_t)usb_index; }

    /**
     * @brief Check for an attached USB MIDI device.
     * @return True if one is attached.
     */
    bool IsConnectedUSB ()                      { return (_ConnectedUSB); }
    };

//####################################################################################################
/**
 * @brief Global MIDI nexus instance.
 *
 * @details No hardware is started until BeginUSB or BeginSerial is called from setup ().
 *          Call SetReadIndexUSB to be sure the correct USB port is looked at for input.
 */
extern MIDI_NEXUS_C    MidiNexus;
