#pragma once

/**
 * @file runtime.hpp
 * @brief Mise en service de l'ordonnancement, et façade du noyau.
 *
 * Un ordonnanceur et un fil de repos par cœur, rangés en `PerCpu`. C'est le seul
 * endroit qui connaisse à la fois les cœurs et les fils : ni `LocalScheduler` ni
 * `Thread` ne savent combien de cœurs la machine possède.
 */

#include <cstddef>

#include "cpu/cpu_id.hpp"
#include "memory/core/memory_error.hpp"
#include "sched/scheduler.hpp"
#include "sched/thread.hpp"

namespace aura::kernel::sched {

    /**
     * @brief Prépare l'ordonnanceur du cœur courant et son fil de repos.
     *
     * @param frames Gestionnaire physique, source des piles.
     * @returns `false` si le fil de repos n'a pas pu être créé — le cœur reste
     *          alors sans ordonnanceur plutôt que d'en avoir un inutilisable.
     *
     * @post `CurrentScheduler()` est en service sur ce cœur.
     */
    [[nodiscard]] bool InitialiseLocalScheduler(memory::PhysicalMemoryManager& frames);

    /**
     * @brief Fait entrer le cœur courant dans son fil de repos. Ne revient jamais.
     *
     * Le cœur s'exécute sur la pile où il se trouve, qui devient de fait le
     * contexte du fil de repos : la première fois qu'un autre fil lui rendra la
     * main, c'est là qu'il reviendra. Le contexte préparé par `Initialise` n'est
     * donc jamais emprunté, et c'est sans conséquence.
     *
     * @pre `InitialiseLocalScheduler` a réussi sur ce cœur.
     */
    [[noreturn]] void EnterIdle();

    // L'ordonnanceur du cœur courant.
    [[nodiscard]] Scheduler& CurrentScheduler();

    // L'ordonnanceur d'un cœur désigné, pour l'observation et l'équilibrage.
    [[nodiscard]] Scheduler& SchedulerOf(CpuId cpu);

    /**
     * @brief Crée un fil et le confie à l'ordonnanceur du cœur courant.
     *
     * @param entry    Fonction exécutée par le fil.
     * @param argument Valeur transmise à @p entry.
     * @param name     Nom court, pour les diagnostics. Non copié.
     * @param priority Priorité initiale.
     *
     * @returns Le fil créé, ou NONE si la mémoire manque. Le fil appartient au
     *          noyau et vit jusqu'à ce que `Reap` le reprenne.
     */
    [[nodiscard]] lib::Option<lib::RefMut<Thread>> Spawn(
        Thread::Entry entry,
        void* argument,
        const char* name,
        Priority priority = PRIORITY_NORMAL,
        TaskClass task_class = TaskClass::Kernel);

    /**
     * @brief Crée un fil et le confie à un cœur désigné.
     *
     * @param cpu Cœur destinataire. Doit être en ligne : confier un fil à un
     *            cœur éteint le laisserait en file sans que personne ne l'élise.
     *
     * @returns Le fil créé, ou NONE si la mémoire manque ou si le cœur n'est pas
     *          disponible.
     *
     * @post Le cœur destinataire a été prévenu par interruption
     *       inter-processeur : un cœur au repos ignorerait sinon qu'on lui a
     *       donné du travail, et resterait endormi jusqu'au prochain tick.
     */
    [[nodiscard]] lib::Option<lib::RefMut<Thread>> SpawnOn(
        CpuId cpu,
        Thread::Entry entry,
        void* argument,
        const char* name,
        Priority priority = PRIORITY_NORMAL,
        TaskClass task_class = TaskClass::Kernel);

    /**
     * @brief Confie une tâche à un nouveau fil du cœur courant.
     *
     * La tâche doit rester vivante jusqu'à la fin du fil ; le noyau ne la
     * possède pas et ne la détruit pas. C'est la même règle que pour un
     * `Process::Entry`, rendue explicite par le type.
     */
    [[nodiscard]] lib::Option<lib::RefMut<Thread>> Spawn(
        Task& task, Priority priority = PRIORITY_NORMAL);

    /// Variante sur un cœur désigné.
    [[nodiscard]] lib::Option<lib::RefMut<Thread>> SpawnOn(
        CpuId cpu, Task& task, Priority priority = PRIORITY_NORMAL);

    /**
     * @brief Demande à un cœur de réexaminer sa file.
     *
     * Sur place si c'est le cœur courant, par interruption inter-processeur
     * sinon : un cœur au repos ignore qu'on lui a confié du travail tant que
     * rien ne l'interrompt.
     */
    void RequestReschedule(CpuId cpu);

    // Rend la main volontairement. @returns `true` si un autre fil a pris le relais.
    bool Yield();

    /**
     * @brief Endort le fil courant pendant au moins `milliseconds`.
     *
     * Le fil quitte la file de son cœur jusqu'à l'échéance, que le battement
     * suivant constate (granularité : une période du minuteur). Avant le
     * démarrage de l'ordonnanceur, ou depuis le fil de repos, on retombe sur
     * l'attente du minuteur.
     */
    void SleepMs(std::uint64_t milliseconds);

    // Termine le fil courant. Ne revient jamais.
    [[noreturn]] void Exit();

    /**
     * @brief Rend les ressources des fils terminés.
     *
     * Séparée d'`Exit` à dessein : un fil ne peut pas libérer la pile sur
     * laquelle il s'exécute. C'est un autre fil, plus tard, qui la reprend.
     *
     * @returns Nombre de fils repris.
     */
    std::size_t Reap();

    /**
     * @brief `true` quand le fil identifié par `id` a définitivement fini.
     *
     * Un identifiant déjà repris n'est plus présent dans la réserve : il
     * appartient donc lui aussi au passé. Cette interrogation survit à la
     * réutilisation d'un emplacement de fil, contrairement à un pointeur
     * `Thread*` conservé par un autre sous-système.
     */
    [[nodiscard]] bool IsThreadFinished(ThreadId id);

    // Nombre de fils vivants, tous états confondus.
    [[nodiscard]] std::size_t ThreadCount();

    // Le fil en cours d'exécution sur ce cœur.
    [[nodiscard]] Thread* CurrentThread();

    // Nombre maximal de fils que cette compilation sait décrire.
    inline constexpr std::size_t MAX_THREADS = 32;

}
 // namespace aura::kernel::sched