#include "hal/hal.hpp"
#include "kernel/string.hpp"
#include "kernel/memory.hpp"

namespace HAL {

namespace {

    // ====================================================
    // FLATTENED DEVICE TREE
    // ====================================================
    //
    // Sur ARM il n'existe pas d'équivalent du BIOS pour énumérer le matériel :
    // le firmware transmet un « Device Tree » aplati, un arbre de nœuds et de
    // propriétés entièrement en gros-boutiste. On n'en extrait ici que ce dont
    // BootInfo a besoin : la carte mémoire et la ligne de commande.

    constexpr std::uint32_t FDT_MAGIC = 0xD00DFEED;

    constexpr std::uint32_t FDT_BEGIN_NODE = 1;
    constexpr std::uint32_t FDT_END_NODE   = 2;
    constexpr std::uint32_t FDT_PROP       = 3;
    constexpr std::uint32_t FDT_NOP        = 4;
    constexpr std::uint32_t FDT_END        = 9;

    struct [[gnu::packed]] FdtHeader {
        std::uint32_t magic;
        std::uint32_t total_size;
        std::uint32_t struct_offset;
        std::uint32_t strings_offset;
        std::uint32_t reserved_map_offset;
        std::uint32_t version;
        std::uint32_t last_compatible_version;
        std::uint32_t boot_cpu_id;
        std::uint32_t strings_size;
        std::uint32_t struct_size;
    };

    std::uint32_t ReadBe32(const void* source) {
        std::uint32_t value = 0;
        memcpy(&value, source, sizeof(value));
        return __builtin_bswap32(value);
    }

    std::uint64_t ReadBe64(const void* source) {
        std::uint64_t value = 0;
        memcpy(&value, source, sizeof(value));
        return __builtin_bswap64(value);
    }

    /// Lit un entier de `cells` mots de 32 bits, tel qu'encodé dans une propriété `reg`.
    std::uint64_t ReadCells(const std::uint8_t* source, std::uint32_t cells) {
        return (cells >= 2) ? ReadBe64(source) : ReadBe32(source);
    }

    /// Compare le nom d'un nœud à un préfixe, en ignorant la partie « @adresse ».
    bool NodeNameMatches(const char* name, const char* prefix) {
        while (*prefix != '\0') {
            if (*name != *prefix) {
                return false;
            }
            ++name;
            ++prefix;
        }
        return *name == '\0' || *name == '@';
    }

    /**
     * @brief Parcourt le bloc de structure du DTB et remplit BootInfo.
     * @returns `false` si le blob n'est pas un Device Tree valide.
     */
    bool ParseDeviceTree(PhysAddr address) {
        const auto* header = reinterpret_cast<const FdtHeader*>(address);
        if (address == 0 || ReadBe32(&header->magic) != FDT_MAGIC) {
            return false;
        }

        const auto* base    = reinterpret_cast<const std::uint8_t*>(address);
        const auto* cursor  = base + ReadBe32(&header->struct_offset);
        const auto* end     = cursor + ReadBe32(&header->struct_size);
        const char* strings = reinterpret_cast<const char*>(
            base + ReadBe32(&header->strings_offset));

        BootInfo& info = detail::MutableBootInfo();

        // Le nombre de mots utilisés pour coder adresses et tailles est déclaré
        // par le nœud racine ; 2 (soit 64 bits) est la valeur usuelle en AArch64.
        std::uint32_t address_cells = 2;
        std::uint32_t size_cells    = 2;

        // Le nœud racine est lui-même un FDT_BEGIN_NODE (au nom vide) : ses
        // propriétés se trouvent donc à la profondeur 1, et ses enfants directs
        // — dont `memory@...` et `chosen` — à la profondeur 2.
        constexpr int ROOT_DEPTH  = 1;
        constexpr int CHILD_DEPTH = 2;

        int  depth         = 0;
        bool inside_memory = false;
        bool inside_chosen = false;

        while (cursor + 4 <= end) {
            const std::uint32_t token = ReadBe32(cursor);
            cursor += 4;

            if (token == FDT_END) {
                break;
            }
            if (token == FDT_NOP) {
                continue;
            }

            if (token == FDT_BEGIN_NODE) {
                const char* name = reinterpret_cast<const char*>(cursor);
                cursor += AlignUp(strlen(name) + 1, 4);
                ++depth;

                // Seuls les nœuds directement sous la racine nous intéressent.
                if (depth == CHILD_DEPTH) {
                    inside_memory = NodeNameMatches(name, "memory");
                    inside_chosen = NodeNameMatches(name, "chosen");
                }
                continue;
            }

            if (token == FDT_END_NODE) {
                if (depth == CHILD_DEPTH) {
                    inside_memory = false;
                    inside_chosen = false;
                }
                --depth;
                continue;
            }

            if (token != FDT_PROP) {
                // Jeton inconnu : le blob est corrompu, mieux vaut s'arrêter que
                // de continuer à lire n'importe quoi.
                return false;
            }

            const std::uint32_t length    = ReadBe32(cursor);
            const std::uint32_t name_offset = ReadBe32(cursor + 4);
            const auto*         value     = cursor + 8;
            cursor += 8 + AlignUp(length, 4);

            const char* property = strings + name_offset;

            if (depth == ROOT_DEPTH && strcmp(property, "#address-cells") == 0) {
                address_cells = ReadBe32(value);
            } else if (depth == ROOT_DEPTH && strcmp(property, "#size-cells") == 0) {
                size_cells = ReadBe32(value);
            } else if (inside_memory && strcmp(property, "reg") == 0) {
                // `reg` est une suite de couples (adresse, taille).
                const std::uint32_t pair_size = (address_cells + size_cells) * 4;
                for (std::uint32_t offset = 0; offset + pair_size <= length;
                     offset += pair_size) {
                    const std::uint64_t base_address =
                        ReadCells(value + offset, address_cells);
                    const std::uint64_t region_size =
                        ReadCells(value + offset + address_cells * 4, size_cells);

                    detail::AddMemoryRegion(base_address, region_size, MemoryType::Usable);
                }
            } else if (inside_chosen && strcmp(property, "bootargs") == 0 && length > 0) {
                info.command_line = reinterpret_cast<const char*>(value);
            }
        }

        return true;
    }

} /* namespace */

bool EarlyInit(std::uint64_t arg0, std::uint64_t arg1) {
    // arg0 n'a pas d'équivalent AArch64 (il porte le magic Multiboot2 sur x86) ;
    // la signature reste commune aux deux architectures.
    (void)arg0;

    Console::Init();

    detail::ResetBootInfo();
    detail::MutableBootInfo().bootloader_name = "firmware (Device Tree)";
    detail::MutableBootInfo().platform_blob   = arg1;

    if (!ParseDeviceTree(arg1)) {
        // Sans Device Tree exploitable, on retombe sur la configuration de la
        // machine `virt` de QEMU : 128 Mio de RAM à partir de 0x4000_0000.
        detail::AddMemoryRegion(0x4000'0000, 128ull * 1024 * 1024, MemoryType::Usable);
        return false;
    }

    detail::MutableBootInfo().boot_protocol_valid = true;

    const BootInfo& info = GetBootInfo();
    detail::AddMemoryRegion(info.kernel_start, info.kernel_end - info.kernel_start,
                            MemoryType::KernelImage);

    return true;
}

} /* namespace HAL */
