#pragma once

/**
 * @brief Description generique d'une faute de page.
 *
 * Les trois architectures rapportent la meme information par des voies
 * completement differentes : un code d'erreur empile sur x86_64, le registre de
 * syndrome ESR_EL1 sur AArch64, la cause de trappe scause sur RISC-V. Chaque
 * backend traduit sa forme vers celle-ci, et le gestionnaire generique n'a plus
 * a savoir laquelle.
 */

#include <cstdint>

#include "memory/core/address.hpp"

namespace kernel::memory {

    /// Nature de l'acces qui a fait fauter.
    enum class AccessType : std::uint8_t {
        Read,
        Write,
        Execute,
    };

    /// Pourquoi l'acces a echoue.
    enum class FaultReason : std::uint8_t {
        /// Aucune traduction n'existe. C'est le cas d'une allocation paresseuse
        /// ou d'une pile qui grandit.
        NotPresent,
        /// La traduction existe mais interdit cet acces. C'est le cas d'une
        /// ecriture sur une page partagee en Copy-on-Write.
        ProtectionViolation,
        /// L'entree contient des bits reserves non nuls : la table est corrompue.
        MalformedEntry,
        /// L'architecture n'a pas su preciser davantage.
        Unknown,
    };

    struct PageFault {
        /// Adresse dont la traduction a echoue.
        VirtualAddress address{};

        AccessType  access = AccessType::Read;
        FaultReason reason = FaultReason::Unknown;

        /// `true` si la faute vient du mode utilisateur.
        bool user = false;

        /// Adresse de l'instruction fautive.
        std::uint64_t instruction = 0;
    };

    const char* Describe(AccessType access);
    const char* Describe(FaultReason reason);

} /* namespace kernel::memory */
