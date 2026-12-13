#include "lib/crc32.hpp"

#include "arch/current_crc32.hpp"

namespace aura::kernel::lib {

namespace {

    /// CRC-32C sous forme réfléchie : le polynôme lu à l'envers, bit de poids
    /// fort en tête, parce que le registre se décale vers la droite.
    constexpr std::uint32_t POLYNOMIAL = 0x82F6'3B78u;

    /**
     * @brief Table du chemin logiciel : un octet consommé par tour.
     *
     * Chaque entrée est le reste de la division du polynôme `index · x^32` par
     * le polynôme générateur — autrement dit, ce que huit décalages successifs
     * auraient produit. La table remplace donc huit itérations par une lecture,
     * au prix d'un kilo-octet de `.rodata`.
     *
     * Elle est bâtie à la **compilation** : le noyau n'exécute aucun
     * constructeur statique, et une table calculée au démarrage serait une
     * dépendance d'initialisation de plus à ordonner.
     */
    struct Table {
        std::uint32_t entries[256]{};

        constexpr Table() {
            for (std::uint32_t index = 0; index < 256; ++index) {
                std::uint32_t remainder = index;

                for (int bit = 0; bit < 8; ++bit) {
                    // Le bit sortant décide : s'il vaut un, le reste doit être
                    // corrigé par le polynôme.
                    const bool carry = (remainder & 1u) != 0;
                    remainder >>= 1;
                    if (carry) {
                        remainder ^= POLYNOMIAL;
                    }
                }

                entries[index] = remainder;
            }
        }
    };

    constexpr Table TABLE{};

    /**
     * @brief Ce que le module a décidé d'emprunter.
     *
     * Faux tant qu'`InitialiseCrc32` n'a pas eu lieu : le chemin logiciel est le
     * repli **et** l'état initial. Une somme calculée avant la détection est
     * donc plus lente, jamais fausse.
     */
    bool g_accelerated = false;

    [[nodiscard]] std::uint32_t SoftwareUpdate(std::uint32_t crc,
                                               const std::uint8_t* data,
                                               std::size_t length) {
        while (length != 0) {
            // L'octet entrant se mêle au bas du registre, et l'octet ainsi formé
            // indexe la table ; le reste du registre glisse de huit rangs.
            crc = TABLE.entries[(crc ^ *data) & 0xFFu] ^ (crc >> 8);

            ++data;
            --length;
        }

        return crc;
    }

} /* namespace */

bool InitialiseCrc32(void) {
    g_accelerated = arch::Crc32::IsAvailable();
    return g_accelerated;
}

const char* Crc32Backend(void) {
    return g_accelerated ? arch::Crc32::Name() : "table logicielle (256 entrees)";
}

bool Crc32IsAccelerated(void) {
    return g_accelerated;
}

std::uint32_t Crc32Update(std::uint32_t crc, const void* data, std::size_t length) {
    if (data == nullptr || length == 0) {
        return crc;
    }

    const auto* bytes = static_cast<const std::uint8_t*>(data);

    // Le branchement est à l'échelle du tampon, pas de l'octet : son coût se
    // dilue dès la première dizaine d'octets, et le mesurer serait difficile.
    return g_accelerated ? arch::Crc32::Update(crc, bytes, length)
                         : SoftwareUpdate(crc, bytes, length);
}

std::uint32_t Crc32(const void* data, std::size_t length) {
    return Crc32Finish(Crc32Update(CRC32_SEED, data, length));
}

std::uint32_t Crc32SoftwareUpdate(std::uint32_t crc, const void* data,
                                  std::size_t length) {
    if (data == nullptr || length == 0) {
        return crc;
    }
    return SoftwareUpdate(crc, static_cast<const std::uint8_t*>(data), length);
}

std::uint32_t Crc32Software(const void* data, std::size_t length) {
    return Crc32Finish(Crc32SoftwareUpdate(CRC32_SEED, data, length));
}

} /* namespace aura::kernel::lib */
