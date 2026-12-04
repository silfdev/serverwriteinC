#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include "storageEngine.h"
#include "common.h"

static int get_page_slot(uint8_t* page_buf, SlotEntry** slots){
    if (page_buf == NULL || slots == NULL){
        return -EINVAL;
    }
    *slots = (SlotEntry*) (page_buf + sizeof(PageHeader));
    return 0;
}

static int check_reusable_slot(const uint8_t* page_buf, uint16_t wr_length, uint16_t* out_slot_id) {
    const PageHeader* hdr = (const PageHeader*)page_buf;
    SlotEntry* currSlot = (SlotEntry*)(page_buf + sizeof(PageHeader));
    int compacted_slot_id = -1;

    for (uint16_t i = 0; i < hdr->slot_count; i++) {
        if (!currSlot[i].is_deleted) {
            continue;
        }
        if (currSlot[i].length >= wr_length) {
            *out_slot_id = i;
            return 0;
        }
        if (compacted_slot_id == -1 && currSlot[i].length == 0 && currSlot[i].offset == 0) {
            compacted_slot_id = i;
        }
    }

    if (compacted_slot_id != -1) {
        *out_slot_id = (uint16_t) compacted_slot_id;
        return 1;
    }

    return -ENOENT;
}

static size_t get_exact_free_space(const PageHeader* hdr, const SlotEntry* slots, size_t free_start) {
    size_t used_payload_bytes = 0;
    for (uint16_t i = 0; i < hdr->slot_count; i++) {
        if (!slots[i].is_deleted) {
            used_payload_bytes += slots[i].length;
        }
    }
    const size_t total_capacity = PAGE_SIZE - free_start;
    return (total_capacity >= used_payload_bytes) ? (total_capacity - used_payload_bytes) : 0;
}

int page_init(uint8_t *page_buf) {
    if (page_buf == NULL) {
        return -EINVAL;
    }

    memset(page_buf, 0, PAGE_SIZE);

    PageHeader *hdr = (PageHeader *)page_buf;
    hdr->free_space_ptr = PAGE_SIZE;
    hdr->slot_count = 0;
    return 0;
}

int page_free(uint8_t* page_buf){
    if (page_buf == NULL) return -EINVAL;
    free(page_buf);
    return 0;
}

static int do_write_record(uint8_t* page_buf, const uint8_t* wr_buf, uint16_t wr_length, uint16_t* out_slot_id){
    // Get page header, get slot entry
    // check if any slot entry reusable -> reuse it if available -> write payload at that offset -> change the length
    // create new slot entry then write it after the last slot entry -> increase slot count + 1
    // write payload data from the tail
    if (page_buf == NULL || wr_buf == NULL || out_slot_id == NULL){
        return -EINVAL;
    }

    if (wr_length == 0 || wr_length > MAX_PAYLOAD_SIZE) {
        return -EMSGSIZE;
    }

    PageHeader* hdr = (PageHeader*) page_buf;
    SlotEntry* slots;
    int getRs = get_page_slot(page_buf, &slots);
    if (getRs < 0) return getRs;

    size_t slot_array_bytes = (size_t)hdr->slot_count * sizeof(SlotEntry);
    size_t free_start = sizeof(PageHeader) + slot_array_bytes;


    if (free_start > hdr->free_space_ptr || hdr->free_space_ptr > PAGE_SIZE) {
        return -EIO;
    }

    int reusableResult = check_reusable_slot(page_buf, wr_length, out_slot_id);
    if (reusableResult == 0){
        if (slots[*out_slot_id].offset < hdr->free_space_ptr ||
            (size_t)slots[*out_slot_id].offset + wr_length > PAGE_SIZE) {
            return -EIO;
        }
        slots[*out_slot_id].is_deleted = 0;
        slots[*out_slot_id].length = wr_length;
        memcpy(page_buf + slots[*out_slot_id].offset, wr_buf, wr_length);
        return 0;
    }else if (reusableResult == 1){ // used for reusable slot after compact that length && offset == 0
        if (hdr->free_space_ptr >= wr_length + free_start){
            slots[*out_slot_id].is_deleted = 0;
            slots[*out_slot_id].length = wr_length;
            hdr->free_space_ptr -= wr_length;
            slots[*out_slot_id].offset = hdr->free_space_ptr;
            memcpy(page_buf + hdr->free_space_ptr, wr_buf, wr_length);
            return 0;
        }
        return -EAGAIN;

    }


    size_t contigous_free = hdr->free_space_ptr - free_start;
    size_t required_bytes = sizeof(SlotEntry) + wr_length;

    if (contigous_free < required_bytes){
        return -EAGAIN;
    }

    SlotEntry* newSlotEntry = (SlotEntry*) (page_buf + free_start);
    newSlotEntry->is_deleted = 0;
    newSlotEntry->length = wr_length;
    newSlotEntry->offset = hdr->free_space_ptr - wr_length;

    memcpy(page_buf + (hdr->free_space_ptr - wr_length), wr_buf, wr_length);

    *out_slot_id = hdr->slot_count;
    hdr->slot_count += 1;
    hdr->free_space_ptr -= wr_length;
    return 0;
}

