#pragma once

/**
 * @brief Chaines du noyau : vue dans lib/text.hpp, chaine possedante ici.
 *
 * ## Contrat : infaillible
 *
 * `String` ne rapporte aucun echec. L'epuisement du tas arrete le noyau plutot
 * que de rendre un pointeur nul. Voir lib/storage.hpp pour ce que ce choix
 * implique.
 *
 * ## Toujours lisible comme une chaine C
 *
 * `ToCStr()` ne rend jamais `nullptr` : une chaine vide rend un litteral vide,
 * et non le pointeur nul. Un appelant peut donc la passer telle quelle a
 * n'importe quelle fonction attendant un `const char*`, sans test prealable —
 * c'est tout l'interet d'une chaine du noyau, ou le moindre oubli de test se
 * paie par une faute de page dans un gestionnaire de diagnostic.
 *
 * ## Une chaine vide n'alloue pas
 *
 * `String s;` ne touche pas au tas. C'est ce qui permet d'en declarer une comme
 * membre d'une structure, ou avant que le tas n'existe, sans consequence. La
 * version precedente allouait un octet des la construction par defaut.
 */

#include <cstddef>

#include "lib/contract.hpp"
#include "lib/storage.hpp"
#include "lib/text.hpp"

namespace aura::kernel::lib {

/**
 * @brief Chaine possedante, terminee par un zero.
 *
 * Invariants : `m_length < m_capacity` des qu'une allocation existe — la place
 * du zero final est toujours reservee, et jamais comptee dans la longueur.
 */
class String {
public:
    constexpr String() = default;

    String(const char* text) { Assign(StringView{text}); }
    String(StringView text) { Assign(text); }

    ~String() { storage::Release(m_data, alignof(char)); }

    // --- Copie profonde des deux cotes ---
    //
    // La version precedente declarait un constructeur de copie sans operateur
    // d'affectation : le compilateur en fabriquait un qui recopiait le pointeur,
    // et `a = b` menait a deux liberations du meme bloc.

    String(const String& other) { Assign(other.View()); }

    String& operator=(const String& other) {
        if (this != &other) {
            Assign(other.View());
        }
        return *this;
    }

    String& operator=(const char* text) {
        Assign(StringView{text});
        return *this;
    }

    // --- Deplacement ---

    String(String&& other) noexcept
        : m_data(other.m_data), m_length(other.m_length), m_capacity(other.m_capacity) {
        other.m_data     = nullptr;
        other.m_length   = 0;
        other.m_capacity = 0;
    }

    String& operator=(String&& other) noexcept {
        if (this == &other) {
            return *this;
        }

        storage::Release(m_data, alignof(char));
        m_data     = other.m_data;
        m_length   = other.m_length;
        m_capacity = other.m_capacity;

        other.m_data     = nullptr;
        other.m_length   = 0;
        other.m_capacity = 0;
        return *this;
    }

    // --- Lecture ---

    /// Jamais nullptr, meme sur une chaine vide qui n'a rien alloue.
    [[nodiscard]] const char* ToCStr() const { return m_data != nullptr ? m_data : ""; }

    [[nodiscard]] std::size_t GetLength() const { return m_length; }
    [[nodiscard]] bool        IsEmpty() const { return m_length == 0; }
    [[nodiscard]] std::size_t GetCapacity() const { return m_capacity; }

    [[nodiscard]] StringView View() const { return StringView{ToCStr(), m_length}; }
    operator StringView() const { return View(); }

    [[nodiscard]] char operator[](std::size_t index) const {
        KERNEL_REQUIRE(index < m_length, "String : index hors bornes");
        return m_data[index];
    }

    [[nodiscard]] char& operator[](std::size_t index) {
        KERNEL_REQUIRE(index < m_length, "String : index hors bornes");
        return m_data[index];
    }

    // --- Ecriture ---

    void Append(StringView text) {
        if (text.IsEmpty()) {
            return;
        }

        // La vue peut designer une partie de notre propre tampon — `s.Append(s)`
        // est legitime. La reallocation le ferait disparaitre sous nos pieds, on
        // retient donc de quoi le retrouver.
        const bool interne = m_data != nullptr && text.GetData() >= m_data &&
                             text.GetData() < m_data + m_length;
        const std::size_t decalage = interne
                                         ? static_cast<std::size_t>(text.GetData() - m_data)
                                         : 0;
        const std::size_t ajoute = text.GetLength();

        Reserve(m_length + ajoute);

        const char* source = interne ? (m_data + decalage) : text.GetData();
        storage::Copy(m_data + m_length, source, ajoute);

        m_length += ajoute;
        m_data[m_length] = '\0';
    }

    void Append(const char* text) { Append(StringView{text}); }

    void PushBack(char character) {
        Reserve(m_length + 1);
        m_data[m_length] = character;
        ++m_length;
        m_data[m_length] = '\0';
    }

    String& operator+=(StringView text) {
        Append(text);
        return *this;
    }

    String& operator+=(const char* text) {
        Append(StringView{text});
        return *this;
    }

