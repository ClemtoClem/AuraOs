#include "memory/dma/dma_allocator.hpp"

#include "kernel/memory.hpp"

namespace kernel::memory {

namespace {

    DmaAllocator g_dma;

} /* namespace */

void DmaBuffer::Release() {
    if (m_allocator == nullptr || !m_region.IsValid()) {
        return;
    }

    // Retirer la visibilite avant de rendre les trames : l'ordre inverse
    // laisserait un peripherique capable d'ecrire dans de la memoire
    // redistribuee a quelqu'un d'autre.
    (void)SystemIommu::Unmap(m_device, m_size);

    m_allocator->Free(m_region);
    m_region = ContiguousRegion{};
    m_size   = 0;
}

MemoryResult<DmaBuffer> DmaAllocator::Allocate(std::uint64_t bytes,
                                               const DmaConstraints& constraints) {
    if (!m_contiguous.IsReady()) {
        return lib::Err(MemoryError::InvalidState);
    }
    if (bytes == 0) {
        return lib::Err(MemoryError::InvalidRange);
    }
    if (!constraints.contiguous && !SystemIommu::IsPresent()) {
        // Sans IOMMU, un tampon disperse ferait ecrire le controleur au-dela de
        // sa premiere page. Refuser vaut mieux que servir quelque chose
        // d'inutilisable.
        return lib::Err(MemoryError::InvalidState);
    }

    PhysicalAllocationConstraints physical{};
    physical.alignment   = constraints.alignment;
    physical.max_address = constraints.max_address;
    physical.contiguous  = true;

    // La zone decoule de la portee du controleur : la demander explicitement
    // evite de tirer une plage haute pour la rendre aussitot.
    physical.zone = ZoneOf(constraints.max_address);

    const auto region = m_contiguous.Allocate(PagesFor(bytes), physical);
    if (region.IsError()) {
        return lib::Err(region.Error());
    }

    const auto device = SystemIommu::Map(region.Value().physical, bytes);
    if (device.IsError()) {
        m_contiguous.Free(region.Value());
        return lib::Err(device.Error());
    }

    DmaBuffer buffer;
    buffer.m_allocator = &m_contiguous;
    buffer.m_region    = region.Value();
    buffer.m_device    = device.Value();
    buffer.m_size      = bytes;
    buffer.m_direction = constraints.direction;

    // Un tampon neuf est remis a zero : sans cela, il exposerait au peripherique
    // ce que son precedent proprietaire y avait laisse.
    memset(buffer.Data(), 0, bytes);

    return lib::Ok(static_cast<DmaBuffer&&>(buffer));
}

DmaAllocator& Dma() {
    return g_dma;
}

MemoryStatus InitialiseDma(PhysicalMemoryManager& frames) {
    if (g_dma.IsReady()) {
        return lib::Err(MemoryError::InvalidState);
    }
    g_dma.Bind(frames);
    return {};
}

} /* namespace kernel::memory */
