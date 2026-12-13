#pragma once

/**
 * @file class.hpp
 * @brief Classification des périphériques, indépendante de leur pilote.
 *
 * ## Pourquoi une classe, en plus du pilote
 * Un pilote sait *comment* parler à un matériel ; il ne dit pas *à quoi* ce
 * matériel sert. La distinction devient nécessaire dès qu'on veut :
 *   - trouver le premier disque sans connaître son pilote ;
 *   - suspendre tous les périphériques d'une catégorie ;
 *   - présenter l'arbre des périphériques par fonction plutôt que par bus ;
 *   - écrire un pilote générique de classe, qui s'apparie sur la fonction.
 *
 * La classe est donc une propriété du **périphérique**, renseignée par le bus
 * quand il la connaît (classe PCI) ou par le pilote quand il la découvre.
 * `Device::Class()` combine les deux sans stocker de doublon.
 *
 * ## Un vocabulaire fermé, mais extensible
 * L'énumération couvre les fonctions qu'un noyau personnel rencontre. Ajouter
 * une valeur ne casse aucun pilote : `Generic` reste le défaut, et les
 * sélecteurs par classe ignorent ce qu'ils ne connaissent pas.
 */

#include <cstdint>

namespace aura::kernel::dev {

    /// Fonction d'un périphérique, du point de vue du système.
    enum class DeviceClass : std::uint8_t {
        Generic,             ///< Non classé, ou classe inconnue du bus.
        Block,               ///< Support adressé par blocs : disque, carte.
        Stream,              ///< Flux d'octets : console, RNG, port série.
        Network,             ///< Carte réseau.
        Display,             ///< Contrôleur graphique ou framebuffer.
        Input,               ///< Clavier, souris, tablette.
        Audio,               ///< Sortie ou entrée sonore.
        Clock,               ///< Horloge temps réel, minuteur.
        Bus,                 ///< Pont, contrôleur de bus, racine.
        Memory,              ///< Contrôleur mémoire ou support fixe.
        InterruptController, ///< PIC, APIC, GIC, PLIC.
        Other,               ///< Fonction connue, hors des catégories ci-dessus.
    };

    /// Nom lisible, pour le journal et le shell.
    const char* Describe(DeviceClass device_class);

    /// `true` si la classe désigne un support de stockage.
    [[nodiscard]] constexpr bool IsStorage(DeviceClass device_class) {
        return device_class == DeviceClass::Block;
    }

    /// `true` si la classe désigne un flux d'octets.
    [[nodiscard]] constexpr bool IsStream(DeviceClass device_class) {
        return device_class == DeviceClass::Stream;
    }

    /**
     * @brief Classe déduite du code de classe PCI.
     *
     * La table est volontairement grossière : elle sert à orienter un pilote
     * générique, pas à remplacer l'identité constructeur-modèle. Un code
     * inconnu rend `Generic`, jamais une classe inventée.
     */
    [[nodiscard]] DeviceClass ClassifyPci(std::uint8_t class_code);

} // namespace aura::kernel::dev
