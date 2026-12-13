#pragma once

/**
 * @file file_tree.hpp
 * @brief Arborescence d'un projet : repertoires repliables, ouverture d'un fichier.
 *
 * La liste est « aplatie » : seules les entrees visibles existent, avec leur
 * profondeur. Deplier un repertoire insere ses entrees (repertoires d'abord,
 * puis ordre alphabetique) ; le replier les retire. `Refresh` relit le disque
 * en gardant les repertoires deplies.
 */

#include <cstddef>
#include <cstdint>

#include "editor/files.hpp"
#include "lib/vector.hpp"
#include "ui/widgets/base.hpp"

namespace aura::editor {

    class FileTree : public ui::Widget {
    public:
        static constexpr std::size_t MAX_NODES = 1500;
        static constexpr std::int32_t ROW_HEIGHT = 22;

        using OpenCallback = void (*)(void* context, StringView path);

        FileTree() { m_focusable = true; }

        void SetOpenCallback(OpenCallback callback, void* context) {
            m_open = callback;
            m_context = context;
        }

        /// Change la racine (repertoire du projet) et relit son contenu.
        void SetRoot(StringView path);
        [[nodiscard]] StringView Root() const { return m_root.View(); }
        /// Relit le disque ; les repertoires deplies le restent.
        void Refresh();
        /// Selectionne (et rend visible) un fichier deja liste.
        void Reveal(StringView path);
        [[nodiscard]] std::size_t Count() const { return m_nodes.GetSize(); }
        [[nodiscard]] StringView PathAt(std::size_t index) const;
        [[nodiscard]] bool IsDirectoryAt(std::size_t index) const;
        [[nodiscard]] bool ExpandedAt(std::size_t index) const;
        /// Deplie ou replie un repertoire de la liste.
        void Toggle(std::size_t index);
        /// Repertoire de l'entree choisie (racine sinon) : cible d'une creation.
        [[nodiscard]] StringView SelectedDirectory() const;

        void Draw(gfx::Canvas& canvas, const ui::Theme& theme) override;
        bool OnEvent(const ui::Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;


    private:
        struct Node {
            PathText path{};
            std::uint16_t depth = 0;
            bool directory = false;
            bool expanded = false;
        };

        /// Entrees de `directory`, triees, a la profondeur `depth`.
        void ListChildren(StringView directory, std::uint16_t depth, aura::kernel::lib::Vector<Node>& out) const;
        void Activate(std::size_t index);
        void EnsureVisible();
        [[nodiscard]] std::int32_t VisibleRows() const;

        PathText m_root{};
        aura::kernel::lib::Vector<Node> m_nodes{};
        static constexpr std::size_t NONE = static_cast<std::size_t>(-1);
        std::size_t m_selected = NONE;  // NONE : aucune ligne choisie
        std::size_t m_top = 0;
        std::size_t m_hover = static_cast<std::size_t>(-1);
        OpenCallback m_open = nullptr;
        void* m_context = nullptr;
        std::uint64_t m_last_click_ms = 0;
        std::size_t m_last_click_index = static_cast<std::size_t>(-1);
    };

} /* namespace aura::editor */
