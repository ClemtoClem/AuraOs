#pragma once

/**
 * @file widgets.hpp
 * @brief Bibliotheque de widgets Aura, portee en C++ depuis SDL-UI.
 *
 * Tous les composants heritent de `ui::Widget`. Chacun expose un `Builder`
 * imbrique qui herite de `ui::Builder` ; les methodes de configuration sont
 * chainables et peuvent etre surchargees dans le builder du widget.
 *
 * Les implementations restent deterministes et bornees : tableaux fixes,
 * aucun allocateur dans le chemin de rendu. Les widgets complexes (editeur,
 * document, navigateur) fournissent le contrat et un rendu simplifie, pret a
 * recevoir un backend plus riche sans changer l'arbre.
 *
 * Chaque widget est declare dans `ui/widgets/<nom>.hpp` et implemente dans
 * `src/ui/widgets/<nom>.cpp` ; cet en-tete les rassemble.
 */

#include "ui/widgets/base.hpp"
#include "ui/widgets/container.hpp"
#include "ui/widgets/panel.hpp"
#include "ui/widgets/scroll_view.hpp"
#include "ui/widgets/grid.hpp"
#include "ui/widgets/card.hpp"
#include "ui/widgets/expander.hpp"
#include "ui/widgets/label.hpp"
#include "ui/widgets/button.hpp"
#include "ui/widgets/icon_button.hpp"
#include "ui/widgets/icon.hpp"
#include "ui/widgets/checkbox.hpp"
#include "ui/widgets/switch.hpp"
#include "ui/widgets/slider.hpp"
#include "ui/widgets/text_input.hpp"
#include "ui/widgets/toggle.hpp"
#include "ui/widgets/radio_button.hpp"
#include "ui/widgets/separator.hpp"
#include "ui/widgets/spacer.hpp"
#include "ui/widgets/progress_bar.hpp"
#include "ui/widgets/scroll_bar.hpp"
#include "ui/widgets/digits.hpp"
#include "ui/widgets/list_view.hpp"
#include "ui/widgets/tree.hpp"
#include "ui/widgets/menu_bar.hpp"
#include "ui/widgets/window_header.hpp"
#include "ui/widgets/app_bar.hpp"
#include "ui/widgets/tab_bar.hpp"
#include "ui/widgets/chips.hpp"
#include "ui/widgets/path_bar.hpp"
#include "ui/widgets/table.hpp"
#include "ui/widgets/item_view.hpp"
#include "ui/widgets/popup_menu.hpp"
#include "ui/widgets/dialog.hpp"
#include "ui/widgets/toast.hpp"
#include "ui/widgets/mini_player.hpp"
#include "ui/widgets/ring.hpp"
#include "ui/widgets/canvas_widget.hpp"
#include "ui/widgets/canvas_view.hpp"
#include "ui/widgets/surface_view.hpp"
#include "ui/widgets/text_view.hpp"
#include "ui/widgets/code_edit.hpp"
#include "ui/widgets/hex_view.hpp"
#include "ui/widgets/md_view.hpp"
#include "ui/widgets/doc_view.hpp"
#include "ui/widgets/image_view.hpp"
#include "ui/widgets/image.hpp"
#include "ui/widgets/page.hpp"
#include "ui/widgets/navigator.hpp"
#include "ui/widgets/remote_view.hpp"
