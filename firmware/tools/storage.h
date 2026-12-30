#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifndef UHBADGE_STORAGE
    #define UHBADGE_STORAGE

    #define STORAGE_MAX_ENTRIES 32
    #define STORAGE_MAX_NAME_LEN 64

    typedef struct {
        char name[STORAGE_MAX_NAME_LEN];
        bool isDirectory;
    } StorageEntry;
    
    typedef enum {
        STORAGE_STATUS_NOT_MOUNTED,     // storageInit() has not been called yet
        STORAGE_STATUS_OK,              // card found and filesystem mounted
        STORAGE_STATUS_NO_CARD,         // the card does not answer (missing, or not seated)
        STORAGE_STATUS_NO_FILESYSTEM,   // card found but not formatted as FAT
        STORAGE_STATUS_ERROR            // any other mount error
    } StorageStatus;

    bool storageInit();
    void storageUnmount(); // to be called when the card is removed
    StorageStatus storageGetStatus();
    bool storageReadTextFile(const char* path, char* buf, size_t bufSize);

    // Like storageReadTextFile(), but fails if the file does not fit in buf or is not a text file.
    // To be used before modifying and rewriting a file, so that no part of it gets lost.
    bool storageReadEntireTextFile(const char* path, char* buf, size_t bufSize);

    // Reads up to bufSize bytes from the given offset. At the end of the file bytesRead is 0.
    bool storageReadChunk(const char* path, uint32_t offset, uint8_t* buf, size_t bufSize, size_t* bytesRead);

    // Writes a temporary file and then puts it in place of the old one, which is lost only when the new one is complete.
    bool storageWriteTextFile(const char* path, const char* text);

    // Completes a storageWriteTextFile() interrupted (for example by a power loss) before its last step.
    void storageRecoverFile(const char* path);

    int storageListDir(const char* path, StorageEntry* out);

    // Like storageListDir(), but leaves out the first entries: to be used for the folders with more than STORAGE_MAX_ENTRIES.
    int storageListDirFrom(const char* path, int first, StorageEntry* out);

    bool storageReadBinaryFile(const char* path, uint8_t* buf, size_t bufSize, size_t* bytesRead);
    bool storageExists(const char* path);
    bool storageDeleteFile(const char* path);

    // Creates the directory if it does not exist. Returns true if it was created or it already was a directory.
    bool storageMakeDir(const char* path);

    // Creates the file with the given content ONLY if it does not exist (an existing file is never touched).
    // Returns true if the file exists after the call. If created is not NULL, it tells if the file was just created.
    bool storageCreateTextFileIfMissing(const char* path, const char* text, bool* created);
#endif
