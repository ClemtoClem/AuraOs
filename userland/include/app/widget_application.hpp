#pragma once

/**
 * @file widget_application.hpp
 * @brief Base des applications construites avec la fabrique de widgets.
 *
 * Toutes les applications integrees suivaient le meme schema : une arene, un
 * `ui::Ui`, un theme relu chaque seconde depuis le disque, un `Draw` qui
 * efface puis rend l'arbre, un `OnEvent` qui le parcourt. Cette base le porte
 * une fois pour toutes, et ajoute ce qui manquait :
 *
 * - **Disposition adaptative.** `Build` est rappele quand la fenetre franchit
 *   `app::COMPACT_WIDTH` : chaque application decrit une presentation bureau
 *   et une presentation mobile (`Compact()`), comme les applications SDL-UI.
 * - **Theme a chaud.** Un changement de theme reconstruit l'arbre avec la
 *   nouvelle palette, sans relire de fichier.
 * - **Construction sure.** L'arbre est construit sous `ui::BuildScope`, meme
 *   si d'autres applications construisent le leur en parallele.
 * - **Briques communes** : barre d'outils, carte, titre, bouton d'outil qui
 *   n'affiche que son icone en mode mobile.
 */

#include <cstddef>
#include <cstdint>

#include "app/application.hpp"
#include "ui/factory.hpp"
#include "ui/theme.hpp"
#include "ui/widgets.hpp"

namespace aura::app {

    class WidgetApplication : public Application {
    public:
        WidgetApplication(Context& context, void* arena, std::size_t arena_size);

        void OnStart() override;
        void Draw(gfx::Canvas& canvas) override;
        bool OnEvent(const ui::Event& event) override;
        void OnResize(std::int32_t width, std::int32_t height) override;
        void OnSettingsChanged(const config::SystemSettings& settings) override;

    protected:
        /// Decrit l'interface. `root` est une colonne pleine fenetre deja
        /// coloree ; `Compact()` indique la disposition attendue.
        virtual void Build(ui::NodeBuilder& root) = 0;
        /// Raccourcis clavier, consultes avant les widgets.
        virtual bool OnShortcut(const ui::Event& event) {
            (void)event;
            return false;
        }
        /// Appele avant chaque reconstruction, quand les widgets sont encore
        /// valides : recopier les saisies, essuyer les champs secrets (l'arene
        /// est ensuite reutilisee par le nouvel arbre).
        virtual void OnBeforeRebuild() {}
        /// Couche dessinee par-dessus l'arbre (menus, boites modales).
        virtual void DrawOverlay(gfx::Canvas& canvas) { (void)canvas; }
        /// Evenements de la couche superieure ; `true` les consomme.
        virtual bool HandleOverlay(const ui::Event& event) {
            (void)event;
            return false;
        }

        /// Reconstruit l'arbre immediatement. A ne pas appeler depuis le rappel
        /// d'un widget : utiliser `RequestRebuild`.
        void Rebuild();
        /// Reconstruction differee apres la distribution de l'evenement en
        /// cours : le widget qui a declenche le rappel reste valide.
        void RequestRebuild() {
            m_rebuild = true;
            m_context.Damage();
        }
        [[nodiscard]] bool Compact() const { return m_compact; }
        [[nodiscard]] const ui::Theme& Theme() const { return m_theme; }
        void Damage() { m_context.Damage(); }

        // --- Briques de construction communes ---
        [[nodiscard]] ui::NodeBuilder Toolbar() const;
        [[nodiscard]] ui::NodeBuilder Title(aura::kernel::lib::StringView text) const;
        [[nodiscard]] ui::NodeBuilder Caption(aura::kernel::lib::StringView text) const;
        [[nodiscard]] ui::NodeBuilder Card() const;
        /// Espace extensible : en fin de colonne, les elements precedents
        /// gardent leur hauteur naturelle au lieu d'une part egale.
        [[nodiscard]] static ui::NodeBuilder Fill() { return ui::factory::Spacer().Grow(1); }
        /// Bouton d'outil : icone + libelle, icone seule en mode mobile.
        [[nodiscard]] ui::NodeBuilder Tool(ui::Glyph glyph, aura::kernel::lib::StringView label,
                                           ui::Widget::Action action, void* context) const;

        static void SetLabel(ui::Widget* widget, aura::kernel::lib::StringView text);

        Context& m_context;
        ui::Theme m_theme;
        ui::Ui m_ui;

    private:
        bool m_compact = false;
        bool m_rebuild = false;
    };

    /// Variante qui embarque son arene : `class X : public WidgetApp<32 * 1024>`.
    template <std::size_t ArenaSize>
    class WidgetApp : public WidgetApplication {
    protected:
        explicit WidgetApp(Context& context) : WidgetApplication(context, m_arena, ArenaSize) {}

    private:
        alignas(16) unsigned char m_arena[ArenaSize];
    };

} /* namespace aura::app */
