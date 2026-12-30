#include "storage.h"
#include "../lib/fatfs/ff.h"
#include "sd.h"

#include <stdio.h>
#include <string.h>

#define STORAGE_TEMP_PATH_MAX_LEN 256

static FATFS fatFs;
static bool mounted = false;
static StorageStatus status = STORAGE_STATUS_NOT_MOUNTED;

bool storageInit() {
    FRESULT res = f_mount(&fatFs, "", 1);

    mounted = (res == FR_OK);

    switch (res) {
        case FR_OK:
            status = STORAGE_STATUS_OK;
            break;

        case FR_NOT_READY:
        case FR_DISK_ERR:
            status = STORAGE_STATUS_NO_CARD;
            break;

        case FR_NO_FILESYSTEM:
            status = STORAGE_STATUS_NO_FILESYSTEM;
            break;

        default:
            status = STORAGE_STATUS_ERROR;
            break;
    }

    return mounted;
}

void storageUnmount() {
    f_unmount("");

    mounted = false;
    status = STORAGE_STATUS_NO_CARD;
}

StorageStatus storageGetStatus() {
    return status;
}

bool storageReadTextFile(const char* path, char* buf, size_t bufSize) {
    if (!mounted || bufSize == 0) {
        return false;
    }

    FIL file;

    if (f_open(&file, path, FA_READ) != FR_OK) {
        return false;
    }

    UINT bytesRead = 0;
    FRESULT res = f_read(&file, buf, bufSize - 1, &bytesRead);

    f_close(&file);

    if (res != FR_OK) {
        return false;
    }

    buf[bytesRead] = '\0';

    return true;
}

bool storageReadEntireTextFile(const char* path, char* buf, size_t bufSize) {
    FILINFO info;

    if (!mounted || f_stat(path, &info) != FR_OK || info.fsize >= bufSize) {
        return false;
    }

    return storageReadTextFile(path, buf, bufSize) && strlen(buf) == info.fsize;
}

bool storageReadChunk(const char* path, uint32_t offset, uint8_t* buf, size_t bufSize, size_t* bytesRead) {
    if (!mounted) {
        return false;
    }

    FIL file;

    if (f_open(&file, path, FA_READ) != FR_OK) {
        return false;
    }

    UINT read = 0;
    FRESULT res = f_lseek(&file, offset);

    if (res == FR_OK) {
        res = f_read(&file, buf, bufSize, &read);
    }

    f_close(&file);

    *bytesRead = read;

    return res == FR_OK;
}

static bool buildTempPath(const char* path, char* out) {
    int length = snprintf(out, STORAGE_TEMP_PATH_MAX_LEN, "%s.tmp", path);

    return length > 0 && length < STORAGE_TEMP_PATH_MAX_LEN;
}

bool storageWriteTextFile(const char* path, const char* text) {
    char tempPath[STORAGE_TEMP_PATH_MAX_LEN];
    FILINFO info;

    if (!mounted || !buildTempPath(path, tempPath)) {
        return false;
    }

    if (f_stat(path, &info) == FR_OK && (info.fattrib & (AM_DIR | AM_RDO)) != 0) {
        return false;
    }

    FIL file;

    if (f_open(&file, tempPath, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) {
        return false;
    }

    size_t length = strlen(text);
    UINT bytesWritten = 0;

    FRESULT writeRes = f_write(&file, text, length, &bytesWritten);
    FRESULT closeRes = f_close(&file);

    if (writeRes != FR_OK || closeRes != FR_OK || bytesWritten != length) {
        f_unlink(tempPath);

        return false;
    }

    // f_rename() does not replace an existing file
    FRESULT unlinkRes = f_unlink(path);

    if (unlinkRes != FR_OK && unlinkRes != FR_NO_FILE) {
        f_unlink(tempPath);

        return false;
    }

    return f_rename(tempPath, path) == FR_OK;
}

void storageRecoverFile(const char* path) {
    char tempPath[STORAGE_TEMP_PATH_MAX_LEN];

    if (!mounted || !buildTempPath(path, tempPath)) {
        return;
    }

    if (!storageExists(path) && storageExists(tempPath)) {
        f_rename(tempPath, path);
    }
}

int storageListDir(const char* path, StorageEntry* out) {
    return storageListDirFrom(path, 0, out);
}

int storageListDirFrom(const char* path, int first, StorageEntry* out) {
    if (!mounted) {
        return 0;
    }

    DIR dir;

    if (f_opendir(&dir, path) != FR_OK) {
        return 0;
    }

    int count = 0;
    int skipped = 0;
    FILINFO info;

    while (count < STORAGE_MAX_ENTRIES) {
        if (f_readdir(&dir, &info) != FR_OK || info.fname[0] == '\0') {
            break;
        }

        if (skipped < first) {
            skipped++;

            continue;
        }

        strncpy(out[count].name, info.fname, STORAGE_MAX_NAME_LEN - 1);
        out[count].name[STORAGE_MAX_NAME_LEN - 1] = '\0';
        out[count].isDirectory = (info.fattrib & AM_DIR) != 0;

        count++;
    }

    f_closedir(&dir);

    return count;
}

bool storageReadBinaryFile(const char* path, uint8_t* buf, size_t bufSize, size_t* bytesRead) {
    if (!mounted) {
        return false;
    }

    FIL file;

    if (f_open(&file, path, FA_READ) != FR_OK) {
        return false;
    }

    UINT read = 0;
    FRESULT res = f_read(&file, buf, bufSize, &read);
    f_close(&file);

    if (res != FR_OK) {
        return false;
    }

    *bytesRead = read;

    return true;
}

bool storageExists(const char* path) {
    if (!mounted) {
        return false;
    }

    FILINFO info;
    
    return f_stat(path, &info) == FR_OK;
}

bool storageDeleteFile(const char* path) {
    FILINFO info;

    if (!mounted || f_stat(path, &info) != FR_OK || (info.fattrib & AM_DIR) != 0) {
        return false;
    }

    return f_unlink(path) == FR_OK;
}

bool storageMakeDir(const char* path) {
    if (!mounted) {
        return false;
    }

    FRESULT res = f_mkdir(path);

    if (res == FR_OK) {
        return true;
    }

    if (res == FR_EXIST) {
        FILINFO info;

        return f_stat(path, &info) == FR_OK && (info.fattrib & AM_DIR) != 0;
    }

    return false;
}

bool storageCreateTextFileIfMissing(const char* path, const char* text, bool* created) {
    if (created != NULL) {
        *created = false;
    }

    if (!mounted) {
        return false;
    }

    FIL file;
    FRESULT res = f_open(&file, path, FA_WRITE | FA_CREATE_NEW);

    if (res == FR_EXIST) {
        FILINFO info;

        // Already there: leave it untouched (but a directory with the same name is a problem)
        return f_stat(path, &info) == FR_OK && (info.fattrib & AM_DIR) == 0;
    }

    if (res != FR_OK) {
        return false;
    }

    size_t length = strlen(text);
    UINT bytesWritten = 0;

    FRESULT writeRes = f_write(&file, text, length, &bytesWritten);
    FRESULT closeRes = f_close(&file);

    if (writeRes != FR_OK || closeRes != FR_OK || bytesWritten != length) {
        f_unlink(path); // do not leave a partial file: it would be taken as valid at the next boot

        return false;
    }

    if (created != NULL) {
        *created = true;
    }

    return true;
}

DWORD get_fattime(void) {
    return ((DWORD)(2026 - 1980) << 25) | ((DWORD)1 << 21) | ((DWORD)1 << 16);
}
