#include "nfc.h"
#include "hardware/i2c.h"
#include "hardware/gpio.h"
#include "pico/stdlib.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#define NFC_USER_MEM_START 0x0000
#define NFC_CC_SIZE 8
#define NFC_TLV_TAG_OFFSET NFC_CC_SIZE // NDEF Message TLV: 0x03, length, value, then 0xFE
#define NFC_TLV_LENGTH_OFFSET (NFC_CC_SIZE + 1)
#define NFC_RECORD_OFFSET (NFC_CC_SIZE + 2)
#define NFC_MAX_RECORD_LEN 254 // the TLV length is a single byte (0xFF would start the 3-byte format)
#define NFC_WRITE_CHUNK 16 // chunks never cross 16-byte
#define NFC_TEXT_LANGUAGE "en"

static bool ready = false;
static bool hasMessage = false;
static absolute_time_t clearTime;

// ST25DV64K = 8192 bytes of user memory, so the Capability Container is the 8-byte one (magic 0xE2).
// MLEN = full user memory / 8 = 0x0400: the recommended value for the Android old versions.
// The value for the NFC Forum certification would be 0x03FF.
static void buildCapabilityContainer(uint8_t* cc) {
    cc[0] = 0xE2;
    cc[1] = 0x40; // version 1.0, read and write access
    cc[2] = 0x00;
    cc[3] = 0x01; // read multiple blocks supported
    cc[4] = 0x00;
    cc[5] = 0x00;
    cc[6] = 0x04;
    cc[7] = 0x00;
}

// While the chip is busy with its internal write cycle (or an RF write is going on) it does not ACK.
// Polling the address is the right way to know when it is ready, not a fixed delay.
static bool waitReady() {
    absolute_time_t deadline = make_timeout_time_ms(NFC_WRITE_TIMEOUT_MS);
    uint8_t dummy;

    do {
        if (i2c_read_timeout_us(NFC_I2C_PORT, NFC_ADDR_USER_MEMORY, &dummy, 1, false, NFC_I2C_TIMEOUT_US) == 1) {
            return true;
        }

        sleep_us(250);
    } while (absolute_time_diff_us(get_absolute_time(), deadline) > 0);

    return false;
}

static bool memWrite(uint16_t memAddr, const uint8_t* data, size_t len) {
    uint8_t buf[2 + NFC_WRITE_CHUNK];

    if (!waitReady()) {
        return false;
    }

    while (len > 0) {
        size_t chunk = NFC_WRITE_CHUNK - (memAddr % NFC_WRITE_CHUNK);

        if (chunk > len) {
            chunk = len;
        }

        buf[0] = (memAddr >> 8) & 0xFF;
        buf[1] = memAddr & 0xFF;
        memcpy(&buf[2], data, chunk);

        if (i2c_write_timeout_us(NFC_I2C_PORT, NFC_ADDR_USER_MEMORY, buf, chunk + 2, false, NFC_I2C_TIMEOUT_US) != (int)(chunk + 2)) {
            return false;
        }

        if (!waitReady()) {
            return false;
        }

        memAddr += chunk;
        data += chunk;
        len -= chunk;
    }

    return true;
}

static bool memRead(uint16_t memAddr, uint8_t* out, size_t len) {
    uint8_t addr[2] = { (uint8_t)((memAddr >> 8) & 0xFF), (uint8_t)(memAddr & 0xFF) };

    if (i2c_write_timeout_us(NFC_I2C_PORT, NFC_ADDR_USER_MEMORY, addr, 2, true, NFC_I2C_TIMEOUT_US) != 2) {
        return false;
    }

    return i2c_read_timeout_us(NFC_I2C_PORT, NFC_ADDR_USER_MEMORY, out, len, false, NFC_I2C_TIMEOUT_US) == (int)len;
}

static bool writeNdefMessage(const uint8_t* record, size_t recordLen) {
    if (!ready || recordLen > NFC_MAX_RECORD_LEN) {
        return false;
    }

    // Set before writing: a write that fails halfway has to be deleted too
    if (recordLen > 0) {
        hasMessage = true;
        clearTime = make_timeout_time_ms(NFC_CLEAR_AFTER_MS);
    }

    uint8_t image[NFC_RECORD_OFFSET + NFC_MAX_RECORD_LEN + 1];
    size_t imageLen = NFC_RECORD_OFFSET + recordLen + 1;

    buildCapabilityContainer(image);
    image[NFC_TLV_TAG_OFFSET] = 0x03;
    image[NFC_TLV_LENGTH_OFFSET] = (uint8_t)recordLen;

    if (recordLen > 0) {
        memcpy(&image[NFC_RECORD_OFFSET], record, recordLen);
    }

    image[NFC_RECORD_OFFSET + recordLen] = 0xFE; // terminator TLV

    uint8_t invalidate[NFC_TLV_TAG_OFFSET + 1];

    memcpy(invalidate, image, NFC_CC_SIZE);
    invalidate[NFC_TLV_TAG_OFFSET] = 0xFE;

    if (!memWrite(NFC_USER_MEM_START, invalidate, sizeof(invalidate))) {
        return false;
    }

    if (!memWrite(NFC_TLV_LENGTH_OFFSET, &image[NFC_TLV_LENGTH_OFFSET], imageLen - NFC_TLV_LENGTH_OFFSET)) {
        return false;
    }

    uint8_t commit = 0x03;

    if (!memWrite(NFC_TLV_TAG_OFFSET, &commit, 1)) {
        return false;
    }

    uint8_t readBack[sizeof(image)];

    if (!memRead(NFC_USER_MEM_START, readBack, imageLen)) {
        return false;
    }

    return memcmp(readBack, image, imageLen) == 0;
}

