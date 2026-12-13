/*
 * Copyright (c) 2026 Vladislav Levitskii
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * - Redistributions of source code must retain the above copyright
 *   notice, this list of conditions and the following disclaimer.
 * - Redistributions in binary form must reproduce the above copyright
 *   notice, this list of conditions and the following disclaimer in the
 *   documentation and/or other materials provided with the distribution.
 * - The name of the author may not be used to endorse or promote products
 *   derived from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR
 * IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
 * OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
 * IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT,
 * INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
 * NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/** @addtogroup kernel_genarch
 * @{
 */
/**
 * @file
 * @brief Parsing Flattened Device Tree
 */

#include <str.h>
#include <genarch/fdt/fdt.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <align.h>
#include <mm/km.h>

typedef enum {
    FDT_BEGIN_NODE = 0x00000001,
    FDT_END_NODE = 0x00000002,
    FDT_PROP = 0x00000003,
    FDT_NOP = 0x00000004,
    FDT_END = 0x00000009
} TOKEN_TYPE;

#define FDT_HEADER_MAGIC (0xd00dfeed)

#define MAX_DEPTH (32)
#define TOKEN_SIZE (sizeof(uint32_t))

#define DEFAULT_ADDRESS_CELLS (2)
#define DEFAULT_SIZE_CELLS (1)

// this pointer is set twice,
// first in main after reading the bootinfo,
// second in mapping to virtual address
fdt_header_t* fdt_pointer = NULL;

static bool fdt_initialized = false;

/**
 * @brief Prints misaligned string byte by byte
 * 
 * Copies string to buffer with size: BUFFER_STRING_SIZE.
 * If the string is longer, str_cpy truncates it and terminates with \0
 * 
 * @param string String to print
 */
static void print_misaligned_string(const char* string) {
    char safe_name[BUFFER_STRING_SIZE];
    str_cpy(safe_name, BUFFER_STRING_SIZE, string);
    printf("%s", safe_name);
}

static inline bool is_printable_ascii(char c) {
	if (c < 0x20 || c > 0x7E) {
		return false;
	}

	return true;
}

/**
 * @brief Checks if the given data is a printable ASCII string.
 *
 * In case len == 0, the string is not valid.
 *
 * Allow \0 so we can print <string list> too
 *
 * @param string String to check.
 * @param len Length of the potential string in bytes.
 * @return true If the string has the length of 'len', every byte from index 0 
 * to len - 2 is a valid printable ASCII character (from 0x20 to 0x7E and 0x00), 
 * and the byte at index len - 1 is '\0'.
 * @return false Otherwise.
 */
static bool is_printable_ascii_string_list(const char* string, size_t len) {
	if (len == 0) {
		return false;
	}

	for (size_t i = 0; i < len - 1; ++i) {
        const char c = string[i];
		if (!is_printable_ascii(c) && c != '\0') {
			return false;
		}
	}

	if (string[len - 1] != '\0') {
		return false;
	}

	return true;
}

/**
 * @brief Prints value of the property
 *
 * Heuristically guesses whether the value is a flag, string (string list) or just raw data.
 * 
 * @param data Pointer to the data of the property
 * @param len Length of the property value
 */
static void print_property_value(const uint8_t* data, size_t len) {
    // flag
    if (len == 0) {
        printf("= (flag);\n");
        return;
    }
    
    // string or string list
    if (is_printable_ascii_string_list((char*)data, len)) {
        printf("= \"");
        
        // here we can't use print_misaligned_string because we need to transform '\0' to ','
        for (size_t i = 0; i < len - 1; ++i) {
            char c = data[i];
            
            if (c == '\0') {
                printf("\", \"");
            } else {
                printf("%c", c);
            }
        }
        
        printf("\";\n");
        return;
    }

    // raw data
    printf("= RAW DATA: ");
    for (size_t i = 0; i < len; ++i) {
        printf("%02X ", data[i]);
    }
    printf(";\n");

    return;
}

/**
 * @brief Creates printable string and copies it to the buffer.
 * 
 * @param path Array of the folders
 * @param depth Depth of the folders
 * @param out_buffer Buffer to copy into
 * @param buffer_size Buffer size
 * @return errno_t 
 * EOK if copying was successful, 
 * EOVERFLOW if copying was successful but buffer was too small to copy everything (still printable string)
 * EINVAL if the function was called with invalid parameters (practically unreachable)
 */
