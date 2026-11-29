#include <stdint.h>

#ifndef STORAGEENGINE_H
#define STORAGEENGINE_H

typedef struct {
    int file_descriptor;
    uint64_t file_size;
} DiskFile;

DiskFile disk_open(const char* pathname);
int disk_close(DiskFile file);
uint64_t disk_get_page_count(DiskFile file);

#endif // STORAGEENGINE_H
