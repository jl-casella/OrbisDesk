/* platform/ps4/pw_foreign_iosb.h with the checked write replaced by a model of one mapped page (07.95 run-0032). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stddef.h>
typedef int32_t LONG, NTSTATUS, BOOL;
typedef uint32_t ULONG;
typedef uintptr_t ULONG_PTR, client_ptr_t;
typedef size_t SIZE_T;
typedef struct { union { NTSTATUS Status; void *Pointer; }; ULONG_PTR Information; } IO_STATUS_BLOCK;
typedef struct { union { NTSTATUS Status; ULONG Pointer; }; ULONG Information; } IO_STATUS_BLOCK32;
#define wine_server_get_ptr(p) ((void *)(uintptr_t)(p))
#define InterlockedIncrement(p) (++*(p))
static unsigned char page[64] __attribute__((aligned(16)));
static int mapped = 1, order[4], writes;
static NTSTATUS virtual_uninterrupted_write_memory(void *addr, const void *data, SIZE_T size)
{
    unsigned char *at = addr;
    if (!mapped || at < page || at + size > page + sizeof(page)) return (NTSTATUS)0xc00000e8;
    memcpy(at, data, size);
    order[writes++ & 3] = (int)(at - page);
    return 0;
}
#include "../platform/ps4/pw_foreign_iosb.h"
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); return 1; } } while (0)
int main(void)
{
    memset(page, 0xaa, sizeof(page));
    pw_foreign_iosb((client_ptr_t)(page + 4), 1, (NTSTATUS)0xc000014b, 7);  /* a 32-bit block at a 4-byte boundary */
    CHECK(((IO_STATUS_BLOCK32 *)(page + 4))->Status == (NTSTATUS)0xc000014b);
    CHECK(((IO_STATUS_BLOCK32 *)(page + 4))->Information == 7);
    for (unsigned i = 0; i < sizeof(page); ++i) if (i < 4 || i >= 12) CHECK(page[i] == 0xaa);
    CHECK(writes == 2 && order[0] == 8 && order[1] == 4);  /* Status last */
    memset(page, 0xaa, sizeof(page)); writes = 0;
    pw_foreign_iosb((client_ptr_t)(page + 16), 0, 0, 0x123456789aull);
    CHECK(((IO_STATUS_BLOCK *)(page + 16))->Status == 0 && ((IO_STATUS_BLOCK *)(page + 16))->Information == 0x123456789aull);
    CHECK(page[15] == 0xaa && page[32] == 0xaa && order[0] == 24 && order[1] == 16);
    mapped = 0; writes = 0;
    pw_foreign_iosb((client_ptr_t)(page + 4), 1, (NTSTATUS)0xc000014b, 0);
    pw_foreign_iosb(0x11089ad4, 1, (NTSTATUS)0xc000014b, 0);
    pw_foreign_iosb(0, 1, 0, 0);
    CHECK(!writes);
    puts("PASS: owner's layout, Status last, nothing outside the block, dropped when the memory is gone");
    return 0;
}
