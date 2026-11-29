#include "wdm_irp.h"

/* Reinitialize all stack locations and transient IRP fields, preserving the
 * original allocator's flags so its owner can release the packet normally. */
VOID NTAPI IoReuseIrp(PIRP irp, NTSTATUS status)
{
    UCHAR allocationFlags = irp->AllocationFlags;
    IoInitializeIrp(irp, irp->Size, irp->StackCount);
    irp->AllocationFlags = allocationFlags;
    irp->IoStatus.Status = status;
}

/* IoInitializeIrp for a hosted driver on NT 3.1 to 3.51. Those kernels'
 * IoAllocateIrp takes most packets from the I/O manager's own IRP lists and
 * marks them with a 1 in the byte the NT 4.0 DDK calls AllocationFlags;
 * their IoFreeIrp gives a packet back to the lists when that byte is set and
 * to ExFreePool when it is clear (NTOSKRNL.EXE of NT 3.1, 3.5 and 3.51, read
 * from their code). Their IoInitializeIrp clears the whole packet, so a
 * driver written for Windows XP that reinitializes its allocated IRP with it
 * (XP's usbvideo.sys does) has ExFreePool handed a list entry that is no
 * pool block. A packet that already reads as an IRP of this size and stack
 * count is one IoAllocateIrp or an earlier initialization made; its byte is
 * kept. Any other memory is initialized as the kernel does. */
VOID NTAPI WkIoInitializeAllocatedIrp(PIRP irp, USHORT size, CCHAR count)
{
    BOOLEAN allocated = size >= sizeof(IRP) && irp->Type == IO_TYPE_IRP && irp->Size == size &&
                        irp->StackCount == count;
    UCHAR allocationFlags = irp->AllocationFlags;
    IoInitializeIrp(irp, size, count);
    if (allocated) irp->AllocationFlags = allocationFlags;
}
