#pragma once

/**
 * @brief Tableau dynamique du noyau.
 *
 * ## Contrat : infaillible
 *
 * Aucune operation ne rapporte d'echec. L'epuisement du tas arrete le noyau
 * avec un diagnostic qui nomme le conteneur, plutot que de rendre un pointeur
 * nul dans lequel l'appelant ecrirait. Voir lib/storage.hpp pour ce que ce
 * choix implique, et pour les chemins de code auxquels il interdit ce type.
 *
 * ## Ce que le conteneur garantit
 *
 * - **Les elements sont construits, jamais assignes par-dessus du vide.** Le
 *   stockage est brut et chaque element y est bati par placement new. T n'a donc
 *   pas besoin d'etre constructible par defaut, et rien n'est construit deux
 *   fois.
 * - **Les destructeurs sont appeles** : a `pop_back`, a `clear`, à la
 *   destruction, et sur les elements deplaces lors d'une reallocation.
 * - **La copie est profonde, l'affectation aussi.** C'est ce que la version
 *   precedente ne faisait pas : elle declarait un constructeur de copie sans
 *   operateur d'affectation, laissant le compilateur en fabriquer un qui
 *   recopiait le *pointeur*. Deux vecteurs partageaient alors le meme bloc, que
 *   leurs deux destructeurs liberaient — une double liberation à chaque `a = b`.
 *
 * ## Ce qu'il ne garantit pas
 *
 * Aucune surete entre cœurs : le verrouillage appartient a l'appelant, seul a
 * savoir quelles operations doivent etre atomiques ensemble.
 */

#include <cstddef>
#include <new>
#include <utility>

#include "lib/contract.hpp"
#include "lib/storage.hpp"

namespace aura::kernel::lib {

template <typename T>
class Vector {
public:
    /// Capacite retenue au premier ajout : quatre elements, pour ne pas
    /// reallouer trois fois sur les tout petits vecteurs.
    static constexpr std::size_t INITIAL_CAPACITY = 4;

    constexpr Vector() = default;

    ~Vector() {
        DestroyAll();
        storage::Release(m_data, alignof(T));
    }

    // --- Copie : profonde des deux cotes ---

    Vector(const Vector& other) {
        Reserve(other.m_size);
        for (std::size_t index = 0; index < other.m_size; ++index) {
            new (Slot(index)) T(other.m_data[index]);
        }
        m_size = other.m_size;
    }

    Vector& operator=(const Vector& other) {
        if (this == &other) {
            // Sans ce test, l'effacement qui suit detruirait les elements qu'on
            // s'apprete a recopier.
            return *this;
        }

        DestroyAll();
        Reserve(other.m_size);
        for (std::size_t index = 0; index < other.m_size; ++index) {
            new (Slot(index)) T(other.m_data[index]);
        }
        m_size = other.m_size;
        return *this;
    }

    // --- Deplacement : le bloc change de proprietaire, rien n'est recopie ---

    Vector(Vector&& other) noexcept
        : m_data(other.m_data), m_size(other.m_size), m_capacity(other.m_capacity) {
        other.m_data     = nullptr;
        other.m_size     = 0;
        other.m_capacity = 0;
    }

    Vector& operator=(Vector&& other) noexcept {
        if (this == &other) {
            return *this;
        }

        DestroyAll();
        storage::Release(m_data, alignof(T));

        m_data     = other.m_data;
        m_size     = other.m_size;
        m_capacity = other.m_capacity;

        other.m_data     = nullptr;
        other.m_size     = 0;
        other.m_capacity = 0;
        return *this;
    }

    // --- Ajout ---

    void PushBack(const T& value) {
        GrowIfFull();
        new (Slot(m_size)) T(value);
        ++m_size;
    }

    void PushBack(T&& value) {
        GrowIfFull();
        new (Slot(m_size)) T(std::move(value));
        ++m_size;
    }

    /// Construit l'element sur place, sans copie ni deplacement intermediaire.
    template <typename... Arguments>
    T& EmplaceBack(Arguments&&... arguments) {
        GrowIfFull();
        T* element = new (Slot(m_size)) T(std::forward<Arguments>(arguments)...);
        ++m_size;
        return *element;
    }

    // --- Retrait ---

