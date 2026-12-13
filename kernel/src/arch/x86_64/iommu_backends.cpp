/**
 * @file iommu_backends.cpp
 * @brief Unités de remappage candidates sur x86_64.
 *
 * Deux constructeurs, un seul binaire. Le `#if` d'architecture ne suffit donc
 * pas : une même image démarre sur une machine Intel comme sur une machine AMD,
 * et seule la lecture des tables du firmware — `DMAR` d'un côté, `IVRS` de
 * l'autre — dira laquelle est présente.
 *
 * L'ordre est celui de l'essai. Il est sans conséquence ici : les deux tables
 * ne coexistent pas sur une machine réelle, et chaque `Probe` commence par
 * vérifier que la sienne existe.
 */
#include "amdvi.hpp"
#include "arch/current_iommu.hpp"
#include "vtd.hpp"

namespace arch {

namespace {

    using aura::kernel::memory::IommuOps;

    constexpr const IommuOps* CANDIDATES[] = {
        &::x86_64::Vtd::OPS,
        &::x86_64::AmdVi::OPS,
    };

} /* namespace */

const IommuOps* const* IommuBackends(std::size_t& count) {
    count = sizeof(CANDIDATES) / sizeof(CANDIDATES[0]);
    return CANDIDATES;
}

} /* namespace arch */