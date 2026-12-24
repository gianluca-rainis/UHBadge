#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifndef UHBADGE_WIFI
    #define UHBADGE_WIFI

    #define WIFI_SSID_MAX_LEN 64
    #define WIFI_PASSWORD_MAX_LEN 65
    #define WIFI_CONNECT_TIMEOUT_MS 15000
    #define WIFI_SCAN_TIMEOUT_MS 10000
    #define WIFI_DISCONNECT_TIMEOUT_MS 1000
    #define WIFI_SCAN_MAX_RESULTS 40

    // After every failed attempt the wait doubles, up to the maximum
    #define WIFI_AUTO_CONNECT_MIN_RETRY_MS 10000
    #define WIFI_AUTO_CONNECT_MAX_RETRY_MS 300000

    typedef enum {
        WIFI_STATE_DISCONNECTED,
        WIFI_STATE_CONNECTING,
        WIFI_STATE_CONNECTED,
        WIFI_STATE_FAILED
    } WifiState;

    typedef struct {
        char ssid[WIFI_SSID_MAX_LEN];
        bool isOpen; // no password needed
    } WifiScanResult;

    bool wifiInit();

    // Starts the connection without waiting: wifiGetState() is WIFI_STATE_CONNECTING until wifiPoll() knows the result.
    // An empty password means an open network.
    bool wifiStartConnect(const char* ssid, const char* password);

    // Like wifiStartConnect(), but waits for the result.
    bool wifiConnect(const char* ssid, const char* password);
    void wifiDisconnect();
    WifiState wifiGetState();
    const char* wifiGetSsid(); // the last network the badge connected, or tried to connect, to
    bool wifiGetIpAddress(char* out, size_t outSize);
    void wifiPoll();
    bool wifiIsEnabled();
    void wifiSetEnabled(bool enabled);

    // Starts a scan without waiting for its end. A connection in progress is cancelled.
    bool wifiScanStart();
    bool wifiScanIsActive();
    int wifiScanGetResults(WifiScanResult* out, int maxCount); // results of the last scan

    // Scans and waits for the results.
    int wifiScanNetworks(WifiScanResult* out, int maxCount);

    // Connects to the first network of networks.json with "autoConnect": true that is in range, and connects again
    // if the connection is lost. Does nothing if the WiFi is off. To be called from the main loop.
    void wifiAutoConnectPoll();

    // To be called when the user disconnects: without this the badge would connect again right away.
    // It ends when the WiFi is turned off or when the user connects to a network.
    void wifiAutoConnectPause();
#endif
