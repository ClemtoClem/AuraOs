#include "kernel/device_tree.hpp"

#include "kernel/string.hpp"

namespace kernel::DeviceTree {

namespace {

    // Jetons du bloc de structure, dans l'ordre ou ils apparaissent.
    constexpr std::uint32_t FDT_BEGIN_NODE = 1;
    constexpr std::uint32_t FDT_END_NODE   = 2;
    constexpr std::uint32_t FDT_PROP       = 3;
    constexpr std::uint32_t FDT_NOP        = 4;
    constexpr std::uint32_t FDT_END        = 9;

    struct [[gnu::packed]] Header {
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

    /// Profondeur maximale suivie : au-dela, le nom du noeud n'est plus retenu.
    constexpr int MAX_DEPTH = 8;

    constexpr std::uint32_t AlignUp4(std::uint32_t value) {
        return (value + 3u) & ~3u;
    }

} /* namespace */

// Les deux lectures se font octet par octet, ce qui regle d'un coup les trois
// difficultes du format : le gros-boutisme, l'absence de toute garantie
// d'alignement dans le blob, et l'absence d'instruction d'inversion d'octets sur
// certaines architectures (RISC-V sans l'extension Zbb, ou __builtin_bswap se
// traduirait par un appel a la libgcc, absente d'un noyau lie sans bibliotheque).

std::uint32_t ReadBe32(const void* source) {
    const auto* bytes = static_cast<const std::uint8_t*>(source);
    return (static_cast<std::uint32_t>(bytes[0]) << 24) |
           (static_cast<std::uint32_t>(bytes[1]) << 16) |
           (static_cast<std::uint32_t>(bytes[2]) <<  8) |
            static_cast<std::uint32_t>(bytes[3]);
}

std::uint64_t ReadBe64(const void* source) {
    const auto* bytes = static_cast<const std::uint8_t*>(source);
    return (static_cast<std::uint64_t>(ReadBe32(bytes)) << 32) |
            static_cast<std::uint64_t>(ReadBe32(bytes + 4));
}

std::uint64_t ReadCells(const std::uint8_t* source, std::uint32_t cells) {
    return (cells >= 2) ? ReadBe64(source) : ReadBe32(source);
}

bool NodeNameMatches(const char* name, const char* prefix) {
    while (*prefix != '\0') {
        if (*name != *prefix) {
            return false;
        }
        ++name;
        ++prefix;
    }
    // Le nom s'arrete la, ou bien seule l'adresse de l'unite le prolonge.
    return *name == '\0' || *name == '@';
}

bool PropertyNameIs(const Property& property, const char* name) {
    return strcmp(property.name, name) == 0;
}

bool Parse(std::uintptr_t address, Visitor visitor, void* user) {
    if (address == 0 || visitor == nullptr) {
        return false;
    }

    const auto* header = reinterpret_cast<const Header*>(address);
    if (ReadBe32(&header->magic) != MAGIC) {
        return false;
    }

    const auto* base    = reinterpret_cast<const std::uint8_t*>(address);
    const auto* cursor  = base + ReadBe32(&header->struct_offset);
    const auto* end     = cursor + ReadBe32(&header->struct_size);
    const char* strings = reinterpret_cast<const char*>(base + ReadBe32(&header->strings_offset));

    // Pile des noms de noeuds ouverts : elle permet de rapporter au visiteur le
    // noeud auquel appartient chaque propriete.
    const char* names[MAX_DEPTH] = {};
    int         depth            = 0;

    // Le nombre de mots codant adresses et tailles est declare par la racine ;
    // 2 (soit 64 bits) est la valeur usuelle sur les architectures 64 bits.
    Node node{"", 0, 2, 2};

    while (cursor + sizeof(std::uint32_t) <= end) {
        const std::uint32_t token = ReadBe32(cursor);
        cursor += sizeof(std::uint32_t);

        if (token == FDT_END) {
            return true;
        }
        if (token == FDT_NOP) {
            continue;
        }

        if (token == FDT_BEGIN_NODE) {
            const char* name = reinterpret_cast<const char*>(cursor);
            cursor += AlignUp4(static_cast<std::uint32_t>(strlen(name)) + 1);

            ++depth;
            if (depth <= MAX_DEPTH) {
                names[depth - 1] = name;
            }
            continue;
        }

        if (token == FDT_END_NODE) {
            if (depth > 0) {
                --depth;
            }
            continue;
        }

        if (token != FDT_PROP) {
            // Jeton inconnu : le blob est corrompu. Mieux vaut s'arreter que de
            // continuer a interpreter des octets au hasard.
            return false;
        }

        if (cursor + 8 > end) {
            return false;
        }

        Property property{};
        property.length = ReadBe32(cursor);
        property.name   = strings + ReadBe32(cursor + 4);
        property.value  = cursor + 8;
        cursor += 8 + AlignUp4(property.length);

        node.name  = (depth > 0 && depth <= MAX_DEPTH) ? names[depth - 1] : "";
        node.depth = depth;

        // Les proprietes de la racine precedent toujours ses noeuds enfants :
        // les compteurs de cellules sont donc a jour quand un `reg` les reclame.
        if (depth == ROOT_DEPTH) {
            if (PropertyNameIs(property, "#address-cells")) {
                node.address_cells = ReadBe32(property.value);
            } else if (PropertyNameIs(property, "#size-cells")) {
                node.size_cells = ReadBe32(property.value);
            }
        }

        visitor(node, property, user);
    }

    return true;
}

} /* namespace kernel::DeviceTree */