static uint8_t uriAbbreviationCode(const char* uri, size_t* prefixLen) {
    // Identifier codes of the NFC Forum URI Record Type Definition. Longer prefixes first.
    struct { const char* prefix; uint8_t code; } table[] = {
        { "http://www.", 0x01 },
        { "https://www.", 0x02 },
        { "http://", 0x03 },
        { "https://", 0x04 },
        { "tel:", 0x05 },
        { "mailto:", 0x06 },
    };

    for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); i++) {
        size_t len = strlen(table[i].prefix);

        if (strncmp(uri, table[i].prefix, len) == 0) {
            *prefixLen = len;

            return table[i].code;
        }
    }

    *prefixLen = 0;

    return 0x00;
}

static bool isChipEmpty() {
    uint8_t header[NFC_RECORD_OFFSET];

    return memRead(NFC_USER_MEM_START, header, sizeof(header)) && header[NFC_TLV_TAG_OFFSET] == 0x03 && header[NFC_TLV_LENGTH_OFFSET] == 0;
}

bool nfcInit() {
    i2c_init(NFC_I2C_PORT, NFC_I2C_BAUDRATE);
    gpio_set_function(GPIO_NFC_SDA, GPIO_FUNC_I2C);
    gpio_set_function(GPIO_NFC_SCL, GPIO_FUNC_I2C);
    gpio_pull_up(GPIO_NFC_SDA);
    gpio_pull_up(GPIO_NFC_SCL);

    gpio_init(GPIO_NFC_GPO);
    gpio_set_dir(GPIO_NFC_GPO, GPIO_IN);
    gpio_pull_up(GPIO_NFC_GPO); // the GPO of the ST25DV is open drain

    // The chip answers on its user memory address if it is there and powered
    uint8_t dummy;

    ready = i2c_read_timeout_us(NFC_I2C_PORT, NFC_ADDR_USER_MEMORY, &dummy, 1, false, NFC_I2C_TIMEOUT_US) == 1;

    if (ready && !isChipEmpty()) {
        hasMessage = true;
        clearTime = get_absolute_time();

        nfcPoll();
    }

    return ready;
}

void nfcPoll() {
    if (!hasMessage || !time_reached(clearTime)) {
        return;
    }

    // It fails while a phone is reading
    if (!nfcClear()) {
        clearTime = make_timeout_time_ms(NFC_CLEAR_RETRY_MS);
    }
}

bool nfcIsReady() {
    return ready;
}

bool nfcWriteUri(const char* uri) {
    size_t uriLen = strlen(uri);

    if (uriLen == 0 || uriLen > NFC_MAX_URI_LEN) {
        return false;
    }

    size_t prefixLen;
    uint8_t idCode = uriAbbreviationCode(uri, &prefixLen);
    size_t payloadUriLen = uriLen - prefixLen;

    uint8_t record[5 + NFC_MAX_URI_LEN];
    size_t idx = 0;

    record[idx++] = 0xD1; // MB=1, ME=1, SR=1, TNF=0x01 (well-known type)
    record[idx++] = 0x01; // Type length
    record[idx++] = (uint8_t)(1 + payloadUriLen); // Payload length: identifier code + the rest of the URI
    record[idx++] = 'U';
    record[idx++] = idCode;
    memcpy(&record[idx], uri + prefixLen, payloadUriLen);
    idx += payloadUriLen;

    return writeNdefMessage(record, idx);
}

bool nfcWriteText(const char* text) {
    size_t textLen = strlen(text);
    size_t langLen = strlen(NFC_TEXT_LANGUAGE);

    if (textLen == 0 || textLen > NFC_MAX_TEXT_LEN) {
        return false;
    }

    uint8_t record[4 + 1 + 2 + NFC_MAX_TEXT_LEN];
    size_t idx = 0;

    record[idx++] = 0xD1;
    record[idx++] = 0x01;
    record[idx++] = (uint8_t)(1 + langLen + textLen);
    record[idx++] = 'T';
    record[idx++] = (uint8_t)langLen; // status byte: UTF-8 (bit 7 = 0) + language code length
    memcpy(&record[idx], NFC_TEXT_LANGUAGE, langLen);
    idx += langLen;
    memcpy(&record[idx], text, textLen);
    idx += textLen;

    return writeNdefMessage(record, idx);
}

