/* 
 * Minimal configuration file for BTstack
 * Only BLE (no Bluetooth Classic)
*/

#ifndef BTSTACK_CONFIG_H
    #define BTSTACK_CONFIG_H

    #define HAVE_EMBEDDED_TIME_MS
    #define HCI_ACL_PAYLOAD_SIZE 256

    #define ENABLE_PRINTF_HEXDUMP

    #define HCI_OUTGOING_PRE_BUFFER_SIZE 4
    #define HCI_ACL_CHUNK_SIZE_ALIGNMENT 4

    #define ENABLE_LE_PERIPHERAL    // advertising
    #define ENABLE_LE_CENTRAL       // scanning

    #define MAX_ATT_DB_SIZE 64      // 64 bytes for GATT database

    // Data channel used to exchange the contacts between two badges, encrypted
    #define ENABLE_L2CAP_LE_CREDIT_BASED_FLOW_CONTROL_MODE
    #define ENABLE_LE_SECURE_CONNECTIONS
    #define ENABLE_MICRO_ECC_FOR_LE_SECURE_CONNECTIONS
    #define ENABLE_SOFTWARE_AES128
    #define MAX_NR_L2CAP_CHANNELS 2
    #define MAX_NR_L2CAP_SERVICES 1

    // The bus shared with the WiFi of the CYW43 can be overrun without these limits
    #define MAX_NR_CONTROLLER_ACL_BUFFERS 3
    #define MAX_NR_CONTROLLER_SCO_PACKETS 3
    #define ENABLE_HCI_CONTROLLER_TO_HOST_FLOW_CONTROL
    #define HCI_HOST_ACL_PACKET_LEN 256
    #define HCI_HOST_ACL_PACKET_NUM 3
    #define HCI_HOST_SCO_PACKET_LEN 120
    #define HCI_HOST_SCO_PACKET_NUM 3

    #define MAX_NR_HCI_CONNECTIONS 2 // only one is used: the second allows to refuse who connects in the meantime
    #define MAX_NR_SM_LOOKUP_ENTRIES 3
    #define MAX_NR_WHITELIST_ENTRIES 1
    #define MAX_NR_LE_DEVICE_DB_ENTRIES 1

    #define MAX_NR_BTSTACK_LINK_KEY_DB_MEMORY_ENTRIES 0
    #define MAX_NR_SERVICE_RECORD_ITEMS 0
    #define MAX_NR_HFP_CONNECTIONS 0

    #define NVM_NUM_DEVICE_DB_ENTRIES 1
    #define NVM_NUM_LINK_KEYS 0
#endif
