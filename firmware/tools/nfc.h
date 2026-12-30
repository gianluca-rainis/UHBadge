#include "firmware.h"

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifndef UHBADGE_NFC
    #define UHBADGE_NFC

    #define NFC_I2C_PORT i2c1
    #define NFC_I2C_BAUDRATE (100 * 1000) // 100 kHz
    #define NFC_ADDR_USER_MEMORY 0x53
    #define NFC_ADDR_SYSTEM_CONFIG 0x57
    #define NFC_MAX_URI_LEN 128
    #define NFC_MAX_TEXT_LEN 128

    #define NFC_I2C_TIMEOUT_US 10000
    #define NFC_WRITE_TIMEOUT_MS 25 // the ST25DV write cycle is ~5 ms

    #define NFC_CLEAR_AFTER_MS 180000 // the chip would keep the message forever, also with the badge off
    #define NFC_CLEAR_RETRY_MS 1000

    typedef enum {
        NFC_KIND_AUTO,
        NFC_KIND_URL,
        NFC_KIND_EMAIL,
        NFC_KIND_PHONE,
        NFC_KIND_TEXT
    } NfcKind;

    // Returns false if the ST25DV does not answer on the I2C bus.
    // Deletes the message that was in the chip when the badge was turned off.
    bool nfcInit();

    // Deletes the message after NFC_CLEAR_AFTER_MS. To be called from the main loop.
    void nfcPoll();
    bool nfcIsReady();

    // Every write returns true only if the data was written and read back correctly
    bool nfcWriteUri(const char* uri);
    bool nfcWriteText(const char* text);

    // Builds the right NDEF record for the value and writes it:
    //   URL   -> URI record (adds https:// if there is no scheme)
    //   EMAIL -> URI record "mailto:"
    //   PHONE -> URI record "tel:"
    //   TEXT  -> Text record (the phone just shows it)
    //   AUTO  -> guessed from the value
    bool nfcSend(NfcKind kind, const char* value);

    // "url", "email", "phone", "text" (case insensitive); anything else, or NULL, gives NFC_KIND_AUTO.
    NfcKind nfcKindFromString(const char* name);

    bool nfcClear();
    bool nfcHasMessage(); // true until the message is deleted
    bool nfcFieldDetected();
#endif
