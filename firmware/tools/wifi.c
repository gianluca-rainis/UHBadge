#include "wifi.h"
#include "radio.h"
#include "storage.h"
#include "hardware/watchdog.h"
#include "pico/cyw43_arch.h"

#include <string.h>
#include <stdio.h>

static WifiState currentState = WIFI_STATE_DISCONNECTED;
static bool wifiEnabledFlag = false;

typedef struct {
    char (*ssidsOut)[WIFI_SSID_MAX_LEN];
    int maxCount;
    int foundCount;
} ScanContext;

bool wifiInit() {
    if (!radioInit(RADIO_USER_WIFI)) {
        currentState = WIFI_STATE_FAILED;

        return false;
    }

    cyw43_arch_enable_sta_mode();

    // cyw43_arch_enable_sta_mode() returns nothing: if the chip did not answer, the interface is still down
    if ((cyw43_state.itf_state & (1 << CYW43_ITF_STA)) == 0) {
        radioRelease(RADIO_USER_WIFI);
        currentState = WIFI_STATE_FAILED;

        return false;
    }

    // The chip sleeps between one beacon and the next: slower to answer, but it consumes much less
    cyw43_wifi_pm(&cyw43_state, CYW43_AGGRESSIVE_PM);

    currentState = WIFI_STATE_DISCONNECTED;

    return true;
}

// Like cyw43_arch_wifi_connect_timeout_ms(), which would wait for longer than the watchdog allows
static bool joinNetwork(const char* ssid, const char* password, uint32_t auth) {
    if (cyw43_arch_wifi_connect_async(ssid, password, auth) != 0) {
        return false;
    }

    absolute_time_t deadline = make_timeout_time_ms(WIFI_CONNECT_TIMEOUT_MS);

    while (!time_reached(deadline)) {
        watchdog_update();
        radioPoll();

        int linkStatus = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA);

        if (linkStatus == CYW43_LINK_UP) {
            return true;
        }

        if (linkStatus == CYW43_LINK_NONET) {
            // Not found: it can happen with a weak signal, so it tries until the timeout
            if (cyw43_arch_wifi_connect_async(ssid, password, auth) != 0) {
                return false;
            }
        }
        else if (linkStatus < 0) {
            return false;
        }

        sleep_ms(10);
    }

    return false;
}

bool wifiConnect(const char* ssid, const char* password) {
    if (!wifiEnabledFlag) {
        return false;
    }

    // With the old link still up, the driver would report the new connection as successful right away
    wifiDisconnect();

    currentState = WIFI_STATE_CONNECTING;

    bool isOpen = password[0] == '\0';

    if (!joinNetwork(ssid, isOpen ? NULL : password, isOpen ? CYW43_AUTH_OPEN : CYW43_AUTH_WPA2_AES_PSK)) {
        wifiDisconnect();
        currentState = WIFI_STATE_FAILED;

        return false;
    }

    currentState = WIFI_STATE_CONNECTED;

    return true;
}

void wifiDisconnect() {
    if (!wifiEnabledFlag) {
        return;
    }

    if (cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA) != CYW43_LINK_DOWN) {
        cyw43_wifi_leave(&cyw43_state, CYW43_ITF_STA);

        // The link goes down only when the chip confirms it
        absolute_time_t deadline = make_timeout_time_ms(WIFI_DISCONNECT_TIMEOUT_MS);

        while (cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA) != CYW43_LINK_DOWN && !time_reached(deadline)) {
            watchdog_update();
            radioPoll();
            sleep_ms(10);
        }
    }

    currentState = WIFI_STATE_DISCONNECTED;
}

bool wifiConnectFromStorage() {
    char content[WIFI_SSID_MAX_LEN + WIFI_PASSWORD_MAX_LEN + 4];

    if (!storageReadTextFile("/wifi.txt", content, sizeof(content))) {
        currentState = WIFI_STATE_FAILED;

        return false;
    }

    char ssid[WIFI_SSID_MAX_LEN] = {0};
    char password[WIFI_PASSWORD_MAX_LEN] = {0};

    char* line1 = strtok(content, "\r\n");
    char* line2 = strtok(NULL, "\r\n");

    if (line1 == NULL || line2 == NULL) {
        currentState = WIFI_STATE_FAILED;

        return false; // /wifi.txt without SSID or password
    }

    strncpy(ssid, line1, WIFI_SSID_MAX_LEN - 1);
    strncpy(password, line2, WIFI_PASSWORD_MAX_LEN - 1);

    return wifiConnect(ssid, password);
}

WifiState wifiGetState() {
    return currentState;
}

bool wifiGetIpAddress(char* out, size_t outSize) {
    if (currentState != WIFI_STATE_CONNECTED) {
        return false;
    }

    return ip4addr_ntoa_r(netif_ip4_addr(&cyw43_state.netif[CYW43_ITF_STA]), out, outSize) != NULL;
}

void wifiPoll() {
    if (!wifiEnabledFlag || currentState == WIFI_STATE_FAILED) {
        return;
    }

    bool linkUp = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA) == CYW43_LINK_UP;

    currentState = linkUp ? WIFI_STATE_CONNECTED : WIFI_STATE_DISCONNECTED;
}

bool wifiIsEnabled() {
    return wifiEnabledFlag;
}

void wifiSetEnabled(bool enabled) {
    if (enabled == wifiEnabledFlag) {
        return;
    }

    if (enabled) {
        wifiEnabledFlag = wifiInit();
    }
    else {
        wifiDisconnect();
        cyw43_arch_disable_sta_mode();
        radioRelease(RADIO_USER_WIFI);

        wifiEnabledFlag = false;
    }
}

static int scanResultCallback(void* env, const cyw43_ev_scan_result_t* result) {
    ScanContext* ctx = (ScanContext*)env;

    if (result == NULL || result->ssid_len == 0) {
        return 0;
    }

    char ssid[WIFI_SSID_MAX_LEN];
    size_t len = result->ssid_len;

    if (len >= sizeof(ssid)) {
        len = sizeof(ssid) - 1;
    }

    memcpy(ssid, result->ssid, len);
    ssid[len] = '\0';

    for (int i = 0; i < ctx->foundCount; i++) {
        if (strcmp(ctx->ssidsOut[i], ssid) == 0) {
            return 0;
        }
    }

    if (ctx->foundCount < ctx->maxCount) {
        strncpy(ctx->ssidsOut[ctx->foundCount], ssid, WIFI_SSID_MAX_LEN - 1);
        ctx->ssidsOut[ctx->foundCount][WIFI_SSID_MAX_LEN - 1] = '\0';
        ctx->foundCount++;
    }

    return 0;
}

int wifiScanNetworks(char ssidsOut[][WIFI_SSID_MAX_LEN], int maxCount) {
    if (!wifiEnabledFlag) {
        return 0;
    }

    static ScanContext ctx;

    ctx.ssidsOut = ssidsOut;
    ctx.maxCount = maxCount;
    ctx.foundCount = 0;

    cyw43_wifi_scan_options_t scanOptions;
    memset(&scanOptions, 0, sizeof(scanOptions));

    int err = cyw43_wifi_scan(&cyw43_state, &scanOptions, &ctx, scanResultCallback);

    if (err != 0) {
        return 0;
    }

    uint32_t start = to_ms_since_boot(get_absolute_time());

    while (cyw43_wifi_scan_active(&cyw43_state)) {
        watchdog_update();
        radioPoll();

        if (to_ms_since_boot(get_absolute_time()) - start > WIFI_SCAN_TIMEOUT_MS) {
            break;
        }

        sleep_ms(50);
    }

    return ctx.foundCount;
}