static errno_t copy_path(const char** path, int depth, char* out_buffer, int buffer_size) {
	// check if we have place for '/\0'
	if (!out_buffer || !path || buffer_size < 2) {
		return EINVAL;
	}

	// for checking if we copied everything we could
	int totalsize = 0;

	int buffer_size_local = buffer_size;

	// root directory
	*out_buffer++ = '/';
	totalsize++;
	buffer_size_local--;

	for (int node_idx = 0; node_idx <= depth; ++node_idx) {
		const char* current_folder = path[node_idx];

		totalsize += str_size(current_folder);

		str_cpy(out_buffer, buffer_size_local, current_folder);
		
		size_t copied_len = str_size(out_buffer);
		// we don't add '\0' as a byte because we will overwrite it with '/'
		out_buffer += copied_len;
		buffer_size_local -= copied_len;

		// if it is not last folder and it is not first one (because it always has '')
		if (node_idx < depth && current_folder[0] != '\0') {
			totalsize++;
			if (buffer_size_local - 1 > 0) {
				*out_buffer++ = '/';
				buffer_size_local--;
			}
		}
	}

	*(out_buffer) = '\0';
	totalsize++;

	if (totalsize > buffer_size) {
		return EOVERFLOW;
	}

	return EOK;
}

static uintptr_t skip_property(uintptr_t current_address) {
	current_address += TOKEN_SIZE;
	fdt_prop_t* current_property = (fdt_prop_t*)current_address;
	uint32_t len = BE2HOST(current_property->len);
	
	current_address += sizeof(fdt_prop_t);
	current_address += len;
	current_address = ALIGN_UP(current_address, TOKEN_SIZE);
	return current_address;
}

static uintptr_t skip_node_name(uintptr_t current_address) {
	current_address += TOKEN_SIZE;
	const char* raw_unit_name = (char*)current_address;
	current_address += str_size(raw_unit_name) + 1;
	current_address = ALIGN_UP(current_address, TOKEN_SIZE);
	return current_address;
}

fdt_node_t fdt_get_parent(fdt_node_t node) {
	if (!fdt_pointer || !fdt_initialized || !node.addr) {
		return (fdt_node_t){0};
	}

	fdt_node_t current_path[MAX_DEPTH];

	uintptr_t current_address = (uintptr_t)fdt_pointer + BE2HOST(fdt_pointer->off_dt_struct);
	uintptr_t end_structure_ptr = current_address + BE2HOST(fdt_pointer->size_dt_struct);

	int depth = 0;

	while (true) {
		if (current_address + TOKEN_SIZE > end_structure_ptr) {
			return (fdt_node_t){0};
		}

		TOKEN_TYPE token = BE2HOST(*(uint32_t*)current_address);
		switch (token) {
			case FDT_BEGIN_NODE:
                {
					if (depth >= MAX_DEPTH) {
                        return (fdt_node_t){0};
                    }
					fdt_node_t current_node = {current_address + TOKEN_SIZE};

					if (current_node.addr == node.addr) {
						if (depth == 0) {
							return node;
						}
						return current_path[depth - 1];
					}

					current_path[depth] = current_node;

					current_address = skip_node_name(current_address);
					depth++;
					break;
				}
			case FDT_END_NODE:
				{
					if (depth <= 0) {
						return (fdt_node_t){0};
					}

					current_address += TOKEN_SIZE;
					depth--;
					current_path[depth] = (fdt_node_t){0};
					break;
				}
			case FDT_PROP:
				{
					current_address = skip_property(current_address);
				}
				break;
			case FDT_NOP:
				{
					current_address += TOKEN_SIZE;
                    continue;
				}
			case FDT_END: 
            default:
				{
					return (fdt_node_t){0};
				}
		}

	}

	return (fdt_node_t){0};
}

const char* fdt_get_name_prop(const fdt_prop_t* property) {
	if (!fdt_pointer || !property || !fdt_initialized) {
		return NULL;
	}

	uintptr_t strings_addr = (uintptr_t)fdt_pointer + BE2HOST(fdt_pointer->off_dt_strings);
	uint32_t name_offset = BE2HOST(property->nameoff);

	if (name_offset >= BE2HOST(fdt_pointer->size_dt_strings)) {
		return NULL;
	}

	return (const char*)(strings_addr + name_offset);
}

