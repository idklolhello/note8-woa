// SPDX-License-Identifier: GPL-2.0
/*
 * Data cache maintenance by virtual address for ARM64 Clang builds
 * (replacing cache.asm's armasm64 MwDcClean / MwDcCleanInvalidate).
 */
#include <ntddk.h>

void MwDcClean(PVOID Va, SIZE_T Length)
{
    ULONG64 ctr;
    SIZE_T line;
    ULONG_PTR cur, end;

    if (Va == NULL || Length == 0)
        return;
    __asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
    line = (SIZE_T)4 << ((ctr >> 16) & 0xF);
    cur = (ULONG_PTR)Va & ~(line - 1);
    end = (ULONG_PTR)Va + Length;
    for (; cur < end; cur += line)
        __asm__ volatile("dc cvac, %0" :: "r"(cur) : "memory");
    __asm__ volatile("dsb sy" ::: "memory");
}

void MwDcCleanInvalidate(PVOID Va, SIZE_T Length)
{
    ULONG64 ctr;
    SIZE_T line;
    ULONG_PTR cur, end;

    if (Va == NULL || Length == 0)
        return;
    __asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
    line = (SIZE_T)4 << ((ctr >> 16) & 0xF);
    cur = (ULONG_PTR)Va & ~(line - 1);
    end = (ULONG_PTR)Va + Length;
    for (; cur < end; cur += line)
        __asm__ volatile("dc civac, %0" :: "r"(cur) : "memory");
    __asm__ volatile("dsb sy" ::: "memory");
}
