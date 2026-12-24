#include "wifi.h"
#include "radio.h"
#include "wifiNetworks.h"
#include "hardware/watchdog.h"
#include "pico/cyw43_arch.h"

#include <stdio.h>
#include <string.h>

static WifiState currentState = WIFI_STATE_DISCONNECTED;
static bool wifiEnabledFlag = false;

static char joinSsid[WIFI_SSID_MAX_LEN];
static char joinPassword[WIFI_PASSWORD_MAX_LEN];
static bool joinIsWaiting = false; // the old link or a scan must end before the join can start
static absolute_time_t joinDeadline;

static WifiScanResult scanResults[WIFI_SCAN_MAX_RESULTS];
static int scanResultCount = 0;
static bool isScanning = false;
static absolute_time_t scanDeadline;

static SavedNetworksList autoNetworks;
static int autoNextCandidate = 0;
static bool autoIsPaused = false;
static uint32_t autoLastAttemptMs = 0;
static uint32_t autoRetryDelayMs = 0; // 0 = the next attempt can start immediately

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

static void leaveNetwork() {
    if (cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA) != CYW43_LINK_DOWN) {
        cyw43_wifi_leave(&cyw43_state, CYW43_ITF_STA);
    }
}

static bool requestJoin() {
    bool isOpen = joinPassword[0] == '\0';

    return cyw43_arch_wifi_connect_async(joinSsid, isOpen ? NULL : joinPassword, isOpen ? CYW43_AUTH_OPEN : CYW43_AUTH_WPA2_AES_PSK) == 0;
}

static void failJoin() {
    leaveNetwork();
    currentState = WIFI_STATE_FAILED;
}

static void pollJoin() {
    int linkStatus = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA);

    if (joinIsWaiting) {
        // With the old link still up, the driver would report the new connection as successful right away
        if (wifiScanIsActive() || (linkStatus != CYW43_LINK_DOWN && !time_reached(joinDeadline))) {
            return;
        }

        joinIsWaiting = false;
        joinDeadline = make_timeout_time_ms(WIFI_CONNECT_TIMEOUT_MS);

        if (!requestJoin()) {
            failJoin();
        }

        return;
    }

    if (linkStatus == CYW43_LINK_UP) {
        currentState = WIFI_STATE_CONNECTED;
    }
    else if (time_reached(joinDeadline)) {
        failJoin();
    }
    else if (linkStatus == CYW43_LINK_NONET) {
        // Not found: it can happen with a weak signal, so it tries until the timeout
        if (!requestJoin()) {
            failJoin();
        }
    }
    else if (linkStatus < 0) {
        failJoin();
    }
}

bool wifiStartConnect(const char* ssid, const char* password) {
    if (!wifiEnabledFlag) {
        return false;
    }

    leaveNetwork();

    snprintf(joinSsid, sizeof(joinSsid), "%s", ssid);
    snprintf(joinPassword, sizeof(joinPassword), "%s", password);

    joinIsWaiting = true;
    joinDeadline = make_timeout_time_ms(WIFI_DISCONNECT_TIMEOUT_MS);
    currentState = WIFI_STATE_CONNECTING;

    return true;
}

bool wifiConnect(const char* ssid, const char* password) {
    if (!wifiStartConnect(ssid, password)) {
        return false;
    }

    while (currentState == WIFI_STATE_CONNECTING) {
        watchdog_update();
        radioPoll();
        wifiPoll();
        sleep_ms(10);
    }

    return currentState == WIFI_STATE_CONNECTED;
}

void wifiDisconnect() {
    if (!wifiEnabledFlag) {
        return;
    }

    leaveNetwork();

    // The link goes down only when the chip confirms it
    absolute_time_t deadline = make_timeout_time_ms(WIFI_DISCONNECT_TIMEOUT_MS);

    while (cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA) != CYW43_LINK_DOWN && !time_reached(deadline)) {
        watchdog_update();
        radioPoll();
        sleep_ms(10);
    }

    currentState = WIFI_STATE_DISCONNECTED;
}

WifiState wifiGetState() {
    return currentState;
}

const char* wifiGetSsid() {
    return joinSsid;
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

    if (currentState == WIFI_STATE_CONNECTING) {
        pollJoin();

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

        isScanning = false;
        wifiEnabledFlag = false;
    }
}