errno_t fdt_init(void) {
	if (fdt_initialized) {
		return EOK;
	}

	if (!fdt_pointer) {
		return EINVAL;
	}
	
	const unsigned int fdt_flags = PAGE_READ | PAGE_KERNEL;

    // the first mapping
	fdt_header_t* fdt_header_pointer = (fdt_header_t*)km_map((uintptr_t)fdt_pointer, sizeof(fdt_header_t), KM_NATURAL_ALIGNMENT, fdt_flags);
	const uint32_t magic = BE2HOST(fdt_header_pointer->magic);

	if (magic != FDT_HEADER_MAGIC) {
		return EINVAL;
	}

	const uint32_t fdt_size = BE2HOST(fdt_header_pointer->totalsize);

    // here is the second mapping
	fdt_pointer = (fdt_header_t*)km_map((uintptr_t)fdt_pointer, fdt_size, KM_NATURAL_ALIGNMENT, fdt_flags);

	fdt_initialized = true;
	return EOK;
}

errno_t fdt_dump(void) {
	if (!fdt_pointer) {
		printf("FDT pointer is not initialized!\n");
		return EINVAL;
	}

	if (!fdt_initialized) {
		printf("FDT pointer is not mapped. Use fdt_init().\n");
		return EINVAL;
	}

	printf("Starting dumping...\n");

	const char* path[MAX_DEPTH];

	uintptr_t current_address = (uintptr_t)fdt_pointer + BE2HOST(fdt_pointer->off_dt_struct);
	uintptr_t end_structure_ptr = current_address + BE2HOST(fdt_pointer->size_dt_struct);

	int depth = 0;

	while (true) {
		if (current_address + TOKEN_SIZE > end_structure_ptr) {
			printf("Parsing loop jumped outside DT structure!\n");
			return EINVAL;
		}
		TOKEN_TYPE token = BE2HOST(*(uint32_t*)current_address);
		switch (token) {
			case FDT_BEGIN_NODE:
                {
					if (depth >= MAX_DEPTH) {
                        printf("FDT too deep!\n");
                        return EINVAL;
                    }

					const char* raw_unit_name = (char*)(current_address + TOKEN_SIZE);
					path[depth] = raw_unit_name;
					
					for (int i = 0; i < depth; ++i) { printf("\t"); }
					char path_name[BUFFER_STRING_SIZE];
					errno_t err = copy_path(path, depth, path_name, BUFFER_STRING_SIZE);
					if (err == EINVAL) {
						// should be unreachable
						printf("Some problems with parameters while copying the path!\n");
						return EINVAL;
					}
					
					printf("%s {\n", path_name);
					
					current_address = skip_node_name(current_address);

					depth++;

					break;
				}
			case FDT_END_NODE:
				{
					if (depth <= 0) {
						return EINVAL;
					}

					current_address += TOKEN_SIZE;
					depth--;
					path[depth] = NULL;
					for (int i = 0; i < depth; ++i) { printf("\t"); }
					printf("};\n");
					break;
				}
			case FDT_PROP:
				{	
					fdt_prop_t* current_property = (fdt_prop_t*)(current_address + TOKEN_SIZE);

					const char* string_name = fdt_get_name_prop(current_property);

					if (!string_name) {
						printf("Invalid property name!\n");
						return EINVAL;
					}

					for (int j = 0; j < depth; ++j) printf("\t");
                    print_misaligned_string(string_name);
					printf(":\n");

					uint32_t len = BE2HOST(current_property->len);

                    for (int j = 0; j < depth + 1; ++j) printf("\t");
                    print_property_value(current_property->data, len);
					
					current_address = skip_property(current_address);
				}
				break;
			case FDT_NOP:
				{
					current_address += TOKEN_SIZE;
                    continue;
				}
			case FDT_END: 
                {
					printf("Found FDT_END. End of tree.\n");
                	return EOK; 
				}
            default:
				{
					printf("Unknown token: %x\n", token);
					return EINVAL;
				}
		}

	}

	printf("FDT_END wasn't found.");
	return EINVAL;
}

