#pragma once

/**
 * @brief Projection des registres de peripheriques.
 *
 * ## Pourquoi le type de memoire n'est pas negociable
 *
 * Un registre de peripherique n'est pas de la memoire. Le lire deux fois peut
 * rendre deux valeurs differentes ; l'ecrire declenche une action. Le traiter
 * comme de la RAM autorise le processeur a garder la valeur en cache, a
 * regrouper deux ecritures en une, ou a les reordonner — et le peripherique ne
 * verra jamais ce que le pilote croit lui avoir dit.
 *
 * Toute projection passe donc par MemoryType::Device, sans exception possible.
 *
 * ## Ecriture seule, appliquee par le compilateur
 *
 * Certains registres ne doivent jamais etre lus : le registre de donnees d'un
 * UART depile la FIFO de reception, celui d'acquittement d'un controleur
 * d'interruptions efface l'etat qu'on voulait consulter. Aucune des trois
 * architectures ne sait exprimer cela dans une entree de table de pages —
 * x86_64 n'a aucun bit pour interdire la lecture, RISC-V reserve l'encodage
 * R=0 W=1, et les bits AP d'AArch64 ne couvrent que RO et RW.
 *
 * L'interdiction est donc portee par l'accesseur, ou elle devient une erreur de
 * compilation : plus tot qu'une faute a l'execution, et sans coût.
 */

#include <cstddef>
#include <cstdint>

#include "hal/io.hpp"
#include "memory/core/memory_attributes.hpp"
#include "memory/core/memory_error.hpp"
#include "memory/core/page.hpp"
#include "memory/vmm/kernel_space.hpp"

namespace kernel::memory {

    /**
     * @brief Registre accessible en lecture et en ecriture.
     *
     * `volatile` garantit que chaque acces atteint réellement le materiel : sans
     * lui, le compilateur supprimerait une lecture dont il croit connaitre le
     * resultat, ou fusionnerait deux ecritures successives.
     */
    template <typename T>
    class Register {
    public:
        constexpr explicit Register(VirtualAddress address)
            : m_pointer(reinterpret_cast<volatile T*>(
                  static_cast<std::uintptr_t>(address.Value()))) {}

        [[nodiscard]] T Read() const { return *m_pointer; }
        void Write(T value) const { *m_pointer = value; }

        [[nodiscard]] operator T() const { return Read(); }
        void operator=(T value) const { Write(value); }

    private:
        volatile T* m_pointer;
    };

    /**
     * @brief Registre dont la lecture est interdite à la compilation.
     *
     * @code
     * WriteOnly<std::uint8_t> emission{uart + 0};
     * emission = 'A';                    // compile
     * std::uint8_t c = emission;         // erreur de compilation
     * @endcode
     *
     * L'absence d'operateur de conversion et de methode Read n'est pas un oubli :
     * c'est tout le mecanisme.
     */
    template <typename T>
    class WriteOnly {
    public:
        constexpr explicit WriteOnly(VirtualAddress address)
            : m_pointer(reinterpret_cast<volatile T*>(
                  static_cast<std::uintptr_t>(address.Value()))) {}

        void Write(T value) const { *m_pointer = value; }
        void operator=(T value) const { Write(value); }

    private:
        volatile T* m_pointer;
    };

    /**
     * @brief Registre dont l'ecriture est interdite à la compilation.
     *
     * Symetrique du precedent : registres d'état, identifiants materiels,
     * compteurs. Ecrire dedans est au mieux sans effet, au pire destructeur.
     */
    template <typename T>
    class ReadOnly {
    public:
        constexpr explicit ReadOnly(VirtualAddress address)
            : m_pointer(reinterpret_cast<const volatile T*>(
                  static_cast<std::uintptr_t>(address.Value()))) {}

        [[nodiscard]] T Read() const { return *m_pointer; }
        [[nodiscard]] operator T() const { return Read(); }

    private:
        const volatile T* m_pointer;
    };

    /**
     * @brief Plage de registres projetee dans l'espace du noyau.
     *
     * Propriete : la region possede sa projection, jamais les trames — celles-ci
     * appartiennent au peripherique. Sa destruction demappe sans rien liberer.
     */
    class MmioRegion {
    public:
        constexpr MmioRegion() = default;

        MmioRegion(const MmioRegion&)            = delete;
        MmioRegion& operator=(const MmioRegion&) = delete;

        MmioRegion(MmioRegion&& other) noexcept { Adopt(other); }

        MmioRegion& operator=(MmioRegion&& other) noexcept {
            if (this != &other) {
                Release();
                Adopt(other);
            }
            return *this;
        }

        ~MmioRegion() { Release(); }

        [[nodiscard]] bool IsValid() const { return !m_range.IsEmpty(); }
        [[nodiscard]] VirtualAddress Base() const { return m_range.Start(); }
        [[nodiscard]] std::uint64_t Bytes() const { return m_range.Length(); }
        [[nodiscard]] PhysicalAddress Physical() const { return m_physical; }

        /// Accesseur en lecture et ecriture sur un registre de la plage.
        template <typename T>
        [[nodiscard]] Register<T> At(std::uint64_t offset) const {
            KERNEL_REQUIRE(offset + sizeof(T) <= m_range.Length(),
                           "MmioRegion : registre hors de la plage projetee");
            return Register<T>{m_range.Start() + offset};
        }

        template <typename T>
        [[nodiscard]] WriteOnly<T> WriteOnlyAt(std::uint64_t offset) const {
            KERNEL_REQUIRE(offset + sizeof(T) <= m_range.Length(),
                           "MmioRegion : registre hors de la plage projetee");
            return WriteOnly<T>{m_range.Start() + offset};
        }

        template <typename T>
        [[nodiscard]] ReadOnly<T> ReadOnlyAt(std::uint64_t offset) const {
            KERNEL_REQUIRE(offset + sizeof(T) <= m_range.Length(),
                           "MmioRegion : registre hors de la plage projetee");
            return ReadOnly<T>{m_range.Start() + offset};
        }

        /// Garantit que toutes les ecritures precedentes ont atteint le materiel.
        void Barrier() const { HAL::IO::Barrier(); }

        friend MemoryResult<MmioRegion> MapDevice(PhysicalAddress, std::uint64_t,
                                                  const char*);

    private:
        void Adopt(MmioRegion& other) {
            m_range     = other.m_range;
            m_vma_start = other.m_vma_start;
            m_physical  = other.m_physical;
            other.m_range = VirtualRange{};
        }

        void Release();

        /// Plage rendue a l'appelant : elle porte le decalage du registre dans
        /// sa page, et ne coincide donc pas avec le debut de la zone.
        VirtualRange m_range{};

        /// Debut de la zone declaree dans l'espace d'adressage. C'est cette
        /// adresse — alignee sur une page — que le demappage exige.
        VirtualAddress  m_vma_start{};
        PhysicalAddress m_physical{};
    };

    /**
     * @brief Projette une plage de registres dans l'espace du noyau.
     *
     * La plage physique est alignee vers l'exterieur : un registre situe au
     * milieu d'une page rend la page entiere accessible, faute de granularite
     * plus fine dans les tables.
     *
     * @param label Nom affiche par le gestionnaire de fautes si un acces
     *              deborde ; sans lui, seul un numero apparaitrait.
     */
    [[nodiscard]] MemoryResult<MmioRegion> MapDevice(PhysicalAddress physical,
                                                     std::uint64_t bytes,
                                                     const char* label = "mmio");

} /* namespace kernel::memory */
