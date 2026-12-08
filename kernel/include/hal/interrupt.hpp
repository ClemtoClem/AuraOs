#pragma once

/**
 * @brief Abstraction du controleur d'interruptions (PIC/APIC sur x86, GIC sur ARM).
 */

#include "types.hpp"

namespace HAL::Interrupt {

    /// Nombre de vecteurs geres par la HAL (exceptions CPU + lignes materielles).
    constexpr std::size_t VECTOR_COUNT = 256;

    /**
     * @brief Etat du processeur au moment de l'interruption, normalise.
     *
     * Les champs varient de sens d'une architecture a l'autre : ils sont la pour
     * le diagnostic (panic, debug) et pour permettre à un ordonnanceur de
     * reprendre l'execution, pas pour etre interpretes de maniere portable.
     */
    struct Frame {
        std::uint64_t vector;        ///< Numero de vecteur / d'exception.
        std::uint64_t error_code;    ///< Code d'erreur materiel (ESR_EL1 sur ARM).
        std::uint64_t instruction;   ///< RIP / ELR_EL1.
        std::uint64_t stack_pointer; ///< RSP / SP_EL0.
        std::uint64_t flags;         ///< RFLAGS / SPSR_EL1.
        std::uint64_t fault_address; ///< CR2 / FAR_EL1 (0 si non pertinent).
        void*         registers;     ///< Bloc de registres brut, specifique a l'arch.
    };

    /// Signature d'un gestionnaire d'interruption.
    using Handler = void (*)(const Frame& frame);

    /**
     * @brief Initialiser le controleur d'interruptions et la table des vecteurs.
     */
    /**
     * @brief Initialisation **globale** du sous-systeme d'interruptions.
     *
     * A n'appeler qu'une fois, depuis le cœur d'amorçage : elle remet a zero la
     * table des gestionnaires, qui est partagee par tous les cœurs, et
     * programme les controleurs qui le sont aussi.
     */
    bool Init(void);

    /**
     * @brief Initialisation **par cœur**.
     *
     * A appeler sur chaque cœur, celui d'amorçage compris. Elle ne touche que
     * ce qui lui appartient en propre : sa table de descripteurs, son interface
     * de controleur, ses masques locaux.
     *
     * La distinction n'est pas cosmetique. Confondre les deux fait qu'un cœur
     * secondaire, en s'initialisant, efface les gestionnaires que le cœur
     * d'amorçage avait installes — et la panne survient bien plus tard, sur une
     * faute de page devenue soudain fatale.
     */
    bool InitLocal(void);

    /**
     * @brief Mise en service du routage **définitif** des interruptions de
     *        périphériques, une fois la mémoire virtuelle disponible.
     *
     * Certains contrôleurs ne sont pas atteignables au moment où `Init` doit
     * s'exécuter : leurs registres vivent au-delà de la fenêtre de périphériques
     * que l'espace du noyau projette à l'identique, et il faut une projection
     * explicite — donc un gestionnaire de mémoire virtuelle en service. Or `Init`
     * précède la pagination : sans elle, aucune exception ne serait traitée.
     *
     * D'où cette seconde phase. Sur x86_64 elle projette le Local APIC et
     * l'IO-APIC, bascule le routage des lignes de périphériques du PIC 8259A
     * vers l'IO-APIC, puis masque définitivement le PIC. Sur AArch64 et RISC-V,
     * le GIC et le PLIC tombent dans la fenêtre identité : il n'y a rien à faire,
     * et la fonction se contente de réussir.
     *
     * @returns `false` si la bascule a échoué. Ce n'est pas fatal : l'appelant
     *          garde le routage établi par `Init`.
     *
     * @pre L'espace d'adressage du noyau est en service.
     * @pre Les interruptions sont encore masquées au niveau du processeur.
     */
    bool InitRouting(void);

    /**
     * @brief Nom du contrôleur qui route effectivement les interruptions de
     *        périphériques, tel qu'il a été reconnu à l'exécution.
     *
     * Destiné au journal d'amorçage et aux tests. Une machine peut porter
     * plusieurs générations de contrôleur — PIC ou IO-APIC sur x86_64, GICv2 ou
     * GICv3 sur AArch64 — et savoir laquelle sert vaut mieux que de le déduire
     * d'un silence.
     */
    [[nodiscard]] const char* ControllerName(void);

    /**
     * @brief Associer un gestionnaire à un vecteur.
     * @param vector  Numero de vecteur absolu (voir ToVector pour les IRQ materielles).
     * @param handler Gestionnaire, ou nullptr pour detacher.
     * @returns `false` si le vecteur est hors bornes.
     */
    bool Register(std::uint32_t vector, Handler handler);

    /**
     * @brief Detacher le gestionnaire associe a `vector`.
     */
    bool Unregister(std::uint32_t vector);

    /**
     * @brief Convertit un numero de ligne materielle (IRQ) en numero de vecteur.
     *
     * x86_64 : IRQ 0 correspond au vecteur 32 apres remappage du PIC.
     * AArch64 : l'INTID du GIC est deja le numero de vecteur.
     */
    std::uint32_t ToVector(std::uint32_t irq);

    /// Masquer / demasquer une ligne materielle au niveau du controleur.
    void Mask(std::uint32_t irq);
    void Unmask(std::uint32_t irq);

    /**
     * @brief Signaler la fin de traitement d'une interruption au controleur.
     *        Appelee automatiquement par la HAL apres le gestionnaire.
     */
    void EndOfInterrupt(std::uint32_t irq);

    /// Lignes materielles standard, exposees de maniere portable.
    enum : std::uint32_t {
        IRQ_TIMER    = 0,   ///< PIT sur x86_64, Generic Timer (PPI) sur AArch64.
        IRQ_KEYBOARD = 1,   ///< Clavier PS/2 (x86 uniquement).
        IRQ_SERIAL   = 4,   ///< UART COM1 sur x86_64, PL011 sur AArch64.
        IRQ_MOUSE    = 12,  ///< Souris PS/2 (x86 uniquement).
    };

} /* namespace HAL::Interrupt */
