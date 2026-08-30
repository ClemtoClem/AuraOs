#include "memory/mmio/mmio_mapping.hpp"

namespace kernel::memory {

void MmioRegion::Release() {
    if (m_range.IsEmpty()) {
        return;
    }

    // La zone est retiree de l'espace d'adressage, mais aucune trame n'est
    // liberee : elles appartiennent au peripherique, pas au noyau. C'est
    // exactement ce que garantit un support BackingKind::Physical.
    (void)KernelSpace().Unmap(m_vma_start);
    m_range = VirtualRange{};
}

MemoryResult<MmioRegion> MapDevice(PhysicalAddress physical, std::uint64_t bytes,
                                   const char* label) {
    if (bytes == 0) {
        return lib::Err(MemoryError::InvalidRange);
    }
    if (!KernelSpace().IsReady()) {
        return lib::Err(MemoryError::InvalidState);
    }

    // Vers l'exterieur : un registre au milieu d'une page impose de projeter la
    // page entiere, les tables n'ayant pas de granularite plus fine.
    const PhysicalRange aligned =
        PhysicalRange::FromLength(physical, bytes).AlignedOutward(Page::SIZE);

    const auto range = KernelSpace().Map(aligned.Length(), Attributes::DeviceRegisters,
                                         MemoryBacking::Fixed(aligned.Start()),
                                         Page::SIZE, label);
    if (range.IsError()) {
        return lib::Err(range.Error());
    }

    MmioRegion region;
    // Le decalage du registre dans sa page est reporte sur l'adresse rendue :
    // l'appelant retrouve exactement ce qu'il a demande, page alignee ou non.
    const std::uint64_t offset = physical.Value() - aligned.Start().Value();

    region.m_range     = VirtualRange::FromLength(range.Value().Start() + offset, bytes);
    region.m_vma_start = range.Value().Start();
    region.m_physical  = physical;

    return lib::Ok(static_cast<MmioRegion&&>(region));
}

} /* namespace kernel::memory */
