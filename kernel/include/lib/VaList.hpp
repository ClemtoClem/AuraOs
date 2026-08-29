#pragma once
#include "cstdarg.hpp"

namespace kernel::lib {

    class VaList {
    private:
        va_list m_args;

    public:
        // Le constructeur prend une va_list existante et en fait une copie sûre.
        // Cela permet de ne pas altérer la va_list d'origine si elle est réutilisée.
        explicit VaList(va_list src) {
            va_copy(m_args, src);
        }

        // Le destructeur garantit l'appel à va_end
        ~VaList() {
            va_end(m_args);
        }

        // Suppression de la copie pour éviter les doubles libérations (double va_end)
        VaList(const VaList&) = delete;
        VaList& operator=(const VaList&) = delete;

        // Récupère l'argument suivant en spécifiant son type
        template <typename T>
        T next() {
            return va_arg(m_args, T);
        }

        // Permet d'obtenir la va_list brute si on doit l'envoyer à 
        // une fonction C standard (comme un formateur vsnprintf interne)
        va_list& raw() {
            return m_args;
        }
    };

} // namespace kernel::lib