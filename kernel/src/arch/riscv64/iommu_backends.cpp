/**
 * @file iommu_backends.cpp
 * @brief Unités de remappage candidates sur cette architecture.
 *
 * Aucune pour l'instant : le gestionnaire retombe sur `NoIommu`, et le noyau
 * fonctionne comme sur une machine qui n'en a pas.
 */
#include "arch/current_iommu.hpp"

namespace arch {

const aura::kernel::memory::IommuOps* const* IommuBackends(std::size_t& count) {
    count = 0;
    return nullptr;
}

} /* namespace arch */
