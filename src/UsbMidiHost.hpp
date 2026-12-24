//#######################################################################
// Module:     UsbMidiHost.hpp
// Descrption: MIDI USB interfaces
// Creator:    markeby
// Date:       12/07/2026
//#######################################################################
/**
 * @file UsbMidiHost.hpp
 * @brief USB host for class compliant MIDI devices, presented as an Arduino Stream.
 * @details Can be used on its own, without MIDI_Nexus.h.
 * @author Mark Ebersole (markeby)
 * @date 2026-12-07
 * @copyright MIT License.  See the LICENSE file.
 */
#pragma once

#include <Arduino.h>
#include <usb/usb_host.h>
#include <freertos/FreeRTOS.h>
#include <freertos/stream_buffer.h>
#include <freertos/semphr.h>

/**
 * @brief Board specific USB host setup, such as switching on the 5 V supply.
 * @details Supplied by the ESP32 core.  Declared weak so that the library also
 *          links with older cores that do not have it.
 */
extern "C" void USBHostBoardInit (void) __attribute__((weak));

/**
 * @brief Function called when a device is attached or removed.
 * @param [in] slot Slot of the device.
 * @param [in] connect True when attached, false when removed.
 * @param [in] context Pointer that was given to UsbMidiHost::OnEvent.
 */
using EventCb = void (*)(uint8_t slot, bool connect, void* context);

/**
 * @class UsbMidiHost
 * @brief Runs the ESP32 USB host and exchanges raw MIDI bytes with the attached devices.
 * @details Two FreeRTOS tasks handle the USB traffic.  Bytes from all devices are
 *          put in one receive buffer.  Turn on TagCables to tell the sources apart,
 *          and use WriteSelectCable to choose where data is sent.  When no port has been
 *          selected, data goes to port 0 of the first device found.
 *
 *          A port is identified by a tag byte: the device slot in the upper 4 bits
 *          and the cable number in the lower 4 bits.
 * @note Only one USB host can run at a time, so do not use this together with
 *       MIDI_NEXUS_C::BeginUSB.
 */
