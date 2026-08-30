#pragma once

/**
 * @brief Lecteur de Device Tree aplati (FDT / DTB).
 *
 * Ni ARM ni RISC-V ne possedent d'equivalent du BIOS pour enumerer le materiel :
 * le firmware transmet a la place un « Device Tree », un arbre de noeuds et de
 * proprietes serialise, entierement en gros-boutiste. Ce module est partage par
 * toutes les architectures qui demarrent de cette facon ; chacune fournit
 * simplement le visiteur qui en extrait ce dont elle a besoin.
 */

#include <cstddef>
#include <cstdint>

namespace kernel::DeviceTree {

    /// Nombre magique en tete de tout blob DTB valide.
    constexpr std::uint32_t MAGIC = 0xD00DFEED;

    /// Profondeur du noeud racine, puis de ses enfants directs.
    constexpr int ROOT_DEPTH  = 1;
    constexpr int CHILD_DEPTH = 2;

    /// Une propriete rencontree pendant le parcours.
    struct Property {
        const char*         name;
        const std::uint8_t* value;
        std::uint32_t       length;
    };

    /// Le noeud auquel appartient la propriete visitee.
    struct Node {
        /// Nom du noeud, partie « @adresse » comprise ("memory@40000000").
        const char* name;
        /// 1 pour la racine, 2 pour ses enfants directs, etc.
        int depth;
        /// Valeurs declarees par la racine, indispensables pour lire un `reg`.
        std::uint32_t address_cells;
        std::uint32_t size_cells;
    };

    /// Appele pour chaque propriete rencontree.
    using Visitor = void (*)(const Node& node, const Property& property, void* user);

    /**
     * @brief Parcourir le blob et appeler `visitor` sur chaque propriete.
     * @param address Adresse du blob, telle que transmise par le firmware.
     * @returns `false` si le blob est absent, de magic invalide ou corrompu.
     */
    bool Parse(std::uintptr_t address, Visitor visitor, void* user);

    // --- Lecture des entiers gros-boutistes du blob ---

    std::uint32_t ReadBe32(const void* source);
    std::uint64_t ReadBe64(const void* source);

    /// Lit un entier code sur `cells` mots de 32 bits (cas des proprietes `reg`).
    std::uint64_t ReadCells(const std::uint8_t* source, std::uint32_t cells);

    /**
     * @brief Compare le nom d'un noeud a un prefixe, en ignorant le « @adresse ».
     *        NodeNameMatches("memory@40000000", "memory") vaut `true`.
     */
    bool NodeNameMatches(const char* name, const char* prefix);

    /// Compare le nom d'une propriete a une chaine litterale.
    bool PropertyNameIs(const Property& property, const char* name);

} /* namespace kernel::DeviceTree */
