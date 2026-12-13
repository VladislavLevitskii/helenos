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
 */

#ifndef KERN_FDT_H_
#define KERN_FDT_H_

#include <stdint.h>
#include <byteorder.h>
#include <str.h>

#define BUFFER_STRING_SIZE (256)
#define BE2HOST(value) (uint32_t_be2host(value))
#define CELL_SIZE (sizeof(uint32_t))

// All of the fields are Big Endian
typedef struct {
    uint32_t len;
    uint32_t nameoff;
    uint8_t data[];
} fdt_prop_t;

// the implementation points this address to the name of the node
// right after the FDT_BEGIN_NODE token
typedef struct {
	uintptr_t addr;
} fdt_node_t;

// All of the fields are Big Endian
typedef struct {
    uint32_t magic;
    uint32_t totalsize;
    uint32_t off_dt_struct;
    uint32_t off_dt_strings;
    uint32_t off_mem_rsvmap;
    uint32_t version;
    uint32_t last_comp_version;
    uint32_t boot_cpuid_phys;
    uint32_t size_dt_strings;
    uint32_t size_dt_struct;
} fdt_header_t;

extern fdt_header_t* fdt_pointer;

/**
 * @brief Initialize the FDT parser and map the device tree blob into kernel memory.
 *
 * Validates the FDT magic number and remaps FDT structure based on its totalsize field.
 *
 * @return EOK on success.
 * @return EINVAL if fdt_pointer is NULL or the FDT header magic is invalid.
 */
errno_t fdt_init(void);

/**
 * @brief Dump the entire FDT to the console in a readable format.
 *
 * @return EOK on success.
 * @return EINVAL if the FDT is not initialized, malformed, or exceeds MAX_DEPTH.
 */
errno_t fdt_dump(void);

/**
 * @brief Find node by a provided path
 * 
 * @param path Example paths: "/" (root), "/soc/gpio@7e200000/spi0-gpio35", can be misaligned
 * @param out_node Output pointer to store the found node address
 * @return errno_t 
 * EOK on success (out_node points right after the FDT_BEGIN_NODE token)
 * EINVAL if fdt_pointer is uninitialized or tree is invalid
 * EOVERFLOW if the path is longer than BUFFER_STRING_SIZE
 * ENOENT if there is no such node
 */
errno_t fdt_find_node(const char* path, fdt_node_t* out_node);

/**
 * @brief Get pointer to a property section
 * 
 * @param node Pointer to the node structure
 * @param prop_name Property name to find (string can be misaligned)
 * @return const fdt_prop_t* property
 */
const fdt_prop_t* fdt_get_prop(fdt_node_t node, const char* prop_name);

/**
 * @brief Get the name of the property
 * 
 * For printing it is necessary to copy that string 
 * using str_cpy into a buffer.
 *
 * @param property Property
 * @return const char* In most cases misaligned pointer
 */
const char* fdt_get_name_prop(const fdt_prop_t* property);

/**
 * @brief Searches the /aliases node for the given alias
 * and copies the result into the buffer.
 * 
 * @param alias Alias to search for
 * @param out_path Buffer to copy the string to
 * @param buffer_size Size of the buffer
 * @return errno_t 
 * EOK if successful
 * EINVAL if the result string is invalid or input parameters are invalid
 * EOVERFLOW if the buffer size is too small
 * ENOENT if the /aliases node or the alias does not exist
 */
errno_t fdt_retrieve_alias(const char* alias, char* out_path, size_t buffer_size);

/**
 * @brief Find parent node.
 * 
 * If the node is the root, it will return itself.
 *
 * @param node Pointer to the child node
 * @return uintptr_t Pointer to the parent node, right after the token. 
 * 0 if invalid.
 */
fdt_node_t fdt_get_parent(fdt_node_t node);

/**
 * @brief Retrieves #address-cells from the node.
 * 
 * @param node Node
 * @return uint32_t 
 * #address-cells if the node has a property named #address-cells
 * DEFAULT_ADDRESS_CELLS if the is no such property (still valid fdt)
 * 0 if there is such property but it has a different size than uint32_t
 */
uint32_t fdt_get_address_cells(const fdt_node_t node);

/**
 * @brief Retrieves #size-cells from the node.
 * 
 * @param node Node
 * @return uint32_t 
 * #size-cells if the node has a property named #size-cells
 * DEFAULT_SIZE_CELLS if the is no such property (still valid fdt)
 * 0 if there is such property but it has a different size than uint32_t
 */
uint32_t fdt_get_size_cells(const fdt_node_t node);

/**
 * @brief Get the translated CPU physical address and size of a reg entry.
 *
 * Searches for the reg entry of the node and uses predecessors to
 * calculate the physical address.
 * 
 * @param node Pointer to the node containing the reg property
 * @param index Zero-based index of the (address, size) entry in reg.
 * @param address Output pointer for the translated physical address.
 * @param size Output pointer for the region size in bytes.
 * @return errno_t 
 * EOK on success, 
 * ENOENT if reg, index, or a matching ranges entry is missing, 
 * EINVAL on invalid parameters or malformed FDT data.
 */
errno_t fdt_get_reg(fdt_node_t node, size_t index, uintptr_t* address, size_t* size);

#endif

/** @}
 */
