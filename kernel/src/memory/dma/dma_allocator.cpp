#include "memory/dma/dma_allocator.hpp"

#include "kernel/memory.hpp"

namespace aura::kernel::memory {

namespace {

    DmaAllocator g_dma;

} /* namespace */

void DmaBuffer::Release() {
    if (m_allocator == nullptr || !m_region.IsValid()) {
        return;
    }

    // Retirer la visibilité avant de rendre les trames : l'ordre inverse
    // laisserait un périphérique capable décrire dans de la mémoire
    // redistribuée a quelqu'un d'autre.
    if (m_domain != nullptr) {
        (void)m_domain->Unmap(m_device, AlignUp(m_size, Page::SIZE));
        m_domain->Release(m_device, m_size);
        m_domain = nullptr;
    }

    m_allocator->Free(m_region);
    m_region = ContiguousRegion{};
    m_size   = 0;
}

namespace {

    /**
     * @brief Rend une région physique visible d'un périphérique, et dit a
     *        quelle adresse il devra l'atteindre.
     *
     * Sans IOMMU, la réponse est l'adresse physique elle-meme : c'est ce que le
     * contrôleur émettra sur le bus, et il n'y a rien a programmer.
     *
     * Avec IOMMU, il faut reserver une adresse dans le domaine puis y poser la
     * traduction. Les droits ne sont pas choisis : ils découlent du sens du
     * transfert, ce qui supprime la possibilité meme d'en accorder plus que
     * nécessaire.
     */
    [[nodiscard]] MemoryResult<DeviceAddress> Publish(IommuDomain* domain,
                                                      const ContiguousRegion& region,
                                                      std::uint64_t bytes,
                                                      const DmaConstraints& constraints) {
        if (domain == nullptr) {
            return lib::Ok(DeviceAddress{region.physical.Value()});
        }

        const auto device = domain->Reserve(bytes, constraints.alignment);
        if (device.IsError()) {
            return lib::Err(device.Error());
        }

        const auto status =
            domain->Map(device.Value(), region.physical, AlignUp(bytes, Page::SIZE),
                        PermissionsFor(constraints.direction));

        if (status.IsError()) {
            // Rendre l'adresse réservée : la garder fuirait une plage de
            // l'espace du périphérique a chaque échec.
            domain->Release(device.Value(), bytes);
            return lib::Err(status.Error());
        }

        return lib::Ok(device.Value());
    }

} /* namespace */

MemoryResult<DmaBuffer> DmaAllocator::AllocateFor(IommuDomain& domain,
                                                  std::uint64_t bytes,
                                                  const DmaConstraints& constraints) {
    IommuDomain* const previous = m_domain;
    m_domain = &domain;
    auto buffer = Allocate(bytes, constraints);
    m_domain = previous;
    return buffer;
}

MemoryResult<DmaBuffer> DmaAllocator::Allocate(std::uint64_t bytes,
                                               const DmaConstraints& constraints) {
    if (!m_contiguous.IsReady()) {
        return lib::Err(MemoryError::InvalidState);
    }
    if (bytes == 0) {
        return lib::Err(MemoryError::InvalidRange);
    }
    if (!constraints.contiguous && !Iommu().IsPresent()) {
        // Sans IOMMU, un tampon disperse ferait écrire le contrôleur au-delà de
        // sa première page. Refuser vaut mieux que servir quelque chose
        // d'inutilisable.
        return lib::Err(MemoryError::InvalidState);
    }

    PhysicalAllocationConstraints physical{};
    physical.alignment   = constraints.alignment;
    physical.max_address = constraints.max_address;
    physical.contiguous  = true;

    // La zone découle de la portée du contrôleur : la demander explicitement
    // évite de tirer une plage haute pour la rendre aussitôt.
    physical.zone = ZoneOf(constraints.max_address);
    const auto region = m_contiguous.Allocate(PagesFor(bytes), physical);
    if (region.IsError()) {
        return lib::Err(region.Error());
    }

    const auto device = Publish(m_domain, region.Value(), bytes, constraints);
    if (device.IsError()) {
        m_contiguous.Free(region.Value());
        return lib::Err(device.Error());
    }

    DmaBuffer buffer;
    buffer.m_allocator = &m_contiguous;
    buffer.m_domain    = m_domain;
    buffer.m_region    = region.Value();
    buffer.m_device    = device.Value();
    buffer.m_size      = bytes;
    buffer.m_direction = constraints.direction;

    // Un tampon neuf est remis a zéro : sans cela, il exposerait au périphérique
    // ce que son précédent propriétaire y avait laisse.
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

    // Avec une IOMMU, les tampons du noyau ont besoin d'un domaine. Ce n'est
    // **pas** le domaine de repli : celui-ci doit rester vide, c'est toute la
    // valeur de la fermeture par défaut. Un domaine dédie porte les traductions
    // des tampons que les pilotes demanderont, et reste inaccessible tant
    // qu'aucun périphérique n'y est rattache.
    if (Iommu().IsPresent()) {
        const auto domain = Iommu().CreateDomain();
        if (domain.IsError()) {
            return lib::Err(domain.Error());
        }
        g_dma.AdoptDomain(*domain.Value());
    }

    return {};
}

} /* namespace aura::kernel::memory */
