#include <stdbool.h>

#ifndef UHBADGE_CONTACT_EXCHANGE
    #define UHBADGE_CONTACT_EXCHANGE

    // Signal strength (dBm) above which another badge is considered close enough to propose the exchange.
    // It depends on the antenna and on the case: "bt scan" in the console shows the values to choose it.
    #define EXCHANGE_NEAR_RSSI (-50)

    // Used when the owner of the other badge has already accepted: the two badges never measure the same strength
    #define EXCHANGE_NEAR_RSSI_WANTED (-65)

    #define EXCHANGE_ANSWER_TIMEOUT_MS 30000
    #define EXCHANGE_TRANSFER_TIMEOUT_MS 15000
    #define EXCHANGE_RESULT_TIMEOUT_MS 10000
    #define EXCHANGE_NAME_MAX_LEN 64

    typedef enum {
        EXCHANGE_IDLE,
        EXCHANGE_PROMPT,    // another badge is close: the user has to accept or refuse
        EXCHANGE_WAITING,   // the user has accepted, the other one not yet
        EXCHANGE_SENDING,   // both have accepted
        EXCHANGE_DONE,      // the contact is saved on the SD
        EXCHANGE_NO_ANSWER,
        EXCHANGE_REFUSED,
        EXCHANGE_LINK_LOST,
        EXCHANGE_FILE_ERROR // contactsExchange.json is not valid or too long, or the contact could not be saved
    } ExchangeState;

    typedef enum {
        EXCHANGE_FIELD_OK,
        EXCHANGE_FIELD_INVALID,   // name or value of the field too long
        EXCHANGE_FIELD_TOO_LARGE, // the contact could no longer be sent
        EXCHANGE_FIELD_FILE_ERROR // contactsExchange.json is not valid or could not be written
    } ExchangeFieldResult;

    // Proposes the exchange when another badge gets close, and carries it out when both users accept.
    // Needs the Bluetooth on and the SD. To be called from the main loop.
    void contactExchangePoll();

    ExchangeState contactExchangeGetState();
    const char* contactExchangeGetPeerName();
    const char* contactExchangeGetPeerBadgeId();

    // Accepts the proposed exchange, or tries again after a failure.
    void contactExchangeAccept();

    // Refuses or interrupts the exchange, or closes its result.
    void contactExchangeClose();

    // To be called when badge.json may have changed: the other badges see the first name of the owner.
    void contactExchangeRefreshName();

    // Changes, or adds, a field of contactsExchange.json. The empty fields are not sent to the other badges.
    ExchangeFieldResult contactExchangeSetField(const char* field, const char* value);
#endif
