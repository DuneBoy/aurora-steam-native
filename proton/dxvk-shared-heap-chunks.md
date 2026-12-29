# DXVK: smaller memory chunks on small shared heaps

Apply [dxvk-shared-heap-chunks.patch](dxvk-shared-heap-chunks.patch) to DXVK
`71ec7b5be6c517db39bcca4d38f38a63f6ddbc56` from GE-Proton11-9. It is
independent of the other DXVK patches here.

DXVK takes device memory in chunks of up to 256 MiB, as long as seven of them
fit into the heap. On an 8 GB Mac the heap is about 3.5 GB, so it does. The
unused parts of those chunks can't be swapped out and are missing for the game
and everything else.

On integrated graphics the patch halves the largest chunk size until 30 chunks
fit into the heap. That gives 64 MiB on an 8 GB Mac (3530 MiB heap) and keeps
256 MiB from a 7.5 GiB heap up, which includes 16 GB Macs (about 7.7 GiB).
Resources that would fill a third of a chunk already get an allocation of their
own, so more of them now do.

| Genshin Impact, 2560x1600, M2 8 GB, same scene | before | after |
|---|---|---|
| DXVK allocated | 1871 MB | 1657 MB |
| DXVK used | 1438 MB | 1436 MB |
| Average FPS (one run each) | 45.3 | 45.6 |
