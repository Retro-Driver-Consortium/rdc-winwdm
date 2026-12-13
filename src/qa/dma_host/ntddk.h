#ifndef WINWDM_QA_DMA_NTDDK_H
#define WINWDM_QA_DMA_NTDDK_H
#include <stddef.h>
#include <stdint.h>
#define NTAPI
typedef void VOID;
typedef void *PVOID;
typedef struct _ADAPTER_OBJECT *PADAPTER_OBJECT;
typedef unsigned char BOOLEAN;
typedef uint32_t ULONG;
typedef int32_t NTSTATUS;
typedef union {
    struct { ULONG LowPart; int32_t HighPart; };
    int64_t QuadPart;
} PHYSICAL_ADDRESS;
#define FALSE 0
#define STATUS_SUCCESS 0
#define STATUS_DEVICE_BUSY ((NTSTATUS)0x80000011u)
#define STATUS_INVALID_PARAMETER ((NTSTATUS)0xc000000du)
#define STATUS_CONFLICTING_ADDRESSES ((NTSTATUS)0xc0000018u)
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xc000009au)
#define STATUS_BUFFER_TOO_SMALL ((NTSTATUS)0xc0000023u)
#define NT_SUCCESS(s) ((NTSTATUS)(s) >= 0)
typedef uint64_t ULONGLONG;
typedef int64_t LONGLONG;
typedef ULONG *PULONG;
/* Record 0112: the scatter-gather page walk, with the DDK's MDL fields the
 * walk reads and the PFN array after the MDL. */
typedef struct _MDL {
    struct _MDL *Next;
    short Size, MdlFlags;
    PVOID MappedSystemVa, StartVa;
    ULONG ByteCount, ByteOffset;
} MDL, *PMDL;
#define MmGetMdlByteCount(m) ((m)->ByteCount)
#define MmGetMdlVirtualAddress(m) ((PVOID)((unsigned char *)(m)->StartVa + (m)->ByteOffset))
typedef struct { PHYSICAL_ADDRESS Address; ULONG Length; uintptr_t Reserved; } SCATTER_GATHER_ELEMENT;
typedef struct { ULONG NumberOfElements; uintptr_t Reserved; SCATTER_GATHER_ELEMENT Elements[1]; } SCATTER_GATHER_LIST, *PSCATTER_GATHER_LIST;
PVOID HalAllocateCommonBuffer(PADAPTER_OBJECT, ULONG, PHYSICAL_ADDRESS *, BOOLEAN);
VOID HalFreeCommonBuffer(PADAPTER_OBJECT, ULONG, PHYSICAL_ADDRESS, PVOID, BOOLEAN);
#endif
