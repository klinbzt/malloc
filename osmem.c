// SPDX-License-Identifier: BSD-3-Clause

#include "osmem.h"
#include <block_meta.h>
#include <unistd.h>
#include <sys/mman.h>

#define UINT_MAX 4294967295U
#define MMAP_THRESHOLD (128 * 1024)
#define ALIGNMENT 8
#define ALIGN(size) (((size) + (ALIGNMENT - 1)) & ~(ALIGNMENT - 1))
#define MAP_ANONYMOUS 0x20
#define PAGE_SIZE 4096
#define START NULL

static struct block_meta *heap_start = START;

int coalesce_memory(void)
{
	if (heap_start == NULL)
		return -1;

	struct block_meta *current = heap_start;
	int done_coalesce = -1, stay_on_block = 0;

	while (current != NULL) {
		if (current == current->next) {
			current->next = NULL;
			break;
		}

		if (current->next != NULL) {
			if (current->status == STATUS_FREE && (current->next)->status == STATUS_FREE && current->size < MMAP_THRESHOLD) {
				current->size += sizeof(struct block_meta) + (current->next)->size;

				if (current->next->next != NULL)
					(current->next->next)->prev = current;

				current->next = current->next->next;

				done_coalesce = 0;
				stay_on_block = 1;
			}
		}

		if (!stay_on_block)
			current = current->next;

		stay_on_block = 0;
	}

	return done_coalesce;
}

struct block_meta *find_best_fit(size_t size)
{
	struct block_meta *best_fit = NULL;
	size_t best_size = UINT_MAX;
	struct block_meta *current = heap_start;

	while (current != NULL) {
		if (current->status == STATUS_FREE && current->size >= size) {
			if (current->size < best_size) {
				best_fit = current;
				best_size = current->size;
			}
		}
		current = current->next;
	}

	return best_fit;
}

void *add_brk_block(size_t size)
{
	struct block_meta *new_block = sbrk(sizeof(struct block_meta) + size);

	if (new_block == (void *)-1)
		return NULL;

	new_block->size = size;
	new_block->status = STATUS_ALLOC;
	new_block->prev = NULL;
	new_block->next = NULL;

	struct block_meta *find_last = heap_start;

	while (find_last->next != NULL)
		find_last = find_last->next;

	find_last->next = new_block;
	new_block->prev = find_last;

	return (char *)new_block + sizeof(struct block_meta);
}

