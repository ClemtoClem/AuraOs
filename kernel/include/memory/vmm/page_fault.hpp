#pragma once

/**
 * @brief Description générique d'une faute de page.
 *
 * Les trois architectures rapportent la même information par des voies
 * complètement différentes : un code d'erreur empilé sur x86_64, le registre de
 * syndrome ESR_EL1 sur AArch64, la cause de trappe scause sur RISC-V. Chaque
 * backend traduit sa forme vers celle-ci, et le gestionnaire générique n'a plus
 * à savoir laquelle.
 */

#include <cstdint>

#include "memory/core/address.hpp"

namespace aura::kernel::memory {

    // Nature de l'accès qui a fait fauter.
    enum class AccessType : std::uint8_t {
        Read,
        Write,
        Execute,
    };

    // Pourquoi l'accès a échoué.
    enum class FaultReason : std::uint8_t {
        // Aucune traduction n'existe. C'est le cas d'une allocation paresseuse
        // ou d'une pile qui grandit.
        NotPresent,
        // La traduction existe mais interdit cet accès. C'est le cas d'une
        // écriture sur une page partagée en Copy-on-Write.
        ProtectionViolation,
        // L'entrée contient des bits réservés non nuls : la table est corrompue.
        MalformedEntry,
        // L'architecture n'a pas su préciser davantage.
        Unknown,
    };

    struct PageFault {
        // Adresse dont la traduction a échoué.
        VirtualAddress address{};
        AccessType access = AccessType::Read;
        FaultReason reason = FaultReason::Unknown;

        // `true` si la faute vient du mode utilisateur.
        bool user = false;
        // Adresse de l'instruction fautive.
        std::uint64_t instruction = 0;
    };

    const char* Describe(AccessType access);
    const char* Describe(FaultReason reason);

} /* namespace aura::kernel::memory */