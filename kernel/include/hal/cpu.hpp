#pragma once

#include "types.hpp"

namespace HAL::CPU {

    /**
     * @brief Initialiser le cœur d'execution courant.
     *
     * x86_64 : construit et charge la GDT 64 bits ainsi que la TSS.
     * AArch64 : verifie le niveau d'exception (EL1 attendu) et configure SCTLR_EL1.
     *
     * @returns Renvoie `true` si l'initialisation a reussi sinon `false`.
     */
    bool Init(void);

    /**
     * @brief Stoppe l'execution du processeur jusqu'à la prochaine interruption.
     */
    void Halt();

    /**
     * @brief Boucle d'arret definitif : interruptions masquees puis mise en veille.
     */
    [[noreturn]] void HaltForever(void);

    /**
     * @brief Indique au processeur qu'on est dans une boucle d'attente active
     *        (`pause` sur x86, `yield` sur ARM) afin d'economiser le pipeline.
     */
    void Relax(void);

    /**
     * @brief Identifiant materiel du cœur courant (APIC ID / MPIDR_EL1.Aff0).
     */
    std::uint64_t CoreId(void);

    /**
     * @brief Chaine d'identification du processeur (marque CPUID / MIDR_EL1).
     */
    const char* VendorName(void);

    // ====================================================
    // DONNEES LOCALES AU COEUR
    // ====================================================

    /**
     * @brief Retient un pointeur propre au cœur courant.
     *
     * Chaque architecture dispose d'un registre reserve a cet usage :
     *
     *   x86_64  : IA32_GS_BASE
     *   AArch64 : TPIDR_EL1
     *   RISC-V  : tp
     *
     * C'est ce qui permet a `Cpu::Current()` de repondre en une lecture de
     * registre plutot qu'en parcourant la table de topologie. Le code generique
     * ne connait aucun de ces trois noms.
     *
     * @pre Appèle une fois par cœur, tot dans son initialisation.
     */
    void  SetLocal(void* pointer);

    /// Le pointeur retenu par SetLocal sur ce cœur. Nul avant le premier appel.
    void* GetLocal(void);

    /**
     * @brief Compteur de cycles monotone (TSC / CNTPCT_EL0).
     */
    std::uint64_t Timestamp(void);

    // ====================================================
    // GESTION DES INTERRUPTIONS
    // ====================================================

    /**
     * @brief Initialiser l'Interrupt Descriptor Table et les exceptions CPU.
     * @returns Renvoie `true` si l'initialisation a réussie sinon `false`.
     */
    bool InitInterrupts(void);

    /**
     * @brief Désactiver les interruptions du processeur.
     */
    void DisableInterrupts(void);

    /**
     * @brief Activer les interruptions du processeur.
     */
    void EnableInterrupts(void);

    /**
     * @brief Vérifier si les interruptions du processeur sont activées.
     * @returns Retourne `true` si activées, sinon `false`.
     */
    bool AreInterruptsEnabled(void);

    /**
     * @brief Section critique RAII : masque les interruptions à la construction
     *        et restaure *exactement* l'etat precedent à la destruction.
     */
    class InterruptGuard {
    public:
        InterruptGuard() : m_was_enabled(AreInterruptsEnabled()) { DisableInterrupts(); }
        ~InterruptGuard() { if (m_was_enabled) EnableInterrupts(); }

        InterruptGuard(const InterruptGuard&)            = delete;
        InterruptGuard& operator=(const InterruptGuard&) = delete;

    private:
        bool m_was_enabled;
    };

} /* namespace HAL::CPU */
