#include "kernel/device_tree.hpp"

#include "kernel/string.hpp"

namespace aura::kernel::DeviceTree {

namespace {

    // Jetons du bloc de structure, dans l'ordre où ils apparaissent.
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

    /// Profondeur maximale suivie : au-delà, le nom du nœud n'est plus retenu.
    constexpr int MAX_DEPTH = 8;

    constexpr std::uint32_t AlignUp4(std::uint32_t value) {
        return (value + 3u) & ~3u;
    }

} /* namespace */

// Les deux lectures se font octet par octet, ce qui règle d'un coup les trois
// difficultés du format : le gros-boutisme, l'absence de toute garantie
// d'alignement dans le blob, et l'absence d'instruction d'inversion d'octets sur
// certaines architectures (RISC-V sans l'extension Zbb, où __builtin_bswap se
// traduirait par un appel à la libgcc, absente d'un noyau lié sans bibliothèque).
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

std::uint32_t BlobSize(std::uintptr_t address) {
    if (address == 0) {
        return 0;
    }
    const auto* header = reinterpret_cast<const Header*>(address);
    if (ReadBe32(&header->magic) != MAGIC) {
        return 0;
    }
    return ReadBe32(&header->total_size);
}

bool NodeNameMatches(const char* name, const char* prefix) {
    while (*prefix != '\0') {
        if (*name != *prefix) {
            return false;
        }
        ++name;
        ++prefix;
    }
    // Le nom s'arrête là, ou bien seule l'adresse de l'unité le prolonge.
    return *name == '\0' || *name == '@';
}

bool PropertyNameIs(const Property& property, const char* name) {
    return strcmp(property.name, name) == 0;
}

bool PropertyValueIs(const Property& property, const char* text) {
    // Une propriété texte du blob est terminée par un zéro, compté dans sa
    // longueur : la comparaison de chaînes s'applique donc telle quelle.
    return property.length > 0 &&
           strcmp(reinterpret_cast<const char*>(property.value), text) == 0;
}

void FlushCpu(CpuCollector& collector, CpuSink sink) {
    if (collector.has_id && sink != nullptr) {
        sink(collector.hardware_id, !collector.disabled);
        ++collector.count;
    }

    collector.node     = nullptr;
    collector.has_id   = false;
    collector.disabled = false;
}

void FlushNuma(NumaCollector& collector, MemoryNodeSink memory, CpuNodeSink cpu) {
    if (collector.has_node) {
        if (collector.is_memory && collector.has_reg && memory != nullptr) {
            memory(collector.base, collector.length, collector.numa_node);
        } else if (collector.is_cpu && collector.has_id && cpu != nullptr) {
            cpu(collector.hardware_id, collector.numa_node);
        }
    }

    collector = NumaCollector{};
}

void CollectNuma(const Node& node, const Property& property, NumaCollector& collector,
                 MemoryNodeSink memory, CpuNodeSink cpu, DistanceSink distance) {
    // La matrice des distances vit dans son propre nœud, sans rapport avec les
    // deux autres cas : elle est traitée à part.
    if (NodeNameMatches(node.name, "distance-map") &&
        PropertyNameIs(property, "distance-matrix") && distance != nullptr) {
        // Des triplets (source, destination, distance), chacun sur un mot.
        constexpr std::uint32_t TRIPLET = 12;
        for (std::uint32_t offset = 0; offset + TRIPLET <= property.length;
             offset += TRIPLET) {
            distance(ReadBe32(property.value + offset),
                     ReadBe32(property.value + offset + 4),
                     ReadBe32(property.value + offset + 8));
        }
        return;
    }

    const bool is_memory = node.depth == CHILD_DEPTH &&
                           NodeNameMatches(node.name, "memory");
    const bool is_cpu    = node.depth == GRANDCHILD_DEPTH &&
                           NodeNameMatches(node.name, "cpu") &&
                           NodeNameMatches(node.parent, "cpus");

    if (!is_memory && !is_cpu) {
        if (collector.node != nullptr) {
            FlushNuma(collector, memory, cpu);
        }
        return;
    }

    if (collector.node != node.name) {
        FlushNuma(collector, memory, cpu);
        collector.node      = node.name;
        collector.is_memory = is_memory;
        collector.is_cpu    = is_cpu;
    }

    if (PropertyNameIs(property, "numa-node-id") && property.length >= 4) {
        collector.numa_node = ReadBe32(property.value);
        collector.has_node  = true;
        return;
    }

    if (!PropertyNameIs(property, "reg") || property.length < 4) {
        return;
    }

    if (is_cpu) {
        collector.hardware_id = ReadCells(property.value, node.address_cells);
        collector.has_id      = true;
        return;
    }

    // Une plage mémoire peut en déclarer plusieurs ; seule la première est
    // retenue, les autres appartenant de toute façon au même nœud.
    const std::uint32_t pair_size = (node.address_cells + node.size_cells) * 4;
    if (pair_size != 0 && property.length >= pair_size) {
        collector.base = ReadCells(property.value, node.address_cells);
        collector.length =
            ReadCells(property.value + node.address_cells * 4, node.size_cells);
        collector.has_reg = true;
    }
}

void CollectCpu(const Node& node, const Property& property, CpuCollector& collector,
                CpuSink sink) {
    // Un nœud `cpu@N` n'est un processeur que sous `/cpus` : le même nom
    // ailleurs dans l'arbre désignerait tout autre chose.
    const bool is_cpu_node = node.depth == GRANDCHILD_DEPTH &&
                             NodeNameMatches(node.name, "cpu") &&
                             NodeNameMatches(node.parent, "cpus");

    if (!is_cpu_node) {
        // Le premier nœud étranger rencontré après un `cpu@N` clôt celui-ci.
        if (collector.node != nullptr) {
            FlushCpu(collector, sink);
        }
        return;
    }

    // Les noms de nœuds pointent dans le blob : deux nœuds distincts ont donc
    // toujours deux adresses distinctes, ce qui suffit à détecter le changement.
    if (collector.node != node.name) {
        FlushCpu(collector, sink);
        collector.node = node.name;
    }

    if (PropertyNameIs(property, "reg") && property.length >= 4) {
        collector.hardware_id = ReadCells(property.value, node.address_cells);
        collector.has_id      = true;
    } else if (PropertyNameIs(property, "status")) {
        // « disabled » désigne un cœur présent mais que le firmware interdit de
        // démarrer ; « fail » un cœur déclaré défaillant.
        collector.disabled = PropertyValueIs(property, "disabled") ||
                             PropertyValueIs(property, "fail");
    }
}

void FlushEcam(EcamCollector& collector, EcamSink sink) {
    if (collector.node != nullptr && collector.is_ecam && collector.has_reg &&
        sink != nullptr) {
        sink(collector.base, collector.size, collector.segment, collector.bus_start,
             collector.bus_end);
    }

    collector.node      = nullptr;
    collector.is_ecam   = false;
    collector.base      = 0;
    collector.size      = 0;
    collector.has_reg   = false;
    collector.bus_start = 0;
    collector.bus_end   = 255;
    collector.segment   = 0;
}

void CollectEcam(const Node& node, const Property& property, EcamCollector& collector,
                 EcamSink sink) {
    // Le nom varie — `pcie@...` sur la machine `virt` d'ARM, `pci@...` sur celle
    // de RISC-V — et ne peut donc pas servir seul de critère : c'est
    // `compatible` qui tranche.
    //
    // La profondeur varie aussi, et c'est le piège : ARM place ses
    // périphériques à la racine, RISC-V les range sous un nœud `/soc`. Exiger
    // la seule profondeur d'enfant direct faisait passer le pont de RISC-V
    // inaperçu — sans erreur, sans message, simplement aucun périphérique.
    const bool is_candidate = (node.depth == CHILD_DEPTH ||
                               node.depth == GRANDCHILD_DEPTH) &&
                              (NodeNameMatches(node.name, "pcie") ||
                               NodeNameMatches(node.name, "pci"));

    if (!is_candidate) {
        if (collector.node != nullptr) {
            FlushEcam(collector, sink);
        }
        return;
    }

    if (collector.node != node.name) {
        FlushEcam(collector, sink);
        collector.node = node.name;
    }

    if (PropertyNameIs(property, "compatible")) {
        collector.is_ecam = PropertyValueIs(property, "pci-host-ecam-generic");
        return;
    }

    if (PropertyNameIs(property, "reg")) {
        // `reg` se lit avec les cellules déclarées par le *parent*, ici la
        // racine. Sur les deux machines visées elle annonce deux cellules
        // d'adresse et deux de taille : la fenêtre d'ARM commence à
        // 0x40_10000000, qui ne tiendrait pas sur une seule.
        const std::uint32_t needed = (node.address_cells + node.size_cells) * 4;
        if (needed == 0 || property.length < needed) {
            return;
        }

        collector.base = ReadCells(property.value, node.address_cells);
        collector.size = ReadCells(property.value + node.address_cells * 4,
                                   node.size_cells);
        collector.has_reg = collector.size != 0;
        return;
    }

    if (PropertyNameIs(property, "bus-range") && property.length >= 8) {
        collector.bus_start = static_cast<std::uint8_t>(ReadBe32(property.value));
        collector.bus_end   = static_cast<std::uint8_t>(ReadBe32(property.value + 4));
        return;
    }

    if (PropertyNameIs(property, "linux,pci-domain") && property.length >= 4) {
        collector.segment = static_cast<std::uint16_t>(ReadBe32(property.value));
    }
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

    // Pile des noms de nœuds ouverts : elle permet de rapporter au visiteur le
    // nœud auquel appartient chaque propriété.
    const char* names[MAX_DEPTH] = {};
    int depth = 0;

    // Cellules déclarées par chaque nœud ouvert. L'indice 0 tient lieu de parent
    // fictif de la racine : 2 mots (soit 64 bits) est la valeur usuelle sur les
    // architectures 64 bits, et la seule hypothèse raisonnable si le blob se
    // taisait. Un nœud qui ne déclare rien hérite de son parent.
    std::uint32_t address_cells[MAX_DEPTH + 1];
    std::uint32_t size_cells[MAX_DEPTH + 1];
    address_cells[0] = 2;
    size_cells[0]    = 2;

    Node node{"", 0, "", 2, 2};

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
                // Valeurs héritées par défaut : elles seront écrasées si le
                // nœud déclare les siennes, ce qu'il fait avant tout enfant.
                address_cells[depth] = address_cells[depth - 1];
                size_cells[depth]    = size_cells[depth - 1];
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
            // Jeton inconnu : le blob est corrompu. Mieux vaut s'arrêter que de
            // continuer à interpréter des octets au hasard.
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

        node.name   = (depth > 0 && depth <= MAX_DEPTH) ? names[depth - 1] : "";
        node.parent = (depth > 1 && depth <= MAX_DEPTH) ? names[depth - 2] : "";
        node.depth  = depth;

        // Les propriétés d'un nœud précèdent toujours ses enfants : les
        // compteurs sont donc à jour quand le `reg` d'un enfant les réclame.
        if (depth >= 1 && depth <= MAX_DEPTH) {
            if (PropertyNameIs(property, "#address-cells")) {
                address_cells[depth] = ReadBe32(property.value);
            } else if (PropertyNameIs(property, "#size-cells")) {
                size_cells[depth] = ReadBe32(property.value);
            }
        }

        // Le `reg` d'un nœud se lit avec les cellules de son parent.
        const int parent = (depth >= 1 && depth <= MAX_DEPTH) ? depth - 1 : 0;
        node.address_cells = address_cells[parent];
        node.size_cells    = size_cells[parent];

        visitor(node, property, user);
    }

    return true;
}

} /* namespace aura::kernel::DeviceTree */