static int scanResultCallback(void* env, const cyw43_ev_scan_result_t* result) {
    if (result == NULL || result->ssid_len == 0 || !isScanning) {
        return 0;
    }

    char ssid[WIFI_SSID_MAX_LEN];
    size_t len = result->ssid_len;

    if (len >= sizeof(ssid)) {
        len = sizeof(ssid) - 1;
    }

    memcpy(ssid, result->ssid, len);
    ssid[len] = '\0';

    for (int i = 0; i < scanResultCount; i++) {
        if (strcmp(scanResults[i].ssid, ssid) == 0) {
            return 0;
        }
    }

    if (scanResultCount < WIFI_SCAN_MAX_RESULTS) {
        strcpy(scanResults[scanResultCount].ssid, ssid);
        scanResults[scanResultCount].isOpen = result->auth_mode == 0;
        scanResultCount++;
    }

    return 0;
}

bool wifiScanStart() {
    if (!wifiEnabledFlag) {
        return false;
    }

    if (wifiScanIsActive()) {
        return true;
    }

    if (currentState == WIFI_STATE_CONNECTING) {
        wifiDisconnect();
    }

    scanResultCount = 0;

    cyw43_wifi_scan_options_t scanOptions;
    memset(&scanOptions, 0, sizeof(scanOptions));

    if (cyw43_wifi_scan(&cyw43_state, &scanOptions, NULL, scanResultCallback) != 0) {
        return false;
    }

    isScanning = true;
    scanDeadline = make_timeout_time_ms(WIFI_SCAN_TIMEOUT_MS);

    return true;
}

bool wifiScanIsActive() {
    if (isScanning && (!cyw43_wifi_scan_active(&cyw43_state) || time_reached(scanDeadline))) {
        isScanning = false;
    }

    return isScanning;
}

int wifiScanGetResults(WifiScanResult* out, int maxCount) {
    int count = scanResultCount < maxCount ? scanResultCount : maxCount;

    memcpy(out, scanResults, sizeof(WifiScanResult) * count);

    return count;
}

int wifiScanNetworks(WifiScanResult* out, int maxCount) {
    if (!wifiScanStart()) {
        return 0;
    }

    while (wifiScanIsActive()) {
        watchdog_update();
        radioPoll();
        sleep_ms(50);
    }

    return wifiScanGetResults(out, maxCount);
}

static void resetAutoConnect() {
    autoNetworks.count = 0;
    autoNextCandidate = 0;
    autoRetryDelayMs = 0;
}

static bool isInRange(const char* ssid) {
    for (int i = 0; i < scanResultCount; i++) {
        if (strcmp(scanResults[i].ssid, ssid) == 0) {
            return true;
        }
    }

    return false;
}

static bool connectToNextCandidate() {
    while (autoNextCandidate < autoNetworks.count) {
        const SavedNetwork* network = &autoNetworks.networks[autoNextCandidate++];

        if (network->autoConnect && isInRange(network->ssid)) {
            return wifiStartConnect(network->ssid, network->password);
        }
    }

    return false;
}

static void startAutoConnectAttempt() {
    autoLastAttemptMs = to_ms_since_boot(get_absolute_time());
    autoNextCandidate = 0;

    wifiNetworksLoad(&autoNetworks);

    if (!wifiNetworksHasAutoConnect(&autoNetworks)) {
        autoRetryDelayMs = WIFI_AUTO_CONNECT_MIN_RETRY_MS; // only the file is read again, the radio is not used

        return;
    }

    wifiScanStart();
    autoRetryDelayMs = autoRetryDelayMs == 0 ? WIFI_AUTO_CONNECT_MIN_RETRY_MS : autoRetryDelayMs * 2;

    if (autoRetryDelayMs > WIFI_AUTO_CONNECT_MAX_RETRY_MS) {
        autoRetryDelayMs = WIFI_AUTO_CONNECT_MAX_RETRY_MS;
    }
}

void wifiAutoConnectPoll() {
    if (!wifiEnabledFlag || currentState == WIFI_STATE_CONNECTED) {
        autoIsPaused = false;
        resetAutoConnect();

        return;
    }

    if (currentState == WIFI_STATE_CONNECTING) {
        autoIsPaused = false;

        return;
    }

    if (autoIsPaused || wifiScanIsActive() || connectToNextCandidate()) {
        return;
    }

    if (to_ms_since_boot(get_absolute_time()) - autoLastAttemptMs >= autoRetryDelayMs) {
        startAutoConnectAttempt();
    }
}

void wifiAutoConnectPause() {
    autoIsPaused = true;
    resetAutoConnect();
}
