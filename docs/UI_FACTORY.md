# Factory UI : arbre, IDs et layout

## API

```cpp
alignas(16) static unsigned char storage[64 * 1024];
ui::Ui ui(storage, sizeof(storage), ui::Theme::Dark());

ui::Widget* status = nullptr;
ui::WidgetId button_id = 0;

ui.Root(ui::Box().Padding(16).Gap(8).Children({
    ui::Text("Parametres").Bold().FontSize(24),
    ui::factory::Separator(),
    ui::factory::Button("Appliquer").Ref(button_id),
    ui::Text("...").Ref(status),
    ui::Box().Absolute(ui::Anchor::Center).Width(120).Height(44),
}));
ui.Render(canvas);
ui.Handle(event);
```

- `ui::Ui` possède une arène fixe ; chaque `Create` reçoit un `WidgetId`
  unique et est enregistré dans `Ui::Find`.
- `ui::NodeBuilder` est copiable : il peut être passé dans
  `std::initializer_list<NodeBuilder>`.
- `Box`, `Row`, `Column` et `Text` existent aussi dans `ui` ; `Button`, `Panel`,
  `Spacer` et `Separator` sont dans `ui::factory` pour éviter le conflit C++
  entre une classe et une fonction de même nom.
- Le layout résout les `Dimension` (`px`, % parent/root/viewport, % police)
  sans flottant. Les positions absolues, ancres, `PreferredWidth/Height`,
  poids flex et `Justify` sont pris en compte.

## Contraintes AuraOS

Les unités sont entières : le userland AArch64/RISC-V est compilé avec
`-mgeneral-regs-only`. Les pourcentages sont des entiers (50 = 50 %).

## Complété

- `Overflow::Hidden/Scroll`, molette et barre de défilement.
- Ombres par couches (`Shadow`).
- `ResolveFonts` récursif avec bornes min/max.
- Flex shrink itératif avec freezing min/max.
- Paramètres, Moniteur, Multimédia, Éditeur et Terminal migrés vers
  `Ui`/`NodeBuilder`.

## Restant

- Migrer l'Explorateur.
- Le noyau ne sauvegarde pas encore le contexte FP/SIMD ; les unités de
  layout restent entières pour cette raison.
