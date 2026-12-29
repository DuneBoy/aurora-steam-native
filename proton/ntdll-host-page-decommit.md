# ntdll: decommitted memory on 16K pages

[`wine-ntdll-host-page-decommit.patch`](ge-proton11-9/wine-ntdll-host-page-decommit.patch)
changes `dlls/ntdll/unix/virtual.c`. Apply it after
`wine-ntdll-virtual-free-prezap.patch`.

## Problem

Windows programs work with 4K pages. When Proton itself runs with 16K pages
(started without `userpages 4k`):

- Memory that was decommitted in pieces smaller than 16K kept its contents and
  still had them after it was committed again. Windows guarantees zeroes, and
  allocators such as Chromium's PartitionAlloc skip their own clearing because
  of that.
- `VirtualAlloc(MEM_RESET)` on a 4K page could wipe up to 12K of live data
  behind it.

Genshin Impact crashed in `telemetry.dll` or hung while loading in 15 of 54
starts because of this
([fedora-aurora#1259](https://github.com/aurora-silicon/fedora-aurora/issues/1259)).

## Fix

Clear the 4K pages that can't be unmapped, unmap the host page once nothing in
it is committed, and only discard host pages that lie completely inside a
`MEM_RESET` range. Nothing changes with 4K host pages.

If no page of the host page is writable, the bytes are cleared through
`/proc/self/mem`, so the protections of the other pages never change. This needs
a kernel that lets a process write to its own read-only private memory that way,
which is the default (`proc_mem.force_override=always`). If the write fails, the
decommit fails too.

## Test

[`tests/wine-host-page-decommit.c`](../tests/wine-host-page-decommit.c) is a
small x86-64 program. It also covers read-only, no-access, guard and
executable neighbours, code that runs in the same host page meanwhile, and write
watches.
It exits with 0 if everything is right:

```sh
x86_64-w64-mingw32-clang -O1 -fno-builtin -o check.exe tests/wine-host-page-decommit.c
```

| M2, 16K pages | before | after |
|---|---|---|
| decommit, commit: pages with old data | 96 | 0 |
| `MEM_RESET`: other pages changed | 15 | 0 |
| page by page, whole view: pages with old data | 13 | 0 |
| read-only, no-access, executable neighbours: problems | 4 | 0 |
| next to running code, write watch: problems | hangs before this | 0 |
