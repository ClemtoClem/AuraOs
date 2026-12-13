# Analyse SDL3 et SDL-UI pour AuraOS

Références lues : `apps-lib/libs/platform/sdl3` (wrapper C++), `development/sdl3/SDL`
(SDL3 amont), `SDL-UI/libs/ui` (UI, builder, layout).

## 1. Concepts SDL3 retenus

| Concept SDL3 | Implémentation AuraOS |
| --- | --- |
| `SDL_Renderer` : couleur de dessin, blend mode, alpha | `gfx::Canvas::SetBlendMode`/`SetDrawAlpha` ; modes `None`, `Blend`, `Add`, `Mod` |
| `SDL_SetRenderVSync` | `gfx::FramePacer` + `config::SystemSettings::vsync` ; cadence logicielle 60 Hz, une image sur deux ou désactivée |
| `SDL_SetRenderViewport` | `Canvas::SetViewport` : translation des coordonnées, clip implicite |
| `SDL_SetRenderClipRect` | `Canvas::SetClipRect`, `PushClip`, `PopClip` |
| `SDL_Texture` | `gfx::Texture` : surface, couleur/alpha mod, blend mode, filtre nearest/linear |
| `SDL_Surface` | `gfx::Surface` : pixels, pitch, format XRGB/ARGB, pixel/fill |
| `SDL_RenderTexture` | `Canvas::DrawTexture` (source/destination, modulation, filtre) |
| `SDL_RenderGeometry` / shaders | `gfx::Rasterizer3D` + `FragmentShader3D` ; pipeline logiciel, pas de Vulkan |
| Presentation logique | déjà en place : `gfx::DisplayLayout` / `PresentScaled` |
| Surface cible | non exposé au GPU ; les applications dessinent dans leurs tampons XRGB |

### Limite 3D

AuraOS bare-metal n'a ni pilote GPU ni Vulkan. Le module fournit un pipeline
logiciel déterministe (Q16.16, z-buffer, rasterisation, shader de fragments
optionnel) qui reprend la séparation vertex/projection/raster/fragment. Un
backend Vulkan pourra implémenter le même contrat lorsque le noyau exposera un
device GPU et une swapchain.

## 2. Concepts SDL-UI retenus

- Arbre de widgets statique, builders chaînables.
- `layout_dirty` / `styles_dirty` : `Widget::InvalidateLayout` et
  `ui::LayoutHost::Update`.
- Re-layout uniquement si le viewport ou un widget change.
- Poids `flex`, marges, taille min/max, `Measure` récursif.
- `Builder::MinWidth/MaxWidth/...` pour les contraintes.

## 3. Correspondance des fichiers

- `userland/include/gfx/surface.hpp` : Surface/Texture.
- `userland/include/gfx/canvas.hpp` + `src/gfx/canvas.cpp` : états SDL_Renderer.
- `userland/include/gfx/frame.hpp` : VSync.
- `userland/include/gfx/math3d.hpp` + `src/gfx/math3d.cpp` : maths fixes.
- `userland/include/gfx/rasterizer3d.hpp` + `src/gfx/rasterizer3d.cpp` : 3D.
- `userland/include/ui/layout.hpp` : hôte de layout dynamique.
- `userland/src/ui/widgets/container.cpp` : flex, marges, min/max.

## 4. Étapes restantes

1. Réécrire chaque application avec un arbre de widgets `ui::*` et des builders
   (les canvas 2D/3D restent des widgets `SurfaceView`/`CanvasView`).
2. Exposer un vrai backend GPU (Vulkan) une fois le pilote et la swapchain
   disponibles ; le contrat 3D ne change pas.
3. Ajouter un compilateur de shaders SPIR-V et des ressources GPU.
4. Étendre le protocole d'événements (clavier/IME, tactile, gamepad) en
   s'alignant sur `SDL_Event`.