NfcKind nfcKindFromString(const char* name) {
    static const struct { const char* name; NfcKind kind; } table[] = {
        { "url", NFC_KIND_URL },
        { "email", NFC_KIND_EMAIL },
        { "phone", NFC_KIND_PHONE },
        { "text", NFC_KIND_TEXT },
    };

    if (name == NULL) {
        return NFC_KIND_AUTO;
    }

    for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); i++) {
        const char* a = name;
        const char* b = table[i].name;

        while (*a != '\0' && *b != '\0' && tolower((unsigned char)*a) == *b) {
            a++;
            b++;
        }

        if (*a == '\0' && *b == '\0') {
            return table[i].kind;
        }
    }

    return NFC_KIND_AUTO;
}

static bool startsWith(const char* text, const char* prefix) {
    return strncmp(text, prefix, strlen(prefix)) == 0;
}

static bool looksLikePhone(const char* value) {
    // "+" followed by digits, with spaces, dashes, dots and parentheses allowed in between
    if (value[0] != '+') {
        return false;
    }

    int digits = 0;

    for (const char* p = value + 1; *p != '\0'; p++) {
        if (isdigit((unsigned char)*p)) {
            digits++;
        }
        else if (*p != ' ' && *p != '-' && *p != '.' && *p != '(' && *p != ')') {
            return false;
        }
    }

    return digits >= 7;
}

static bool looksLikeEmail(const char* value) {
    const char* at = strchr(value, '@');

    if (at == NULL || at == value || strchr(value, ' ') != NULL || strchr(value, '/') != NULL) {
        return false;
    }

    const char* dot = strrchr(at, '.');

    return dot != NULL && dot > at + 1 && isalpha((unsigned char)dot[1]) && dot[2] != '\0';
}

static bool looksLikeUrl(const char* value) {
    if (strchr(value, ' ') != NULL) {
        return false;
    }

    // Host = everything up to the first '/', it must look like "name.tld"
    size_t hostLen = strcspn(value, "/");
    const char* lastDot = NULL;

    for (size_t i = 0; i < hostLen; i++) {
        if (value[i] == '.') {
            lastDot = &value[i];
        }
    }

    if (lastDot == NULL || lastDot == value || (size_t)(lastDot - value) + 2 >= hostLen) {
        return false;
    }

    for (const char* p = lastDot + 1; p < value + hostLen; p++) {
        if (!isalpha((unsigned char)*p)) {
            return false;
        }
    }

    return true;
}

static NfcKind guessKind(const char* value) {
    if (startsWith(value, "http://") || startsWith(value, "https://")) {
        return NFC_KIND_URL;
    }

    if (startsWith(value, "mailto:")) {
        return NFC_KIND_EMAIL;
    }

    if (startsWith(value, "tel:") || looksLikePhone(value)) {
        return NFC_KIND_PHONE;
    }

    if (looksLikeEmail(value)) {
        return NFC_KIND_EMAIL;
    }

    if (looksLikeUrl(value)) {
        return NFC_KIND_URL;
    }

    return NFC_KIND_TEXT;
}

bool nfcSend(NfcKind kind, const char* value) {
    if (value == NULL || value[0] == '\0') {
        return false;
    }

    if (kind == NFC_KIND_AUTO) {
        kind = guessKind(value);
    }

    char uri[NFC_MAX_URI_LEN + 1];
    int length = 0;

    switch (kind) {
        case NFC_KIND_URL:
            if (strstr(value, "://") != NULL) {
                length = snprintf(uri, sizeof(uri), "%s", value);
            }
            else {
                length = snprintf(uri, sizeof(uri), "https://%s", value);
            }
            break;

        case NFC_KIND_EMAIL:
            if (startsWith(value, "mailto:")) {
                length = snprintf(uri, sizeof(uri), "%s", value);
            }
            else {
                length = snprintf(uri, sizeof(uri), "mailto:%s", value);
            }
            break;

        case NFC_KIND_PHONE: {
            // tel: URIs carry only the digits and the leading '+', removing spaces
            const char* number = startsWith(value, "tel:") ? value + 4 : value;

            length = snprintf(uri, sizeof(uri), "tel:");

            for (const char* p = number; *p != '\0'; p++) {
                if (isdigit((unsigned char)*p) || (*p == '+' && p == number)) {
                    if (length >= (int)sizeof(uri) - 1) {
                        return false;
                    }

                    uri[length++] = *p;
                }
            }

            uri[length] = '\0';
            break;
        }

        case NFC_KIND_TEXT:
        default:
            return nfcWriteText(value);
    }

    if (length < 0 || length >= (int)sizeof(uri)) {
        return false; // it did not fit: better to fail than to send a truncated link
    }

    return nfcWriteUri(uri);
}

bool nfcClear() {
    if (!writeNdefMessage(NULL, 0)) {
        return false;
    }

    hasMessage = false;

    return true;
}

bool nfcHasMessage() {
    return hasMessage;
}

bool nfcFieldDetected() {
    return gpio_get(GPIO_NFC_GPO);
}
