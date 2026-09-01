#pragma once

/**
 * @brief Interruptions inter-processeurs.
 *
 * ## Ce que c'est
 *
 * Le seul moyen qu'un coeur a d'obtenir quelque chose d'un autre. Tout le reste
 * du multi-coeur — invalidation de tampon de traduction, reveil d'un fil,
 * arret propre — se ramene a « faire executer une action à un autre coeur », et
 * c'est cette primitive qui le permet.
 *
 * ## Une raison, pas un message
 *
 * Un IPI ne transporte rien : il dit seulement « il y a quelque chose à faire de
 * cette nature ». Les donnees, s'il en faut, voyagent par la memoire partagee et
 * sont publiees *avant* l'envoi. C'est ce que fait le shootdown : la plage a
 * invalider est ecrite en memoire, puis l'IPI signale qu'elle est prete.
 *
 * Ce choix n'est pas une simplification. Un IPI porteur de donnees exigerait une
 * file par couple de coeurs, et la file deborderait — alors qu'une raison se
 * fusionne : recevoir deux fois « reordonnance-toi » revient à le recevoir une
 * fois.
 */

#include <cstddef>
#include <cstdint>

#include "cpu/cpu_id.hpp"

namespace kernel {

    /// Ce qu'un coeur peut demander à un autre.
    enum class IpiReason : std::uint8_t {
        /// Un fil est devenu executable : regarde ta file.
        Reschedule = 0,
        /// Des traductions ont change : invalide ce qu'on t'indique.
        TlbShootdown,
        /// Arrete-toi proprement.
        Stop,
        /// Sors de ta veille, sans autre raison.
        Wakeup,

        Count
    };

    inline constexpr std::size_t IPI_REASON_COUNT =
        static_cast<std::size_t>(IpiReason::Count);

    const char* Describe(IpiReason reason);

    /// Envoie un IPI à un coeur precis.
    void SendIpi(CpuId target, IpiReason reason);

    /// Envoie un IPI a tous les coeurs en ligne sauf celui qui appelle.
    void SendIpiOthers(IpiReason reason);

    /// Envoie un IPI a tous les coeurs en ligne, celui qui appelle compris.
    void SendIpiAll(IpiReason reason);

    /**
     * @brief Traite les raisons en attente sur le coeur courant.
     *
     * Appelee par le gestionnaire d'interruption, et **aussi depuis les boucles
     * d'attente active**. Cette seconde voie n'est pas un raffinement : sans
     * elle, un coeur qui attend un verrou les interruptions masquees ne
     * repondrait jamais à un shootdown, et le coeur qui l'attend tournerait
     * indefiniment. Voir §3.4.20.
     */
    void ServiceIpi();

    /// Action associee à une raison, installee par le module qui la traite.
    using IpiAction = void (*)();

    /**
     * @brief Installe le traitement d'une raison.
     *
     * Une seule action par raison : elles sont peu nombreuses et connues du
     * noyau seul. Une liste de souscripteurs n'apporterait rien qu'une
     * indirection de plus sur un chemin d'interruption.
     */
    void SetIpiAction(IpiReason reason, IpiAction action);

    /// Nombre d'IPI recus par le coeur courant, pour les diagnostics.
    [[nodiscard]] std::uint64_t IpiReceivedCount();

    /// Met en service la reception des IPI. A appeler une fois par coeur.
    bool InitialiseIpi();

} /* namespace kernel */
