#pragma once

/**
 * @brief Abstraction de l'unite de pagination.
 *
 * x86_64 : tables a 4 niveaux (PML4 -> PDPT -> PD -> PT) pointees par CR3.
 * AArch64 : tables a 4 niveaux (L0 -> L3) pointees par TTBR0_EL1 / TTBR1_EL1,
 *           TTBR1 couvrant la moitie haute de l'espace (adresses noyau).
 */

#include "types.hpp"

namespace HAL::MMU {

    /// Attributs d'une page, combinables par OU binaire.
    using PageFlags = std::uint32_t;

    constexpr PageFlags FLAG_NONE       = 0;
    constexpr PageFlags FLAG_READ       = 1u << 0; ///< Toujours implicite si mappee.
    constexpr PageFlags FLAG_WRITE      = 1u << 1; ///< Ecriture autorisee.
    constexpr PageFlags FLAG_EXECUTE    = 1u << 2; ///< Execution autorisee (sinon NX/XN).
    constexpr PageFlags FLAG_USER       = 1u << 3; ///< Accessible depuis Ring 3 / EL0.
    constexpr PageFlags FLAG_GLOBAL     = 1u << 4; ///< Non invalidee lors d'un changement d'espace.
    constexpr PageFlags FLAG_NO_CACHE   = 1u << 5; ///< Memoire non cachable.
    constexpr PageFlags FLAG_DEVICE     = 1u << 6; ///< Memoire de type peripherique (MMIO).

    /// Attributs usuels d'une page de donnees noyau.
    constexpr PageFlags FLAG_KERNEL_DATA = FLAG_READ | FLAG_WRITE;
    /// Attributs usuels d'une page de code noyau.
    constexpr PageFlags FLAG_KERNEL_CODE = FLAG_READ | FLAG_EXECUTE;

    /**
     * @brief Fournisseur de trames physiques pour les tables intermediaires.
     *
     * Doit renvoyer une page de PAGE_SIZE octets alignee, ou 0 en cas d'echec.
     * Tant que le gestionnaire de memoire physique du noyau n'est pas en place,
     * la HAL utilise un allocateur de secours statique.
     */
    using FrameAllocator = PhysAddr (*)();

    /**
     * @brief Initialiser la MMU en reprenant les tables construites au demarrage.
     */
    bool Init(void);

    /**
     * @brief Remplacer l'allocateur de trames utilise pour les tables de pages.
     */
    void SetFrameAllocator(FrameAllocator allocator);

    /**
     * @brief Mapper `length` octets de memoire physique dans l'espace virtuel.
     * @param virtual_address  Adresse virtuelle de depart (alignee sur PAGE_SIZE).
     * @param physical_address Adresse physique de depart (alignee sur PAGE_SIZE).
     * @param length           Taille en octets, arrondie au multiple de PAGE_SIZE.
     * @returns `false` si les adresses sont mal alignees ou si l'allocation echoue.
     */
    bool Map(VirtAddr virtual_address, PhysAddr physical_address,
             std::size_t length, PageFlags flags);

    /**
     * @brief Supprimer la traduction de `length` octets a partir de `virtual_address`.
     */
    bool Unmap(VirtAddr virtual_address, std::size_t length);

    /**
     * @brief Modifier les attributs d'une plage deja mappee sans changer sa cible.
     */
    bool SetFlags(VirtAddr virtual_address, std::size_t length, PageFlags flags);

    /**
     * @brief Resoudre une adresse virtuelle.
     * @returns L'adresse physique correspondante, ou 0 si la page n'est pas mappee.
     */
    PhysAddr Translate(VirtAddr virtual_address);

    /**
     * @brief Invalider l'entree de TLB associee a `virtual_address`.
     */
    void FlushPage(VirtAddr virtual_address);

    /**
     * @brief Invalider integralement le TLB.
     */
    void FlushAll(void);

    /**
     * @brief Racine de la table de traduction active (CR3 / TTBR1_EL1).
     */
    PhysAddr RootTable(void);

    /**
     * @brief Nombre de trames consommees par les tables de pages depuis le boot.
     */
    std::size_t TableFramesUsed(void);

} /* namespace HAL::MMU */
