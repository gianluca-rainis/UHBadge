#include <stdbool.h>
#include <stddef.h>

#ifndef UHBADGE_SD_STRUCTURE
    #define UHBADGE_SD_STRUCTURE

    // Folders and files the firmware expects on the SD card.
    #define SD_DIR_MAIN "/UHBadge-main"
    #define SD_DIR_WIFI "/UHBadge-wifi"
    #define SD_DIR_CONTACTS "/UHBadge-contacts" // contacts received from the other badges, one file each

    #define SD_PATH_BADGE_JSON SD_DIR_MAIN "/badge.json"
    #define SD_PATH_CONTACTS_JSON SD_DIR_MAIN "/contacts.json"
    #define SD_PATH_CONTACTS_EXCHANGE_JSON SD_DIR_MAIN "/contactsExchange.json" // what is given to the other badges
    #define SD_PATH_SETTINGS_JSON SD_DIR_MAIN "/settings.json" // written by the firmware at the first change
    #define SD_PATH_NETWORKS_JSON SD_DIR_WIFI "/networks.json"

    typedef enum {
        SD_FILE_BADGE,
        SD_FILE_CONTACTS,
        SD_FILE_CONTACTS_EXCHANGE,
        SD_FILE_NETWORKS,
        SD_FILE_COUNT
    } SdFileId;

    typedef enum {
        SD_STRUCTURE_NOT_INITIALIZED, // sdStructureInit() has not been called yet
        SD_STRUCTURE_OK,              // card mounted and the tree was already complete
        SD_STRUCTURE_CREATED,         // card mounted and part of the tree had to be created
        SD_STRUCTURE_NO_CARD,         // the card does not answer
        SD_STRUCTURE_NO_FILESYSTEM,   // card found but not formatted as FAT
        SD_STRUCTURE_ERROR            // card mounted but the tree could not be created (full, write protected...)
    } SdStructureStatus;

    // Mounts the card and makes sure the folders and files above exist.
    // Whatever is missing is created with a default content; whatever already exists is NEVER modified or overwritten.
    // The card must already be formatted (FAT/FAT32): the firmware does not format it.
    SdStructureStatus sdStructureInit();

    // Notices when the card is inserted or removed and mounts or unmounts it. To be called from the main loop.
    // Returns true if the content of the card has changed, so that the screen can be drawn again.
    bool sdStructurePoll();

    SdStructureStatus sdStructureGetStatus();

    // True if the card is mounted and the tree is complete.
    bool sdStructureIsReady();

    const char* sdStructureGetPath(SdFileId id);

    // Reads one of the known files as text (always null-terminated).
    bool sdStructureReadFile(SdFileId id, char* buf, size_t bufSize);
#endif
