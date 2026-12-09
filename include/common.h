#include "storageEngine.h"
#include <stdint.h>
#ifndef COMMON_H
#define COMMON_H
#define PAGE_SIZE 4096
#define MAX_PAYLOAD_SIZE (PAGE_SIZE - sizeof(PageHeader) - sizeof(SlotEntry))
#define INVALID_PAGE_ID UINT64_MAX
#define OVERFLOW_ID UINT64_MAX
#endif