    String& operator+=(char character) {
        PushBack(character);
        return *this;
    }

    /**
     * @brief Garantit la place pour `length` caracteres, zero final compris.
     *
     * Ne reduit jamais.
     */
    void Reserve(std::size_t length) {
        KERNEL_REQUIRE(length < ~std::size_t{0}, "String : longueur au-dela du representable");
        const std::size_t needed = length + 1;   // le zero final
        if (needed <= m_capacity) {
            return;
        }

        // Doublement, comme pour Vector : sans lui, une construction caractere
        // par caractere serait quadratique.
        std::size_t capacity = (m_capacity == 0) ? INITIAL_CAPACITY : m_capacity;
        while (capacity < needed) {
            KERNEL_REQUIRE(capacity <= (~std::size_t{0}) / 2,
                           "String : capacite au-dela du representable");
            capacity *= 2;
        }

        char* fresh = static_cast<char*>(
            storage::Allocate(capacity, alignof(char), "String : tas epuise"));

        storage::Copy(fresh, ToCStr(), m_length);
        fresh[m_length] = '\0';

        storage::Release(m_data, alignof(char));
        m_data     = fresh;
        m_capacity = capacity;
    }

    /**
     * @brief Insere `text` avant l'octet `position` (bornee a la longueur).
     *
     * `text` ne doit pas designer le tampon de la chaine elle-meme : une
     * reallocation le ferait disparaitre.
     */
    void Insert(std::size_t position, StringView text) {
        if (text.IsEmpty()) {
            return;
        }
        if (position > m_length) {
            position = m_length;
        }
        const std::size_t added = text.GetLength();
        Reserve(m_length + added);
        storage::Move(m_data + position + added, m_data + position, m_length - position);
        storage::Copy(m_data + position, text.GetData(), added);
        m_length += added;
        m_data[m_length] = '\0';
    }

    /**
     * @brief Retire `count` octets a partir de `position`.
     *
     * Les octets liberes en fin de tampon sont mis a zero : une saisie
     * masquee effacee ne laisse pas de copie au-dela de la longueur.
     */
    void Erase(std::size_t position, std::size_t count) {
        if (position >= m_length || count == 0) {
            return;
        }
        if (count > m_length - position) {
            count = m_length - position;
        }
        storage::Move(m_data + position, m_data + position + count, m_length - position - count);
        for (std::size_t index = m_length - count; index < m_length; ++index) {
            m_data[index] = '\0';
        }
        m_length -= count;
        m_data[m_length] = '\0';
    }

    /// Ramene la longueur a `length` (sans effet si elle est deja plus courte).
    void Truncate(std::size_t length) {
        if (length < m_length) {
            Erase(length, m_length - length);
        }
    }

    /// Ecrit des zeros sur tout le tampon, puis vide la chaine.
    void Wipe() {
        if (m_data != nullptr) {
            volatile char* data = m_data;
            for (std::size_t index = 0; index < m_capacity; ++index) {
                data[index] = '\0';
            }
        }
        m_length = 0;
    }

    /// Vide la chaine sans rendre son tampon : le prochain remplissage n'aura
    /// rien a reallouer.
    void Clear() {
        m_length = 0;
        if (m_data != nullptr) {
            m_data[0] = '\0';
        }
    }

    // --- Comparaison ---

    friend bool operator==(const String& left, const String& right) {
        return left.View() == right.View();
    }
    friend bool operator!=(const String& left, const String& right) {
        return !(left == right);
    }
    friend bool operator==(const String& left, const char* right) {
        return left.View() == StringView{right};
    }
    friend bool operator!=(const String& left, const char* right) {
        return !(left == right);
    }

private:
    /// Capacite du premier tampon, zero final compris.
    static constexpr std::size_t INITIAL_CAPACITY = 16;

    /**
     * @brief Remplace le contenu par `text`.
     *
     * Le texte peut designer notre propre tampon — `s = s.ToCStr()` est une
     * ecriture plausible, et une reallocation le ferait disparaitre sous nos
     * pieds. Ce cas est donc traite a part : le texte tient deja dans le
     * tampon, il suffit de le ramener au debut.
     */
    void Assign(StringView text) {
        if (text.IsEmpty()) {
            Clear();
            return;
        }

        if (m_data != nullptr && text.GetData() >= m_data &&
            text.GetData() < m_data + m_capacity) {
            const auto offset = static_cast<std::size_t>(text.GetData() - m_data);
            const std::size_t length = text.GetLength();

            // Les deux plages se recouvrent des que le texte commence au debut.
            storage::Move(m_data, m_data + offset, length);
            m_length         = length;
            m_data[m_length] = '\0';
            return;
        }

        Clear();
        Reserve(text.GetLength());
        storage::Copy(m_data, text.GetData(), text.GetLength());
        m_length         = text.GetLength();
        m_data[m_length] = '\0';
    }

    char*       m_data     = nullptr;
    std::size_t m_length   = 0;
    std::size_t m_capacity = 0;
};

} /* namespace aura::kernel::lib */