class UsbMidiHost : public Stream
    {
public:
    /**
     * @brief Largest number of devices that can be attached at once.
     */
    static const int MAX_DEV = 8;

    //#######################################################################
    /**
     * @brief Start the USB host and its tasks.
     * @param [in] rxSize Size of the receive buffer in bytes.  Data that does not fit is lost.
     * @return True if the host is running, false if it could not be started.
     */
    bool Begin (size_t rxSize = 2048)
        {
        if ( _Started )
            return true;
        _Rx      = xStreamBufferCreate    (rxSize, 1);
        _TxMutex = xSemaphoreCreateMutex  ();
        _TxDone  = xSemaphoreCreateBinary ();

        if ( USBHostBoardInit != nullptr )
            USBHostBoardInit ();

        usb_host_config_t cfg = {};
        cfg.skip_phy_setup    = false;
        cfg.intr_flags        = ESP_INTR_FLAG_LEVEL1;
#if CONFIG_USB_HOST_ENABLE_ENUM_FILTER_CALLBACK
        cfg.enum_filter_cb    = enumFilter;
#endif
        if ( usb_host_install (&cfg) != ESP_OK )
            return false;

        usb_host_client_config_t cc    = {};
        cc.is_synchronous              = false;
        cc.max_num_event_msg           = 10;
        cc.async.client_event_callback = clientCb;
        cc.async.callback_arg          = this;
        if ( usb_host_client_register (&cc, &_Client) != ESP_OK )
            return false;

        xTaskCreate (libTask, "usbh_lib", 4096, this, 5, nullptr);
        xTaskCreate (clientTask, "usbh_cli", 4096, this, 5, nullptr);
        _Started = true;
        return true;
        }

    //#######################################################################
    /**
     * @brief Choose whether received data is marked with its source.
     * @details When on, the bytes F5 and a tag byte are put in the received data each time
     *          the source changes.  Set this before calling Begin.
     * @param [in] on True to mark the source.  The default is off.
     */
    void TagCables (bool on)
        {
        _Tag = on;
        }

    //#######################################################################
    /**
     * @brief Count the attached devices.
     * @return Number of MIDI devices attached.
     */
    int ConnectedCount () const
        {
        int n = 0;
        for ( auto &d : _Devs )
            if ( d.Active)
                n++;
        return n;
        }

    //#######################################################################
    /**
     * @brief Check for any attached device.
     * @return True if at least one MIDI device is attached.
     */
    bool Connected () const
        {
        return (ConnectedCount () > 0);
        }

    //#######################################################################
    /**
     * @brief Check one slot for an attached device.
     * @param [in] slot Slot to check, 0 to #MAX_DEV - 1.
     * @return True if a device is attached there.
     */
    bool IsConnected (uint8_t slot) const
        {
        return (slot < MAX_DEV && _Devs[slot].Active);
        }

    //#######################################################################
    /**
     * @brief Get the amount of received data.
     * @return Number of bytes that can be read, 0 before Begin is called.
     */
    int available () override
        {
        if ( _Rx == nullptr )           // Begin () has not been called
            return (0);
        return ((int)xStreamBufferBytesAvailable (_Rx) + (_Peek >= 0 ? 1 : 0));
        }

    //#######################################################################
    /**
     * @brief Read one received byte.
     * @return The byte, or -1 if there is none.
     */
    int read () override
        {
        if ( _Peek >= 0 )
            { int v = _Peek;
            _Peek = -1; return v;
            }
    if ( _Rx == nullptr )               // Begin () has not been called
        return (-1);
    uint8_t b;
    return (xStreamBufferReceive (_Rx, &b, 1, 0) == 1 ? b : -1);
    }

    //#######################################################################
    /**
     * @brief Look at the next received byte without removing it.
     * @return The byte, or -1 if there is none.
     */
    int peek () override
        {
        if ( _Peek < 0 && _Rx != nullptr )
            {
            uint8_t b;
            if ( xStreamBufferReceive (_Rx, &b, 1, 0) == 1 )
                _Peek = b;
            }
        return (_Peek);
        }

    //#######################################################################
    /**
     * @brief Does nothing.  write sends its data before it returns.
     */
    void flush() override
        {}

    //#######################################################################
    /**
     * @brief Send one raw MIDI byte.
     * @param [in] b Byte to send.
     * @return 1, or 0 if no device is attached.
     */
    size_t write (uint8_t b) override
        {
        return (write (&b, 1));
        }

    //#######################################################################
    /**
     * @brief Send raw MIDI bytes to the selected port.
     * @details The bytes are converted to USB MIDI packets.  An incomplete message is kept and
     *          finished by the next call.  Waits up to 100 ms for each packet to be sent.
     * @param [in] buf Bytes to send.  F5 followed by a tag byte selects the port.
     * @param [in] n Number of bytes.
     * @return n, or 0 if no device is attached.  It does not show whether the device
     *         accepted the data.
     */
    size_t write (const uint8_t* buf, size_t n) override
        {
        if ( !Connected() )
            return (0);
        xSemaphoreTake (_TxMutex, portMAX_DELAY);
        _TxLen = 0;
        for ( size_t z = 0;  z < n;  z++ )
            encode (buf[z]);
        sendPackets ();
        xSemaphoreGive (_TxMutex);
        return (n);
        }

    //#######################################################################
    /**
     * @brief Select the port that write sends to.
     * @param [in] slot Tag byte of the port: device slot in the upper 4 bits, up to 7, and cable
     *             in the lower 4 bits.  For the device in slot 0 this is just the cable number.
     * @return True on failure, when no device is attached.
     */
    bool WriteSelectCable (uint8_t slot)
        {
        uint8_t buf[2] = { 0xF5, 0 };

        buf[1] = slot;
        if ( write (buf, 2) == 2 )
            return (false);
        return (true);
        }

    //#######################################################################
    /**
     * @struct INFO_S
     * @brief Description of an attached device, filled in by GetInfo.
     */
    struct INFO_S
        {
        uint8_t       Slot;                             ///< Slot of the device
        uint8_t       Port;                             ///< Hub port, 0 when attached directly
        uint16_t      Vid;                              ///< USB vendor ID
        uint16_t      Pid;                              ///< USB product ID
        const char*   Mfr;                              ///< Manufacturer name
        const char*   Name;                             ///< Product name
        const char*   Serial;                           ///< Serial number
        };

    //#######################################################################
    /**
     * @brief Get the description of an attached device.
     * @param [in] slot Slot of the device.
     * @param [out] out Receives the description.  Its text pointers are only valid while
     *              the device stays attached.
     * @return True if a device is attached in that slot, otherwise out is not changed.
     */
    bool GetInfo (uint8_t slot, INFO_S &out) const
        {
        if ( slot >= MAX_DEV || !_Devs[slot].Active )
            return (false);
        const DEV_S &d = _Devs[slot];
        out = { slot, d.Port, d.Vid, d.Pid, d.Mfr, d.Name, d.Serial };
        return (true);
        }

    //#######################################################################
    /**
     * @brief Reserve a slot for one kind of device, so that it always gets the same slot.
     * @details Call this before the device is attached.
     * @param [in] slot Slot to reserve.
     * @param [in] Vid USB vendor ID.
     * @param [in] Pid USB product ID.
     * @param [in] port Hub port the device must be on, or 0xFF for any.
     */
    void PinSlot (uint8_t slot, uint16_t Vid, uint16_t Pid, uint8_t port = 0xFF)
        {
        if ( slot < MAX_DEV )
            _Pins[slot] = { true, Vid, Pid, port };
        }

    //#######################################################################
    /**
     * @brief Set the function to call when a device is attached or removed.
     * @details It is called from the USB client task, so keep it short.  Set it before
     *          calling Begin.
     * @param [in] cb Function to call, or nullptr for none.
     * @param [in] context Pointer handed back to the function.
     */
    void OnEvent (EventCb cb, void* context)
        {
        _EventCallback = cb;
        _EventContext  = context;
        }

private:

    //#######################################################################
    /**
     * @struct DEV_S
     * @brief State of one device slot.
     */
    struct DEV_S
        {
        UsbMidiHost*        pUsbMidiHost = nullptr;     ///< Host that owns this slot
        usb_device_handle_t hUsbMidiHost = nullptr;     ///< Device handle, nullptr when the slot is free
        usb_transfer_t*     inX          = nullptr,     ///< Transfer for receiving
                            *outX        = nullptr;     ///< Transfer for sending
        uint8_t             slot         = 0;           ///< Number of this slot
        uint8_t             ifn          = 0xFF;        ///< MIDI interface number
        uint8_t             alt          = 0;           ///< Alternate setting of the interface
        uint8_t             inEp         = 0;           ///< Endpoint address for receiving
        uint8_t             outEp        = 0;           ///< Endpoint address for sending, 0 if none
        uint16_t            inMps        = 0;           ///< Largest receive packet in bytes
        uint16_t            outMps       = 0;           ///< Largest send packet in bytes
        uint16_t            Vid          = 0;           ///< USB vendor ID
        uint16_t            Pid          = 0;           ///< USB product ID
        uint8_t             Port         = 0;           ///< Hub port, 0 when attached directly
        char                Mfr[33]      = "";          ///< Manufacturer name
        char                Name[33]     = "";          ///< Product name
        char                Serial[33]   = "";          ///< Serial number
        volatile bool       Active       = false;       ///< Device is in use
        volatile bool       Gone         = false;       ///< Device was removed and must be cleaned up
        volatile bool       InActive     = false;       ///< A receive transfer is running
        volatile bool       OutBusy      = false;       ///< A send transfer is running
        };

    DEV_S                     _Devs[MAX_DEV];                   ///< Device slots
    StreamBufferHandle_t      _Rx      = nullptr;               ///< Buffer of received bytes
    SemaphoreHandle_t         _TxMutex = nullptr;               ///< Lets one task send at a time
    SemaphoreHandle_t         _TxDone  = nullptr;               ///< Signals that a send transfer has finished
    usb_host_client_handle_t  _Client  = nullptr;               ///< Handle of this USB host client
    bool                      _Started = false;                 ///< Begin has succeeded
    bool                      _Tag     = false;                 ///< Mark received data with its source
    uint8_t                   _RxTag   = 0xFF;                  ///< Source of the last received data, 0xFF for none
    int                       _Peek    = -1;                    ///< Byte read ahead by peek, -1 for none

    // encoder state (raw -> USB-MIDI packets)
    uint8_t                   _TxTag   = 0xFF;                  ///< Port selected for sending, 0xFF for the first device
    bool                      _SelTag  = false;                 ///< The next byte to send selects the port
    uint8_t                   _TxBuf[64];                       ///< Packets waiting to be sent
    size_t                    _TxLen  = 0;                      ///< Number of bytes in _TxBuf
    uint8_t                   _St = 0;                          ///< Status byte of the message being sent, 0 for none
    uint8_t                   _Need = 0;                        ///< Number of data bytes the message needs
    uint8_t                   _Have = 0;                        ///< Number of data bytes collected so far
    uint8_t                   _Dat[2];                          ///< Data bytes of the message
    bool                      _Sx = false;                      ///< A SysEx message is being sent
    uint8_t                   _Sxb[3];                          ///< SysEx bytes for the next packet
    uint8_t                   _Sxn = 0;                         ///< Number of bytes in _Sxb

    /**
     * @struct PIN_S
     * @brief Slot reservation made by PinSlot.
     */
    struct PIN_S
        {
        bool     Used = false;                          ///< Slot is reserved
        uint16_t Vid  = 0;                              ///< USB vendor ID
        uint16_t Pid  = 0;                              ///< USB product ID
        uint8_t  Port = 0xFF;                           ///< Hub port, 0xFF for any
        };

    PIN_S   _Pins[MAX_DEV];                                     ///< Slot reservations
    EventCb _EventCallback = nullptr;                           ///< User function for attached and removed devices
    void*   _EventContext = nullptr;                            ///< User pointer handed to _EventCallback

    //#######################################################################
    /**
     * @brief Convert a USB string descriptor to text.
     * @param [in] sd Descriptor, may be nullptr.
     * @param [out] out Receives the text.  Characters outside ASCII become '?'.
     * @param [in] n Size of out in bytes.
     */
    static void toAscii (const usb_str_desc_t *sd, char *out, size_t n)
        {
        out[0] = 0;
        if ( !sd || sd->bLength < 2 )
            return;
        size_t cnt = (sd->bLength - 2) / 2, k = 0;
        for ( size_t z = 0;  z < cnt && k < n - 1;  z++ )
            {
            uint16_t c = sd->wData[z];
            out[k++] = c < 128 ? (char)c : '?';
            }
        out[k] = 0;
        }

    //#######################################################################
    /**
     * @brief Find a free slot for a new device.
     * @param [in] Vid USB vendor ID.
     * @param [in] Pid USB product ID.
     * @param [in] port Hub port, 0 when attached directly.
     * @return A slot reserved for this device if there is one, otherwise the first free slot
     *         that is not reserved, or -1 if there is none.
     */
    int pickSlot (uint16_t Vid, uint16_t Pid, uint8_t port)
        {
        for ( int z = 0;  z < MAX_DEV;  z++ )                  // pinned slot first
            {
            PIN_S& p = _Pins[z];
            if ( !_Devs[z].hUsbMidiHost && p.Used && p.Vid == Vid && p.Pid == Pid && (p.Port == 0xFF || p.Port == port) )
                return (z);
            }
        for ( int z = 0;  z < MAX_DEV;  z++ )                  // otherwise a slot nobody reserved
            {
            if ( !_Devs[z].hUsbMidiHost && !_Pins[z].Used )
                return (z);
            }
        return (-1);
        }

    //#######################################################################
#if CONFIG_USB_HOST_ENABLE_ENUM_FILTER_CALLBACK
    /**
     * @brief Accept every device, using its first configuration.
     * @param [out] cfgValue Receives the configuration number.
     * @return Always true.
     */
    static bool enumFilter (const usb_device_desc_t *, uint8_t *cfgValue)
        {
        *cfgValue = 1;
        return true;
        }
#endif

    //#######################################################################
    // ---- tasks / callbacks ----
    //#######################################################################
    /**
     * @brief Task that handles the events of the USB host library.
     */
    static void libTask (void *)
        {
        for ( ;; )
            {
            uint32_t flags = 0;
            if ( usb_host_lib_handle_events(portMAX_DELAY, &flags) != ESP_OK )
                 vTaskDelete (nullptr);
            if ( flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS )
                usb_host_device_free_all ();
            }
        }

    //#######################################################################
    /**
     * @brief Task that handles the device events and cleans up after removed devices.
     * @param [in] a Pointer to the UsbMidiHost object.
     */
    static void clientTask (void *a)
        {
        auto *s = (UsbMidiHost *)a;
        for ( ;; )
            {
            usb_host_client_handle_events (s->_Client, pdMS_TO_TICKS (100));
            for (auto& d : s->_Devs)
                {
                if ( d.Gone )
                    s->teardown (d);
                }
            }
        }

    //#######################################################################
    /**
     * @brief Called by the USB host library for new and removed devices.
     * @param [in] m Event message.
     * @param [in] a Pointer to the UsbMidiHost object.
     */
    static void clientCb (const usb_host_client_event_msg_t *m, void *a)
        {
        auto *s = (UsbMidiHost *)a;
        if ( m->event == USB_HOST_CLIENT_EVENT_NEW_DEV )
            {
            s->onNewDev (m->new_dev.address);
            }
        else if ( m->event == USB_HOST_CLIENT_EVENT_DEV_GONE )
            {
            for ( auto &d : s->_Devs )
                if ( d.hUsbMidiHost && d.hUsbMidiHost == m->dev_gone.dev_hdl )
                    d.Gone = true;
            }
        }

    //#######################################################################
    /**
     * @brief Called when data has arrived from a device.  Decodes it and asks for more.
     * @param [in] t Finished transfer.
     */
    static void inCb (usb_transfer_t *t)
        {
        DEV_S *d = (DEV_S *)t->context;
        UsbMidiHost *s = d->pUsbMidiHost;
        if (t->status == USB_TRANSFER_STATUS_COMPLETED)
            {
            for ( int i = 0;  i + 3 < t->actual_num_bytes;  i += 4 )
                s->decode(*d, &t->data_buffer[i]);
            }
        bool again = d->Active && (t->status == USB_TRANSFER_STATUS_COMPLETED || t->status == USB_TRANSFER_STATUS_TIMED_OUT);
        if ( again )
            {
            t->num_bytes = d->inMps;
            if ( usb_host_transfer_submit(t) == ESP_OK )
                return;
            }
        d->InActive = false;
        }

    //#######################################################################
    /**
     * @brief Called when data has been sent to a device.
     * @param [in] t Finished transfer.
     */
    static void outCb (usb_transfer_t *t)
        {
        DEV_S *d = (DEV_S *)t->context;
        d->OutBusy = false;
        xSemaphoreGive (d->pUsbMidiHost->_TxDone);
        }

    //#######################################################################
    // ---- device handling ----
    /**
     * @brief Find the MIDI interface of a device and its endpoints.
     * @param [in] cd Configuration descriptor of the device.
     * @param [out] d Receives the interface and endpoint numbers.
     * @return True if the device can send MIDI.
     */
    bool findMidi (const usb_config_desc_t *cd, DEV_S &d)
        {
        const uint8_t *p = (const uint8_t *)cd;
        size_t total = cd->wTotalLength;
        size_t z = 0;
        bool in = false;
        d.ifn = 0xFF;
        d.inEp = d.outEp = 0;

        while ( z + 2 <= total )
            {
            uint8_t len = p[z];
            uint8_t typ = p[z + 1];

            if ( !len )
                 break;
            if ( typ== 4 )
                {                                   // interface descriptor
                bool match = (d.ifn == 0xFF) && p[z + 5] == 0x01 && p[z + 6] == 0x03; // MIDIStreaming
                in = match;
                if (match) { d.ifn = p[z + 2]; d.alt = p[z + 3]; }
                }
            else if ( typ == 5 && in )                      // endpoint descriptor
                {
                uint8_t addr = p[z + 2], xfer = p[z + 3] & 3;
                if ( xfer == 2 || xfer == 3 )                   // bulk or interrupt
                    {
                    uint16_t mps = p[z + 4] | (p[z + 5] << 8);
                    if ( addr & 0x80 )
                        {
                        if ( !d.inEp )
                            {
                            d.inEp = addr;
                            d.inMps = mps;
                            }
                        }
                    else
                        {
                        if ( !d.outEp )
                            {
                            d.outEp = addr;
                            d.outMps = mps;
                            }
                        }
                    }
                }
            z += len;
            }
        return (d.inEp != 0);
        }

    //#######################################################################
    /**
     * @brief Open a new device and start receiving from it if it is a MIDI device.
     * @param [in] addr USB address of the device.
     */
    void onNewDev (uint8_t addr)
        {
        usb_device_handle_t hUsbMidiHost = nullptr;
        if ( usb_host_device_open (_Client, addr, &hUsbMidiHost) != ESP_OK )
            return;

        usb_device_info_t info;
        const usb_device_desc_t *dd = nullptr;
        if ( usb_host_device_info (hUsbMidiHost, &info) != ESP_OK || usb_host_get_device_descriptor (hUsbMidiHost, &dd) != ESP_OK )
            {
            usb_host_device_close (_Client, hUsbMidiHost);
            return;
            }
        uint8_t port = info.parent.dev_hdl ? info.parent.port_num : 0;

        int s = pickSlot (dd->idVendor, dd->idProduct, port);
        if ( s < 0 )
            {
            usb_host_device_close (_Client, hUsbMidiHost);
            return;
            }

        DEV_S &d = _Devs[s];
        d.pUsbMidiHost = this;
        d.slot = s;
        d.hUsbMidiHost = hUsbMidiHost;
        d.Vid = dd->idVendor;
        d.Pid = dd->idProduct;
        d.Port = port;
        toAscii (info.str_desc_manufacturer, d.Mfr, sizeof (d.Mfr));
        toAscii (info.str_desc_product, d.Name, sizeof (d.Name));
        toAscii (info.str_desc_serial_num, d.Serial, sizeof (d.Serial));

        const usb_config_desc_t *cd;
        if ( usb_host_get_active_config_descriptor (d.hUsbMidiHost, &cd) != ESP_OK || !findMidi (cd, d) || usb_host_interface_claim (_Client, d.hUsbMidiHost, d.ifn, d.alt) != ESP_OK )
            {
            usb_host_device_close (_Client, d.hUsbMidiHost); d.hUsbMidiHost = nullptr;
            return;
            }
        usb_host_transfer_alloc (d.inMps, 0, &d.inX);
        d.inX->device_handle =  d.hUsbMidiHost;
        d.inX->bEndpointAddress = d.inEp;
        d.inX->callback = inCb;
        d.inX->context = &d;
        d.inX->num_bytes = d.inMps;
        if ( d.outEp )
            {
            usb_host_transfer_alloc (d.outMps, 0, &d.outX);
            d.outX->device_handle = d.hUsbMidiHost;
            d.outX->bEndpointAddress = d.outEp;
            d.outX->callback = outCb;
            d.outX->context = &d;
            }
        d.Active = true; d.InActive = true;
        usb_host_transfer_submit (d.inX);
        if ( _EventCallback )
            _EventCallback (d.slot, true, _EventContext);
        }

    //#######################################################################
    /**
     * @brief Release everything that belongs to a removed device and free its slot.
     * @param [in,out] d Slot of the device.
     */
    void teardown (DEV_S &d)
        {
        d.Active = false;
        if ( d.inEp )
            {
            usb_host_endpoint_halt (d.hUsbMidiHost, d.inEp);
            usb_host_endpoint_flush (d.hUsbMidiHost, d.inEp);
            }
        if ( d.outEp )
            {
            usb_host_endpoint_halt (d.hUsbMidiHost, d.outEp);
            usb_host_endpoint_flush (d.hUsbMidiHost, d.outEp);
            }
        for ( int z = 0;  z < 20 && (d.InActive || d.OutBusy);  z++ )
            usb_host_client_handle_events (_Client, pdMS_TO_TICKS (50));
        if ( d.inX )
            {
            usb_host_transfer_free (d.inX);
            d.inX = nullptr;
            }
        if ( d.outX )
            {
            usb_host_transfer_free (d.outX);
            d.outX = nullptr;
            }
        usb_host_interface_release (_Client, d.hUsbMidiHost, d.ifn);
        usb_host_device_close (_Client, d.hUsbMidiHost);
        d.hUsbMidiHost = nullptr; d.inEp = d.outEp = 0; d.ifn = 0xFF;
        d.Gone = false; d.InActive = d.OutBusy = false;
        _RxTag = 0xFF;                                       // re-tag the next message
        if ( _EventCallback )
            _EventCallback (d.slot, false, _EventContext);
        }

    //#######################################################################
    // ---- USB-MIDI packet -> raw bytes (with optional F5 tag) ----
    /**
     * @brief Convert one USB MIDI packet to raw bytes and put them in the receive buffer.
     * @param [in] d Device the packet came from.
     * @param [in] pk Packet of 4 bytes.
     */
    void decode (DEV_S &d, const uint8_t *pk)
        {
        static const int8_t len[16] = {-1,-1,2,3,3,1,2,3,3,3,3,3,2,2,3,1};
        int n = len[pk[0] & 0x0F];
        if (n <= 0) return;
        uint8_t tag = (d.slot << 4) | (pk[0] >> 4);
        uint8_t out[5];
        size_t k = 0;
        if ( _Tag && tag != _RxTag )
            {
            out[k++] = 0xF5;
            out[k++] = tag;
            _RxTag = tag;
            }
        memcpy (out + k, &pk[1], n);
        k += n;
        xStreamBufferSend (_Rx, out, k, 0);
        }

    //#######################################################################
    // ---- raw bytes -> USB-MIDI packets ----
    /**
     * @brief Find the device that data is sent to.
     * @return The selected device, or the first one attached if none was selected.  nullptr if
     *         it is not attached.
     */
    DEV_S *txDev ()
        {
        if ( _TxTag != 0xFF )
            {
            DEV_S &d = _Devs[_TxTag >> 4];
            return (d.Active ? &d : nullptr);
            }
        for (auto& d : _Devs)
            {
            if ( d.Active )
            return (&d);
            }
        return nullptr;
        }

    //#######################################################################
    /**
     * @brief Add one USB MIDI packet to the transmit buffer, sending the buffer first if it is full.
     * @param [in] cin Code index number, the USB MIDI packet type.
     * @param [in] a First MIDI byte.
     * @param [in] b Second MIDI byte, or 0.
     * @param [in] c Third MIDI byte, or 0.
     */
    void put (uint8_t cin, uint8_t a, uint8_t b, uint8_t c)
        {
        DEV_S *d = txDev();
        size_t cap = d ? d->outMps : sizeof(_TxBuf);
        if ( cap > sizeof(_TxBuf) )
            cap = sizeof(_TxBuf);
        if ( _TxLen + 4 > cap )
            sendPackets ();
        uint8_t cable = (_TxTag == 0xFF) ? 0 : (_TxTag & 0x0F);
        _TxBuf[_TxLen++] = (cable << 4) | cin;
        _TxBuf[_TxLen++] = a; _TxBuf[_TxLen++] = b; _TxBuf[_TxLen++] = c;
        }

    //#######################################################################
    /**
     * @brief Send the transmit buffer and wait up to 100 ms for it to finish.
     */
    void sendPackets ()
        {
        DEV_S *d = txDev ();
        if ( _TxLen && d && d->outX )
            {
            memcpy (d->outX->data_buffer, _TxBuf, _TxLen);
            d->outX->num_bytes = _TxLen;
            d->OutBusy = true;
            if (usb_host_transfer_submit(d->outX) == ESP_OK) xSemaphoreTake (_TxDone, pdMS_TO_TICKS (100));
            else d->OutBusy = false;
            }
        _TxLen = 0;
        }

    //#######################################################################
    /**
     * @brief Forget any incomplete message that was being sent.
     */
    void resetEnc ()
        {
        _St = _Need = _Have = 0;
        _Sx = false; _Sxn = 0;
        }

    //#######################################################################
    /**
     * @brief Take one raw MIDI byte and make a USB MIDI packet when enough bytes are there.
     * @param [in] b Byte to send.
     */
    void encode (uint8_t b)
        {
        if ( b >= 0xF8 )
            {
            put (0x0F, b, 0, 0);
            return;         // realtime
            }
        if ( _SelTag )     // byte after F5
             {
             _SelTag = false;
             if ( !(b & 0x80) )
                 {
                 sendPackets ();
                 _TxTag = b & 0x7F;
                 resetEnc ();
                 return;
                 }
             }
        if ( b == 0xF5 )
            {
            _SelTag = true;
            return;
            }              // port select
        if ( b & 0x80 )
            {
            if ( b == 0xF0 )
                {
                _Sx = true;
                _Sxn = 0;
                _Sxb[_Sxn++] = b;
                _St = 0;
                return;
                }
            if ( b == 0xF7 )
                {
                if ( _Sx )
                    {
                    _Sxb[_Sxn++] = b;
                    put (4 + _Sxn, _Sxb[0], _Sxn > 1 ? _Sxb[1] : 0, _Sxn > 2 ? _Sxb[2] : 0);
                    }
                _Sx = false; _Sxn = 0; return;
                }
            _Sx = false;
            _Sxn = 0;
            _St = b;
            _Have = 0;
            if ( b < 0xF0 )
                _Need = ( (b >> 4) == 0xC || (b >> 4) == 0xD ) ? 1 : 2;
            else if ( b == 0xF1 || b == 0xF3 )
                _Need = 1;
            else if ( b == 0xF2 )
                _Need = 2;
            else
                {
                if ( b == 0xF6 )
                    put (5, b, 0, 0);
                _St = 0;
                }
            return;
            }
        if ( _Sx )
            {
            _Sxb[_Sxn++] = b;
            if ( _Sxn == 3 )
                {
                put (4, _Sxb[0], _Sxb[1], _Sxb[2]);
                _Sxn = 0;
                }
            return;
            }
        if ( !_St )
            return;
        _Dat[_Have++] = b;
        if ( _Have == _Need )
            {
            uint8_t cin = _St < 0xF0 ? (_St >> 4) : (_Need == 1 ? 2 : 3);
            put (cin, _St, _Dat[0], _Need == 2 ? _Dat[1] : 0);
            _Have = 0;
            if ( _St >= 0xF0 )
                _St = 0;
            }
        }
    };
