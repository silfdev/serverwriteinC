#include <stdint.h>
#include <pthread.h>
#include <stdbool.h>

#ifndef STORAGEENGINE_H
#define STORAGEENGINE_H

typedef struct {
    int file_descriptor;
    bool is_open;
    pthread_mutex_t lock;
    uint64_t file_size;
} DiskFile;

typedef struct __attribute__((packed)){
    uint16_t free_space_ptr;
    uint16_t slot_count;
    uint32_t reserved;
} PageHeader;

typedef struct __attribute__((packed)){
    uint16_t offset;
    uint16_t length;
    uint8_t is_deleted;
    uint8_t padding[3];
} SlotEntry;
// Disk Manager
DiskFile disk_open(const char* pathname);

int disk_close(DiskFile* file);
int disk_read_page(DiskFile* df, void* buf, uint64_t page_id);
int disk_write_page(DiskFile* df, const void* buf, uint64_t page_id);
uint64_t disk_get_page_count(const DiskFile file);

// Storage Engine
int page_init(uint8_t* page_buf);
int page_free(uint8_t* page_buf);
int page_write_record(uint8_t* page_buf, uint8_t* wr_buf, uint16_t wr_length, uint16_t* out_slot_id);
int page_get_record(uint8_t* page_buf, uint16_t slot_id, uint8_t* record_buf, uint16_t record_buf_cap, uint16_t* out_length);
int page_delete_record(uint8_t* page_buf, uint16_t slot_id);
int page_compact(uint8_t* page_buf);
#endif // STORAGEENGINE_H