void *add_mmap_block(size_t size)
{
	struct block_meta *new_block = mmap(NULL, sizeof(struct block_meta) + size,
									PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (new_block == MAP_FAILED)
		return NULL;

	new_block->size = size;
	new_block->status = STATUS_MAPPED;
	new_block->prev = NULL;
	new_block->next = NULL;

	return (char *)new_block + sizeof(struct block_meta);
}

void *os_malloc(size_t size)
{
	if (size == 0)
		return NULL;

	size = ALIGN(size);

	if (heap_start == NULL) {
		if (size + sizeof(struct block_meta) < MMAP_THRESHOLD) {
			heap_start = sbrk(MMAP_THRESHOLD);

			if (heap_start == (void *)-1)
				return NULL;

			heap_start->size = MMAP_THRESHOLD - sizeof(struct block_meta);
			heap_start->prev = NULL;
			heap_start->next = NULL;
			heap_start->status = STATUS_FREE;
		} else {
			return add_mmap_block(size);
		}
	}

	coalesce_memory();

	struct block_meta *block = find_best_fit(size);

	if (block == NULL) {
		struct block_meta *last_block = heap_start;

		while (last_block->next != NULL)
			last_block = last_block->next;

		if (last_block->status == STATUS_MAPPED) {
			while (last_block->prev != NULL && last_block->status != STATUS_FREE)
				last_block = last_block->prev;
		}

		if (last_block->status == STATUS_FREE) {
			void *expand = sbrk(size - last_block->size);

			if (expand == (void *)-1)
				return NULL;

			last_block->size += size - last_block->size;
			last_block->status = STATUS_ALLOC;

			return (char *)last_block + sizeof(struct block_meta);
		}

		if (size < MMAP_THRESHOLD)
			return add_brk_block(size);
		else
			return add_mmap_block(size);

	} else {
		if (block->size - size < sizeof(struct block_meta) + 1) {
			block->status = STATUS_ALLOC;

			return (char *)block + sizeof(struct block_meta);
		}

		struct block_meta *new_block = (struct block_meta *)((char *)block + sizeof(struct block_meta) + size);

		new_block->size = block->size - (sizeof(struct block_meta) + size);
		new_block->prev = block;
		new_block->next = NULL;
		new_block->status = STATUS_FREE;

		if (block->next != NULL) {
			(block->next)->prev = new_block;
			new_block->next = block->next;
		}

		block->next = new_block;
		block->status = STATUS_ALLOC;
		block->size = size;

		return (char *)block + sizeof(struct block_meta);
	}

	return NULL;
}

void os_free(void *ptr)
{
	if (ptr == NULL)
		return;

	struct block_meta *block = (struct block_meta *)((char *)ptr - sizeof(struct block_meta));

	if (block->status == STATUS_ALLOC)
		block->status = STATUS_FREE;

	if (block->status == STATUS_MAPPED)
		munmap(block, sizeof(struct block_meta) + block->size);

	coalesce_memory();
}

void *os_calloc(size_t nmemb, size_t size)
{
	if (size == 0 || nmemb == 0)
		return NULL;

	size = ALIGN(nmemb * size);

	if (heap_start == NULL) {
		if (size + sizeof(struct block_meta) < PAGE_SIZE) {
			heap_start = sbrk(MMAP_THRESHOLD);

			if (heap_start == (void *)-1)
				return NULL;

			heap_start->size = MMAP_THRESHOLD - sizeof(struct block_meta);
			heap_start->prev = NULL;
			heap_start->next = NULL;
			heap_start->status = STATUS_FREE;

			for (size_t i = 0; i < heap_start->size; i++)
				*((char *)heap_start + sizeof(struct block_meta) + i) = 0;

			return (char *)heap_start + sizeof(struct block_meta);
		} else {
			return add_mmap_block(size);
		}
	}

	if (size + sizeof(struct block_meta) >= PAGE_SIZE)
		return add_mmap_block(size);

	coalesce_memory();

	struct block_meta *block = find_best_fit(size);

	if (block == NULL) {
		struct block_meta *last_block = heap_start;

		while (last_block->next != NULL)
			last_block = last_block->next;

		if (last_block->status == STATUS_FREE) {
			void *expand = sbrk(size - last_block->size);

			if (expand == (void *)-1)
				return NULL;

			last_block->size += size - last_block->size;
			last_block->status = STATUS_ALLOC;

			for (size_t i = 0; i < last_block->size; i++)
				*((char *)last_block + sizeof(struct block_meta) + i) = 0;

			return (char *)last_block + sizeof(struct block_meta);
		}

		if (size + sizeof(struct block_meta) < PAGE_SIZE) {
			struct block_meta *new_block = add_brk_block(size);

			for (size_t i = 0; i < new_block->size; i++)
				*((char *)new_block + i) = 0;

			return new_block;

		} else {
			struct block_meta *new_block = add_mmap_block(size);

			for (size_t i = 0; i < new_block->size; i++)
				*((char *)new_block + i) = 0;

			return new_block;
		}

	} else {
		if (block->size - size < sizeof(struct block_meta) + 1) {
			block->status = STATUS_ALLOC;

			for (size_t i = 0; i < block->size; i++)
				*((char *)block + sizeof(struct block_meta) + i) = 0;

			return (char *)block + sizeof(struct block_meta);
		}

		struct block_meta *new_block = (struct block_meta *)((char *)block + sizeof(struct block_meta) + size);

		new_block->size = block->size - (sizeof(struct block_meta) + size);
		new_block->prev = block;
		new_block->next = NULL;
		new_block->status = STATUS_FREE;

		if (block->next != NULL) {
			(block->next)->prev = new_block;
			new_block->next = block->next;
		}

		block->next = new_block;
		block->status = STATUS_ALLOC;
		block->size = size;

		for (size_t i = 0; i < block->size; i++)
			*((char *)block + sizeof(struct block_meta) + i) = 0;

		return (char *)block + sizeof(struct block_meta);
	}

	return NULL;
}

void *os_realloc(void *ptr, size_t size)
{
	if (ptr == NULL)
		return os_malloc(size);

	if (size == 0) {
		os_free(ptr);
		return NULL;
	}

	size = ALIGN(size);
	struct block_meta *block = (struct block_meta *)((char *)ptr - sizeof(struct block_meta));

	if (block->status == STATUS_FREE)
		return NULL;

	struct block_meta *last_block = heap_start;

	if (heap_start != NULL) {
		while (last_block->next != NULL)
			last_block = last_block->next;
	}

	if (block->status == STATUS_ALLOC) {
		if (size >= MMAP_THRESHOLD) {
			struct block_meta *new_block = (struct block_meta *)add_mmap_block(size);

			if (new_block == NULL)
				return NULL;

			for (size_t i = 0; i < block->size; i++)
				*((char *)new_block + i) = *((char *)ptr + i);

			os_free(ptr);
			return new_block;
		}

		if (size > block->size && last_block == block) {
			void *expand = sbrk(size - last_block->size);

			if (expand == (void *)-1)
				return NULL;

			block->size += (size - block->size);

			return (char *)block + sizeof(struct block_meta);
		}

		struct block_meta *current = block;

		while (current->next != NULL && block->size < size && block->size < MMAP_THRESHOLD) {
			if (current == current->next) {
				current->next = NULL;
				break;
			}

			if (current->next->status == STATUS_FREE) {
				block->size += sizeof(struct block_meta) + current->next->size;
				if (current->next->next != NULL)
					current->next->next->prev = block;

				current->next = current->next->next;
			} else {
				break;
			}
		}

		if (block->size >= size) {
			if (block->size - size >= sizeof(struct block_meta) + 1) {
				struct block_meta *new_block = (struct block_meta *)((char *)block + sizeof(struct block_meta) + size);

				new_block->size = block->size - (sizeof(struct block_meta) + size);
				new_block->prev = block;
				new_block->next = NULL;
				new_block->status = STATUS_FREE;

				if (block->next != NULL) {
					(block->next)->prev = new_block;
					new_block->next = block->next;
				}

				block->next = new_block;
				block->status = STATUS_ALLOC;
				block->size = size;
			}

			return (char *)block + sizeof(struct block_meta);
		}
	}

	struct block_meta *new_block = os_malloc(size);

	if (new_block == NULL)
		return NULL;

	size_t min_size = size > block->size ? block->size : size;

	for (size_t i = 0; i < min_size; i++)
		*((char *)new_block + i) = *((char *)ptr + i);

	os_free(ptr);

	return new_block;
}
