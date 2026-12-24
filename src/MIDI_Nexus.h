//#######################################################################
// Module:     MIDI_Nexus.h
// Descrption: MIDI interfaces
// Creator:    markeby
// Date:       12/07/2026
//#######################################################################
/**
 * @file MIDI_Nexus.h
 * @brief Routes MIDI signals through multiple hardware channels
 * @author Markeby
 * @date 2026-12-10
 */
#pragma once

#include <Arduino.h>

#define MAX_SYS_EX      256                 // Maximum size for SysEx message

/**
 * @enum MIDI_E
 * @brief Index names for MIDI hardware
 */
enum MIDI_E : uint32_t                       // enumeration of MIDI device indexes
    {
    SER0 = 0,       // Serial #1
    SER1,           // Serial #2
    USB0,           // H4MIDI USB port enumeration
    USB1,
    USB2,
    USB3,
    USB4,
    USB5,
    USB6,
    USB7,
    LAST            // end of table
    };

/**
 * @enum MIDI_TYPE_E
 * @brief MIDI commands for parsing.
 * @details Adapted from the Arduino MIDI Library, Copyright (c) 2016
 *          Francois Best, MIT License.  See THIRD-PARTY-NOTICES.txt.
 */
enum MIDI_TYPE_E : uint8_t                      // Enumeration of MIDI types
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
    UndefinedF4           = 0xF4,
    UsbSelect             = 0xF5,    ///< Command code for current port change
    TuneRequest           = 0xF6,    ///< System Common - Tune Request
    SystemExclusiveEnd    = 0xF7,    ///< System Exclusive End
    Clock                 = 0xF8,    ///< System Real Time - Timing Clock
    UndefinedF9           = 0xF9,
    Start                 = 0xFA,    ///< System Real Time - Start
    Continue              = 0xFB,    ///< System Real Time - Continue
    Stop                  = 0xFC,    ///< System Real Time - Stop
    UndefinedFD           = 0xFD,
    ActiveSensing         = 0xFE,    ///< System Real Time - Active Sensing
    SystemReset           = 0xFF,    ///< System Real Time - System Reset
    };

//########################################################
// -----------------------------------------------------------------------------
// Aliasing

using ErrCb  = void (*)(int8_t err);
using MidiCb = void (*)(uint8_t* buffer, int length, void* context);

//########################################################
/**
 * @class MIDI_NEXUS_C
 * @brief MIDI routhing class.
 * @details Provides interface for serial and USB based MIDI interfaces.
 */
class MIDI_NEXUS_C
    {
private:
    /**
     * @struct MDEV
     * @brief Storage of each devices information.
     * @details Used by the read and write operations to direct
     *          signal routing.
    */
    struct MDEV
        {
        Stream*     DevStream = nullptr;                ///< Pointer supplied assigned for the backend streaming device
        MidiCb      Callback = nullptr;                 ///< Function pointer for user callback on read MIDI for parsing
        ErrCb       ErrorCallback = nullptr;            ///< Pointer for user callback function. No callback when not set.
        void*       Context = nullptr;                  ///< Optionall pointer for user supplied class or structure context
        uint8_t*    Buffer = nullptr;                   ///< Data buffer for read data.  Each input MIDI command overrites buffer
        };

    bool            _ConnectedUSB = false;              ///< Flag for USB device online.
    uint32_t        _LastReadUSB;                       ///< index of the last USB read device.
    unsigned        _PendingMessageIndex;               ///< Internal position of data placement.
    unsigned        _PendingMessageExpectedLength;      ///< Expected number of bytes for data placement.
    MDEV            _MidiDevices[MIDI_E::LAST + 1];     ///< Device data table.  The extra last entry discards input from unsupported USB ports
    int8_t          _LastError;                         ///< error code of last operation

    /**
     * @brief Internal parser to determine storage size and placemtn
     *        of MIDI input.
     * @param [in] mdev Reference to device structure that was
     *        assigned for MIDI input processing.
     */
    void Parse (MDEV& mdev);
    /**
     * @brief Function to reset input controls for next MIDI block
     *        to be received.
     */
    void ResetInput ()  { _PendingMessageIndex = 0; _PendingMessageExpectedLength = 0; }

    static void usbEventCB (uint8_t slot, bool connected, void* context);

public:
            MIDI_NEXUS_C ();
    /**
     * @brief Creates a String class that is a hexiddecimal dump of
     *        MIDI data.
     * @param [in] data Pointer to MIDI data bytes
     * @param [in] size Number of bytes to process in the data
     *        buffer buffer
     * @param [in] ascii Set this flag to dump data as ASCII
     *        character as well as hex output.
     * @return Reference to locally saved String class which is
     *         overritten on next call.
     */
    String& DebugDump (const uint8_t* data, unsigned size, bool ascii = false);

    /**
     * @brief Start the USB host.  Call this from setup () to use the
     *        USB ports.  USB is left alone when it is not called, so a
     *        sketch can run its own UsbMidiHost instead.
     * @param [in] buffer_size Size of the USB receive buffer in bytes.
     * @return True if the USB host could not be started.
     */
    bool BeginUSB (size_t buffer_size = 4096);

    /**
     * @brief Start one of the 2 serial ports on the given pins.
     * @param [in] which Port number, 0 for SER0 or 1 for SER1.
     * @param [in] rxpin Receive GPIO pin.
     * @param [in] txpin Transmit GPIO pin.
     * @param [in] baud Baud rate if not the MIDI default.
     */
    void BeginSerial (int which, int8_t rxpin, int8_t txpin, unsigned long baud = 31250);

    /**
     * @brief User assingment of MIDI I/O device.
     * @param [in] mcb Pointer to callback function after MIDI block
     *        is received.
     * @param [in] context User supplied pointer for class or struct
     *        to connect the context of this assignment
     * @return True of index is invalid.
     */
    bool AssignParser (MIDI_E index, MidiCb mcb, void* context);

    /**
     * @brief User assingment of MIDI error on device.
     * @param [in] mcb Pointer to callback function after MIDI block
     *        is received.
     * @param [in] context User supplied pointer for class or struct
     *        to connect the context of this assignment
     * @return True of index is invalid.
     */
    bool AssignError (MIDI_E index, ErrCb ecb, void* context);

    /**
     * @brief Loop function to process inputs.  This needs to be
     *        called to obtain data from MIDI ports.
     */
    void Process ();

    /**
     * @brief Function to write a MIDI block.
     * @param [in] index Often referred to as "cable" to select
     *        which MIDI port to write data..
     * @param [in] buf User supplied pointer for data to send.
     * @param [in] n Number of bytes in buf to send.
     * @return True on sending error.
     */
    bool Write (MIDI_E index, const uint8_t* buf, size_t n);

    /**
     * @brief Set the default USB read index.  This must be called
     *        once at the beginning to be sure that the data read is
     *        the correct device.
     * @param [in] usb_index Index as defined in the enum.
     */
    void SetReadIndexUSB (MIDI_E usb_index)     { _LastReadUSB = (uint32_t)usb_index; }

    /**
     * @brief Idendity that the USB port is online
     * @return If online returns true;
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
