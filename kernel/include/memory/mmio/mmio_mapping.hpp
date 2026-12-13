#pragma once

/**
 * @brief Projection des registres de périphériques.
 *
 * ## Pourquoi le type de mémoire n'est pas négociable
 * Un registre de périphérique n'est pas de la mémoire. Le lire deux fois peut
 * rendre deux valeurs différentes ; l'écrire déclenche une action. Le traiter
 * comme de la RAM autorise le processeur à garder la valeur en cache, à
 * regrouper deux écritures en une, ou à les réordonner — et le périphérique ne
 * verra jamais ce que le pilote croit lui avoir dit.
 *
 * Toute projection de registres passe donc par MemoryType::Device. Une surface
 * graphique fait exception explicitement : elle demande `Framebuffer`
 * (write-combining) parce qu'elle est ecrite en masse et jamais relue par le
 * processeur, mais elle reste projetee par le meme chemin.
 *
 * ## Écriture seule, appliquée par le compilateur
 * Certains registres ne doivent jamais être lus : le registre de données d'un
 * UART dépile la FIFO de réception, celui d'acquittement d'un contrôleur
 * d'interruptions efface l'état qu'on voulait consulter. Aucune des trois
 * architectures ne sait exprimer cela dans une entrée de table de pages —
 * x86_64 n'a aucun bit pour interdire la lecture, RISC-V réserve l'encodage
 * R=0 W=1, et les bits AP d'AArch64 ne couvrent que RO et RW.
 *
 * L'interdiction est donc portée par l'accesseur, ou elle devient une erreur de
 * compilation : plus tôt qu'une faute à l'exécution, et sans coût.
 */

#include <cstddef>
#include <cstdint>

#include "hal/io.hpp"
#include "memory/core/memory_attributes.hpp"
#include "memory/core/memory_error.hpp"
#include "memory/core/page.hpp"
#include "memory/vmm/kernel_space.hpp"

namespace aura::kernel::memory {

    /**
     * @brief Registre accessible en lecture et en écriture.
     * `volatile` garantit que chaque accès atteint réellement le matériel : sans
     * lui, le compilateur supprimerait une lecture dont il croit connaître le
     * résultat, ou fusionnerait deux écritures successives.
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
     * @code
     * WriteOnly<std::uint8_t> émission{uart + 0};
     * émission = 'A';                    // compile
     * std::uint8_t c = émission;         // erreur de compilation
     * @endcode
     * L'absence d'opérateur de conversion et de méthode Read n'est pas un oubli :
     * c'est tout le mécanisme.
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
     * @brief Registre dont l'écriture est interdite à la compilation.
     * Symétrique du précédent : registres d'état, identifiants matériels,
     * compteurs. Écrire dedans est au mieux sans effet, au pire destructeur.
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
     * @brief Plage de registres projetée dans l'espace du noyau.
     * Propriété : la région possède sa projection, jamais les trames — celles-ci
     * appartiennent au périphérique. Sa destruction démappe sans rien libérer.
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

        // Accesseur en lecture et écriture sur un registre de la plage.
        template <typename T>
        [[nodiscard]] Register<T> At(std::uint64_t offset) const {
            KERNEL_REQUIRE(offset + sizeof(T) <= m_range.Length(),
                           "MmioRegion : registre hors de la plage projetée");
            return Register<T>{m_range.Start() + offset};
        }

        template <typename T>
        [[nodiscard]] WriteOnly<T> WriteOnlyAt(std::uint64_t offset) const {
            KERNEL_REQUIRE(offset + sizeof(T) <= m_range.Length(),
                           "MmioRegion : registre hors de la plage projetée");
            return WriteOnly<T>{m_range.Start() + offset};
        }

        template <typename T>
        [[nodiscard]] ReadOnly<T> ReadOnlyAt(std::uint64_t offset) const {
            KERNEL_REQUIRE(offset + sizeof(T) <= m_range.Length(),
                           "MmioRegion : registre hors de la plage projetée");
            return ReadOnly<T>{m_range.Start() + offset};
        }

        // Garantit que toutes les écritures précédentes ont atteint le matériel.
        void Barrier() const { HAL::IO::Barrier(); }

        friend MemoryResult<MmioRegion> MapDevice(PhysicalAddress, std::uint64_t,
                                                  const char*, MemoryAttributes);

    private:
        void Adopt(MmioRegion& other) {
            m_range     = other.m_range;
            m_vma_start = other.m_vma_start;
            m_physical  = other.m_physical;
            other.m_range = VirtualRange{};
        }

        void Release();

        // Plage rendue à l'appelant : elle porte le décalage du registre dans
        // sa page, et ne coïncide donc pas avec le début de la zone.
        VirtualRange m_range{};

        // Début de la zone déclarée dans l'espace d'adressage. C'est cette
        // adresse — alignée sur une page — que le démappage exige.
        VirtualAddress  m_vma_start{};
        PhysicalAddress m_physical{};
    };

    /**
     * @brief Projette une plage de registres dans l'espace du noyau.
     * La plage physique est alignée vers l'extérieur : un registre situé au
     * milieu d'une page rend la page entière accessible, faute de granularité
     * plus fine dans les tables.
     *
     * @param label Nom affiché par le gestionnaire de fautes si un accès
     *              déborde ; sans lui, seul un numéro apparaîtrait.
     * @param attributes Type memoire de la projection. Les registres gardent
     *              `DeviceRegisters` ; une surface graphique peut demander
     *              `Framebuffer` (write-combining) sans etre prise pour un
     *              registre.
     */
    [[nodiscard]] MemoryResult<MmioRegion> MapDevice(
        PhysicalAddress physical, std::uint64_t bytes,
        const char* label = "mmio",
        MemoryAttributes attributes = Attributes::DeviceRegisters);

}
 // namespace aura::kernel::memory
