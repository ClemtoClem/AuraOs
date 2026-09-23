#include "plic.hpp"

#include "hal/io.hpp"

namespace riscv64::PLIC {

namespace {

    /// Cartographie des registres du PLIC (normalisée par la spécification).
    constexpr HAL::VirtAddr PRIORITY_BASE  = BASE + 0x0000'0000; ///< 4 octets par source
    constexpr HAL::VirtAddr ENABLE_BASE    = BASE + 0x0000'2000; ///< 1 bit par source
    constexpr HAL::VirtAddr THRESHOLD_BASE = BASE + 0x0020'0000;
    constexpr HAL::VirtAddr CLAIM_BASE     = BASE + 0x0020'0004;

    /// Écart entre deux contextes dans les blocs « enable » et « threshold ».
    constexpr std::uint64_t ENABLE_STRIDE    = 0x80;
    constexpr std::uint64_t THRESHOLD_STRIDE = 0x1000;

    /// Contexte superviseur du hart d'amorçage, calculé par Init.
    std::uint64_t g_context = 1;

    /**
     * @brief Calcule l'adresse du mot d'activation pour une source donnée.
     * @param source Identifiant de la source d'interruption.
     * @return Adresse virtuelle du mot d'activation.
     */
    HAL::VirtAddr EnableWord(std::uint32_t source) {
        return ENABLE_BASE + g_context * ENABLE_STRIDE + (source / 32) * 4;
    }

} /* namespace */

bool Init(std::uint64_t hart) {
    // Sur la machine `virt`, chaque hart expose deux contextes consécutifs :
    // le mode machine puis le mode superviseur.
    g_context = 2 * hart + 1;

    // Toutes les sources sont désarmées et remises à priorité nulle : le
    // firmware a pu en laisser d'actives derrière lui.
    for (std::uint32_t source = 1; source < MAX_SOURCES; ++source) {
        HAL::IO::MmioWrite32(PRIORITY_BASE + source * 4, 0);
    }
    for (std::uint32_t word = 0; word < MAX_SOURCES / 32; ++word) {
        HAL::IO::MmioWrite32(ENABLE_BASE + g_context * ENABLE_STRIDE + word * 4, 0);
    }

    // Seuil nul : aucune priorité n'est filtrée. Une valeur trop haute ferait
    // silencieusement disparaître toutes les interruptions.
    HAL::IO::MmioWrite32(THRESHOLD_BASE + g_context * THRESHOLD_STRIDE, 0);

    HAL::IO::Barrier();
    return true;
}

void Enable(std::uint32_t source) {
    if (source == SOURCE_NONE || source >= MAX_SOURCES) {
        return;
    }

    // Une source de priorité nulle reste inerte quoi qu'il arrive : l'armer
    // suppose donc de lui donner d'abord une priorité utile.
    if (HAL::IO::MmioRead32(PRIORITY_BASE + source * 4) == 0) {
        SetPriority(source, 1);
    }

    const HAL::VirtAddr word = EnableWord(source);
    HAL::IO::MmioWrite32(word, HAL::IO::MmioRead32(word) | (1u << (source % 32)));
    HAL::IO::Barrier();
}

void Disable(std::uint32_t source) {
    if (source == SOURCE_NONE || source >= MAX_SOURCES) {
        return;
    }

    const HAL::VirtAddr word = EnableWord(source);
    HAL::IO::MmioWrite32(word, HAL::IO::MmioRead32(word) & ~(1u << (source % 32)));
    HAL::IO::Barrier();
}

std::uint32_t Claim(void) {
    return HAL::IO::MmioRead32(CLAIM_BASE + g_context * THRESHOLD_STRIDE);
}

void Complete(std::uint32_t source) {
    HAL::IO::MmioWrite32(CLAIM_BASE + g_context * THRESHOLD_STRIDE, source);
}

void SetPriority(std::uint32_t source, std::uint32_t priority) {
    if (source == SOURCE_NONE || source >= MAX_SOURCES) {
        return;
    }
    HAL::IO::MmioWrite32(PRIORITY_BASE + source * 4, priority);
}

} /* namespace riscv64::PLIC */