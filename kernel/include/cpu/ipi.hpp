#pragma once

/**
 * @file ipi.hpp
 * @brief Interruptions inter-processeurs.
 *
 * ## Ce que c'est
 *
 * Le seul moyen qu'un cœur a d'obtenir quelque chose d'un autre. Tout le reste
 * du multi-cœur — invalidation de tampon de traduction, réveil d'un fil,
 * arrêt propre — se ramène à « faire exécuter une action à un autre cœur », et
 * c'est cette primitive qui le permet.
 *
 * ## Une raison, pas un message
 *
 * Un IPI ne transporte rien : il dit seulement « il y a quelque chose à faire de
 * cette nature ». Les données, s'il en faut, voyagent par la mémoire partagée et
 * sont publiées *avant* l'envoi. C'est ce que fait le shootdown : la plage à
 * invalider est écrite en mémoire, puis l'IPI signale qu'elle est prête.
 *
 * Ce choix n'est pas une simplification. Un IPI porteur de données exigerait une
 * file par couple de cœurs, et la file déborderait — alors qu'une raison se
 * fusionne : recevoir deux fois « réordonnance-toi » revient à le recevoir une
 * fois.
 */

#include <cstddef>
#include <cstdint>

#include "cpu/cpu_id.hpp"

namespace aura::kernel {

    /// Ce qu'un cœur peut demander à un autre.
    enum class IpiReason : std::uint8_t {
        /// Un fil est devenu exécutable : regarde ta file.
        Reschedule = 0,
        /// Des traductions ont changé : invalide ce qu'on t'indique.
        TlbShootdown,
        /// Arrête-toi proprement.
        Stop,
        /// Sors de ta veille, sans autre raison.
        Wakeup,

        Count
    };

    inline constexpr std::size_t IPI_REASON_COUNT =
        static_cast<std::size_t>(IpiReason::Count);

    const char* Describe(IpiReason reason);

    /// Envoie un IPI à un cœur précis.
    void SendIpi(CpuId target, IpiReason reason);

    /// Envoie un IPI à tous les cœurs en ligne sauf celui qui appelle.
    void SendIpiOthers(IpiReason reason);

    /// Envoie un IPI à tous les cœurs en ligne, celui qui appelle compris.
    void SendIpiAll(IpiReason reason);

    /**
     * @brief Traite les raisons en attente sur le cœur courant.
     *
     * Appelée par le gestionnaire d'interruption, et **aussi depuis les boucles
     * d'attente active**. Cette seconde voie n'est pas un raffinement : sans
     * elle, un cœur qui attend un verrou les interruptions masquées ne
     * répondrait jamais à un shootdown, et le cœur qui l'attend tournerait
     * indéfiniment. Voir §3.4.20.
     */
    void ServiceIpi();

    /// Action associée à une raison, installée par le module qui la traite.
    using IpiAction = void (*)();

    /**
     * @brief Installe le traitement d'une raison.
     *
     * Une seule action par raison : elles sont peu nombreuses et connues du
     * noyau seul. Une liste de souscripteurs n'apporterait rien qu'une
     * indirection de plus sur un chemin d'interruption.
     */
    void SetIpiAction(IpiReason reason, IpiAction action);

    /// Nombre d'IPI reçus par le cœur courant, pour les diagnostics.
    [[nodiscard]] std::uint64_t IpiReceivedCount();

    /// Met en service la réception des IPI. À appeler une fois par cœur.
    bool InitialiseIpi();

} /* namespace aura::kernel */