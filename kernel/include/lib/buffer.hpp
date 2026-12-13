#pragma once

#include <cstdint>
#include "kernel/memory.hpp"

namespace aura::kernel::lib {

/**
 * @brief Objet tampon (buffer) transmis au code de l'application.
 */
class Buffer {
private:
    /** @brief Permet à la classe BufferPool d'accéder aux membres internes. */
    template<size_t, size_t>
    friend class BufferPool;

    uint8_t *m_dataPtr;   /**< Pointeur vers la mémoire du tampon */
    size_t m_dataMax;     /**< Longueur maximale en octets allouée pour les données */
    size_t m_dataLen;     /**< Longueur actuelle des données dans le tampon, définie par l'application */

public:

    /**
     * @brief Récupère un pointeur constant vers les données du tampon.
     * 
     * @return Pointeur constant vers le tampon mémoire.
     */
    const uint8_t *data() {
        return m_dataPtr;
    }

    /**
     * @brief Récupère la capacité totale du tampon.
     * 
     * @return Taille en octets de l'espace de stockage alloué.
     */
    size_t capacity() const {
        return m_dataMax;
    }

    /**
     * @brief Efface le contenu du tampon (réinitialise la longueur des données à zéro).
     */
    void clear() {
        m_dataLen = 0;
    }

    /**
     * @brief Récupère la longueur des données actuellement stockées.
     * 
     * @return Longueur en octets des données dans le tampon.
     */
    size_t length() const {
        return m_dataLen;
    }

    /**
     * @brief Ajoute des données à la fin du tampon.
     *
     * @param[in] data Données à écrire dans le tampon.
     * @param[in] len  Longueur en octets des données à écrire.
     *
     * @return Le nombre d'octets écrits avec succès dans le tampon.
     */
    size_t append(const uint8_t *data, size_t len) {
        size_t write = len;

        // Limite l'écriture à la capacité restante du tampon
        if((m_dataMax - m_dataLen) < write){
            write = (m_dataMax - m_dataLen);
        }

        memcpy(&m_dataPtr[m_dataLen], data, write);
        m_dataLen += write;

        return write;
    }
};


/**
 * @brief Gestionnaire de tampons pré-alloués (Pool).
 * 
 * Contient la mémoire des tampons, une liste chaînée des blocs libres (freeList), 
 * et les fonctions d'allocation et de libération. Ne fait aucune allocation dynamique (heap).
 *
 * Utilise des paramètres de template pour définir la taille du pool et la taille
 * de chaque tampon au moment de la compilation.
 *
 * @tparam POOL_SIZE   Nombre de tampons dans le pool.
 * @tparam BUFFER_SIZE Taille en octets de chaque tampon individuel.
 */
template<size_t POOL_SIZE, size_t BUFFER_SIZE>
class BufferPool {
private:
    /** @brief Élément de stockage individuel du pool */
    struct element {
        Buffer buffer;              /**< Objet Buffer manipulé par l'application */
        struct element *next;       /**< Pointeur vers l'élément de stockage suivant (liste chaînée) */        
        uint8_t data[BUFFER_SIZE];  /**< Zone mémoire brute du tampon */
    };

    /**< Tableau statique contenant tous les éléments de stockage */
    struct element m_pool[POOL_SIZE];

    /**< Liste chaînée simple pointant vers le premier élément libre */
    struct element *m_freeList;
    
public:

    /** 
     * @brief Constructeur du BufferPool.
     * 
     * Initialise la mémoire à zéro et chaîne tous les éléments pour former 
     * la liste initiale des blocs libres (freeList).
     */
    BufferPool(void) {
        static_assert(POOL_SIZE > 0, "POOL_SIZE doit être d'au moins 1");

        size_t i;
        memset(m_pool, 0, sizeof(m_pool));
        m_freeList = m_pool;

        // Chaînage de tous les éléments sauf le dernier
        for(i=0; i < (POOL_SIZE-1); i++){
            m_pool[i].next = &m_pool[i+1];
            m_pool[i].buffer.m_dataPtr = m_pool[i].data;
            m_pool[i].buffer.m_dataMax = BUFFER_SIZE;                
        }

        // Configuration du dernier élément
        m_pool[i].buffer.m_dataPtr =  m_pool[i].data;
        m_pool[i].buffer.m_dataMax = BUFFER_SIZE;                
    };

    /**
     * @brief Alloue un tampon disponible depuis le pool.
     * 
     * @return Pointeur vers le Buffer alloué.
     * @retval nullptr Si le pool est épuisé (plus aucun tampon disponible).
     */
    Buffer *allocBuffer(void) {
        Buffer *retval = nullptr;

        if(m_freeList != nullptr){
            retval = &m_freeList->buffer;
            m_freeList = m_freeList->next;
            retval->m_dataLen = 0U; // Réinitialise la longueur pour le nouvel utilisateur
        }

        return retval;
    };

    /**
     * @brief Retourne un tampon précédemment alloué à la liste des éléments libres.
     *
     * Invalide également le pointeur du tampon (mis à nullptr) du côté 
     * de l'appelant pour prévenir les bugs d'utilisation après libération (use-after-free).
     * 
     * @param[in,out] b Double pointeur vers le tampon à libérer.
     */
    void freeBuffer(Buffer **b) {
        assert(b != nullptr);
        assert(*b != nullptr);
        assert((*b >= &pool->buffer) && (*b <= &pool[POOL_SIZE-1].buffer));
        
        // C'est valide car l'adresse de 'buffer' est la même que celle de la structure 'element' (POD)
        ((struct element *)(*b))->next = m_freeList;  
        m_freeList = (struct element *)(*b);
        *b = nullptr;
    }    
};

} /* namespace aura::kernel::lib */