errno_t fdt_find_node(const char* path, fdt_node_t* out_node) {
	if (!path || !out_node || !fdt_pointer || !fdt_initialized) {
		return EINVAL;
	}

	if (str_size(path) >= BUFFER_STRING_SIZE) {
		return EOVERFLOW;
	}

	const char* current_path[MAX_DEPTH];
	char current_path_buffer[BUFFER_STRING_SIZE];

	uintptr_t current_address = (uintptr_t)fdt_pointer + BE2HOST(fdt_pointer->off_dt_struct);
	uintptr_t end_structure_ptr = current_address + BE2HOST(fdt_pointer->size_dt_struct);

	int depth = 0;

	while (true) {
		if (current_address + TOKEN_SIZE > end_structure_ptr) {
			return EINVAL;
		}

		TOKEN_TYPE token = BE2HOST(*(uint32_t*)current_address);
		switch (token) {
			case FDT_BEGIN_NODE:
                {
					if (depth >= MAX_DEPTH) {
                        return EINVAL;
                    }

					const char* raw_unit_name = (char*)(current_address + TOKEN_SIZE);
					current_path[depth] = raw_unit_name;

					errno_t err = copy_path(current_path, depth, current_path_buffer, BUFFER_STRING_SIZE);

					if (err == EOK) {
						if (!str_cmp(path, current_path_buffer)) {
							*out_node = (fdt_node_t){current_address + TOKEN_SIZE};
							return EOK;
						}
					} else if (err != EOVERFLOW) {
						// the idea behind that is we might encounter
						// a long path that we are not trying to find
						// so we don't want to return early
						return err;
					}

					current_address = skip_node_name(current_address);

					depth++;

					break;
				}
			case FDT_END_NODE:
				{
					if (depth <= 0) {
						return EINVAL;
					}

					current_address += TOKEN_SIZE;
					depth--;
					current_path[depth] = NULL;
					break;
				}
			case FDT_PROP:
				{
					current_address = skip_property(current_address);
				}
				break;
			case FDT_NOP:
				{
					current_address += TOKEN_SIZE;
                    continue;
				}
			case FDT_END: 
                {
                	return ENOENT; 
				}
            default:
				{
					// should be unreachable if device tree is valid
					return EINVAL;
				}
		}

	}

	// should be unreachable if device tree is valid
	return EINVAL;
}

const fdt_prop_t* fdt_get_prop(fdt_node_t node, const char* prop_name) {
	if (!node.addr || !prop_name || !fdt_pointer || !fdt_initialized) {
		return NULL;
	}

	if (BE2HOST(*(uint32_t*)(node.addr - TOKEN_SIZE)) != FDT_BEGIN_NODE) {
		printf("1\n");
		return NULL;
	}

	node.addr += str_size((char*)(node.addr)) + 1;
	node.addr = ALIGN_UP(node.addr, TOKEN_SIZE);

	uintptr_t end_structure_ptr = (uintptr_t)fdt_pointer + BE2HOST(fdt_pointer->off_dt_struct) + BE2HOST(fdt_pointer->size_dt_struct);
	
	while (true) {
		if (node.addr + TOKEN_SIZE > end_structure_ptr) {
			printf("2\n");

			return NULL;
		}

		TOKEN_TYPE token = BE2HOST(*(uint32_t*)node.addr);
		switch (token) {
			case FDT_NOP:
				{
					node.addr += TOKEN_SIZE;
					break;
				}
			case FDT_PROP:
				{
					const fdt_prop_t* current_property = (fdt_prop_t*)(node.addr + TOKEN_SIZE);
					
					const char* string_name = fdt_get_name_prop(current_property);
					
					if (!string_name) {
						printf("3\n");

						return NULL;
					}
					
					if (!str_cmp(string_name, prop_name)) {
						return current_property;
					}
					
					node.addr = skip_property(node.addr);
					break;
				}
			case FDT_END:
			case FDT_BEGIN_NODE:
			case FDT_END_NODE:
			default:
				printf("4\n");
				
				return NULL;
		}
	}
}

errno_t fdt_retrieve_alias(const char* alias, char* out_path, size_t buffer_size) {
	if (!fdt_pointer || !fdt_initialized || !alias || !out_path) {
		return EINVAL;
	}

	fdt_node_t aliases_node;
	errno_t err = fdt_find_node("/aliases", &aliases_node);

	if (err != EOK) {
		return err;
	}

	const fdt_prop_t* property = fdt_get_prop(aliases_node, alias);

	if (!property) {
		return ENOENT;
	}
	
	uint32_t len = BE2HOST(property->len);

	if (len == 0) {
		return EINVAL;
	}

	for (uint32_t i = 0; i < len - 1; ++i) {
		if (!is_printable_ascii(property->data[i])) {
			return EINVAL;
		}
	}

	if (property->data[len - 1] != '\0') {
		return EINVAL;
	}

	if (buffer_size < len) {
		return EOVERFLOW;
	}

	str_cpy(out_path, buffer_size, (const char*) property->data);

	return EOK;
}

uint32_t fdt_get_address_cells(const fdt_node_t node) {
	const fdt_prop_t* address_cells_prop = fdt_get_prop(node, "#address-cells");

	if (!address_cells_prop) {
		return DEFAULT_ADDRESS_CELLS;
	}

	if (BE2HOST(address_cells_prop->len) != sizeof(uint32_t)) {
		return 0;
	}

	return BE2HOST(*(uint32_t*)(address_cells_prop->data));
}

