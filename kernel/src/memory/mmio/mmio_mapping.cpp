#include "memory/mmio/mmio_mapping.hpp"

namespace aura::kernel::memory {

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
                                   const char* label, MemoryAttributes attributes) {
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

    // Priorite a l'identite : un peripherique projete a son adresse physique
    // evite d'ajouter un alias dans la fenetre d'allocation du noyau. Si la
    // plage est deja occupee (MMIO bas, par exemple), on retombe sur une
    // allocation ordinaire.
    const VirtualRange identity = VirtualRange::FromBounds(
        VirtualAddress{aligned.Start().Value()},
        VirtualAddress{aligned.End().Value()});
    auto range = KernelSpace().MapAt(identity, attributes,
                                     MemoryBacking::Fixed(aligned.Start()),
                                     VmaFlag::Fixed, label);
    VirtualRange mapped_range = identity;
    if (range.IsError()) {
        const auto fallback = KernelSpace().Map(
            aligned.Length(), attributes,
            MemoryBacking::Fixed(aligned.Start()), Page::SIZE, label);
        if (fallback.IsError()) {
            return lib::Err(fallback.Error());
        }
        mapped_range = fallback.Value();
    }

    MmioRegion region;
    // Le decalage du registre dans sa page est reporte sur l'adresse rendue :
    // l'appelant retrouve exactement ce qu'il a demande, page alignee ou non.
    const std::uint64_t offset = physical.Value() - aligned.Start().Value();

    region.m_range     = VirtualRange::FromLength(mapped_range.Start() + offset, bytes);
    region.m_vma_start = mapped_range.Start();
    region.m_physical  = physical;

    return lib::Ok(static_cast<MmioRegion&&>(region));
}

} /* namespace aura::kernel::memory */