int page_write_record(uint8_t* page_buf, uint8_t* wr_buf, uint16_t wr_length, uint16_t* out_slot_id){
    if (page_buf == NULL || wr_buf == NULL || out_slot_id == NULL) {
        return -EINVAL;
    }
    if (wr_length == 0 || wr_length > MAX_PAYLOAD_SIZE) {
        return -EMSGSIZE;
    }

    SlotEntry* slots = NULL;
    int getRs = get_page_slot(page_buf, &slots);
    if (getRs < 0) {
        return getRs;
    }

    PageHeader* hdr = (PageHeader*)page_buf;
    const size_t free_start = sizeof(PageHeader) + ((size_t)hdr->slot_count * sizeof(SlotEntry));

    if (free_start > hdr->free_space_ptr || hdr->free_space_ptr > PAGE_SIZE) {
        return -EIO;
    }

    int rc = do_write_record(page_buf, wr_buf, wr_length, out_slot_id); // try without compact
    if (rc != -EAGAIN) {
        return rc;
    }

    bool has_deleted_slot = false;
    for (uint16_t i = 0; i < hdr->slot_count; i++){
        if (slots[i].is_deleted){
            has_deleted_slot = true;
            break;
        }
    }
    size_t needed_bytes = wr_length + (has_deleted_slot ? 0 : sizeof(SlotEntry));
    if(get_exact_free_space(hdr, slots, free_start) < needed_bytes){
        return -ENOSPC;
    }
    int compactRS = page_compact(page_buf);
    if (compactRS < 0) return compactRS;

    // try with compact
    int writeRS = do_write_record(page_buf, wr_buf, wr_length, out_slot_id);
    if (writeRS < 0){
        if (writeRS == -EAGAIN) return -ENOSPC;
        return writeRS;
    }
    return 0;


}


int page_get_record(uint8_t* page_buf, uint16_t slot_id, uint8_t* record_buf, uint16_t record_buf_cap, uint16_t* out_length){
    if (page_buf == NULL || record_buf == NULL || out_length == NULL){
        return -EINVAL;
    }
    PageHeader* hdr = (PageHeader*) page_buf;
    SlotEntry* slots;
    int getRs = get_page_slot(page_buf, &slots);
    if (getRs < 0) return getRs;

    if (slot_id >= hdr->slot_count || slots[slot_id].is_deleted){
        return -ENOENT;
    }

    if (slots[slot_id].offset < hdr->free_space_ptr || (size_t)slots[slot_id].offset + (size_t)slots[slot_id].length > PAGE_SIZE) {
        return -EIO;
    }

    if (slots[slot_id].length > record_buf_cap){
        return -ENOBUFS;
    }

    memcpy(record_buf, page_buf + slots[slot_id].offset, slots[slot_id].length);
    *out_length = slots[slot_id].length;
    return 0;
}

int page_delete_record(uint8_t* page_buf, uint16_t slot_id){
    if (page_buf == NULL){
        return -EINVAL;
    }
    PageHeader* hdr = (PageHeader*) page_buf;
    SlotEntry* slots;
    int getRs = get_page_slot(page_buf, &slots);
    if (getRs < 0) return getRs;

    if (slot_id >= hdr->slot_count || slots[slot_id].is_deleted){
        return -ENOENT;
    }

    if (slots[slot_id].offset < hdr->free_space_ptr || (size_t)slots[slot_id].offset + (size_t)slots[slot_id].length > PAGE_SIZE) {
        return -EIO;
    }

    slots[slot_id].is_deleted = true;
    return 0;
}

int page_compact(uint8_t* page_buf){
    if (page_buf == NULL){
        return -EINVAL;
    }
    PageHeader* hdr = (PageHeader*) page_buf;
    SlotEntry* slots;
    int getRs = get_page_slot(page_buf, &slots);
    if (getRs < 0) return getRs;

    uint8_t scratch_pad[PAGE_SIZE];
    memset(scratch_pad, 0, PAGE_SIZE);

    // Write metadata to scratch pad
    size_t meta_size = sizeof(PageHeader) + sizeof(SlotEntry) * hdr->slot_count;
    if (meta_size > PAGE_SIZE) return -EIO;
    memcpy(scratch_pad, page_buf, meta_size);

    uint16_t write_ptr = PAGE_SIZE; // New free space ptr
    PageHeader* new_hdr = (PageHeader*) scratch_pad;
    SlotEntry* new_slots = (SlotEntry*) (scratch_pad + sizeof(PageHeader));
    for (uint16_t i = 0; i < hdr->slot_count; i++){
        if (new_slots[i].is_deleted){
            new_slots[i].offset = 0;
            new_slots[i].length = 0;
            continue;
        }

        if (write_ptr < meta_size + new_slots[i].length ||
            (size_t)new_slots[i].offset + new_slots[i].length > PAGE_SIZE) {
            return -EIO;
        }

        write_ptr -= new_slots[i].length;
        memcpy(scratch_pad + write_ptr, page_buf + new_slots[i].offset, new_slots[i].length);
        new_slots[i].offset = write_ptr;
    }
    new_hdr->free_space_ptr = write_ptr;
    memcpy(page_buf, scratch_pad, PAGE_SIZE);
    return 0;
}