    void PopBack() {
        // Le vecteur vide n'est pas une erreur de programmation : `pop` sur une
        // pile epuisee est un cas courant. Il ne se passe simplement rien.
        if (m_size == 0) {
            return;
        }
        --m_size;
        m_data[m_size].~T();
    }

    void Clear() {
        DestroyAll();
    }

    // --- Capacite ---

    /**
     * @brief Garantit la place pour `capacity` elements.
     *
     * Ne reduit jamais : une reduction invaliderait des elements existants sans
     * que l'appelant l'ait demande.
     */
    void Reserve(std::size_t capacity) {
        if (capacity <= m_capacity) {
            return;
        }
        Reallocate(capacity);
    }

    [[nodiscard]] std::size_t GetSize() const { return m_size; }
    [[nodiscard]] std::size_t GetCapacity() const { return m_capacity; }
    [[nodiscard]] bool        IsEmpty() const { return m_size == 0; }

    // --- Acces ---
    //
    // Toujours verifie : un index hors bornes lit ou ecrit de la memoire qui
    // appartient a autre chose, et le symptome apparait alors tres loin de la
    // faute. Le cout d'une comparaison est sans commune mesure.

    [[nodiscard]] T& operator[](std::size_t index) {
        KERNEL_REQUIRE(index < m_size, "Vector : index hors bornes");
        return m_data[index];
    }

    [[nodiscard]] const T& operator[](std::size_t index) const {
        KERNEL_REQUIRE(index < m_size, "Vector : index hors bornes");
        return m_data[index];
    }

    [[nodiscard]] T&       front() { return (*this)[0]; }
    [[nodiscard]] const T& front() const { return (*this)[0]; }
    [[nodiscard]] T&       back() { return (*this)[m_size - 1]; }
    [[nodiscard]] const T& back() const { return (*this)[m_size - 1]; }

    [[nodiscard]] T*       GetData() { return m_data; }
    [[nodiscard]] const T* GetData() const { return m_data; }

    // --- Parcours, pour la boucle `for` par intervalle ---

    [[nodiscard]] T*       begin() { return m_data; }
    [[nodiscard]] T*       end() { return m_data + m_size; }
    [[nodiscard]] const T* begin() const { return m_data; }
    [[nodiscard]] const T* end() const { return m_data + m_size; }

private:
    [[nodiscard]] void* Slot(std::size_t index) {
        return static_cast<void*>(m_data + index);
    }

    void DestroyAll() {
        for (std::size_t index = m_size; index > 0; --index) {
            m_data[index - 1].~T();
        }
        m_size = 0;
    }

    void GrowIfFull() {
        if (m_size < m_capacity) {
            return;
        }

        // Le doublement donne un cout amorti constant. La borne evite qu'un
        // vecteur absurde ne fasse deborder le calcul et n'alloue un bloc plus
        // petit que ce qu'on croit y ranger.
        KERNEL_REQUIRE(m_capacity <= (~std::size_t{0}) / 2,
                       "Vector : capacite au-dela du representable");
        Reallocate(m_capacity == 0 ? INITIAL_CAPACITY : m_capacity * 2);
    }

    /**
     * @brief Deplace le contenu dans un bloc plus grand.
     *
     * Les elements sont **deplaces** et non copies quand T le permet, puis
     * detruits a leur ancienne place. La version precedente les assignait dans
     * un tableau construit par defaut, ce qui exigeait de T un constructeur par
     * defaut et faisait deux fois le travail.
     */
    void Reallocate(std::size_t capacity) {
        const std::size_t bytes =
            storage::ByteSize(capacity, sizeof(T), "Vector : taille au-dela du representable");
        T* fresh = static_cast<T*>(
            storage::Allocate(bytes, alignof(T), "Vector : tas epuise"));

        for (std::size_t index = 0; index < m_size; ++index) {
            new (static_cast<void*>(fresh + index)) T(std::move(m_data[index]));
            m_data[index].~T();
        }

        storage::Release(m_data, alignof(T));
        m_data     = fresh;
        m_capacity = capacity;
    }

    T*          m_data     = nullptr;
    std::size_t m_size     = 0;
    std::size_t m_capacity = 0;
};

} /* namespace aura::kernel::lib */