uint32_t fdt_get_size_cells(const fdt_node_t node) {
	const fdt_prop_t* size_cells_prop = fdt_get_prop(node, "#size-cells");

	if (!size_cells_prop) {
		return DEFAULT_SIZE_CELLS;
	}

	if (BE2HOST(size_cells_prop->len) != sizeof(uint32_t)) {
		return 0;
	}
	
	return BE2HOST(*(uint32_t*)(size_cells_prop->data));
}

/**
 * @brief Return value of the cell(s) and convert it using BE2HOST
 * 
 * @param pair Pointer to the pair
 * @param number_cells 1 or 2
 * @return size_t Return value of the cells
 */
static uint64_t read_cells(uintptr_t pair, uint32_t number_cells) {
	uint64_t result = 0;
	for (uint32_t i = 0; i < number_cells; i++) {
		result <<= CELL_SIZE * 8;
		result |= BE2HOST(*((uint32_t*)pair + i));
	}
	return result;
}

errno_t fdt_get_reg(fdt_node_t node, size_t index, uintptr_t* address, size_t* size) {
	if (!address || !size) {
		return EINVAL;
	}

	fdt_node_t parent_node = fdt_get_parent(node);
	if (!parent_node.addr) {
		return EINVAL;
	}

	uint32_t address_cells_parent = fdt_get_address_cells(parent_node);
	uint32_t size_cells_parent = fdt_get_size_cells(parent_node);
	if (!address_cells_parent || !size_cells_parent) {
		return EINVAL;
	}

	const fdt_prop_t *reg_prop = fdt_get_prop(node, "reg");
	if (!reg_prop) {
		return ENOENT;
	}

	size_t reg_len = BE2HOST(reg_prop->len);
	size_t reg_pair_size = CELL_SIZE * (address_cells_parent + size_cells_parent);
	if (reg_len == 0 || reg_len % reg_pair_size != 0) {
		return EINVAL;
	}

	if (index >= reg_len / reg_pair_size) {
		return ENOENT;
	}

	uintptr_t result_pair = (uintptr_t)reg_prop->data + index * reg_pair_size;
	uint64_t result_address = read_cells(result_pair, address_cells_parent);
	uint64_t result_size = read_cells(result_pair + (address_cells_parent * CELL_SIZE), size_cells_parent);

	while (true) {
		fdt_node_t grandparent_node = fdt_get_parent(parent_node);
		if (!grandparent_node.addr) {
			return EINVAL;
		}

		// parent node is now root and it doesn't have any ranges (1:1 mapping)
		if (grandparent_node.addr == parent_node.addr) {
			break;
		}

		const fdt_prop_t *parent_ranges_prop = fdt_get_prop(parent_node, "ranges");
		if (!parent_ranges_prop) {
			return ENOENT;
		}

		size_t ranges_size = BE2HOST(parent_ranges_prop->len);
		if (ranges_size > 0) {
			address_cells_parent = fdt_get_address_cells(parent_node);
			size_cells_parent = fdt_get_size_cells(parent_node);
			uint32_t address_cells_grandparent = fdt_get_address_cells(grandparent_node);
			if (!address_cells_parent || !size_cells_parent || !address_cells_grandparent) {
				return EINVAL;
			}

			size_t ranges_triplet_size = CELL_SIZE * (address_cells_parent + address_cells_grandparent + size_cells_parent);
			if (ranges_size % ranges_triplet_size != 0) {
				return EINVAL;
			}

			size_t number_ranges_triplets = ranges_size / ranges_triplet_size;
			uintptr_t result_triplet = (uintptr_t)parent_ranges_prop->data;
			bool matched = false;

			for (size_t i = 0; i < number_ranges_triplets; ++i) {
				uint64_t child_address = read_cells(result_triplet, address_cells_parent);
				uint64_t parent_address = read_cells(result_triplet + (address_cells_parent * CELL_SIZE), address_cells_grandparent);
				uint64_t length = read_cells(result_triplet + ((address_cells_parent + address_cells_grandparent) * CELL_SIZE), size_cells_parent);

				if (result_address >= child_address && result_size <= length &&
				    (result_address - child_address) <= length - result_size) {
					result_address = parent_address + (result_address - child_address);
					matched = true;
					break;
				}

				result_triplet += ranges_triplet_size;
			}

			if (!matched) {
				return ENOENT;
			}
		}

		parent_node = grandparent_node;
	}

	*address = (uintptr_t)result_address;
	*size = (size_t)result_size;
	return EOK;
}

/** @}
 */
