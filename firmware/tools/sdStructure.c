#include "sdStructure.h"
#include "storage.h"

typedef struct {
    const char* path;
    const char* defaultContent;
} SdFileEntry;

// Folders, in creation order (a parent always comes before its children).
static const char* const directories[] = {
    SD_DIR_MAIN,
    SD_DIR_WIFI
};

// Default content of the files,.
#define DEFAULT_BADGE_JSON \
    "{\n" \
    "    \"topLeft\": \"UHBadge\",\n" \
    "    \"topRight\": \"\",\n" \
    "    \"image\": \"\",\n" \
    "    \"firstName\": \"Your\",\n" \
    "    \"lastName\": \"Name\",\n" \
    "    \"middleTop\": \"Edit badge.json\",\n" \
    "    \"middleBottom\": \"on the SD card\",\n" \
    "    \"bottom\": \"\"\n" \
    "}\n"

#define DEFAULT_CONTACTS_JSON \
    "{\n" \
    "    \"qrcode\": \"\",\n" \
    "    \"links\": [\n" \
    "        { \"label\": \"Website\", \"value\": \"example.com\" }\n" \
    "    ]\n" \
    "}\n"

#define DEFAULT_NETWORKS_JSON \
    "{\n" \
    "    \"networks\": []\n" \
    "}\n"

static const SdFileEntry files[SD_FILE_COUNT] = {
    [SD_FILE_BADGE] = { SD_PATH_BADGE_JSON, DEFAULT_BADGE_JSON },
    [SD_FILE_CONTACTS] = { SD_PATH_CONTACTS_JSON, DEFAULT_CONTACTS_JSON },
    [SD_FILE_NETWORKS] = { SD_PATH_NETWORKS_JSON, DEFAULT_NETWORKS_JSON }
};

static SdStructureStatus status = SD_STRUCTURE_NOT_INITIALIZED;

SdStructureStatus sdStructureInit() {
    if (!storageInit()) {
        switch (storageGetStatus()) {
            case STORAGE_STATUS_NO_CARD:
                status = SD_STRUCTURE_NO_CARD;
                break;

            case STORAGE_STATUS_NO_FILESYSTEM:
                status = SD_STRUCTURE_NO_FILESYSTEM;
                break;

            default:
                status = SD_STRUCTURE_ERROR;
                break;
        }

        return status;
    }

    bool createdSomething = false;

    for (size_t i = 0; i < sizeof(directories) / sizeof(directories[0]); i++) {
        bool existed = storageExists(directories[i]);

        if (!storageMakeDir(directories[i])) {
            status = SD_STRUCTURE_ERROR;

            return status;
        }

        if (!existed) {
            createdSomething = true;
        }
    }

    for (int i = 0; i < SD_FILE_COUNT; i++) {
        bool created = false;

        storageRecoverFile(files[i].path);

        if (!storageCreateTextFileIfMissing(files[i].path, files[i].defaultContent, &created)) {
            status = SD_STRUCTURE_ERROR;

            return status;
        }

        if (created) {
            createdSomething = true;
        }
    }

    status = createdSomething ? SD_STRUCTURE_CREATED : SD_STRUCTURE_OK;

    return status;
}

SdStructureStatus sdStructureGetStatus() {
    return status;
}

bool sdStructureIsReady() {
    return status == SD_STRUCTURE_OK || status == SD_STRUCTURE_CREATED;
}

const char* sdStructureGetPath(SdFileId id) {
    if (id < 0 || id >= SD_FILE_COUNT) {
        return NULL;
    }

    return files[id].path;
}

bool sdStructureReadFile(SdFileId id, char* buf, size_t bufSize) {
    if (!sdStructureIsReady() || id < 0 || id >= SD_FILE_COUNT) {
        return false;
    }

    return storageReadTextFile(files[id].path, buf, bufSize);
}
