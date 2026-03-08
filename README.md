# memalloc

Simple custom memory allocator implemented in C as a shared library (`libosmem.so`).

## Overview

This project implements:

- `os_malloc`
- `os_free`
- `os_calloc`
- `os_realloc`

Allocator behavior includes:

- 8-byte alignment for allocation sizes
- best-fit block selection for heap allocations
- block splitting when a free block is larger than requested
- block coalescing for adjacent free blocks
- `sbrk`-based heap management for smaller allocations
- `mmap` for large allocations (threshold: 128 KiB)

## Files

- `osmem.c` - allocator implementation
- `Makefile` - builds the shared library

## Build

From this directory:

```bash
make
```

Build output:

- `libosmem.so`

## Clean

```bash
make clean
```

## Notes

- `Makefile` expects utility headers/sources in `../utils` (for example `printf.c` and exported headers).
- This code is intended for operating systems coursework and low-level allocator experiments.
