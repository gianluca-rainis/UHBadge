#include "sdStructure.h"

#include <stdbool.h>

#ifndef UHBADGE_WIFI_NETWORKS
    #define UHBADGE_WIFI_NETWORKS

    #define WIFI_NETWORKS_JSON_PATH SD_PATH_NETWORKS_JSON
    #define WIFI_NETWORKS_MAX 50
    #define WIFI_NETWORKS_SSID_MAX_LEN 33
    #define WIFI_NETWORKS_PASSWORD_MAX_LEN 65 // a WPA2 key can also be given as 64 hex digits

    typedef struct {
        char ssid[WIFI_NETWORKS_SSID_MAX_LEN];
        char password[WIFI_NETWORKS_PASSWORD_MAX_LEN];
        bool autoConnect; // false if the field is missing. The first networks of the file have the precedence
    } SavedNetwork;

    typedef struct {
        SavedNetwork networks[WIFI_NETWORKS_MAX];
        int count;
    } SavedNetworksList;

    typedef enum {
        WIFI_NETWORKS_OK,
        WIFI_NETWORKS_NOT_FOUND,
        WIFI_NETWORKS_FULL,
        WIFI_NETWORKS_INVALID,      // wrong length
        WIFI_NETWORKS_NOT_EDITABLE, // networks.json has entries that would be lost by rewriting it
        WIFI_NETWORKS_FILE_ERROR    // networks.json could not be written
    } WifiNetworksResult;

    void wifiNetworksLoad(SavedNetworksList* out);
    bool wifiNetworksFind(const SavedNetworksList* list, const char* ssid, char* passwordOut);

    bool wifiNetworksHasAutoConnect(const SavedNetworksList* list);

    // If the network is already saved, its password is replaced. An empty password means an open network.
    WifiNetworksResult wifiNetworksAdd(const char* ssid, const char* password);
    WifiNetworksResult wifiNetworksRemove(const char* ssid);
    WifiNetworksResult wifiNetworksSetAutoConnect(const char* ssid, bool autoConnect);
#endif
