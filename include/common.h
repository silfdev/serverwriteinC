#include "storageEngine.h"
#ifndef COMMON_H
#define COMMON_H
#define PAGE_SIZE 4096
#define MAX_PAYLOAD_SIZE (PAGE_SIZE - sizeof(PageHeader) - sizeof(SlotEntry))
#endif
