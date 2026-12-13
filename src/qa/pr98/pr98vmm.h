/* VMM and VXDLDR services called from the WDM probes as a VxD calls them
 * (int 20h with the service's dword after it). Test code only.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_PR98VMM_H
#define WINWDM_PR98VMM_H

/* VMM and VXDLDR services, called as a VxD calls them (int 20h). */
static __declspec(naked) PR98_STATE *__cdecl findVxd(void)
{
    __asm {
        push edi
        push esi
        sub esp, 8
        mov dword ptr [esp], 38395250h ; "PR98" in memory order
        mov dword ptr [esp + 4], 20202020h
        mov edi, esp
        xor eax, eax
        int 20h
        _emit 0x46
        _emit 0x01
        _emit 0x01
        _emit 0x00                      ; Get_DDB (VMM.H service 146h)
        xor eax, eax
        test ecx, ecx
        jz done
        cmp dword ptr [ecx + 50h], 38395250h
        jne done
        mov eax, [ecx + 54h]
    done:
        add esp, 8
        pop esi
        pop edi
        ret
    }
}

static __declspec(naked) ULONG __cdecl moduleHandle(const char *name)
{
    __asm {
        push dword ptr [esp + 4]
        int 20h
        _emit 0x08
        _emit 0x00
        _emit 0x27
        _emit 0x00                      ; _PELDR_GetModuleHandle (VXDLDR.H)
        add esp, 4
        ret
    }
}

static __declspec(naked) void *__cdecl procAddress(ULONG module, const char *name)
{
    __asm {
        push 0
        push dword ptr [esp + 12]
        push dword ptr [esp + 12]
        int 20h
        _emit 0x0b
        _emit 0x00
        _emit 0x27
        _emit 0x00                      ; _PELDR_GetProcAddress
        add esp, 12
        ret
    }
}

static __declspec(naked) long __cdecl loadModule(ULONG *module, const char *file)
{
    __asm {
        push 0
        push dword ptr [esp + 12]
        push dword ptr [esp + 12]
        int 20h
        _emit 0x07
        _emit 0x00
        _emit 0x27
        _emit 0x00                      ; _PELDR_LoadModule
        add esp, 12
        ret
    }
}

static __declspec(naked) long __cdecl freeModule(ULONG module)
{
    __asm {
        push 0
        push dword ptr [esp + 8]
        int 20h
        _emit 0x0e
        _emit 0x00
        _emit 0x27
        _emit 0x00                      ; _PELDR_FreeModule
        add esp, 8
        ret
    }
}

#endif
